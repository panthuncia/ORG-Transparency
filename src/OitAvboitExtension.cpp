#include <ORGTransparency/OitAvboitExtension.h>

#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include <ORGModuleServices/Modules/ModuleHost.h>
#include <ORGModuleServices/Modules/ModulePipelineService.h>

#include <ORGTransparency/OitAnchors.h>
#include <ORGTransparency/OitAvboitTypes.h>
#include <ORGTransparency/OitResourceNames.h>
#include "AVBOIT/AVBOITComputePass.h"
#include "AVBOIT/AVBOITEarlyDepthPass.h"
#include "AVBOIT/AVBOITSetupPass.h"
#include "Render/MemoryIntrospectionAPI.h"
#include "Render/PassBuilders.h"
#include "Render/RenderGraph/RenderGraph.h"
#include "Resources/Buffers/Buffer.h"
#include "Resources/GloballyIndexedResource.h"
#include "Resources/PixelBuffer.h"

namespace {

// A structured buffer the graph may alias while it is unused: only one with unordered-access writes, since a buffer populated
// by an upload before its first read gives the aliasing planner no write to initialize it with.
std::shared_ptr<org::Buffer> CreateAliasedUnmaterializedStructuredBuffer(
    uint32_t numElements,
    uint32_t elementSize,
    bool unorderedAccess = true,
    bool unorderedAccessCounter = false,
    bool createNonShaderVisibleUAV = false,
    bool allowAlias = true)
{
    // Aliased: written before it is read every frame. Otherwise the adaptive fit reads it in a later frame.
    const bool aliased = allowAlias && unorderedAccess;
    auto buffer = org::Buffer::CreateUnmaterializedStructuredBuffer(
        aliased ? rhi::ContentLifetime::Transient : rhi::ContentLifetime::Persistent,
        numElements, elementSize, unorderedAccess, unorderedAccessCounter, createNonShaderVisibleUAV, rhi::HeapType::DeviceLocal);
    buffer->SetAllowAlias(aliased);
    return buffer;
}

constexpr std::string_view kSetupPassName = "Oit::TransparentExtinctionSetupPass";
constexpr std::string_view kAdaptiveFitPassName = org::oit::kOccupancyBegin;
constexpr std::string_view kOccupancyHistogramPassName = org::oit::kOccupancyEnd;
constexpr std::string_view kAdaptiveFitUpdatePassName = "Oit::TransparentExtinctionAdaptiveFitUpdatePass";
constexpr std::string_view kDepthWarpPassName = "Oit::TransparentExtinctionDepthWarpPass";
constexpr std::string_view kOccupancyRemapPassName = "Oit::TransparentExtinctionOccupancyRemapPass";
constexpr std::string_view kSparseClearPassName = org::oit::kCaptureBegin;
constexpr std::string_view kIntegratePassName = org::oit::kCaptureEnd;
constexpr std::string_view kEarlyDepthBuildPassName = "Oit::TransparentVBOITEarlyDepthBuildPass";
constexpr std::string_view kEarlyDepthPassName = org::oit::kShadeBegin;
constexpr std::string_view kResolvePassName = org::oit::kShadeEnd;
constexpr std::string_view kTechniquePath = "Transparency::VBOIT";

DirectX::XMUINT2 GetAVBOITLowResolution(const DirectX::XMUINT2& renderResolution)
{
    const uint32_t downsampleFactor = (std::max)(1u, org::oit::AvboitDefaultDownsampleFactor);
    return {
        (std::max)(1u, (renderResolution.x + downsampleFactor - 1u) / downsampleFactor),
        (std::max)(1u, (renderResolution.y + downsampleFactor - 1u) / downsampleFactor)
    };
}

org::TextureDescription CreateAVBOITOccupancyDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc;
    const auto lowResolution = GetAVBOITLowResolution(renderResolution);

    desc.contentLifetime = rhi::ContentLifetime::Transient;
    desc.channels = 1;
    desc.format = rhi::Format::R32_Float;
    desc.hasSRV = true;
    desc.srvFormat = rhi::Format::R32_Float;
    desc.hasUAV = true;
    desc.uavFormat = rhi::Format::R32_Float;
    desc.hasNonShaderVisibleUAV = true;
    desc.allowAlias = true;
    desc.imageDimensions.push_back(org::ImageDimensions{ lowResolution.x, lowResolution.y, 0, 0 });
    return desc;
}

org::TextureDescription CreateAVBOITSliceVolumeDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc = CreateAVBOITOccupancyDescription(renderResolution);
    desc.isArray = true;
    desc.arraySize = org::oit::AvboitDefaultSliceCount;
    return desc;
}

org::TextureDescription CreateAVBOITExtinctionDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc = CreateAVBOITSliceVolumeDescription(renderResolution);
    desc.format = rhi::Format::R32_UInt;
    desc.srvFormat = rhi::Format::R32_UInt;
    desc.uavFormat = rhi::Format::R32_UInt;
    return desc;
}

org::TextureDescription CreateAVBOITChromaticExtinctionDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc = CreateAVBOITSliceVolumeDescription(renderResolution);
    desc.channels = 1;
    desc.arraySize = org::oit::AvboitDefaultSliceCount * 3u;
    desc.format = rhi::Format::R32_UInt;
    desc.srvFormat = rhi::Format::R32_UInt;
    desc.uavFormat = rhi::Format::R32_UInt;
    return desc;
}

org::TextureDescription CreateAVBOITIntegratedTransmittanceDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc = CreateAVBOITSliceVolumeDescription(renderResolution);
    desc.channels = 4;
    desc.format = rhi::Format::R16G16B16A16_Float;
    desc.srvFormat = rhi::Format::R16G16B16A16_Float;
    desc.uavFormat = rhi::Format::R16G16B16A16_Float;
    return desc;
}

org::TextureDescription CreateAVBOITZeroTransmittanceSliceDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc = CreateAVBOITOccupancyDescription(renderResolution);
    desc.format = rhi::Format::R32_UInt;
    desc.srvFormat = rhi::Format::R32_UInt;
    desc.uavFormat = rhi::Format::R32_UInt;
    return desc;
}

org::TextureDescription CreateAVBOITOccupancySliceMaskDescription(const DirectX::XMUINT2& renderResolution)
{
    return CreateAVBOITZeroTransmittanceSliceDescription(renderResolution);
}

org::TextureDescription CreateAVBOITAccumulationDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc;

    desc.contentLifetime = rhi::ContentLifetime::Transient;
    desc.channels = 4;
    desc.format = rhi::Format::R16G16B16A16_Float;
    desc.hasSRV = true;
    desc.srvFormat = rhi::Format::R16G16B16A16_Float;
    desc.hasRTV = true;
    desc.rtvFormat = rhi::Format::R16G16B16A16_Float;
    desc.clearColor[0] = 0.0f;
    desc.clearColor[1] = 0.0f;
    desc.clearColor[2] = 0.0f;
    desc.clearColor[3] = 0.0f;
    desc.allowAlias = true;
    desc.imageDimensions.push_back(org::ImageDimensions{ renderResolution.x, renderResolution.y, 0, 0 });
    return desc;
}

org::TextureDescription CreateAVBOITNormalizationDescription(const DirectX::XMUINT2& renderResolution)
{
    return CreateAVBOITAccumulationDescription(renderResolution);
}

org::TextureDescription CreateAVBOITShadingExtinctionDescription(const DirectX::XMUINT2& renderResolution)
{
    return CreateAVBOITAccumulationDescription(renderResolution);
}

org::TextureDescription CreateAVBOITEarlyDepthDescription(const DirectX::XMUINT2& renderResolution)
{
    org::TextureDescription desc;

    desc.contentLifetime = rhi::ContentLifetime::Transient;
    desc.channels = 1;
    desc.format = rhi::Format::R32_Typeless;
    desc.hasSRV = true;
    desc.srvFormat = rhi::Format::R32_Float;
    desc.hasDSV = true;
    desc.dsvFormat = rhi::Format::D32_Float;
    desc.clearColor[0] = 1.0f;
    desc.clearColor[1] = 0.0f;
    desc.clearColor[2] = 0.0f;
    desc.clearColor[3] = 0.0f;
    desc.allowAlias = true;
    desc.imageDimensions.push_back(org::ImageDimensions{ renderResolution.x, renderResolution.y, 0, 0 });
    return desc;
}

// The host's insert point, also after the given pass of this extension.
org::ExternalInsertPoint AlsoAfter(org::ExternalInsertPoint insertPoint, std::string_view passName)
{
    insertPoint.after.push_back(std::string(passName));
    return insertPoint;
}

} // namespace

namespace org::oit {

OitAvboitExtension::OitAvboitExtension(OitAvboitOptions options)
    : m_options(std::move(options))
{
    m_pipelines = m_options.host ? m_options.host->GetService<org::modules::IModulePipelineService>() : nullptr;
    if (!m_pipelines) {
        throw std::logic_error("OitAvboitExtension needs a module host with an IModulePipelineService (OitAvboitOptions::host)");
    }
    org::modules::RegisterModuleShaderRoot(*m_pipelines, kShaderPrefix, m_options.shaderDirectory, { "Oit::", "OitIn::" });
    if (m_options.renderSize) {
        m_renderSize = m_options.renderSize();
    }
    InitializeResources();
    TagResourceUsages();
}

OitAvboitExtension::~OitAvboitExtension() = default;

void OitAvboitExtension::InitializeResources()
{
    const auto publish = [this](const std::shared_ptr<org::Resource>& resource) {
        if (m_options.publishDiagnostic && resource) {
            m_options.publishDiagnostic(resource);
        }
    };
    const auto structured = [&](uint32_t count, uint32_t stride, bool allowAlias, const char* name) {
        auto buffer = CreateAliasedUnmaterializedStructuredBuffer(count, stride, true, false, false, allowAlias);
        buffer->SetName(std::string(name));
        publish(buffer);
        return buffer;
    };
    const auto texture = [&](const org::TextureDescription& description, const char* name) {
        auto pixels = org::PixelBuffer::CreateSharedUnmaterialized(description);
        pixels->SetName(std::string(name));
        publish(pixels);
        return pixels;
    };

    // Oit::Frame: a constant buffer the setup pass uploads every frame.
    constexpr uint32_t frameSize = (sizeof(AvboitFrame) + 255u) & ~255u;
    m_frameBuffer = org::Buffer::CreateShared(rhi::ContentLifetime::Persistent, rhi::HeapType::DeviceLocal, frameSize, false);
    org::BufferBase::DescriptorRequirements frameViews{};
    frameViews.createCBV = true;
    frameViews.cbvDesc = { .byteOffset = 0, .byteSize = frameSize };
    m_frameBuffer->SetDescriptorRequirements(frameViews);
    m_frameBuffer->RefreshDescriptorContents();
    m_frameBuffer->SetName(std::string("AVBOIT Frame"));
    publish(m_frameBuffer);

    m_sliceLayoutBuffer = structured(1, sizeof(AvboitSliceLayout), false, "AVBOIT Slice Layout");
    m_occupancyHistogramBuffer = structured(AvboitDefaultVirtualSliceCount, sizeof(uint32_t), false, "AVBOIT Occupancy Histogram");
    m_depthWarpLUTBuffer = structured(AvboitDepthWarpLUTResolution, sizeof(AvboitDepthWarpLUTEntry), false, "AVBOIT Depth Warp LUT");
    // The fit state and depth bounds are kept state: TakeKeptState, when the graph is built.
    m_earlyDepthTileCommandsBuffer = structured(1, sizeof(AvboitEarlyDepthTileIndirectCommand), true, "AVBOIT Early Depth Tile Commands");
    m_earlyDepthTileCountBuffer = structured(1, sizeof(uint32_t), true, "AVBOIT Early Depth Tile Count");

    m_occupancyTexture = texture(CreateAVBOITOccupancyDescription(m_renderSize), "AVBOIT Occupancy");
    m_occupancySliceMaskTexture = texture(CreateAVBOITOccupancySliceMaskDescription(m_renderSize), "AVBOIT Occupancy Slice Mask");
    m_extinctionTexture = texture(CreateAVBOITExtinctionDescription(m_renderSize), "AVBOIT Extinction");
    m_chromaticExtinctionTexture = texture(CreateAVBOITChromaticExtinctionDescription(m_renderSize), "AVBOIT Chromatic Extinction");
    m_integratedTransmittanceTexture = texture(CreateAVBOITIntegratedTransmittanceDescription(m_renderSize), "AVBOIT Integrated Transmittance");
    m_zeroTransmittanceSliceTexture = texture(CreateAVBOITZeroTransmittanceSliceDescription(m_renderSize), "AVBOIT Zero Transmittance Slice");
    m_accumulationTexture = texture(CreateAVBOITAccumulationDescription(m_renderSize), "AVBOIT Accumulation");
    m_normalizationTexture = texture(CreateAVBOITNormalizationDescription(m_renderSize), "AVBOIT Normalization");
    m_shadingExtinctionTexture = texture(CreateAVBOITShadingExtinctionDescription(m_renderSize), "AVBOIT Shading Extinction");
    m_earlyDepthTexture = texture(CreateAVBOITEarlyDepthDescription(m_renderSize), "AVBOIT Early Depth");
}

void OitAvboitExtension::TakeKeptState(org::RenderGraph& rg)
{
    m_kept = rg.KeptState<OitAvboitPersistentState>(*this);
    const auto structured = [this](uint32_t count, uint32_t stride, const char* name) {
        auto buffer = CreateAliasedUnmaterializedStructuredBuffer(count, stride, true, false, false, false);
        buffer->SetName(std::string(name));
        if (m_options.publishDiagnostic) m_options.publishDiagnostic(buffer);
        return buffer;
    };
    if (!m_kept->fitState) m_kept->fitState = structured(1, sizeof(AvboitFitState), "AVBOIT Adaptive Fit State");
    if (!m_kept->depthBounds) m_kept->depthBounds = structured(2, sizeof(uint32_t), "AVBOIT Depth Bounds");
    m_fitStateBuffer = m_kept->fitState;
    m_depthBoundsBuffer = m_kept->depthBounds;
    org::memory::SetResourceUsageHint(*m_fitStateBuffer, std::string("Transparency AVBOIT adaptive fit state"));
    org::memory::SetResourceUsageHint(*m_depthBoundsBuffer, std::string("Transparency AVBOIT adaptive fit state"));
}

void OitAvboitExtension::TagResourceUsages()
{
    const auto tag = [](const auto& resource, std::string_view usage) {
        org::memory::SetResourceUsageHint(*resource, std::string(usage));
    };
    tag(m_frameBuffer, "Transparency AVBOIT");
    tag(m_sliceLayoutBuffer, "Transparency AVBOIT adaptive fit state");
    tag(m_occupancyHistogramBuffer, "Transparency AVBOIT adaptive histogram");
    tag(m_depthWarpLUTBuffer, "Transparency AVBOIT depth warp LUT");
    tag(m_earlyDepthTileCommandsBuffer, "Transparency AVBOIT early depth");
    tag(m_earlyDepthTileCountBuffer, "Transparency AVBOIT early depth");
    for (const auto& texture : {m_occupancyTexture, m_occupancySliceMaskTexture, m_extinctionTexture, m_chromaticExtinctionTexture,
        m_integratedTransmittanceTexture, m_zeroTransmittanceSliceTexture, m_accumulationTexture, m_normalizationTexture,
        m_shadingExtinctionTexture})
        tag(texture, "Transparency AVBOIT");
    tag(m_earlyDepthTexture, "Transparency AVBOIT early depth");
}

const org::ModuleManifest* OitAvboitExtension::GetManifest() const
{
    // What the module makes. The graph registers the extension as their provider after PrepareForBuild.
    static const org::ModuleManifest manifest = [] {
        org::ModuleManifest made;
        made.module = "Oit";
        const auto add = [&](std::string_view name, org::ResourceKind kind, org::ResourceLifetime lifetime) {
            made.exports.push_back({ std::string(name), kind, lifetime });
        };
        using org::ResourceKind;
        using org::ResourceLifetime;
        add(res::Frame, ResourceKind::Buffer, ResourceLifetime::Frame);
        add(res::SliceLayout, ResourceKind::Buffer, ResourceLifetime::Frame);
        add(res::DepthWarpLUT, ResourceKind::Buffer, ResourceLifetime::Frame);
        add(res::DepthBounds, ResourceKind::Buffer, ResourceLifetime::Persistent);
        for (const auto name : { res::Occupancy, res::OccupancySliceMask, res::Extinction, res::ChromaticExtinction,
                 res::IntegratedTransmittance, res::ZeroTransmittanceSlice, res::Accumulation, res::Normalization,
                 res::ShadingExtinction, res::EarlyDepth })
            add(name, ResourceKind::Texture, ResourceLifetime::Frame);
        return made;
    }();
    return &manifest;
}

void OitAvboitExtension::PrepareForBuild(org::RenderGraph& rg)
{
    TakeKeptState(rg);
}

std::shared_ptr<org::Resource> OitAvboitExtension::ProvideResource(org::ResourceIdentifier const& key)
{
    if (key == res::Frame) return m_frameBuffer;
    if (key == res::SliceLayout) return m_sliceLayoutBuffer;
    if (key == res::DepthWarpLUT) return m_depthWarpLUTBuffer;
    if (key == res::Occupancy) return m_occupancyTexture;
    if (key == res::OccupancySliceMask) return m_occupancySliceMaskTexture;
    if (key == res::DepthBounds) return m_depthBoundsBuffer;
    if (key == res::Extinction) return m_extinctionTexture;
    if (key == res::ChromaticExtinction) return m_chromaticExtinctionTexture;
    if (key == res::IntegratedTransmittance) return m_integratedTransmittanceTexture;
    if (key == res::ZeroTransmittanceSlice) return m_zeroTransmittanceSliceTexture;
    if (key == res::Accumulation) return m_accumulationTexture;
    if (key == res::Normalization) return m_normalizationTexture;
    if (key == res::ShadingExtinction) return m_shadingExtinctionTexture;
    if (key == res::EarlyDepth) return m_earlyDepthTexture;
    return nullptr;
}

std::vector<org::ResourceIdentifier> OitAvboitExtension::GetSupportedKeys()
{
    return {
        res::Frame, res::SliceLayout, res::DepthWarpLUT, res::Occupancy, res::OccupancySliceMask, res::DepthBounds, res::Extinction,
        res::ChromaticExtinction, res::IntegratedTransmittance, res::ZeroTransmittanceSlice, res::Accumulation,
        res::Normalization, res::ShadingExtinction, res::EarlyDepth,
    };
}

void OitAvboitExtension::GatherStructuralPasses(org::RenderGraph&, std::vector<org::ExternalPassDesc>& outPasses)
{
    if (!m_options.enabled || !m_options.enabled()) {
        return;
    }
    const size_t firstPass = outPasses.size();
    const org::UavView fullUav{static_cast<uint32_t>(org::UAVViewType::Texture2DArrayFull)};

    // The module's internal buffers, declared by pointer and named for the shaders.
    const auto internal = [](org::PassBuilder& builder, std::string_view name, const std::shared_ptr<org::Buffer>& buffer, bool write) {
        builder.NameUse(org::ResourceIdentifier{name}, write ? builder.UnorderedAccess(buffer) : builder.ShaderResource(buffer));
    };
    // What every pass that reads the slice layout declares with it.
    const auto layout = [](org::PassBuilder& builder) {
        builder.ConstantBuffer(res::Frame);
        builder.ShaderResource(res::SliceLayout);
    };
    const auto compute = [&](std::string_view passName, const wchar_t* shader, const wchar_t* entryPoint, const char* pipelineName,
        std::function<std::optional<org::DeclaredViewToken>(org::PassBuilder&)> declare, org::ExternalInsertPoint at,
        uint32_t fixedGroupsX = 1u, std::function<void(const AvboitComputeDesc::Upload&)> update = {}) {
        AvboitComputeDesc desc;
        desc.shader = shader;
        desc.entryPoint = entryPoint;
        desc.pipelineName = pipelineName;
        desc.declare = std::move(declare);
        desc.fixedGroupsX = fixedGroupsX;
        desc.update = std::move(update);
        auto passDesc = org::ExternalPassDesc::Compute(std::string(passName), std::make_shared<AvboitComputePass>(*m_pipelines, std::move(desc)));
        passDesc.At(std::move(at));
        outPasses.push_back(std::move(passDesc));
    };
    const auto after = [](std::string_view passName) { return org::ExternalInsertPoint::After(std::string(passName)); };

    outPasses.push_back(org::ExternalPassDesc::Render(
        std::string(kSetupPassName),
        std::make_shared<AvboitSetupPass>(
            m_frameBuffer,
            m_fitStateBuffer,
            m_kept->fitStateInitialized,
            AvboitSetupPass::Targets{
                m_occupancyTexture, m_occupancySliceMaskTexture, m_integratedTransmittanceTexture, m_zeroTransmittanceSliceTexture,
                m_accumulationTexture, m_normalizationTexture, m_shadingExtinctionTexture},
            m_renderSize.x,
            m_renderSize.y)));

    compute(kAdaptiveFitPassName, L"OitShaders/AVBOITAdaptiveFit.hlsl", L"AvboitAdaptiveFitCS", "Oit.AvboitAdaptiveFit.PSO",
        [this, internal](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            builder.ConstantBuffer(res::Frame);
            internal(builder, res::internal::FitState, m_fitStateBuffer, false);
            builder.UnorderedAccess(res::SliceLayout);
            builder.UnorderedAccess(res::DepthBounds);
            return std::nullopt;
        }, after(kSetupPassName));

    // The provider's occupancy raster: between the adaptive fit and the histogram.

    compute(kOccupancyHistogramPassName, L"OitShaders/AVBOITOccupancyHistogram.hlsl", L"AvboitOccupancyHistogramCS",
        "Oit.AvboitOccupancyHistogram.PSO",
        [this, internal, layout](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            layout(builder);
            const auto size = builder.UnorderedAccess(res::Occupancy).View();
            builder.UnorderedAccess(res::OccupancySliceMask);
            internal(builder, res::internal::OccupancyHistogram, m_occupancyHistogramBuffer, true);
            return size;
        }, {}, 1u, [histogram = m_occupancyHistogramBuffer](const AvboitComputeDesc::Upload& upload) {
            const std::array<uint32_t, AvboitDefaultVirtualSliceCount> zeroHistogram{};
            upload(zeroHistogram.data(), sizeof(zeroHistogram), org::runtime::UploadTarget::FromShared(histogram));
        });

    compute(kAdaptiveFitUpdatePassName, L"OitShaders/AVBOITAdaptiveFit.hlsl", L"AvboitAdaptiveFitUpdateCS",
        "Oit.AvboitAdaptiveFitUpdate.PSO",
        [this, internal, layout](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            layout(builder);
            internal(builder, res::internal::OccupancyHistogram, m_occupancyHistogramBuffer, false);
            internal(builder, res::internal::FitState, m_fitStateBuffer, true);
            builder.ShaderResource(res::DepthBounds);
            return std::nullopt;
        }, after(kOccupancyHistogramPassName));

    compute(kDepthWarpPassName, L"OitShaders/AVBOITDepthWarp.hlsl", L"AvboitDepthWarpCS", "Oit.AvboitDepthWarp.PSO",
        [this, internal, layout](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            layout(builder);
            internal(builder, res::internal::OccupancyHistogram, m_occupancyHistogramBuffer, false);
            builder.UnorderedAccess(res::DepthWarpLUT);
            return std::nullopt;
        }, after(kAdaptiveFitUpdatePassName), (AvboitDepthWarpLUTResolution + 63u) / 64u);

    compute(kOccupancyRemapPassName, L"OitShaders/AVBOITOccupancyRemap.hlsl", L"AvboitOccupancyRemapCS",
        "Oit.AvboitOccupancyRemap.PSO",
        [layout](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            layout(builder);
            builder.ShaderResource(res::DepthWarpLUT);
            const auto size = builder.UnorderedAccess(res::Occupancy).View();
            builder.UnorderedAccess(res::OccupancySliceMask);
            return size;
        }, after(kDepthWarpPassName));

    compute(kSparseClearPassName, L"OitShaders/AVBOITSparseClear.hlsl", L"AvboitSparseClearCS", "Oit.AvboitSparseClear.PSO",
        [layout, fullUav](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            layout(builder);
            const auto size = builder.UnorderedAccess(res::Occupancy).View();
            builder.UnorderedAccess(res::OccupancySliceMask);
            builder.UnorderedAccess(res::Extinction, fullUav);
            builder.UnorderedAccess(res::ChromaticExtinction, fullUav);
            builder.UnorderedAccess(res::ZeroTransmittanceSlice);
            return size;
        }, after(kOccupancyRemapPassName));

    // The provider's capture raster: between the sparse clear and the integration.

    compute(kIntegratePassName, L"OitShaders/AVBOITIntegrate.hlsl", L"AvboitIntegrateCS", "Oit.AvboitIntegrate.PSO",
        [this, internal, layout, fullUav](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            layout(builder);
            internal(builder, res::internal::FitState, m_fitStateBuffer, false);
            const auto size = builder.UnorderedAccess(res::Occupancy).View();
            builder.UnorderedAccess(res::OccupancySliceMask);
            builder.UnorderedAccess(res::Extinction, fullUav);
            builder.UnorderedAccess(res::ChromaticExtinction, fullUav);
            builder.UnorderedAccess(res::IntegratedTransmittance, fullUav);
            builder.UnorderedAccess(res::ZeroTransmittanceSlice);
            builder.UnorderedAccess(in::DebugTarget);
            return size;
        }, m_options.tailInsertPoint);

    compute(kEarlyDepthBuildPassName, L"OitShaders/AVBOITEarlyDepthBuild.hlsl", L"AvboitEarlyDepthBuildCS",
        "Oit.AvboitEarlyDepthBuild.PSO",
        [this, internal, layout](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            layout(builder);
            const auto size = builder.ShaderResource(res::ZeroTransmittanceSlice).View();
            internal(builder, res::internal::EarlyDepthTileCommands, m_earlyDepthTileCommandsBuffer, true);
            internal(builder, res::internal::EarlyDepthTileCount, m_earlyDepthTileCountBuffer, true);
            return size;
        }, AlsoAfter(m_options.tailInsertPoint, kIntegratePassName), 1u,
        [commands = m_earlyDepthTileCommandsBuffer, count = m_earlyDepthTileCountBuffer, zeroSlice = m_zeroTransmittanceSliceTexture](const AvboitComputeDesc::Upload& upload) {
            const uint32_t tileCapacity = zeroSlice->GetWidth() * zeroSlice->GetHeight();
            if (commands->GetSize() < static_cast<size_t>(tileCapacity) * sizeof(AvboitEarlyDepthTileIndirectCommand)) {
                commands->ResizeStructured(tileCapacity);
            }
            const uint32_t zeroCount = 0u;
            upload(&zeroCount, sizeof(uint32_t), org::runtime::UploadTarget::FromShared(count));
        });

    auto earlyDepthPassDesc = org::ExternalPassDesc::Render(
        std::string(kEarlyDepthPassName),
        std::make_shared<AvboitEarlyDepthPass>(*m_pipelines, m_earlyDepthTileCommandsBuffer, m_earlyDepthTileCountBuffer, m_earlyDepthTexture));
    earlyDepthPassDesc.At(AlsoAfter(m_options.tailInsertPoint, kEarlyDepthBuildPassName));
    outPasses.push_back(std::move(earlyDepthPassDesc));

    // The provider's shading raster: between the early depth and the resolve.

    compute(kResolvePassName, L"OitShaders/AVBOITResolve.hlsl", L"AvboitResolveCS", "Oit.AvboitResolve.PSO",
        [](org::PassBuilder& builder) -> std::optional<org::DeclaredViewToken> {
            builder.UnorderedAccess(in::HDRColor);
            const auto size = builder.ShaderResource(res::Accumulation).View();
            builder.ShaderResource(res::Normalization);
            builder.ShaderResource(res::ShadingExtinction);
            return size;
        }, m_options.compositeInsertPoint);

    for (size_t passIndex = firstPass; passIndex < outPasses.size(); ++passIndex) {
        outPasses[passIndex].Technique(std::string(kTechniquePath));
    }
}

} // namespace org::oit
