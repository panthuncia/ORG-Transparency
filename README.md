# ORGTransparency

Order-independent transparency for OpenRenderGraph hosts: adaptive volumetric order-independent transparency (AVBOIT), around
the transparent raster of any geometry provider.

- `ORGTransparency::Contract` (header-only, `include/ORGTransparency/`): what a geometry provider draws its transparent fragments through.
  - the phases its raster passes go between (`OitAnchors.h`);
  - the module's resources by name, and the host resources the module imports (`OitResourceNames.h`);
  - the debug views (`OitDebugViews.h`);
  - the AVBOIT GPU layouts (`OitAvboitTypes.h`).
- `ORGTransparency::Avboit`: the AVBOIT graph extension (`ORGTransparency/OitAvboitExtension.h`). It owns the module's resources and
  provides 14 of them by name: `Oit::Frame`, `Oit::SliceLayout`, `Oit::DepthWarpLUT`, `Oit::DepthBounds` (the transparent
  fragments' depth range, from which the adaptive fit makes the next frame's slice domain) and the phase textures. Its internal
  buffers (the occupancy histogram, the fit state, the early depth's tile list) stay its own; a host that passes
  `OitAvboitOptions::persistent` keeps the fit state and depth bounds across graph builds, so the temporal fit carries on. It emits the screen-space passes
  around the provider's three phases: setup and adaptive fit, occupancy histogram and depth warp, transmittance integration and
  early depth, and the resolve into the host's colour. With it come two headers for providers and hosts:
  - `OitPhase.h`: `oit::DeclarePhase(builder, oit::Phase)`, what a provider's raster pass declares to draw in a phase;
  - `OitFrame.h`: `oit::Frame`, the frame the host carries in each frame's host data (the primary camera and the active debug
    view; `ORGModuleServices/Modules/HostFrame.h`).
- `ORGTransparency::Samples`: a provider that is not CLod (`ORGTransparency/Samples/OitSampleSpheres.h`), a ring of ray-traced glass
  spheres drawn only through the contract.

The host gives the extension, through `OitAvboitOptions`:

- a module host whose `IModulePipelineService` the passes declare their pipelines through;
- the render size, read once per extension instance;
- whether a build composites through AVBOIT;
- the insert points of its tail and composite;
- optionally, a callback for its diagnostics.

The host binds the imported resources (`oit::in`: its HDR colour, its debug target and, for providers that want it, its linear
depth) to its own with `org::ModuleBindings`.

The module knows nothing of the application's materials or lighting. A provider shades its fragments however it likes and
hands the module plain values: linear depth, the per-channel throughput Q (the share of light passing straight through) and
the radiance premultiplied by coverage. The module derives its weights and optical depths from Q (`oitFragment.hlsli` states the
contract). CLod asks its host for these through its own `clod.material.shade`.

## Shaders

The host compiles the shaders at run time. `oit_stage_module_shaders(<target> <dir>)` stages them into `<dir>`, which the module
registers as its shader root, the `OitShaders/` include prefix (`oit::kShaderPrefix`), when the host passes `<dir>` as
`OitAvboitOptions::shaderDirectory`. The host registers `OitHost/` (`oit::kHostShaderPrefix`) for its implementation of the
debug interface. The staged layout:

| Staged at | Contents |
|---|---|
| `<dir>/` | the screen-space shaders, which pipelines name `OitShaders/<file>` |
| `<dir>/include/` | the provider-facing shaders: the AVBOIT types and helpers, and oit.fragment (`oitFragment.hlsli`) |
| `<dir>/OIT/RootConstants/` | the early depth's constant header, which its pass shares with its shader |
| `<dir>/samples/` | the sample provider's shader |

Every shader reads the module's resources by name (the module ABI, `ORGModuleServices/Modules/orgModuleAbi.hlsli`), so no
pass passes a descriptor index. oit.fragment is what a provider's fragments call in each phase: `OitWriteOccupancy`,
`OitCaptureExtinction`, `OitShadeTransmittance`, `OitShadeOutputs`, plus `OitRenderSize`, `OitLowResolutionSize` and
`OitPrimaryCamera` for a provider without a camera of its own. The contract carries no version: it changes in place with its
providers, and a change of meaning changes a signature, so a provider written for the old meaning fails to compile.

The host implements one HLSL interface: `OitHost/oit_debug.hlsli` (oit.debug), `OitHostWriteDebugValue(uint2 pixel, float
value)`, through which the integration writes the active AVBOIT debug view.

`OitModuleBoundaryAudit` (ctest) fails if any file here includes a host's or a provider's header, or names a host resource.

## Building

As a subdirectory of a host that already has `OpenRenderGraph::OpenRenderGraph` and `ORGModuleServices::ORGModuleServices`, or
on its own:

```powershell
cmake -S . -B build -DORG_MODULE_SERVICES_DIR=<ORGModuleServices> -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
```

OpenRenderGraph, BasicRHI, BasicTelemetry and tree-sitter-hlsl are looked for beside ORGModuleServices. When they are elsewhere, name them with
`ORG_OPENRENDERGRAPH_DIR`, `ORG_BASICRHI_DIR`, `ORG_BASIC_TELEMETRY_DIR` and `ORG_MODULE_SERVICES_TREE_SITTER_HLSL_DIR`. These variables are the same
for every ORG module, and work in a host's build too. All of them are at `https://github.com/panthuncia/<name>`. Their packages, as vcpkg names them: spdlog,
flecs, boost-container-hash, directxmath, directx-headers, vulkan-headers (also with the Vulkan backend off), tracy, tbb and tree-sitter.

`ORGTRANSPARENCY_BUILD_TESTS` builds the tests: on by default on its own, off in a host.
