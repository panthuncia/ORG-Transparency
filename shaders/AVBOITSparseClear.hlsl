#include "OitShaders/include/avboitCommon.hlsli"

[shader("compute")]
[numthreads(8, 8, 1)]
void AvboitSparseClearCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const AvboitParams config = AvboitLoadParams();

    if (config.sliceCount == 0u ||
        dispatchThreadId.x >= config.lowResolutionWidth ||
        dispatchThreadId.y >= config.lowResolutionHeight)
    {
        return;
    }

    RWTexture2D<float> occupancyTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Occupancy)];
    RWTexture2D<uint> occupancySliceMaskTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::OccupancySliceMask)];
    RWTexture2DArray<uint> scalarExtinctionTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::Extinction)];
    RWTexture2DArray<uint> chromaticExtinctionTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::ChromaticExtinction)];
    RWTexture2D<uint> zeroTransmittanceSliceTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::ZeroTransmittanceSlice)];

    const uint2 lowPixel = dispatchThreadId.xy;
    if (occupancyTexture[lowPixel] <= 0.0f)
    {
        return;
    }

    const uint occupancySliceMask = occupancySliceMaskTexture[lowPixel];
    if (occupancySliceMask == 0u)
    {
        return;
    }

    zeroTransmittanceSliceTexture[lowPixel] = config.sliceCount;

    [loop]
    for (uint sliceIndex = 0u; sliceIndex < config.sliceCount; ++sliceIndex)
    {
        const uint sliceBit = 1u << sliceIndex;
        if ((occupancySliceMask & sliceBit) != 0u)
        {
            scalarExtinctionTexture[uint3(lowPixel, sliceIndex)] = 0u;
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex, 0u))] = 0u;
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex, 1u))] = 0u;
            chromaticExtinctionTexture[uint3(lowPixel, GetChromaticExtinctionSliceIndex(config, sliceIndex, 2u))] = 0u;
        }
    }
}