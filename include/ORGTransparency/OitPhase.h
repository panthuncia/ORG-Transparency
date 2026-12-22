#pragma once

#include <array>
#include <cstdint>

#include "Render/PassBuilders.h"
#include "Resources/GloballyIndexedResource.h"
#include <ORGTransparency/OitResourceNames.h>

// What a geometry provider's transparent raster pass declares to draw in one of the transparency module's phases (OitAnchors.h):
// the phase's resources, with the views oit.fragment reads them through, and the module's frame and slice layout. Header
// only, on OpenRenderGraph's PassBuilder.
namespace org::oit {

	enum class Phase : uint8_t {
		Occupancy, // low resolution raster: OitWriteOccupancy
		Capture,   // low or full resolution raster: OitCaptureExtinction
		Shade,     // full resolution raster into the three accumulation targets, depth-tested: OitShadeTransmittance, OitShadeOutputs
	};

	struct PhaseDeclaration {
		// The target whose size is the phase's raster: occupancy (low resolution) for occupancy and capture, accumulation for shade.
		org::DeclaredViewToken size;
		// Shade: the render targets (accumulation, normalization, shading extinction; blend one, one) and the read-only depth.
		std::array<org::DeclaredViewToken, 3> colors{};
		org::DeclaredViewToken depth;
	};

	inline PhaseDeclaration DeclarePhase(org::PassBuilder& builder, Phase phase) {
		const org::UavView fullUav{static_cast<uint32_t>(org::UAVViewType::Texture2DArrayFull)};
		const org::SrvView fullSrv{static_cast<uint32_t>(org::SRVViewType::Texture2DArrayFull)};
		PhaseDeclaration declaration;
		builder.ConstantBuffer(res::Frame);
		builder.ShaderResource(res::SliceLayout);
		switch (phase) {
		case Phase::Occupancy:
			declaration.size = builder.UnorderedAccess(res::Occupancy).View();
			builder.UnorderedAccess(res::OccupancySliceMask);
			builder.UnorderedAccess(res::DepthBounds);
			break;
		case Phase::Capture:
			// Occupancy too: every provider's capture raster declares the same, so they share one state.
			declaration.size = builder.UnorderedAccess(res::Occupancy).View();
			builder.ShaderResource(res::DepthWarpLUT);
			builder.UnorderedAccess(res::Extinction, fullUav);
			builder.UnorderedAccess(res::ChromaticExtinction, fullUav);
			break;
		case Phase::Shade:
			builder.ShaderResource(res::DepthWarpLUT);
			builder.ShaderResource(res::IntegratedTransmittance, fullSrv);
			declaration.colors = {builder.RenderTarget(res::Accumulation).View(), builder.RenderTarget(res::Normalization).View(),
				builder.RenderTarget(res::ShadingExtinction).View()};
			declaration.size = declaration.colors[0];
			declaration.depth = builder.DepthRead(res::EarlyDepth).View();
			break;
		}
		return declaration;
	}

} // namespace org::oit
