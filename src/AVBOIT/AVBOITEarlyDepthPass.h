#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <ORGModuleServices/Modules/ModulePipelineService.h>
#include <ORGModuleServices/Modules/PassRevision.h>
#include "RenderPasses/Base/TypedRenderGraphPass.h"

namespace org { class Buffer; }
namespace org { class PixelBuffer; }

namespace org::oit {

struct AvboitEarlyDepthFrameData {
    rhi::ClearValue clear{};
    uint32_t width = 0, height = 0, maximumCount = 0;
};

struct AvboitEarlyDepthBindings {
    org::modules::ModulePipeline pipeline;
    org::modules::ModuleCommandSignature signature;
    org::ResourceBindingToken arguments, count;
    org::DeclaredViewToken depth;
};

// The early depth: one indirect quad per tile the build pass listed (Oit::EarlyDepthTileCommands), at the depth behind which
// the tile's transmittance is zero (Oit::EarlyDepth).
class AvboitEarlyDepthPass final : public org::TypedRenderGraphPass<AvboitEarlyDepthPass,
    AvboitEarlyDepthFrameData, AvboitEarlyDepthBindings> {
public:
    AvboitEarlyDepthPass(
        org::modules::IModulePipelineService& pipelines,
        std::shared_ptr<org::Buffer> tileCommandsBuffer,
        std::shared_ptr<org::Buffer> tileCountBuffer,
        std::shared_ptr<org::PixelBuffer> earlyDepthTexture);

    AvboitEarlyDepthBindings Declare(org::PassBuilder& builder);
    AvboitEarlyDepthFrameData Prepare(const AvboitEarlyDepthBindings&, const org::PassPrepareContext& preparation) const;
    static void Record(const AvboitEarlyDepthBindings&, const AvboitEarlyDepthFrameData&, org::PassRecordContext&);
    // Kept recordings: Record bakes its bindings, the pipeline's build, and the depth size and command capacity it reads from them.
    void Revision(std::vector<uint64_t>& out) const { m_pipelineRevision.Append(out); }

private:
    org::modules::IModulePipelineService& m_pipelines;
    org::modules::PipelineRevisionSet m_pipelineRevision;
    std::shared_ptr<org::Buffer> m_tileCommandsBuffer;
    std::shared_ptr<org::Buffer> m_tileCountBuffer;
    std::shared_ptr<org::PixelBuffer> m_earlyDepthTexture;
};

} // namespace org::oit
