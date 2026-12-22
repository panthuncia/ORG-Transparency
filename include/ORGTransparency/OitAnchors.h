#pragma once

#include <string_view>

// The transparency module's phases, as the passes that bound them (OitAvboitExtension). A geometry provider places each of its
// transparent raster passes between a phase's begin and end (org::ExternalInsertPoint::Between), and declares the phase's
// resources with org::oit::DeclarePhase (OitPhase.h):
// - occupancy: the provider's fragments call OitWriteOccupancy (oit.fragment);
// - capture: they call OitCaptureExtinction;
// - shade: they shade themselves however the provider does, then call OitShadeTransmittance and OitShadeOutputs into
//   Accumulation, Normalization and ShadingExtinction.
namespace org::oit {

	inline constexpr std::string_view kOccupancyBegin = "Oit::TransparentExtinctionAdaptiveFitPass";
	inline constexpr std::string_view kOccupancyEnd = "Oit::TransparentExtinctionOccupancyHistogramPass";
	inline constexpr std::string_view kCaptureBegin = "Oit::TransparentExtinctionSparseClearPass";
	inline constexpr std::string_view kCaptureEnd = "Oit::TransparentTransmittanceIntegratePass";
	inline constexpr std::string_view kShadeBegin = "Oit::TransparentVBOITEarlyDepthPass";
	inline constexpr std::string_view kShadeEnd = "Oit::TransparentVBOITResolvePass";

} // namespace org::oit
