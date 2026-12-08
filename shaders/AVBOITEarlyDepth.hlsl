// The early depth (after the integration): one quad per low resolution tile whose transmittance reached zero, at the depth
// behind which nothing can be seen, so a provider's shading raster skips what AVBOIT would weigh as zero.

#include "OitShaders/include/avboitCommon.hlsli"
#include "OitShaders/OIT/RootConstants/avboitEarlyDepthRootConstants.h"

struct AVBOITEarlyDepthVSOutput
{
    float4 position : SV_Position;
};

[shader("vertex")]
AVBOITEarlyDepthVSOutput AVBOITEarlyDepthTileVSMain(uint vertexID : SV_VertexID)
{
    const AvboitFrame frame = AvboitLoadFrame();

    const uint2 lowPixel = uint2(
        AVBOIT_EARLY_DEPTH_TILE_LOW_PIXEL_X,
        AVBOIT_EARLY_DEPTH_TILE_LOW_PIXEL_Y);
    const uint2 tileMin = lowPixel * AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR;
    const uint2 tileMax = min(
        tileMin + uint2(
            AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR,
            AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR),
        uint2(frame.renderWidth, frame.renderHeight));
    const float2 quadCorner = float2(
        (vertexID == 1u || vertexID == 3u) ? 1.0f : 0.0f,
        vertexID >= 2u ? 1.0f : 0.0f);
    const float2 pixelPosition = lerp(float2(tileMin), float2(tileMax), quadCorner);

    AVBOITEarlyDepthVSOutput output;
    output.position = float4(
        pixelPosition.x / max((float)frame.renderWidth, 1.0f) * 2.0f - 1.0f,
        1.0f - pixelPosition.y / max((float)frame.renderHeight, 1.0f) * 2.0f,
        0.0f,
        1.0f);
    return output;
}

float ComputeDepthFromBaseSliceCoordinate(AvboitParams config, float baseSliceCoordinate)
{
    const uint domainSliceCount = max(config.virtualSliceCount, max(config.sliceCount, 1u));
    if (domainSliceCount <= 1u)
    {
        return config.sliceNearDepth;
    }

    const float normalizedDistributedDepth = saturate(baseSliceCoordinate / (float)(domainSliceCount - 1u));
    const float inverseExponent = rcp(max(config.depthDistributionExponent, 1.0e-4f));
    const float normalizedDepth = pow(normalizedDistributedDepth, inverseExponent);
    return lerp(config.sliceNearDepth, config.sliceFarDepth, normalizedDepth);
}

float InvertWarpedSliceCoordinate(AvboitParams config, float warpedSliceCoordinate)
{
    if (config.sliceCount <= 1u)
    {
        return 0.0f;
    }

    const float clampedWarpedSliceCoordinate = clamp(
        warpedSliceCoordinate,
        0.0f,
        (float)(config.sliceCount - 1u));

    if (config.virtualSliceCount == 0u)
    {
        return clampedWarpedSliceCoordinate *
            ((float)(max(config.virtualSliceCount, max(config.sliceCount, 1u)) - 1u) / (float)(config.sliceCount - 1u));
    }

    StructuredBuffer<AvboitDepthWarpLUTEntry> depthWarpLUT = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::DepthWarpLUT)];

    uint lowerLUTIndex = 0u;
    uint upperLUTIndex = AVBOIT_DEPTH_WARP_LUT_RESOLUTION - 1u;
    [unroll(13)]
    for (uint iterationIndex = 0u; iterationIndex < 13u; ++iterationIndex)
    {
        const uint midLUTIndex = (lowerLUTIndex + upperLUTIndex) >> 1u;
        const AvboitDepthWarpLUTEntry midDepthWarpEntry = depthWarpLUT[midLUTIndex];
        if (midDepthWarpEntry.warpedSliceCoordinate < clampedWarpedSliceCoordinate)
        {
            lowerLUTIndex = min(midLUTIndex + 1u, AVBOIT_DEPTH_WARP_LUT_RESOLUTION - 1u);
        }
        else
        {
            upperLUTIndex = midLUTIndex;
        }
    }

    const uint lutIndex1 = min(upperLUTIndex, AVBOIT_DEPTH_WARP_LUT_RESOLUTION - 1u);
    if (lutIndex1 == 0u)
    {
        return ComputeBaseSliceCoordinateFromDepthWarpLUTSampleCoordinate(config, 0.0f);
    }

    const uint lutIndex0 = lutIndex1 - 1u;
    const AvboitDepthWarpLUTEntry depthWarpEntry0 = depthWarpLUT[lutIndex0];
    if ((depthWarpEntry0.flags & AVBOIT_DEPTH_WARP_FLAG_FILTER_TO_NEXT) == 0u)
    {
        return ComputeBaseSliceCoordinateFromDepthWarpLUTSampleCoordinate(config, (float)lutIndex1);
    }

    const AvboitDepthWarpLUTEntry depthWarpEntry1 = depthWarpLUT[lutIndex1];
    const float segmentExtent = max(
        depthWarpEntry1.warpedSliceCoordinate - depthWarpEntry0.warpedSliceCoordinate,
        1.0e-5f);
    const float interpolationFactor = saturate(
        (clampedWarpedSliceCoordinate - depthWarpEntry0.warpedSliceCoordinate) / segmentExtent);
    return ComputeBaseSliceCoordinateFromDepthWarpLUTSampleCoordinate(
        config,
        lerp((float)lutIndex0, (float)lutIndex1, interpolationFactor));
}

float ComputeConservativeEarlyDepthWarpedSliceCoordinate(
    AvboitParams config,
    uint zeroTransmittanceSlice)
{
    const float guaranteedZeroLookupSliceCoordinate =
        (float)zeroTransmittanceSlice + 1.0f;
    return guaranteedZeroLookupSliceCoordinate + max(config.lookupDepthBiasInSlices, 0.0f);
}

[shader("pixel")]
float AVBOITEarlyDepthPSMain(AVBOITEarlyDepthVSOutput input) : SV_Depth
{
    const AvboitFrame frame = AvboitLoadFrame();
    const AvboitParams config = AvboitLoadParams();
    const uint2 pixel = uint2(input.position.xy);
    if (config.sliceCount == 0u ||
        pixel.x >= frame.renderWidth ||
        pixel.y >= frame.renderHeight)
    {
        discard;
    }

    const uint2 lowPixel = uint2(
        AVBOIT_EARLY_DEPTH_TILE_LOW_PIXEL_X,
        AVBOIT_EARLY_DEPTH_TILE_LOW_PIXEL_Y);
    if (lowPixel.x >= config.lowResolutionWidth || lowPixel.y >= config.lowResolutionHeight)
    {
        discard;
    }

    const uint zeroTransmittanceSlice = AVBOIT_EARLY_DEPTH_TILE_ZERO_SLICE;
    if (zeroTransmittanceSlice >= config.sliceCount)
    {
        discard;
    }

    const float conservativeWarpedSliceCoordinate =
        ComputeConservativeEarlyDepthWarpedSliceCoordinate(config, zeroTransmittanceSlice);
    if (conservativeWarpedSliceCoordinate > (float)(config.sliceCount - 1u))
    {
        discard;
    }

    const float baseSliceCoordinate = InvertWarpedSliceCoordinate(config, conservativeWarpedSliceCoordinate);
    const float linearDepth = max(ComputeDepthFromBaseSliceCoordinate(config, baseSliceCoordinate), config.sliceNearDepth);
    return AvboitHardwareDepth(frame, linearDepth);
}