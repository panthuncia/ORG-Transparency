#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <DirectXMath.h>

#include "Interfaces/IResourceProvider.h"
#include "Render/RenderGraph/ModuleBindings.h"
#include "Render/RenderGraph/RenderGraphExtension.h"
#include <ORGTransparency/OitFrame.h>

namespace org { class Buffer; }
namespace org { class PixelBuffer; }
namespace org { class RenderGraph; }
namespace org { class Resource; }
namespace org::modules { class IModuleHost; }
namespace org::modules { class IModulePipelineService; }

namespace org::oit {

// The prefix the module's shaders are named and included under: its shader root.
inline constexpr std::string_view kShaderPrefix = "OitShaders/";
// The prefix of the host's implementations of the module's HLSL interfaces (oit_debug.hlsli): the module's shaders include them
// under it, and the host registers it for the folder its implementations are in.
inline constexpr std::string_view kHostShaderPrefix = "OitHost/";

// What the AVBOIT extension keeps across graph builds, as its kept state (RenderGraph::KeptState, under its registration id): the
// adaptive fit's state and the depth bounds its update reads. The fit is temporal (each frame's layout comes from the frames
// before), so a new graph (a setting, a capture's readback passes) continues it instead of starting over from the camera's whole
// depth range, which for a few frames composited close surfaces unordered again (BF-24). The extension makes the buffers on its
// first build. A host made by GraphHost keeps them until it drops the extension's kept state (GraphHost::DropKeptState); a graph
// made alone keeps them for its own life.
struct OitAvboitPersistentState {
    std::shared_ptr<org::Buffer> fitState;
    std::shared_ptr<org::Buffer> depthBounds;
    // Whether the fit state holds its initial upload (AvboitSetupPass), shared by every build's setup pass.
    std::shared_ptr<bool> fitStateInitialized = std::make_shared<bool>(false);
};

// What the host gives the transparency module's AVBOIT extension.
struct OitAvboitOptions {
    // Required. The host's module services: the passes declare their pipelines and command signature through its
    // IModulePipelineService (required).
    org::modules::IModuleHost* host = nullptr;
    // The folder the host staged the module's shaders in (oit_stage_module_shaders), which the module registers as its shader root (kShaderPrefix)
    // with the host's pipeline service. Empty: the host registered the root itself.
    std::filesystem::path shaderDirectory;
    // The render size the graph is built for. Read once, when the extension is made: a new size makes a new graph.
    std::function<DirectX::XMUINT2()> renderSize;
    // Whether this build composites transparency through AVBOIT (gathered each build; false emits no passes).
    std::function<bool()> enabled;
    // Where the transmittance integration and the shading phase run: after the opaque frame is lit and before the screen-space
    // passes that read the lit colour.
    org::ExternalInsertPoint tailInsertPoint;
    // Where the resolve composites the transparent layer into the host's HDR colour target.
    org::ExternalInsertPoint compositeInsertPoint;
    // Called once per resource the extension makes, for the host's diagnostics directory. Optional.
    std::function<void(const std::shared_ptr<org::Resource>&)> publishDiagnostic;
};

// The transparency module's AVBOIT extension ("Oit"): the AVBOIT resources, of which it exports the frame, the slice layout,
// the depth warp and the phase textures by org::oit::res names (OitResourceNames.h; its manifest's exports, which the graph registers
// it as the provider of), and the screen-space passes around
// a geometry provider's transparent raster: setup and adaptive fit, then (after the provider's occupancy raster) the occupancy
// histogram, fit update, depth warp, occupancy remap and sparse clear, then (after the provider's capture raster)
// transmittance integration and the early depth, then (after the provider's shading raster) the resolve into the host's
// colour. The phases a provider places its raster passes in are OitAnchors.h's, and it declares their resources with
// org::oit::DeclarePhase (OitPhase.h). The host makes a new instance for every graph build.
class OitAvboitExtension final : public org::IRenderGraphExtension, public org::IResourceProvider {
public:
    explicit OitAvboitExtension(OitAvboitOptions options);
    ~OitAvboitExtension() override;

    const org::ModuleManifest* GetManifest() const override;
    void PrepareForBuild(org::RenderGraph& rg) override;
    void GatherStructuralPasses(org::RenderGraph& rg, std::vector<org::ExternalPassDesc>& outPasses) override;
    std::shared_ptr<org::Resource> ProvideResource(org::ResourceIdentifier const& key) override;
    std::vector<org::ResourceIdentifier> GetSupportedKeys() override;

private:
    void InitializeResources();
    // The fit state and depth bounds, from the kept state: made on the first build, then the same buffers in every build.
    void TakeKeptState(org::RenderGraph& rg);
    void TagResourceUsages();

    OitAvboitOptions m_options;
    org::modules::IModulePipelineService* m_pipelines = nullptr;
    DirectX::XMUINT2 m_renderSize{ 1u, 1u };

    std::shared_ptr<org::Buffer> m_frameBuffer;
    std::shared_ptr<org::Buffer> m_sliceLayoutBuffer;
    std::shared_ptr<org::Buffer> m_depthWarpLUTBuffer;
    // The module's own: read by name inside its passes (PassBuilder::NameUse), not provided to the graph.
    std::shared_ptr<org::Buffer> m_occupancyHistogramBuffer;
    std::shared_ptr<org::Buffer> m_fitStateBuffer;
    std::shared_ptr<org::Buffer> m_depthBoundsBuffer;
    std::shared_ptr<OitAvboitPersistentState> m_kept;
    std::shared_ptr<org::Buffer> m_earlyDepthTileCommandsBuffer;
    std::shared_ptr<org::Buffer> m_earlyDepthTileCountBuffer;
    std::shared_ptr<org::PixelBuffer> m_occupancyTexture;
    std::shared_ptr<org::PixelBuffer> m_occupancySliceMaskTexture;
    std::shared_ptr<org::PixelBuffer> m_extinctionTexture;
    std::shared_ptr<org::PixelBuffer> m_chromaticExtinctionTexture;
    std::shared_ptr<org::PixelBuffer> m_integratedTransmittanceTexture;
    std::shared_ptr<org::PixelBuffer> m_zeroTransmittanceSliceTexture;
    std::shared_ptr<org::PixelBuffer> m_accumulationTexture;
    std::shared_ptr<org::PixelBuffer> m_normalizationTexture;
    std::shared_ptr<org::PixelBuffer> m_shadingExtinctionTexture;
    std::shared_ptr<org::PixelBuffer> m_earlyDepthTexture;
};

} // namespace org::oit
