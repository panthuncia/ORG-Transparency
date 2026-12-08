#ifndef AVBOIT_COMMON_HLSLI
#define AVBOIT_COMMON_HLSLI

// The transparency module's AVBOIT helpers, shared by its screen-space passes and its fragment interface (oit.fragment.v2,
// oitFragment.hlsli). They read the module's own resources by name: Oit::Frame (the frame's constants), Oit::SliceLayout
// (the adaptive fit's layout for the frame) and Oit::DepthWarpLUT; a pass that calls them declares those names.
//
//   AvboitFrame AvboitLoadFrame()                         this frame's constants (Oit::Frame)
//   AvboitParams AvboitLoadParams()                       the slice layout the helpers below take (Oit::Frame + Oit::SliceLayout)
//   float GetAVBOITLuma(float3 value), bool UsesChromaticTransmittance(float3 tint)
//   float3 ComputeChromaticExtinctionOpticalDepth(float scalarOpticalDepth, float3 tint)
//   uint GetChromaticExtinctionSliceIndex(params, sliceIndex, channelIndex)
//   float ComputeBaseDepthSliceCoordinate(params, depth), ComputeDepthSliceCoordinate(params, depth)
//                                                         a fragment's depth to its (depth-warped) slice coordinate
//   float ComputeLookupSliceCoordinate(params, sliceCoordinate)
//   float3 SampleIntegratedTransmittanceAtSliceCoordinate(integratedTransmittance, params, pixel, sliceCoordinate)
//                                                         the transmittance in front of a fragment
//   float AvboitHardwareDepth(AvboitFrame frame, float linearDepth)
//                                                         a linear depth as the primary camera's projection writes it

#include "ORGModuleServices/Modules/orgModuleAbi.hlsli"
#include "OitShaders/include/avboitTypes.hlsli"

// The slice layout every helper takes: the frame's constants with the adaptive fit's virtual slice count and depth
// distribution for the frame.
struct AvboitParams
{
    uint sliceCount;
    uint virtualSliceCount;
    uint lowResolutionWidth;
    uint lowResolutionHeight;
    uint renderWidth;
    uint renderHeight;
    float sliceNearDepth;   // the slice domain: the layout's fitted one (BF-24), or the camera's planes before a fit
    float sliceFarDepth;
    float depthDistributionExponent;
    float lookupDepthBiasInSlices;
    float zeroTransmittanceThreshold;
};

AvboitFrame AvboitLoadFrame()
{
    ConstantBuffer<AvboitFrame> frame = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Frame)];
    return frame;
}

AvboitParams AvboitMakeParams(AvboitFrame frame, AvboitSliceLayout layout)
{
    AvboitParams params;
    params.sliceCount = frame.sliceCount;
    params.virtualSliceCount = layout.virtualSliceCount;
    params.lowResolutionWidth = frame.lowResolutionWidth;
    params.lowResolutionHeight = frame.lowResolutionHeight;
    params.renderWidth = frame.renderWidth;
    params.renderHeight = frame.renderHeight;
    const bool fitted = layout.sliceFarDepth > layout.sliceNearDepth && layout.sliceNearDepth > 0.0f;
    params.sliceNearDepth = fitted ? layout.sliceNearDepth : frame.viewNearDepth;
    params.sliceFarDepth = fitted ? layout.sliceFarDepth : frame.viewFarDepth;
    params.depthDistributionExponent = layout.depthDistributionExponent;
    params.lookupDepthBiasInSlices = frame.lookupDepthBiasInSlices;
    params.zeroTransmittanceThreshold = frame.zeroTransmittanceThreshold;
    return params;
}

AvboitParams AvboitLoadParams()
{
    StructuredBuffer<AvboitSliceLayout> layout = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::SliceLayout)];
    return AvboitMakeParams(AvboitLoadFrame(), layout[0]);
}

float GetAVBOITLuma(float3 value)
{
    return dot(value, float3(0.2126f, 0.7152f, 0.0722f));
}

bool UsesChromaticTransmittance(float3 tint)
{
    const float maxChannel = max(tint.r, max(tint.g, tint.b));
    const float minChannel = min(tint.r, min(tint.g, tint.b));
    return maxChannel - minChannel > 1.0e-3f;
}

float3 ComputeChromaticExtinctionOpticalDepth(float scalarOpticalDepth, float3 tint)
{
    const float3 clampedTint = saturate(tint);
    const float3 channelAbsorption = -log(max(clampedTint, 1.0e-3f.xxx));
    const float averageAbsorption = max(
        (channelAbsorption.r + channelAbsorption.g + channelAbsorption.b) / 3.0f,
        1.0e-4f);
    return scalarOpticalDepth * (channelAbsorption / averageAbsorption.xxx);
}

uint GetChromaticExtinctionSliceIndex(AvboitParams config, uint sliceIndex, uint channelIndex)
{
    return sliceIndex + channelIndex * config.sliceCount;
}

float ComputeDepthWarpLUTSampleCoordinate(AvboitParams config, float baseSliceCoordinate)
{
    if (config.virtualSliceCount <= 1u)
    {
        return 0.0f;
    }

    return saturate(baseSliceCoordinate / (float)(config.virtualSliceCount - 1u)) *
        (float)(AVBOIT_DEPTH_WARP_LUT_RESOLUTION - 1u);
}

float ComputeBaseSliceCoordinateFromDepthWarpLUTSampleCoordinate(AvboitParams config, float lutSampleCoordinate)
{
    if (config.virtualSliceCount <= 1u)
    {
        return 0.0f;
    }

    return saturate(lutSampleCoordinate / (float)(AVBOIT_DEPTH_WARP_LUT_RESOLUTION - 1u)) *
        (float)(config.virtualSliceCount - 1u);
}

float SampleDepthWarpLUT(
    StructuredBuffer<AvboitDepthWarpLUTEntry> depthWarpLUT,
    float lutSampleCoordinate)
{
    const uint lutIndex0 = min(
        (uint)floor(lutSampleCoordinate),
        AVBOIT_DEPTH_WARP_LUT_RESOLUTION - 1u);
    const uint lutIndex1 = min(
        lutIndex0 + 1u,
        AVBOIT_DEPTH_WARP_LUT_RESOLUTION - 1u);
    const AvboitDepthWarpLUTEntry depthWarpEntry0 = depthWarpLUT[lutIndex0];
    if (lutIndex0 == lutIndex1 ||
        (depthWarpEntry0.flags & AVBOIT_DEPTH_WARP_FLAG_FILTER_TO_NEXT) == 0u)
    {
        return depthWarpEntry0.warpedSliceCoordinate;
    }

    const AvboitDepthWarpLUTEntry depthWarpEntry1 = depthWarpLUT[lutIndex1];
    return lerp(
        depthWarpEntry0.warpedSliceCoordinate,
        depthWarpEntry1.warpedSliceCoordinate,
        saturate(lutSampleCoordinate - (float)lutIndex0));
}

float ComputeBaseDepthSliceCoordinate(AvboitParams config, float depth)
{
    const float depthRange = max(config.sliceFarDepth - config.sliceNearDepth, 1.0e-5f);
    const float normalizedDepth = saturate((depth - config.sliceNearDepth) / depthRange);
    const float depthExponent = max(config.depthDistributionExponent, 1.0e-4f);
    const float distributedDepth = pow(normalizedDepth, depthExponent);
    const uint domainSliceCount = max(config.virtualSliceCount, max(config.sliceCount, 1u));
    return distributedDepth * (float)(domainSliceCount - 1u);
}

float ComputeDepthSliceCoordinate(AvboitParams config, float depth)
{
    const float baseSliceCoordinate = ComputeBaseDepthSliceCoordinate(config, depth);
    if (config.virtualSliceCount == 0u)
    {
        return baseSliceCoordinate;
    }

    StructuredBuffer<AvboitDepthWarpLUTEntry> depthWarpLUT = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::DepthWarpLUT)];
    return SampleDepthWarpLUT(depthWarpLUT, ComputeDepthWarpLUTSampleCoordinate(config, baseSliceCoordinate));
}

float ComputeLookupSliceCoordinate(AvboitParams config, float sliceCoordinate)
{
    return clamp(
        sliceCoordinate - config.lookupDepthBiasInSlices,
        0.0f,
        (float)(max(config.sliceCount, 1u) - 1u));
}

float3 SampleIntegratedTransmittanceAtSliceCoordinate(
    Texture2DArray<float4> integratedTransmittanceTexture,
    AvboitParams config,
    uint2 pixel,
    float sliceCoordinate)
{
    if (config.sliceCount == 0u ||
        config.lowResolutionWidth == 0u ||
        config.lowResolutionHeight == 0u ||
        config.renderWidth == 0u ||
        config.renderHeight == 0u)
    {
        return 1.0f.xxx;
    }

    const float2 uv = (float2(pixel) + 0.5f) /
        float2((float)config.renderWidth, (float)config.renderHeight);
    const float lookupSliceCoordinate = ComputeLookupSliceCoordinate(config, sliceCoordinate);
    const uint sliceIndex = min((uint)floor(lookupSliceCoordinate), config.sliceCount - 1u);
    const float sliceLerpFactor = saturate(lookupSliceCoordinate - (float)sliceIndex);
    const float3 previousTransmittance = sliceIndex == 0u
        ? 1.0f.xxx
        : integratedTransmittanceTexture.SampleLevel(g_linearClamp, float3(uv, (float)(sliceIndex - 1u)), 0.0f).rgb;
    const float3 currentTransmittance = integratedTransmittanceTexture.SampleLevel(
        g_linearClamp,
        float3(uv, (float)sliceIndex),
        0.0f).rgb;
    return lerp(previousTransmittance, currentTransmittance, sliceLerpFactor);
}

// The hardware depth the primary camera's projection gives a view-space distance (row vectors; view space looks down -z),
// clamped to the view's depth range: the early depth writes it, and a provider's shading raster is tested against it.
float AvboitHardwareDepth(AvboitFrame frame, float linearDepth)
{
    const float nearPlane = max(frame.viewNearDepth, 1.0e-5f);
    const float farPlane = max(frame.viewFarDepth, nearPlane + 1.0e-5f);
    const float viewZ = -clamp(linearDepth, nearPlane, farPlane);
    const float4x4 projection = frame.cameraUnjitteredProjection;
    const float clipZ = viewZ * projection[2][2] + projection[3][2];
    const float clipW = viewZ * projection[2][3] + projection[3][3];
    return saturate(clipZ / clipW);
}

#endif // AVBOIT_COMMON_HLSLI
