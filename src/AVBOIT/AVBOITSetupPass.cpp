#include "AVBOIT/AVBOITSetupPass.h"

#include <cstring>
#include <stdexcept>

#include "Render/PassBuilders.h"
#include "Render/Runtime/UploadTypes.h"
#include "Resources/Buffers/Buffer.h"
#include "Resources/PixelBuffer.h"
#include "Resources/GloballyIndexedResource.h"
#include <ORGTransparency/OitResourceNames.h>
#include <ORGModuleServices/Modules/RecordHelpers.h>

namespace org::oit {

AvboitSetupPass::AvboitSetupPass(
    std::shared_ptr<org::Buffer> frameBuffer,
    std::shared_ptr<org::Buffer> fitStateBuffer,
    std::shared_ptr<bool> fitStateInitialized,
    Targets targets,
    uint32_t renderWidth,
    uint32_t renderHeight)
    : m_frameBuffer(std::move(frameBuffer))
    , m_fitStateBuffer(std::move(fitStateBuffer))
    , m_fitStateInitialized(fitStateInitialized ? std::move(fitStateInitialized) : std::make_shared<bool>(false))
    , m_targets(std::move(targets))
{
    m_frame.sliceCount = AvboitDefaultSliceCount;
    m_frame.maxVirtualSliceCount = AvboitDefaultVirtualSliceCount;
    m_frame.lowResolutionWidth = m_targets.occupancy->GetWidth();
    m_frame.lowResolutionHeight = m_targets.occupancy->GetHeight();
    m_frame.renderWidth = renderWidth;
    m_frame.renderHeight = renderHeight;
    m_frame.defaultDepthDistributionExponent = AvboitDefaultDepthDistributionExponent;
    m_frame.lookupDepthBiasInSlices = AvboitDefaultLookupDepthBiasInSlices;
    m_frame.zeroTransmittanceThreshold = AvboitDefaultZeroTransmittanceThreshold;
}

AvboitSetupBindings AvboitSetupPass::Declare(org::PassBuilder& builder)
{
    builder.ConstantBuffer(res::Frame);
    builder.ShaderResource(m_fitStateBuffer);
    AvboitSetupBindings bindings;
    for (const auto& resource : {m_targets.occupancy, m_targets.occupancySliceMask, m_targets.integratedTransmittance,
        m_targets.zeroTransmittanceSlice}) {
        AvboitSetupBindings::Clear clear{};
        for (uint32_t slice = 0; slice < resource->GetArraySize(); ++slice) {
            auto use = builder.UnorderedAccessClear(resource, org::UavView{UINT32_MAX, 0, slice});
            clear.shaderViews.push_back(use.View(0));
            clear.cpuViews.push_back(use.View(1));
        }
        bindings.clears.push_back(std::move(clear));
    }
    for (const auto& target : {m_targets.accumulation, m_targets.normalization, m_targets.shadingExtinction})
        bindings.targets.push_back(builder.RenderTargetClear(target).View());
    return bindings;
}

void AvboitSetupPass::Update(const org::UpdateExecutionContext& executionContext)
{
    if (const auto frame = ReadFrame(executionContext.hostData)) {
        m_frame.debugView = static_cast<uint32_t>(frame->debugView);
        if (frame->hasPrimaryCamera) {
            const auto& camera = frame->primaryCamera;
            m_frame.viewNearDepth = camera.zNear;
            m_frame.viewFarDepth = camera.zFar;
            std::memcpy(m_frame.cameraPositionWorldSpace, &camera.positionWorldSpace, sizeof(m_frame.cameraPositionWorldSpace));
            std::memcpy(m_frame.cameraView, camera.view.m, sizeof(m_frame.cameraView));
            std::memcpy(m_frame.cameraViewProjection, camera.viewProjection.m, sizeof(m_frame.cameraViewProjection));
            std::memcpy(m_frame.cameraUnjitteredProjection, camera.unjitteredProjection.m, sizeof(m_frame.cameraUnjitteredProjection));
        }
    }
    UploadBufferData(&m_frame, sizeof(m_frame), org::runtime::UploadTarget::FromShared(m_frameBuffer), 0);

    if (!*m_fitStateInitialized) {
        const AvboitFitState fitState{};
        UploadBufferData(&fitState, sizeof(AvboitFitState), org::runtime::UploadTarget::FromShared(m_fitStateBuffer), 0);
        *m_fitStateInitialized = true;
    }
}

AvboitSetupFrameData AvboitSetupPass::Prepare(const AvboitSetupBindings& bindings, const org::PassPrepareContext& preparation) const
{
    AvboitSetupFrameData data;
    if (bindings.clears.size() != 4) throw std::logic_error("AVBOIT clear declaration is incomplete");
    for (const auto& binding : bindings.clears)
        if (binding.shaderViews.size() != binding.cpuViews.size()) throw std::logic_error("AVBOIT clear view declaration is incomplete");
    for (const auto& target : bindings.targets)
        data.targetClears.push_back(preparation.ClearValue(target.Resource()));
    return data;
}

void AvboitSetupPass::Record(const AvboitSetupBindings& bindings, const AvboitSetupFrameData& data, org::PassRecordContext& recording)
{
    // Per clear group, in declaration order: occupancy, slice mask, integrated transmittance, zero slice.
    struct ClearSpec { bool isFloat; float floatValue; uint32_t uintValue; };
    static constexpr ClearSpec clearValues[] = {
        {true, 0.0f, 0u}, {false, 0.0f, 0u}, {true, 1.0f, 0u}, {false, 0.0f, AvboitDefaultSliceCount}};
    for (size_t group = 0; group < bindings.clears.size(); ++group) {
        const auto& binding = bindings.clears[group];
        const auto& value = clearValues[group];
        for (size_t slice = 0; slice < binding.shaderViews.size(); ++slice) {
            if (value.isFloat) org::modules::record::ClearUavFloat(recording, binding.shaderViews[slice], binding.cpuViews[slice], value.floatValue);
            else org::modules::record::ClearUavUint(recording, binding.shaderViews[slice], binding.cpuViews[slice], value.uintValue);
        }
    }
    for (size_t target = 0; target < bindings.targets.size(); ++target)
        recording.Commands().ClearRenderTargetView(recording.View(bindings.targets[target]), data.targetClears[target]);
}

} // namespace org::oit
