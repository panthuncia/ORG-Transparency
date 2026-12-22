#ifndef AVBOIT_TYPES_HLSLI
#define AVBOIT_TYPES_HLSLI

// The AVBOIT GPU layouts and defaults (C++: ORGTransparency/OitAvboitTypes.h), and the module's debug views (ORGTransparency/OitDebugViews.h).

static const uint AVBOIT_DEFAULT_SLICE_COUNT = 16u;
static const uint AVBOIT_DEFAULT_VIRTUAL_SLICE_COUNT = 32u;
static const uint AVBOIT_DEPTH_WARP_LUT_RESOLUTION = 8192u;
static const uint AVBOIT_DEFAULT_DOWNSAMPLE_FACTOR = 4u;
static const float AVBOIT_EXTINCTION_QUANTIZATION_SCALE = 4096.0f;
static const float AVBOIT_DEFAULT_DEPTH_DISTRIBUTION_EXPONENT = 1.0f;
static const float AVBOIT_DEFAULT_LOOKUP_DEPTH_BIAS_IN_SLICES = 2.0f;
static const float AVBOIT_DEFAULT_ZERO_TRANSMITTANCE_THRESHOLD = 1.0e-3f;
static const float AVBOIT_DEFAULT_RESOLUTION_SCALE = 0.25f;
static const float AVBOIT_MIN_DEPTH_DISTRIBUTION_EXPONENT = 0.5f;
static const float AVBOIT_MAX_DEPTH_DISTRIBUTION_EXPONENT = 2.0f;
static const float AVBOIT_SLICE_DOMAIN_PADDING = 0.05f;
static const float AVBOIT_SLICE_DOMAIN_RELATIVE_MARGIN = 0.01f;

// oit::DebugView.
static const uint kOitDebugViewNone = 0u;
static const uint kOitDebugViewTransmittance = 1u;
static const uint kOitDebugViewCoverage = 2u;
static const uint kOitDebugViewZeroSlice = 3u;
static const uint kOitDebugViewVirtualSliceCount = 4u;
static const uint kOitDebugViewPhysicalSliceCount = 5u;
static const uint kOitDebugViewFittedVirtualSliceCount = 6u;
static const uint kOitDebugViewOccupiedVirtualSliceCount = 7u;
static const uint kOitDebugViewDepthDistributionExponent = 8u;

// Oit::Frame: the frame's constants, written by the setup pass from the host's frame (oit::Frame, in the frame's host data).
struct AvboitFrame
{
    uint sliceCount;
    uint maxVirtualSliceCount;
    uint lowResolutionWidth;
    uint lowResolutionHeight;
    uint renderWidth;
    uint renderHeight;
    uint debugView;             // kOitDebugView*
    uint pad0;
    float viewNearDepth;        // the primary view's near and far plane distances, which the depth slices span
    float viewFarDepth;
    float defaultDepthDistributionExponent;
    float lookupDepthBiasInSlices;
    float zeroTransmittanceThreshold;
    uint3 pad1;
    // The primary camera: world to view and world to clip as rasterized (row vectors), and the projection without jitter.
    float4 cameraPositionWorldSpace;
    row_major float4x4 cameraView;
    row_major float4x4 cameraViewProjection;
    row_major float4x4 cameraUnjitteredProjection;
};

// Oit::SliceLayout: this frame's virtual slice count and depth distribution, which the adaptive fit writes before the
// occupancy phase.
struct AvboitSliceLayout
{
    uint virtualSliceCount;
    float depthDistributionExponent;
    float sliceNearDepth;       // the linear depths the slices span (the fitted slice domain, BF-24)
    float sliceFarDepth;
};

static const uint AVBOIT_DEPTH_WARP_FLAG_FILTER_TO_NEXT = 1u;

struct AvboitDepthWarpLUTEntry
{
    float warpedSliceCoordinate;
    uint flags;
};

struct AvboitFitState
{
    uint fittedVirtualSliceCount;
    uint occupiedVirtualSliceCount;
    float fittedDepthDistributionExponent;
    uint pad1;
    float fittedSliceNearDepth; // the next frame's slice domain; near >= far: the camera's planes
    float fittedSliceFarDepth;
    uint2 pad2;
};

struct AvboitEarlyDepthTileIndirectCommand
{
    uint lowResolutionPixelX;
    uint lowResolutionPixelY;
    uint zeroTransmittanceSlice;
    uint vertexCountPerInstance;
    uint instanceCount;
    uint startVertexLocation;
    uint startInstanceLocation;
};

#endif // AVBOIT_TYPES_HLSLI
