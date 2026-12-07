// The transmittance integration (AvboitIntegrateCS, after the capture phase): per low resolution tile, the scalar and
// chromatic extinction of each occupied slice become the transmittance in front of every slice (Oit::IntegratedTransmittance)
// and the slice where it reaches the threshold (Oit::ZeroTransmittanceSlice). With one of the module's debug views active
// (Oit::Frame debugView, kOitDebugView*), it also writes the view's value over the tile's full resolution pixels through
// the host's debug interface (oit.debug.v1).

#include "OitShaders/include/avboitCommon.hlsli"
#include "OitHost/oit_debug.hlsli"

float GetNormalizedDepthDistributionExponent(AvboitParams config)
{
    const float exponentRange =
        AVBOIT_MAX_DEPTH_DISTRIBUTION_EXPONENT -
        AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT;
    if (exponentRange <= 1.0e-5f)
    {
        return 0.0f;
    }

    return saturate(
        (config.depthDistributionExponent - AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT) /
        exponentRange);
}

// The active view's value for a tile, normalized.
float GetAVBOITDebugValue(
    uint debugView,
    AvboitParams config,
    AvboitFitState fitState,
    float transmittance,
    float coverage,
    uint zeroTransmittanceSlice,
    uint occupiedPhysicalSliceCount)
{
    switch (debugView)
    {
        case kOitDebugViewTransmittance:
            return transmittance;
        case kOitDebugViewCoverage:
            return saturate(coverage);
        case kOitDebugViewZeroSlice:
            return zeroTransmittanceSlice >= config.sliceCount || config.sliceCount <= 1u
                ? 1.0f
                : (float)zeroTransmittanceSlice / (float)(config.sliceCount - 1u);
        case kOitDebugViewVirtualSliceCount:
            return (float)config.virtualSliceCount / (float)AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT;
        case kOitDebugViewPhysicalSliceCount:
            return (float)occupiedPhysicalSliceCount / (float)max(config.sliceCount, 1u);
        case kOitDebugViewFittedVirtualSliceCount:
            return (float)fitState.fittedVirtualSliceCount / (float)AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT;
        case kOitDebugViewOccupiedVirtualSliceCount:
            return (float)fitState.occupiedVirtualSliceCount / (float)AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT;
        case kOitDebugViewDepthDistributionExponent:
        default:
            return GetNormalizedDepthDistributionExponent(config);
    }
}

// Writes a tile's debug value over its full resolution pixels.
void WriteAVBOITDebugTile(
    AvboitFrame frame,
    AvboitParams config,
    AvboitFitState fitState,
    uint2 lowPixel,
    float transmittance,
    float coverage,
    uint zeroTransmittanceSlice,
    uint occupiedPhysicalSliceCount)
{
    const float value = GetAVBOITDebugValue(
        frame.debugView,
        config,
        fitState,
        transmittance,
        coverage,
        zeroTransmittanceSlice,
        occupiedPhysicalSliceCount);
    const uint2 renderResolution = uint2(frame.renderWidth, frame.renderHeight);
    const uint2 tileMin = lowPixel * AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR;
    const uint2 tileMax = min(
        tileMin + uint2(AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR, AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR),
        renderResolution);
    [loop]
    for (uint fullY = tileMin.y; fullY < tileMax.y; ++fullY)
    {
        [loop]
        for (uint fullX = tileMin.x; fullX < tileMax.x; ++fullX)
        {
            OitHostWriteDebugValue(uint2(fullX, fullY), value);
        }
    }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void AvboitIntegrateCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const AvboitFrame frame = AvboitLoadFrame();
    const AvboitParams config = AvboitLoadParams();
    StructuredBuffer<AvboitFitState> fitStateBuffer = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::FitState)];
    const AvboitFitState fitState = fitStateBuffer[0];

    if (config.sliceCount == 0u ||
        dispatchThreadId.x >= config.lowResolutionWidth ||
        dispatchThreadId.y >= config.lowResolutionHeight)
    {
        return;
    }

    RWTexture2DArray<uint> scalarExtinctionTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Extinction)];
    RWTexture2DArray<uint> chromaticExtinctionTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::ChromaticExtinction)];
    RWTexture2D<float> occupancyTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Occupancy)];
    RWTexture2D<uint> occupancySliceMaskTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::OccupancySliceMask)];
    RWTexture2DArray<float4> integratedTransmittanceTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::IntegratedTransmittance)];
    RWTexture2D<uint> zeroTransmittanceSliceTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::ZeroTransmittanceSlice)];
    const uint2 lowPixel = dispatchThreadId.xy;
    const bool lowTileOccupied = occupancyTexture[lowPixel] > 0.0f;
    const uint lowTileSliceMask = occupancySliceMaskTexture[lowPixel];
    const uint occupiedPhysicalSliceCount = countbits(lowTileSliceMask);
    uint zeroTransmittanceSlice = zeroTransmittanceSliceTexture[lowPixel];

    if (!lowTileOccupied || lowTileSliceMask == 0u)
    {
        if (frame.debugView != kOitDebugViewNone)
        {
            WriteAVBOITDebugTile(frame, config, fitState, lowPixel, 1.0f, 0.0f, config.sliceCount, 0u);
        }
        return;
    }

    const float zeroTransmittanceThreshold = clamp(config.zeroTransmittanceThreshold, 0.0f, 1.0f);
    const uint firstOccupiedSlice = (uint)firstbitlow(lowTileSliceMask);
    const uint lastOccupiedSlice = (uint)firstbithigh(lowTileSliceMask);
    float3 cumulativeTransmittance = 1.0f.xxx;
    [loop]
    for (uint leadingSliceIndex = 0u; leadingSliceIndex < firstOccupiedSlice; ++leadingSliceIndex)
    {
        integratedTransmittanceTexture[uint3(lowPixel, leadingSliceIndex)] = float4(cumulativeTransmittance, 1.0f);
    }

    [loop]
    for (uint sliceIndex = firstOccupiedSlice; sliceIndex <= lastOccupiedSlice; ++sliceIndex)
    {
        const uint sliceBit = 1u << sliceIndex;
        if ((lowTileSliceMask & sliceBit) == 0u)
        {
            integratedTransmittanceTexture[uint3(lowPixel, sliceIndex)] = float4(cumulativeTransmittance, 1.0f);
            continue;
        }

        const float scalarOpticalDepth = (float)scalarExtinctionTexture[uint3(lowPixel, sliceIndex)] /
            AVBOIT_EXTINCTION_QUANTIZATION_SCALE;
        const uint3 chromaticQuantizedOpticalDepth = uint3(
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex, 0u))],
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex, 1u))],
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex, 2u))]);
        const float3 chromaticOpticalDepth = float3(chromaticQuantizedOpticalDepth) /
            AVBOIT_EXTINCTION_QUANTIZATION_SCALE;
        cumulativeTransmittance *= exp(-(scalarOpticalDepth.xxx + chromaticOpticalDepth));

        if (zeroTransmittanceThreshold > 0.0f &&
            max(cumulativeTransmittance.r, max(cumulativeTransmittance.g, cumulativeTransmittance.b)) <= zeroTransmittanceThreshold)
        {
            cumulativeTransmittance = 0.0f.xxx;
            zeroTransmittanceSliceTexture[lowPixel] = sliceIndex;
            zeroTransmittanceSlice = sliceIndex;
            integratedTransmittanceTexture[uint3(lowPixel, sliceIndex)] = float4(0.0f.xxx, 1.0f);
            [loop]
            for (uint remainingSliceIndex = sliceIndex + 1u; remainingSliceIndex < config.sliceCount; ++remainingSliceIndex)
            {
                integratedTransmittanceTexture[uint3(lowPixel, remainingSliceIndex)] = float4(0.0f.xxx, 1.0f);
            }
            break;
        }

        integratedTransmittanceTexture[uint3(lowPixel, sliceIndex)] = float4(cumulativeTransmittance, 1.0f);
    }

    [loop]
    for (uint trailingSliceIndex = lastOccupiedSlice + 1u; trailingSliceIndex < config.sliceCount; ++trailingSliceIndex)
    {
        integratedTransmittanceTexture[uint3(lowPixel, trailingSliceIndex)] = float4(cumulativeTransmittance, 1.0f);
    }

    const float cumulativeTransmittanceLuma = GetAVBOITLuma(cumulativeTransmittance);
    if (frame.debugView != kOitDebugViewNone)
    {
        WriteAVBOITDebugTile(frame, config, fitState, lowPixel, cumulativeTransmittanceLuma, 1.0f - cumulativeTransmittanceLuma,
            zeroTransmittanceSlice, occupiedPhysicalSliceCount);
    }
}
