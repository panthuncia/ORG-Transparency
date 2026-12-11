#ifndef OIT_FRAGMENT_HLSLI
#define OIT_FRAGMENT_HLSLI

// The transparency module's fragment interface (oit.fragment.v3): what a geometry provider's transparent pixel shaders call in
// each phase, on plain values, so the provider knows nothing of AVBOIT's volumes and the module nothing of the provider's
// materials. A provider's pass declares the phase's resources with oit::DeclarePhase (OIT/OitPhase.h); its fragments then
// call:
//
//   occupancy phase (low resolution raster):
//     void OitWriteOccupancy(uint2 lowPixel, float linearDepth)
//         also gathers the frame's depth bounds (Oit::DepthBounds) for the next frame's slice domain
//   capture phase (extinction; low or full resolution raster):
//     void OitCaptureExtinction(uint2 lowPixel, float linearDepth, float3 through, float share)
//         share: the part of a low resolution pixel one fragment covers (1 for a low resolution raster,
//         1 / AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR^2 for a full resolution one)
//   shade phase (full resolution raster, three render targets: accumulation, normalization, shading extinction):
//     bool OitShadeTransmittance(uint2 pixel, float linearDepth, out float3 transmittance)
//         false: the fragment is hidden behind the transmittance threshold and writes zeros
//     void OitShadeOutputs(float3 through, float3 premultipliedRadiance, float3 transmittance,
//                          out float4 accumulation, out float4 normalization, out float4 shadingExtinction)
//   any phase:
//     uint2 OitRenderSize(), OitLowResolutionSize()   the full and low resolution sizes the module's targets have
//     OitFrameCamera OitPrimaryCamera()                the primary camera the module composites for (position, view,
//                                                      viewProjection as rasterized; row vectors), for a provider
//                                                      without a camera of its own
//
// The contract: a fragment is two values.
//   through                the per-channel throughput Q in [0, 1]: the share of the light behind the fragment that passes
//                          straight through it. A fragment of coverage a that blocks what it covers has Q = 1 - a; a surface
//                          of coverage C whose covered part transmits T has Q = (1 - C) + C T. Its optical depth is -ln Q
//                          per channel: equal channels are plain extinction, unequal ones chromatic extinction.
//   premultipliedRadiance  the light the fragment sends towards the camera, already weighted by its coverage: a L for the
//                          first fragment above, C L for the surface.
// The module derives the rest (the weights 1 - Q, the optical depths) itself. One fragment alone composites to
// premultipliedRadiance + Q times the background. A provider tests its fragments against its own opaque depth before calling
// these.

// The contract's version. A provider defines OIT_FRAGMENT_EXPECTED_VERSION to the version it was written for before it includes
// this file; a provider written for another version then fails to compile here instead of passing values of the old meaning.
#define OIT_FRAGMENT_VERSION 3
#if !defined(OIT_FRAGMENT_EXPECTED_VERSION)
#error "oit.fragment: define OIT_FRAGMENT_EXPECTED_VERSION (the contract version the provider was written for) before including oitFragment.hlsli"
#elif OIT_FRAGMENT_EXPECTED_VERSION != OIT_FRAGMENT_VERSION
#error "oit.fragment: the provider was written for another contract version (this is oit.fragment.v3)"
#endif

#include "OitShaders/include/avboitCommon.hlsli"

struct OitFrameCamera
{
    float3 positionWorldSpace;
    float4x4 view;
    float4x4 viewProjection;
};

uint2 OitRenderSize()
{
    const AvboitFrame frame = AvboitLoadFrame();
    return uint2(frame.renderWidth, frame.renderHeight);
}

uint2 OitLowResolutionSize()
{
    const AvboitFrame frame = AvboitLoadFrame();
    return uint2(frame.lowResolutionWidth, frame.lowResolutionHeight);
}

OitFrameCamera OitPrimaryCamera()
{
    const AvboitFrame frame = AvboitLoadFrame();
    OitFrameCamera camera;
    camera.positionWorldSpace = frame.cameraPositionWorldSpace.xyz;
    camera.view = frame.cameraView;
    camera.viewProjection = frame.cameraViewProjection;
    return camera;
}


void OitWriteOccupancy(uint2 lowPixel, float linearDepth)
{
    const AvboitParams config = AvboitLoadParams();
    const float virtualSliceCoordinate = ComputeBaseDepthSliceCoordinate(config, linearDepth);
    const uint virtualSliceIndex0 = min((uint)floor(virtualSliceCoordinate), config.virtualSliceCount - 1u);
    const uint virtualSliceIndex1 = min(virtualSliceIndex0 + 1u, config.virtualSliceCount - 1u);
    RWTexture2D<float> occupancyTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Occupancy)];
    RWTexture2D<uint> occupancySliceMaskTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::OccupancySliceMask)];
    occupancyTexture[lowPixel] = 1.0f;

    const uint sliceBit0 = 1u << virtualSliceIndex0;
    const uint sliceBit1 = 1u << virtualSliceIndex1;
    const uint occupancySliceMask = virtualSliceIndex0 == virtualSliceIndex1 ? sliceBit0 : (sliceBit0 | sliceBit1);
    uint ignoredOccupancyMask;
    InterlockedOr(occupancySliceMaskTexture[lowPixel], occupancySliceMask, ignoredOccupancyMask);

    // The frame's depth bounds (Oit::DepthBounds), the next frame's slice domain: one atomic per wave. Positive floats order as
    // their bits.
    const uint depthBits = asuint(max(linearDepth, 0.0f));
    const uint waveNearest = WaveActiveMin(depthBits);
    const uint waveFarthest = WaveActiveMax(depthBits);
    if (WaveIsFirstLane())
    {
        RWStructuredBuffer<uint> depthBounds = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::DepthBounds)];
        uint ignoredBound;
        InterlockedMin(depthBounds[0], waveNearest, ignoredBound);
        InterlockedMax(depthBounds[1], waveFarthest, ignoredBound);
    }
}

void OitCaptureExtinction(uint2 lowPixel, float linearDepth, float3 through, float share)
{
    const AvboitParams config = AvboitLoadParams();
    const float sliceCoordinate = ComputeDepthSliceCoordinate(config, linearDepth);
    const uint sliceIndex0 = min((uint)floor(sliceCoordinate), config.sliceCount - 1u);
    const uint sliceIndex1 = min(sliceIndex0 + 1u, config.sliceCount - 1u);

    const float3 channelOpticalDepth = OitOpticalDepth(through) * share;
    const float opticalDepth = (channelOpticalDepth.r + channelOpticalDepth.g + channelOpticalDepth.b) / 3.0f;
    const float sliceWeight1 = saturate(sliceCoordinate - (float)sliceIndex0);
    const float sliceWeight0 = 1.0f - sliceWeight1;

    const bool useChromaticExtinction = UsesChromaticTransmittance(through);
    const float opticalDepth0 = opticalDepth * sliceWeight0;
    const float opticalDepth1 = opticalDepth * sliceWeight1;

    if (!useChromaticExtinction)
    {
        uint quantizedExtinction0 = (uint)round(opticalDepth0 * AVBOIT_EXTINCTION_QUANTIZATION_SCALE);
        uint quantizedExtinction1 = (uint)round(opticalDepth1 * AVBOIT_EXTINCTION_QUANTIZATION_SCALE);
        if (quantizedExtinction0 == 0u && quantizedExtinction1 == 0u)
        {
            if (sliceWeight0 >= sliceWeight1)
            {
                quantizedExtinction0 = 1u;
            }
            else
            {
                quantizedExtinction1 = 1u;
            }
        }

        RWTexture2DArray<uint> scalarExtinctionTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Extinction)];
        uint ignored;
        if (quantizedExtinction0 != 0u)
        {
            InterlockedAdd(scalarExtinctionTexture[uint3(lowPixel, sliceIndex0)], quantizedExtinction0, ignored);
        }
        if (quantizedExtinction1 != 0u)
        {
            InterlockedAdd(scalarExtinctionTexture[uint3(lowPixel, sliceIndex1)], quantizedExtinction1, ignored);
        }
        return;
    }

    const float3 chromaticOpticalDepth0 = channelOpticalDepth * sliceWeight0;
    const float3 chromaticOpticalDepth1 = channelOpticalDepth * sliceWeight1;
    uint4 quantizedChromaticExtinction0 = uint4(
        (uint)round(chromaticOpticalDepth0.r * AVBOIT_EXTINCTION_QUANTIZATION_SCALE),
        (uint)round(chromaticOpticalDepth0.g * AVBOIT_EXTINCTION_QUANTIZATION_SCALE),
        (uint)round(chromaticOpticalDepth0.b * AVBOIT_EXTINCTION_QUANTIZATION_SCALE),
        0u);
    uint4 quantizedChromaticExtinction1 = uint4(
        (uint)round(chromaticOpticalDepth1.r * AVBOIT_EXTINCTION_QUANTIZATION_SCALE),
        (uint)round(chromaticOpticalDepth1.g * AVBOIT_EXTINCTION_QUANTIZATION_SCALE),
        (uint)round(chromaticOpticalDepth1.b * AVBOIT_EXTINCTION_QUANTIZATION_SCALE),
        0u);
    if ((quantizedChromaticExtinction0.x | quantizedChromaticExtinction0.y | quantizedChromaticExtinction0.z | quantizedChromaticExtinction1.x | quantizedChromaticExtinction1.y | quantizedChromaticExtinction1.z) == 0u)
    {
        if (sliceWeight0 >= sliceWeight1)
        {
            quantizedChromaticExtinction0 = uint4(1u, 1u, 1u, 0u);
        }
        else
        {
            quantizedChromaticExtinction1 = uint4(1u, 1u, 1u, 0u);
        }
    }

    RWTexture2DArray<uint> chromaticExtinctionTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::ChromaticExtinction)];
    uint ignored;
    if ((quantizedChromaticExtinction0.x | quantizedChromaticExtinction0.y | quantizedChromaticExtinction0.z) != 0u)
    {
        InterlockedAdd(
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex0, 0u))],
            quantizedChromaticExtinction0.x,
            ignored);
        InterlockedAdd(
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex0, 1u))],
            quantizedChromaticExtinction0.y,
            ignored);
        InterlockedAdd(
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex0, 2u))],
            quantizedChromaticExtinction0.z,
            ignored);
    }
    if ((quantizedChromaticExtinction1.x | quantizedChromaticExtinction1.y | quantizedChromaticExtinction1.z) != 0u)
    {
        InterlockedAdd(
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex1, 0u))],
            quantizedChromaticExtinction1.x,
            ignored);
        InterlockedAdd(
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex1, 1u))],
            quantizedChromaticExtinction1.y,
            ignored);
        InterlockedAdd(
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex1, 2u))],
            quantizedChromaticExtinction1.z,
            ignored);
    }
}

bool OitShadeTransmittance(uint2 pixel, float linearDepth, out float3 transmittance)
{
    const AvboitParams config = AvboitLoadParams();
    const float sliceCoordinate = ComputeDepthSliceCoordinate(config, linearDepth);
    Texture2DArray<float4> integratedTransmittanceTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::IntegratedTransmittance)];
    transmittance = SampleIntegratedTransmittanceAtSliceCoordinate(
        integratedTransmittanceTexture,
        config,
        pixel,
        sliceCoordinate);
    return max(transmittance.r, max(transmittance.g, transmittance.b)) > max(config.zeroTransmittanceThreshold, 1.0e-4f);
}

void OitShadeOutputs(float3 through, float3 premultipliedRadiance, float3 transmittance,
    out float4 accumulation, out float4 normalization, out float4 shadingExtinction)
{
    // Each channel's weight is the fragment's 1 - Q times the transmittance in front of it. The resolve divides the
    // accumulation by the weights' sum and scales by 1 - the residual, so one fragment alone gives premultipliedRadiance.
    const float3 opticalDepth = OitOpticalDepth(through);
    const float3 opacity = 1.0f.xxx - exp(-opticalDepth);
    accumulation = float4(premultipliedRadiance * transmittance, 0.0f);
    normalization = float4(opacity * transmittance, 0.0f);
    // The fragment's whole optical depth, not scaled by the transmittance in front of it: the resolve's residual exp(-sum) is the
    // product of every fragment's Q whatever their order, and with weights (1 - Q) x transmittance in front the weights sum to
    // exactly 1 - that product, so the resolve is Porter-Duff over (BF-24). Scaled by the transmittance, a back surface counted
    // only its visible share, and a pixel behind two sheets showed more background than their opacities pass.
    shadingExtinction = float4(opticalDepth, 0.0f);
}

#endif // OIT_FRAGMENT_HLSLI
