#include "OitShaders/include/avboitCommon.hlsli"

float ComputeConservativeEarlyDepthWarpedSliceCoordinate(
    AvboitParams config,
    uint zeroTransmittanceSlice)
{
    const float guaranteedZeroLookupSliceCoordinate = (float)zeroTransmittanceSlice + 1.0f;
    return guaranteedZeroLookupSliceCoordinate + max(config.lookupDepthBiasInSlices, 0.0f);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void AvboitEarlyDepthBuildCS(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    Texture2D<uint> zeroTransmittanceSliceTexture = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::ZeroTransmittanceSlice)];
    RWStructuredBuffer<AvboitEarlyDepthTileIndirectCommand> tileCommandsBuffer =
        ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::EarlyDepthTileCommands)];
    RWStructuredBuffer<uint> tileCommandCountBuffer = ResourceDescriptorHeap[ResourceDescriptorIndex(Oit::EarlyDepthTileCount)];
    const AvboitParams config = AvboitLoadParams();

    if (dispatchThreadId.x >= config.lowResolutionWidth ||
        dispatchThreadId.y >= config.lowResolutionHeight ||
        config.sliceCount == 0u)
    {
        return;
    }

    const uint2 lowPixel = dispatchThreadId.xy;
    const uint zeroTransmittanceSlice = zeroTransmittanceSliceTexture[lowPixel];
    if (zeroTransmittanceSlice >= config.sliceCount)
    {
        return;
    }

    const float conservativeWarpedSliceCoordinate =
        ComputeConservativeEarlyDepthWarpedSliceCoordinate(config, zeroTransmittanceSlice);
    if (conservativeWarpedSliceCoordinate > (float)(config.sliceCount - 1u))
    {
        return;
    }

    uint commandIndex = 0u;
    InterlockedAdd(tileCommandCountBuffer[0], 1u, commandIndex);

    AvboitEarlyDepthTileIndirectCommand command;
    command.lowResolutionPixelX = lowPixel.x;
    command.lowResolutionPixelY = lowPixel.y;
    command.zeroTransmittanceSlice = zeroTransmittanceSlice;
    command.vertexCountPerInstance = 4u;
    command.instanceCount = 1u;
    command.startVertexLocation = 0u;
    command.startInstanceLocation = 0u;
    tileCommandsBuffer[commandIndex] = command;
}