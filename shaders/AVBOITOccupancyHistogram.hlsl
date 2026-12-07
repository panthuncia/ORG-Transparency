#include "OitShaders/include/avboitCommon.hlsli"

[shader("compute")]
[numthreads(8, 8, 1)]
void AvboitOccupancyHistogramCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const AvboitParams config = AvboitLoadParams();

    if (config.virtualSliceCount == 0u ||
        dispatchThreadId.x >= config.lowResolutionWidth ||
        dispatchThreadId.y >= config.lowResolutionHeight)
    {
        return;
    }

    RWTexture2D<float> occupancyTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Occupancy)];
    RWTexture2D<uint> occupancySliceMaskTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::OccupancySliceMask)];
    RWStructuredBuffer<uint> occupancyHistogramBuffer = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::OccupancyHistogram)];

    const uint2 lowPixel = dispatchThreadId.xy;
    if (occupancyTexture[lowPixel] <= 0.0f)
    {
        return;
    }

    uint remainingSliceMask = occupancySliceMaskTexture[lowPixel];
    while (remainingSliceMask != 0u)
    {
        const uint sliceIndex = firstbitlow(remainingSliceMask);
        if (sliceIndex >= config.virtualSliceCount)
        {
            break;
        }

        InterlockedAdd(occupancyHistogramBuffer[sliceIndex], 1u);
        remainingSliceMask &= (remainingSliceMask - 1u);
    }
}