#pragma once

#include <memory>
#include <vector>

#include "RenderPasses/Base/TypedRenderGraphPass.h"
#include <OIT/OitAvboitTypes.h>
#include <OIT/OitFrameSource.h>

namespace org { class Buffer; }
namespace org { class PixelBuffer; }

namespace oit {

struct AvboitSetupFrameData {
    std::vector<rhi::ClearValue> targetClears;
};

struct AvboitSetupBindings {
    struct Clear {
        std::vector<org::DeclaredViewToken> shaderViews, cpuViews;
    };
    std::vector<Clear> clears;
    std::vector<org::DeclaredViewToken> targets;
};

// The frame's start: writes Oit::Frame from the host's posted frame (Update), initializes the fit state once, and clears
// the volumes and targets the phases accumulate into.
class AvboitSetupPass final : public org::TypedRenderGraphPass<AvboitSetupPass, AvboitSetupFrameData, AvboitSetupBindings> {
public:
    struct Targets {
        std::shared_ptr<org::PixelBuffer> occupancy, occupancySliceMask, integratedTransmittance, zeroTransmittanceSlice;
        std::shared_ptr<org::PixelBuffer> accumulation, normalization, shadingExtinction;
    };

    AvboitSetupPass(
        std::shared_ptr<const IFrameSource> frameSource,
        std::shared_ptr<org::Buffer> frameBuffer,
        std::shared_ptr<org::Buffer> fitStateBuffer,
        Targets targets,
        uint32_t renderWidth,
        uint32_t renderHeight);

    AvboitSetupBindings Declare(org::PassBuilder& builder);
    void Update(const org::UpdateExecutionContext& executionContext) override;
    AvboitSetupFrameData Prepare(const AvboitSetupBindings&, const org::PassPrepareContext& preparation) const;
    static void Record(const AvboitSetupBindings&, const AvboitSetupFrameData&, org::PassRecordContext&);
    // Kept recordings: Record bakes only its bindings and fixed clear values; Oit::Frame is an upload, not part of the list.
    void Revision(std::vector<uint64_t>&) const {}

private:
    std::shared_ptr<const IFrameSource> m_frameSource;
    std::shared_ptr<org::Buffer> m_frameBuffer;
    std::shared_ptr<org::Buffer> m_fitStateBuffer;
    Targets m_targets;
    AvboitFrame m_frame{};
    bool m_fitStateInitialized = false;
};

} // namespace oit
