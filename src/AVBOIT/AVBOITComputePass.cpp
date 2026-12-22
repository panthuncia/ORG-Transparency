#include "AVBOIT/AVBOITComputePass.h"

#include "Render/PassBuilders.h"
#include <ORGModuleServices/Modules/RecordHelpers.h>

namespace org::oit {

AvboitComputeBindings AvboitComputePass::Declare(org::PassBuilder& builder)
{
	builder.PreferQueue(org::QueueKind::Compute).AutomaticQueueAssignment();
	m_pipelineRevision.Clear();
	AvboitComputeBindings bindings;
	bindings.pipeline = m_pipelineRevision.Add(
		m_pipelines.DeclarePipeline(org::modules::ComputePipeline(m_desc.shader.c_str(), m_desc.entryPoint.c_str(), m_desc.pipelineName.c_str())));
	if (const auto size = m_desc.declare(builder)) {
		bindings.size = *size;
		bindings.hasSize = true;
	}
	return bindings;
}

AvboitComputeFrame AvboitComputePass::Prepare(const AvboitComputeBindings& bindings, const org::PassPrepareContext& preparation) const
{
	if (!bindings.hasSize) return {m_desc.fixedGroupsX, m_desc.fixedGroupsY};
	const auto& size = preparation.Describe(bindings.size);
	return {(size.texture.width + 7u) / 8u, (size.texture.height + 7u) / 8u};
}

void AvboitComputePass::Record(const AvboitComputeBindings& bindings, const AvboitComputeFrame& frame, org::PassRecordContext& context)
{
	if (!frame.groupsX || !frame.groupsY) return;
	org::modules::record::MiscConstants constants{};
	org::modules::record::DispatchCompute(context, bindings.pipeline, constants, frame.groupsX, frame.groupsY);
}

} // namespace org::oit
