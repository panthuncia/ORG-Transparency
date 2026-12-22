#pragma once

#include <cstdint>

// The AVBOIT GPU layouts and defaults, shared by the transparency module's passes and a geometry provider's transparent raster
// (CLod's, for one). The HLSL twins are shaders/include/avboitTypes.hlsli.
namespace org::oit {

inline constexpr uint32_t AvboitDefaultSliceCount = 16u;
inline constexpr uint32_t AvboitDefaultVirtualSliceCount = 32u;
inline constexpr uint32_t AvboitDepthWarpLUTResolution = 8192u;
inline constexpr uint32_t AvboitDefaultDownsampleFactor = 4u;
inline constexpr float AvboitExtinctionQuantizationScale = 4096.0f;
inline constexpr float AvboitMinDepthDistributionExponent = 0.5f;
inline constexpr float AvboitDefaultDepthDistributionExponent = 1.0f;
inline constexpr float AvboitMaxDepthDistributionExponent = 2.0f;
inline constexpr float AvboitDefaultLookupDepthBiasInSlices = 2.0f;
inline constexpr float AvboitDefaultZeroTransmittanceThreshold = 1.0e-3f;
inline constexpr float AvboitDefaultResolutionScale = 1.0f / static_cast<float>(AvboitDefaultDownsampleFactor);
// The slice domain (BF-24): the depth range the slices span is the last frame's transparent fragments' (Oit::DepthBounds), widened
// on each side by this share of its extent and by AvboitSliceDomainRelativeMargin of its far depth, within the camera's.
inline constexpr float AvboitSliceDomainPadding = 0.05f;
inline constexpr float AvboitSliceDomainRelativeMargin = 0.01f;
static_assert(AvboitDefaultVirtualSliceCount <= 32u, "AVBOIT occupancy slice mask supports up to 32 virtual slices");

// Oit::Frame (a constant buffer): what the setup pass writes each frame from the host's posted frame. No descriptor indices:
// the shaders read every resource by name.
struct alignas(16) AvboitFrame
{
    uint32_t sliceCount = 0u;
    uint32_t maxVirtualSliceCount = 0u;
    uint32_t lowResolutionWidth = 0u;
    uint32_t lowResolutionHeight = 0u;
    uint32_t renderWidth = 0u;
    uint32_t renderHeight = 0u;
    uint32_t debugView = 0u;  // org::oit::DebugView
    uint32_t pad0 = 0u;
    float viewNearDepth = 0.0f;
    float viewFarDepth = 0.0f;
    float defaultDepthDistributionExponent = AvboitDefaultDepthDistributionExponent;
    float lookupDepthBiasInSlices = AvboitDefaultLookupDepthBiasInSlices;
    float zeroTransmittanceThreshold = AvboitDefaultZeroTransmittanceThreshold;
    uint32_t pad1[3] = {};
    // The primary camera (org::modules::scene::Camera's): position, view, viewProjection as rasterized, unjittered projection;
    // m[row][column], row vectors.
    float cameraPositionWorldSpace[4] = {};
    float cameraView[4][4] = {};
    float cameraViewProjection[4][4] = {};
    float cameraUnjitteredProjection[4][4] = {};
};

static_assert(sizeof(AvboitFrame) == 272u, "AvboitFrame size must match HLSL");

// Oit::SliceLayout: the frame's virtual slice count, depth distribution and slice domain (the linear depths the slices span),
// written on the GPU by the adaptive fit.
struct AvboitSliceLayout
{
    uint32_t virtualSliceCount = 0u;
    float depthDistributionExponent = 0.0f;
    float sliceNearDepth = 0.0f;
    float sliceFarDepth = 0.0f;
};

static_assert(sizeof(AvboitSliceLayout) == 16u, "AvboitSliceLayout size must match HLSL");

inline constexpr uint32_t AvboitDepthWarpFlagFilterToNext = 1u;

struct AvboitDepthWarpLUTEntry
{
    float warpedSliceCoordinate = 0.0f;
    uint32_t flags = 0u;
};

static_assert(sizeof(AvboitDepthWarpLUTEntry) == 8u, "AvboitDepthWarpLUTEntry size must match HLSL");

struct AvboitFitState
{
    uint32_t fittedVirtualSliceCount = AvboitDefaultVirtualSliceCount;
    uint32_t occupiedVirtualSliceCount = 0u;
    float fittedDepthDistributionExponent = AvboitDefaultDepthDistributionExponent;
    uint32_t pad1 = 0u;
    // The next frame's slice domain, from this frame's Oit::DepthBounds; near >= far: the camera's near and far planes.
    float fittedSliceNearDepth = 0.0f;
    float fittedSliceFarDepth = 0.0f;
    uint32_t pad2[2] = {};
};

static_assert(sizeof(AvboitFitState) == 32u, "AvboitFitState size must match HLSL");

struct AvboitEarlyDepthTileIndirectCommand
{
    uint32_t lowResolutionPixelX = 0u;
    uint32_t lowResolutionPixelY = 0u;
    uint32_t zeroTransmittanceSlice = 0u;
    uint32_t vertexCountPerInstance = 4u;
    uint32_t instanceCount = 1u;
    uint32_t startVertexLocation = 0u;
    uint32_t startInstanceLocation = 0u;
};

static_assert(sizeof(AvboitEarlyDepthTileIndirectCommand) == 28u, "AvboitEarlyDepthTileIndirectCommand size must match HLSL");

} // namespace org::oit
