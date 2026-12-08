// The adaptive fit (AvboitAdaptiveFitCS, before the occupancy phase) writes the frame's slice layout (Oit::SliceLayout) from the
// fit the last frame left (Oit::FitState) and clears the depth bounds the occupancy phase gathers; the update
// (AvboitAdaptiveFitUpdateCS, after the occupancy histogram) fits the next frame's from this frame's occupancy and bounds.
//
// The slice domain (BF-24): the slices span the depth range the transparent fragments occupied in the last frame (Oit::DepthBounds,
// widened by AVBOIT_SLICE_DOMAIN_PADDING of its extent and AVBOIT_SLICE_DOMAIN_RELATIVE_MARGIN of its far depth, within the
// camera's planes), not the camera's whole near-far range. A fragment reads the transmittance AvboitFrame::lookupDepthBiasInSlices
// slices in front of its own (so it does not occlude itself), and over the camera's range (0.1 to 1000 m, 32 virtual slices of
// 31 m) every surface of an ordinary scene shared one virtual slice: the depth warp had nothing to spread, and two sheets 0.3 m
// apart blended with equal weights instead of the front one over the back one. Before a fit (or with no transparent fragment)
// the camera's planes are the domain. Fragments outside the domain (geometry that moved in since the last frame) clamp to its
// end slices for a frame, as fragments beyond the planes always did.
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
    const bool fittedDomain = fitState.fittedSliceFarDepth > fitState.fittedSliceNearDepth && fitState.fittedSliceNearDepth > 0.0f;
    layout.sliceNearDepth = fittedDomain ? fitState.fittedSliceNearDepth : frame.viewNearDepth;
    layout.sliceFarDepth = fittedDomain ? fitState.fittedSliceFarDepth : frame.viewFarDepth;
    sliceLayoutBuffer[0] = layout;

    // This frame's bounds start empty: the nearest at the largest uint, the farthest at 0 (positive floats order as their bits).
    RWStructuredBuffer<uint> depthBounds = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::DepthBounds)];
    depthBounds[0] = 0xFFFFFFFFu;
    depthBounds[1] = 0u;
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

    // The next frame's slice domain: this frame's transparent depths, widened and kept within the camera's planes. None: the
    // camera's planes (near >= far).
    const AvboitFrame frame = AvboitLoadFrame();
    StructuredBuffer<uint> depthBounds = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::DepthBounds)];
    const uint nearestBits = depthBounds[0];
    const uint farthestBits = depthBounds[1];
    fitState.fittedSliceNearDepth = 0.0f;
    fitState.fittedSliceFarDepth = 0.0f;
    if (nearestBits <= farthestBits)
    {
        const float nearest = asfloat(nearestBits);
        const float farthest = asfloat(farthestBits);
        const float margin = (farthest - nearest) * AVBOIT_SLICE_DOMAIN_PADDING + farthest * AVBOIT_SLICE_DOMAIN_RELATIVE_MARGIN;
        const float cameraNear = max(frame.viewNearDepth, 1.0e-5f);
        const float cameraFar = max(frame.viewFarDepth, cameraNear + 1.0e-5f);
        const float sliceNear = clamp(nearest - margin, cameraNear, cameraFar);
        const float sliceFar = clamp(farthest + margin, cameraNear, cameraFar);
        if (sliceFar > sliceNear)
        {
            fitState.fittedSliceNearDepth = sliceNear;
            fitState.fittedSliceFarDepth = sliceFar;
        }
    }
    fitState.pad2 = uint2(0u, 0u);
    fitStateBuffer[0] = fitState;
}