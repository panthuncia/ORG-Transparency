#include "AVBOIT/AVBOITEarlyDepthPass.h"

#include "AVBOIT/AVBOITComputePass.h"
#include "Render/PassBuilders.h"
#include "Resources/Buffers/Buffer.h"
#include "Resources/PixelBuffer.h"
#include <ORGTransparency/OitAvboitTypes.h>
#include <ORGTransparency/OitResourceNames.h>
#include <ORGModuleServices/Modules/ModulePipelineService.h>
#include <ORGModuleServices/Modules/RecordHelpers.h>

namespace org::oit {

AvboitEarlyDepthPass::AvboitEarlyDepthPass(
    org::modules::IModulePipelineService& pipelines,
    std::shared_ptr<org::Buffer> tileCommandsBuffer,
    std::shared_ptr<org::Buffer> tileCountBuffer,
    std::shared_ptr<org::PixelBuffer> earlyDepthTexture)
    : m_pipelines(pipelines)
    , m_tileCommandsBuffer(std::move(tileCommandsBuffer))
    , m_tileCountBuffer(std::move(tileCountBuffer))
    , m_earlyDepthTexture(std::move(earlyDepthTexture))
{
}

AvboitEarlyDepthBindings AvboitEarlyDepthPass::Declare(org::PassBuilder& builder)
{
    m_pipelineRevision.Clear();
    builder.ConstantBuffer(res::Frame);
    builder.ShaderResource(res::SliceLayout);
    builder.ShaderResource(res::DepthWarpLUT);
    org::modules::GraphicsPipelineDesc pipeline;
    pipeline.name = "Oit.AvboitEarlyDepth.PSO";
    pipeline.vertex = org::modules::PipelineShaderSource{ L"OitShaders/AVBOITEarlyDepth.hlsl", L"AVBOITEarlyDepthTileVSMain", L"vs_6_6" };
    pipeline.pixel = org::modules::PipelineShaderSource{ L"OitShaders/AVBOITEarlyDepth.hlsl", L"AVBOITEarlyDepthPSMain", L"ps_6_6" };

    rhi::RasterState rasterState{};
    rasterState.fill = rhi::FillMode::Solid;
    rasterState.cull = rhi::CullMode::None;
    rasterState.frontCCW = false;
    pipeline.raster = rasterState;

    rhi::BlendState blendState{};
    blendState.alphaToCoverage = false;
    blendState.independentBlend = false;
    blendState.numAttachments = 0;
    pipeline.blend = blendState;

    rhi::DepthStencilState depthState{};
    depthState.depthEnable = true;
    depthState.depthWrite = true;
    depthState.depthFunc = rhi::CompareOp::Always;
    pipeline.depth = depthState;

    rhi::RenderTargets renderTargets{};
    renderTargets.count = 0;
    pipeline.renderTargets = renderTargets;
    pipeline.depthFormat = rhi::Format::D32_Float;
    pipeline.sample = rhi::SampleDesc{ 1, 0 };
    pipeline.topology = rhi::PrimitiveTopology::TriangleStrip;

    org::modules::CommandSignatureDesc signature;
    signature.args = {
        {.kind = rhi::IndirectArgKind::Constant, .u = {.rootConstants = { org::modules::abi::IndirectCommandSignatureRootSignatureIndex, 0, 3 } } },
        {.kind = rhi::IndirectArgKind::Draw }
    };
    signature.byteStride = sizeof(AvboitEarlyDepthTileIndirectCommand);
    signature.layout = org::modules::abi::ModuleLayoutKind::Graphics;
    signature.name = "Oit.AvboitEarlyDepth.Signature";

    return {
        m_pipelineRevision.Add(m_pipelines.DeclarePipeline(pipeline)),
        m_pipelines.DeclareCommandSignature(signature),
        builder.IndirectArguments(m_tileCommandsBuffer),
        builder.IndirectArguments(m_tileCountBuffer),
        builder.DepthReadWrite(m_earlyDepthTexture)
    };
}

AvboitEarlyDepthFrameData AvboitEarlyDepthPass::Prepare(
    const AvboitEarlyDepthBindings& bindings, const org::PassPrepareContext& preparation) const {
    AvboitEarlyDepthFrameData data;
    data.clear = preparation.ClearValue(bindings.depth.Resource());
    const auto& depthDesc = preparation.Describe(bindings.depth);
    data.width = depthDesc.texture.width; data.height = depthDesc.texture.height;
    data.maximumCount = static_cast<uint32_t>(preparation.Describe(bindings.arguments).buffer.sizeBytes
        / sizeof(AvboitEarlyDepthTileIndirectCommand));
    return data;
}

void AvboitEarlyDepthPass::Record(const AvboitEarlyDepthBindings& bindings,
    const AvboitEarlyDepthFrameData& data, org::PassRecordContext& recording) {
    auto& commands = recording.Commands();
    rhi::DepthAttachment depth{};
    depth.dsv = recording.View(bindings.depth);
    depth.depthLoad = rhi::LoadOp::Clear; depth.depthStore = rhi::StoreOp::Store;
    depth.stencilLoad = rhi::LoadOp::DontCare; depth.stencilStore = rhi::StoreOp::DontCare;
    depth.clear = data.clear;
    rhi::PassBeginInfo pass{};
    pass.depth = &depth; pass.width = data.width; pass.height = data.height;
    pass.debugName = "Oit AVBOIT early depth";
    commands.BeginPass(pass);
    commands.SetPrimitiveTopology(rhi::PrimitiveTopology::TriangleStrip);
    recording.BindGraphicsPipeline(bindings.pipeline);
    org::modules::record::MiscConstants constants{};
    org::modules::record::PushMiscConstants(recording, constants);
    recording.ExecuteIndirect(bindings.signature, bindings.arguments, 0, data.maximumCount, bindings.count, 0);
    commands.EndPass();
}

} // namespace org::oit
