#pragma once

#include <array>
#include <cstdint>
#include <string_view>

// The transparency module's debug views: what its integration pass shows of the AVBOIT volume for the active view, written
// through the host's debug interface (oit.debug, OitHost/oit_debug.hlsli) as one normalized value per pixel. The host picks
// the view each frame (org::oit::Frame::debugView) and maps its own debug outputs to these. HLSL: kOitDebugView* in
// avboitTypes.hlsli.
namespace org::oit {

	enum class DebugView : uint32_t {
		None = 0,
		Transmittance,              // the transmittance through the whole volume (luma)
		Coverage,                   // 1 - transmittance
		ZeroSlice,                  // the slice where transmittance reaches the threshold, over the slice count (1: none)
		VirtualSliceCount,          // this frame's virtual slice count over the maximum
		PhysicalSliceCount,         // the tile's occupied physical slices over the slice count
		FittedVirtualSliceCount,    // the adaptive fit's next virtual slice count over the maximum
		OccupiedVirtualSliceCount,  // the virtual slices the frame occupied over the maximum
		DepthDistributionExponent,  // this frame's depth distribution exponent, over its range
	};

	inline constexpr std::array<std::string_view, 9> kDebugViewNames = {
		"None", "AVBOIT transmittance", "AVBOIT coverage", "AVBOIT zero slice", "AVBOIT virtual slice count",
		"AVBOIT physical slice count", "AVBOIT fitted virtual slice count", "AVBOIT occupied virtual slice count",
		"AVBOIT depth distribution exponent",
	};

} // namespace org::oit
