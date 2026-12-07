// The adaptive fit (AvboitAdaptiveFitCS, before the occupancy phase) writes the frame's slice layout (Oit::SliceLayout) from the
// fit the last frame left (Oit::FitState); the update (AvboitAdaptiveFitUpdateCS, after the occupancy histogram) fits the next
// frame's from this frame's occupancy.
#include "OitShaders/include/avboitCommon.hlsli"

uint ComputeSmoothedTargetVirtualSliceCount(uint currentVirtualSliceCount, uint targetVirtualSliceCount, uint minVirtualSliceCount, uint maxVirtualSliceCount)
{
    currentVirtualSliceCount = clamp(currentVirtualSliceCount, minVirtualSliceCount, maxVirtualSliceCount);
    targetVirtualSliceCount = clamp(targetVirtualSliceCount, minVirtualSliceCount, maxVirtualSliceCount);

    if (targetVirtualSliceCount > currentVirtualSliceCount + 1u)
    {
        const uint step = max(1u, (targetVirtualSliceCount - currentVirtualSliceCount + 1u) / 2u);
        return min(maxVirtualSliceCount, currentVirtualSliceCount + step);
    }

    if (targetVirtualSliceCount + 1u < currentVirtualSliceCount)
    {
        const uint step = max(1u, (currentVirtualSliceCount - targetVirtualSliceCount + 1u) / 2u);
        return max(minVirtualSliceCount, currentVirtualSliceCount - step);
    }

    return currentVirtualSliceCount;
}

float ComputeTargetDepthDistributionExponent(float normalizedWeightedSliceMean)
{
    const float centeredMean = 0.5f - saturate(normalizedWeightedSliceMean);
    const float targetExponent = exp2(centeredMean * 1.5f);
    return clamp(
        targetExponent,
        AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT,
        AVBOIT_MAX_DEPTH_DISTRIBUTION_EXPONENT);
}

[shader("compute")]
[numthreads(1, 1, 1)]
void AvboitAdaptiveFitCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    if (dispatchThreadId.x != 0u || dispatchThreadId.y != 0u || dispatchThreadId.z != 0u)
    {
        return;
    }

    const AvboitFrame frame = AvboitLoadFrame();
    StructuredBuffer<AvboitFitState> fitStateBuffer = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::FitState)];
    RWStructuredBuffer<AvboitSliceLayout> sliceLayoutBuffer = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::SliceLayout)];

    const AvboitFitState fitState = fitStateBuffer[0];
    const uint minVirtualSliceCount = max(frame.sliceCount, 1u);
    const uint maxVirtualSliceCount = AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT;
    uint fittedVirtualSliceCount = fitState.fittedVirtualSliceCount;
    if (fittedVirtualSliceCount < minVirtualSliceCount || fittedVirtualSliceCount > maxVirtualSliceCount)
    {
        fittedVirtualSliceCount = max(frame.maxVirtualSliceCount, minVirtualSliceCount);
    }

    AvboitSliceLayout layout;
    layout.virtualSliceCount = clamp(fittedVirtualSliceCount, minVirtualSliceCount, maxVirtualSliceCount);
    float fittedDepthDistributionExponent = fitState.fittedDepthDistributionExponent;
    if (fittedDepthDistributionExponent < AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT ||
        fittedDepthDistributionExponent > AVBOIT_MAX_DEPTH_DISTRIBUTION_EXPONENT)
    {
        fittedDepthDistributionExponent = frame.defaultDepthDistributionExponent;
    }

    layout.depthDistributionExponent = clamp(
        fittedDepthDistributionExponent,
        AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT,
        AVBOIT_MAX_DEPTH_DISTRIBUTION_EXPONENT);
    layout.pad = uint2(0u, 0u);
    sliceLayoutBuffer[0] = layout;
}

[shader("compute")]
[numthreads(1, 1, 1)]
void AvboitAdaptiveFitUpdateCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    if (dispatchThreadId.x != 0u || dispatchThreadId.y != 0u || dispatchThreadId.z != 0u)
    {
        return;
    }

    StructuredBuffer<uint> occupancyHistogramBuffer = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::OccupancyHistogram)];
    RWStructuredBuffer<AvboitFitState> fitStateBuffer = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::FitState)];

    const AvboitParams config = AvboitLoadParams();
    const uint minVirtualSliceCount = max(config.sliceCount, 1u);
    const uint maxVirtualSliceCount = AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT;
    uint occupiedVirtualSliceCount = 0u;
    uint totalOccupiedSamples = 0u;
    uint weightedSliceSum = 0u;
    [unroll(AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT)]
    for (uint sliceIndex = 0u; sliceIndex < AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT; ++sliceIndex)
    {
        if (sliceIndex >= config.virtualSliceCount)
        {
            break;
        }

        const uint histogramValue = occupancyHistogramBuffer[sliceIndex];
        occupiedVirtualSliceCount += histogramValue != 0u ? 1u : 0u;
        totalOccupiedSamples += histogramValue;
        weightedSliceSum += histogramValue * sliceIndex;
    }

    const uint currentVirtualSliceCount = clamp(config.virtualSliceCount, minVirtualSliceCount, maxVirtualSliceCount);
    uint targetVirtualSliceCount = currentVirtualSliceCount;
    if (occupiedVirtualSliceCount > 0u)
    {
        targetVirtualSliceCount = max(
            minVirtualSliceCount,
            (currentVirtualSliceCount * config.sliceCount + occupiedVirtualSliceCount - 1u) / occupiedVirtualSliceCount);
    }
    else
    {
        targetVirtualSliceCount = maxVirtualSliceCount;
    }

    const uint fittedVirtualSliceCount = ComputeSmoothedTargetVirtualSliceCount(
        currentVirtualSliceCount,
        targetVirtualSliceCount,
        minVirtualSliceCount,
        maxVirtualSliceCount);

    const float currentDepthDistributionExponent = clamp(
        config.depthDistributionExponent,
        AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT,
        AVBOIT_MAX_DEPTH_DISTRIBUTION_EXPONENT);
    float fittedDepthDistributionExponent = currentDepthDistributionExponent;
    if (totalOccupiedSamples > 0u && config.virtualSliceCount > 1u)
    {
        const float normalizedWeightedSliceMean =
            (float)weightedSliceSum /
            ((float)totalOccupiedSamples * (float)(config.virtualSliceCount - 1u));
        const float targetDepthDistributionExponent =
            ComputeTargetDepthDistributionExponent(normalizedWeightedSliceMean);
        fittedDepthDistributionExponent = lerp(
            currentDepthDistributionExponent,
            targetDepthDistributionExponent,
            0.35f);
    }

    AvboitFitState fitState;
    fitState.fittedVirtualSliceCount = clamp(fittedVirtualSliceCount, minVirtualSliceCount, maxVirtualSliceCount);
    fitState.occupiedVirtualSliceCount = occupiedVirtualSliceCount;
    fitState.fittedDepthDistributionExponent = clamp(
        fittedDepthDistributionExponent,
        AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT,
        AVBOIT_MAX_DEPTH_DISTRIBUTION_EXPONENT);
    fitState.pad1 = 0u;
    fitStateBuffer[0] = fitState;
}