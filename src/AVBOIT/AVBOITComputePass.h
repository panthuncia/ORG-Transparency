#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Render/Runtime/UploadTypes.h"
#include "RenderPasses/Base/TypedRenderGraphPass.h"
#include <ORGModuleServices/Modules/ModulePipelineService.h>
#include <ORGModuleServices/Modules/PassRevision.h>

namespace org::oit {

// The module's internal resources, which its passes read by name (PassBuilder::NameUse) but the graph is not given.
namespace res::internal {
	inline constexpr std::string_view OccupancyHistogram = "Oit::OccupancyHistogram";
	inline constexpr std::string_view FitState = "Oit::FitState";
	inline constexpr std::string_view EarlyDepthTileCommands = "Oit::EarlyDepthTileCommands";
	inline constexpr std::string_view EarlyDepthTileCount = "Oit::EarlyDepthTileCount";
} // namespace res::internal

struct AvboitComputeBindings {
	org::modules::ModulePipeline pipeline;
	org::DeclaredViewToken size;
	bool hasSize = false;
};

struct AvboitComputeFrame {
	uint32_t groupsX = 0, groupsY = 1;
};

// One of the module's compute passes. Its shader reads every resource by name, so the pass pushes no constants: it declares
// the names, and dispatches 8x8 groups over the declared size texture, or a fixed group count.
struct AvboitComputeDesc {
	std::wstring shader;      // OitShaders/<file>
	std::wstring entryPoint;
	std::string pipelineName;
	// Declares what the shader reads and writes; returns the texture whose size sets the dispatch, or nothing for fixedGroups.
	std::function<std::optional<org::DeclaredViewToken>(org::PassBuilder&)> declare;
	uint32_t fixedGroupsX = 1, fixedGroupsY = 1;
	// Per frame, in Update: the CPU's part (uploads that reset a buffer), given the pass's upload. Optional.
	using Upload = std::function<void(const void* data, size_t size, org::runtime::UploadTarget target)>;
	std::function<void(const Upload&)> update;
};

class AvboitComputePass final : public org::TypedRenderGraphPass<AvboitComputePass, AvboitComputeFrame, AvboitComputeBindings> {
public:
	AvboitComputePass(org::modules::IModulePipelineService& pipelines, AvboitComputeDesc desc)
		: m_pipelines(pipelines), m_desc(std::move(desc)) {}

	AvboitComputeBindings Declare(org::PassBuilder& builder);
	void Update(const org::UpdateExecutionContext&) override {
		if (!m_desc.update) return;
		m_desc.update([this](const void* data, size_t size, org::runtime::UploadTarget target) { UploadBufferData(data, size, target, 0); });
	}
	AvboitComputeFrame Prepare(const AvboitComputeBindings& bindings, const org::PassPrepareContext& preparation) const;
	static void Record(const AvboitComputeBindings& bindings, const AvboitComputeFrame& frame, org::PassRecordContext& context);
	// Kept recordings: Record bakes its bindings, the pipeline's build and the group count (from a declared size or fixed).
	void Revision(std::vector<uint64_t>& out) const {
		m_pipelineRevision.Append(out);
		org::modules::AppendRevision(out, m_desc.fixedGroupsX);
		org::modules::AppendRevision(out, m_desc.fixedGroupsY);
	}

private:
	org::modules::IModulePipelineService& m_pipelines;
	AvboitComputeDesc m_desc;
	org::modules::PipelineRevisionSet m_pipelineRevision;
};

} // namespace org::oit
