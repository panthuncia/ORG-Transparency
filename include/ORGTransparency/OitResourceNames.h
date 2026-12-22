#pragma once

#include <string_view>

// The host resources the transparency module imports, by logical name: the host binds each to its own resource (BasicRenderer:
// MakeBrOitBindings), and the transparency shaders read them by the same name (ResourceDescriptorIndex(OitIn::HDRColor)).
namespace org::oit::in {

	// The lit HDR colour the resolve composites the transparent layer into (read and written).
	inline constexpr std::string_view HDRColor = "OitIn::HDRColor";
	// The debug target the host's debug interface (oit.debug, OitHost/oit_debug.hlsli) writes, declared by the integration pass.
	inline constexpr std::string_view DebugTarget = "OitIn::DebugTarget";
	// The opaque frame's linear depth (view-space distance; the far value where nothing is drawn). Optional: only providers
	// that test their fragments against it with this slot read it (the sample provider).
	inline constexpr std::string_view LinearDepth = "OitIn::LinearDepth";

} // namespace org::oit::in

// The transparency module's resources (AVBOIT), by the names its extension provides them under (OitAvboitExtension). A geometry
// provider's transparent raster declares the ones of its phase with org::oit::DeclarePhase (OitPhase.h), and its fragments read
// them by these names through oit.fragment.
namespace org::oit::res {

	// The frame's constants (AvboitFrame, a constant buffer the setup pass writes from the host's posted frame).
	inline constexpr std::string_view Frame = "Oit::Frame";
	// The frame's virtual slice count and depth distribution (AvboitSliceLayout), written by the adaptive fit on the GPU.
	inline constexpr std::string_view SliceLayout = "Oit::SliceLayout";
	// The depth warp from a fragment's base slice coordinate to its physical slice (AvboitDepthWarpLUTEntry), written after
	// the occupancy phase; the capture and shade phases read it.
	inline constexpr std::string_view DepthWarpLUT = "Oit::DepthWarpLUT";

	// Occupancy phase: a provider's raster writes occupancy and the slice mask.
	inline constexpr std::string_view Occupancy = "Oit::Occupancy";
	inline constexpr std::string_view OccupancySliceMask = "Oit::OccupancySliceMask";
	// The transparent fragments' nearest and farthest linear depth this frame (two uints, the floats' bits; the adaptive fit
	// clears it): the fit update makes the next frame's slice domain from it.
	inline constexpr std::string_view DepthBounds = "Oit::DepthBounds";
	// Capture phase: a provider's raster writes occupancy and the scalar and chromatic extinction slices.
	inline constexpr std::string_view Extinction = "Oit::Extinction";
	inline constexpr std::string_view ChromaticExtinction = "Oit::ChromaticExtinction";
	// Shade phase: a provider's raster reads the integrated transmittance and renders into the three targets below,
	// depth-tested against EarlyDepth. The zero transmittance slice is the integration's, for the early depth.
	inline constexpr std::string_view IntegratedTransmittance = "Oit::IntegratedTransmittance";
	inline constexpr std::string_view ZeroTransmittanceSlice = "Oit::ZeroTransmittanceSlice";
	inline constexpr std::string_view Accumulation = "Oit::Accumulation";
	inline constexpr std::string_view Normalization = "Oit::Normalization";
	inline constexpr std::string_view ShadingExtinction = "Oit::ShadingExtinction";
	inline constexpr std::string_view EarlyDepth = "Oit::EarlyDepth";

} // namespace org::oit::res
