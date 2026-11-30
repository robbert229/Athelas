# ROTK Xbox port, 17: Vulkan on Metal (M3-C, 2026-11-29)

M3-C: the Vulkan backend's macOS loader, portability enumeration, the portability subset audit and its workarounds,
and a test switch that imposes a Mac's limits on the PC. The Mac was unreachable throughout, so everything here was
checked on Linux; the Mac runs (MoltenVK against KosmicKrisp, frame rates, pipeline hitches) are still to do (end).

## Loader (`gpu/vk_loader.cpp`)

On macOS the backend opens, in order: `SDL_VULKAN_LIBRARY` (a test's choice), `Contents/Frameworks/libvulkan.1.dylib`
(found from `_NSGetExecutablePath`), `libvulkan.1.dylib` beside the exe (a build folder), `$VULKAN_SDK/lib`, then
dyld's own search, `/usr/local/lib` and `/opt/homebrew/lib`. With no loader anywhere, MoltenVK
(`libMoltenVK.dylib`, same places) is opened directly. A library without `vkGetInstanceProcAddr` is passed over:
Mesa's drivers, KosmicKrisp too, export only `vk_icd*`, which neither the backend nor SDL can use without the
loader.

SDL looks for its Vulkan library only in dyld's paths, never inside the app, and loads it when the window is made
with `SDL_WINDOW_VULKAN`. So `main_sdl.cpp` calls `gpu::vk::SdlHint()` just before `SDL_CreateWindow`, which names
the library found above in `SDL_HINT_VULKAN_LIBRARY`. The window's surface (`VK_EXT_metal_surface`) and the backend
then come from the same library, as the existing comment on `SdlLoader` asks. On Linux and Windows `SdlHint` does
nothing.

Shipping: bundle the loader, as `release_mac.sh` (M3-D) does. `libvulkan.1.dylib` goes in `Contents/Frameworks`,
each driver's dylib beside it, and its ICD JSON in `Contents/Resources/vulkan/icd.d` with `library_path`
`../../../Frameworks/<dylib>`. The loader looks in the main bundle's `Resources/vulkan/icd.d` before the system's
folders (Vulkan-Loader `loader.c`, `CFBundleCopyResourcesDirectoryURL`), so no `VK_DRIVER_FILES` is needed. The
loader keeps the choice of driver open (MoltenVK or KosmicKrisp by JSON, `VK_DRIVER_FILES` for a test) and allows the
validation layer. Opening MoltenVK directly works only for MoltenVK and has no layers, so it is a fallback only.

Instance: off Windows, `VK_KHR_portability_enumeration` and `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR` are
enabled when the instance lists them; without them the loader hides MoltenVK. The same goes for `vk_probe.cpp`
(`XBE_VULKAN_PROBE`). Device: `VK_KHR_portability_subset` is enabled when the device lists it (required then). The
log names the library (`vulkan: library ...`).

## The subset audit

`VkPhysicalDevicePortabilitySubsetFeaturesKHR` is read and every missing feature logged with what the backend does
instead. Values below: MoltenVK 1.4.2 (`MVKDevice.mm`, main at 5189f8d, October 2026) on an M1 (Apple7 GPU family,
macOS). KosmicKrisp (Mesa main, `src/kosmickrisp/vulkan/kk_physical_device.c`) is a full Vulkan 1.4 driver and
lists no portability subset.

| Feature | MoltenVK on M1 | Backend use | Without it |
| --- | --- | --- | --- |
| `samplerMipLodBias` | **false** (true only on Apple10, M5) | the title's, the player's (`lod_bias`) and `console_textures`' bias | the stage's bias as a push constant, added by `SampleBias` in the pixel shader (`BiasInShader`) |
| `constantAlphaColorBlendFactors` | true | `D3DBLEND` 0x8003/0x8004 as colour factors | `CONSTANT_COLOR`, with the blend colour's alpha copied to every channel at the draw |
| `vertexAttributeAccessBeyondStride` | true | raw vertex buffers as the title laid them out | such a draw converted on the CPU (`vertex.cpp` `RawReadable`) |
| `minVertexInputBindingStrideAlignment` | 1 (4 before Apple5) | strides already multiples of 4 | the same check, at the device's step |
| `triangleFans` | true (emulated) | none: fans, quads and polygons are lists (`vertex.cpp`) | nothing needed |
| `pointPolygons` | false | none: `D3DFILL_POINT` is drawn solid | nothing needed |
| `separateStencilMaskRef` | true | one reference and mask for both faces | nothing needed |
| `imageViewFormatSwizzle`, `imageViewFormatReinterpretation` | true | every view has its image's format and identity swizzle | nothing needed |
| `imageView2DOn3DImage`, `multisampleArrayImage`, `events`, `shaderSampleRateInterpolationFunctions`, `tessellation*` | varies | not used | nothing needed |
| `mutableComparisonSamplers` | true | shadow samplers are written to descriptor sets | no workaround (every Mac GPU has it in MoltenVK) |

Also checked in the drivers' sources:

- **No D24S8 on Apple GPUs.** MoltenVK gives `D24_UNORM_S8_UINT` no format features when
  `isDepth24Stencil8PixelFormatSupported` is false (`MVKPixelFormats.mm`), and KosmicKrisp has no D24 format. So
  `PickDepthFormat`'s query falls through to D32S8.
- **Neither driver has `VK_EXT_depth_bias_control`.** The D32S8 depth bias stays in float steps (the existing log line
  says decals may differ slightly near the camera).
- **Dynamic rendering:** both list `VK_KHR_dynamic_rendering`. **Timeline semaphores:** both have them.
  **`VK_KHR_present_id`/`present_wait`:** both now expose them (MoltenVK 1.4.2, KosmicKrisp), so frame pacing works
  as on the PC. **`VK_EXT_device_fault`:** neither.
- Every vertex format `VkVertexFormat` uses has a Metal vertex format in MoltenVK.

## The test switch: `XBE_VK_PORTABILITY=1`

The switch is for tests; players never set it. It treats any card as a Mac's: every subset feature false (stricter
than MoltenVK on an M1, so every workaround runs), strides in steps of 4, D24S8 refused, and `depth_bias_control`
and `device_fault` hidden. The log then lists each missing feature.

The PC's NVIDIA card faulted (Xid 51, then `NV_ERR_RESET_REQUIRED`) during the first probe run, so every check below
ran on llvmpipe (Mesa 26.2.7) in an Xvfb of the stream's own, 640x480 windowed, `skip_all_videos`, a virtual pad
pressing A to skip the first-start film. Screenshots were taken with SIGUSR1.

- **Normal path unchanged:** the main menu from the unchanged build and from this one differs only inside the
  animated sparkle by "Single Player" (box 59..156 x 57..173). Everything else is pixel for pixel the same.
- **Emulated path:** the intro films, the Helm's Deep film, Helm's Deep (fighting), the pause menu, its Show Upgrades
  page, the "Are you sure?" box and the main menu all render as the normal path. A 230x140 area of the opaque Show Upgrades panel matched pixel for pixel. The
  main menu differs only inside the same sparkle. The depth buffers are D32S8 (D24S8 on the normal path). The
  constant-alpha workaround runs (logged at the first blend that needs it). No vertex draw needed the stride
  fallback.
- **The shader-side mip bias is right:** with a temporary +6 added to every stage's bias (a local build only), the
  ground in Helm's Deep flattened the same way on the normal path (sampler bias) and the emulated one (`SampleBias`).
  Edge strength over the 3D picture: about 13 to 15 at bias 0, and 9.7 to 11.4 at +6 on both paths. The
  `lod_bias` setting takes -1.00..0 only, too small to show against the scene's own variation.
- **Validation layer** (`XBE_VK_VALIDATE=1`) on the emulated path through the intros, the film skip and Helm's Deep:
  no errors.
- `wincheck.sh` on `vk.cpp`, `vk_loader.cpp`, `vk_probe.cpp`, `vertex.cpp` and `d3d12.cpp`; `wincross.sh` links
  `xbe_smoke.exe`.

Level 1 (after Helm's Deep) wasn't reached: scripted play doesn't finish Helm's Deep (rotkx-12).

## Licences, for `THIRD_PARTY.txt`

- Vulkan loader (`libvulkan.1.dylib`, Khronos Vulkan-Loader): Apache-2.0.
- MoltenVK (`libMoltenVK.dylib`): Apache-2.0. It is built with SPIRV-Cross (Apache-2.0), SPIRV-Tools and
  SPIRV-Headers (Apache-2.0, MIT), Vulkan-Headers (Apache-2.0) and cereal (BSD-3-Clause), whose notices go with it.
- KosmicKrisp (`libvulkan_kosmickrisp.dylib`, Mesa): MIT. Ship Mesa's licence text; Mesa's `docs/license.rst` lists
  the few files under other permissive licences.

## On the Mac, still to do

1. The Vulkan SDK for macOS (LunarG, user-local, no installer needing admin) or MoltenVK's and KosmicKrisp's own
   releases into `~/athelas-m3/shared/vulkan` (`lib/`, `share/vulkan/icd.d/`, as `release_mac.sh` expects).
2. The `.app` from `release_mac.sh` with each driver alone (`VULKAN_ICDS`), and with both: the log's
   `vulkan: library` line should name `Contents/Frameworks/libvulkan.1.dylib`, MoltenVK's should list the subset
   with only `samplerMipLodBias` and `pointPolygons` (and the unused ones) missing, and the depth buffers should be
   D32S8.
3. Screenshots of the menu, the film, Helm's Deep (and level 1 if reached) on each driver; 5 s fps lines in Helm's
   Deep; the hitch lines (`hitch: frame ... pipelines N`) of a first and a second run with the same
   `--shader-cache`. The second run should log `warming up N pipelines` and `vk_pipeline_cache.bin` should be read.
   Both drivers turn SPIR-V into MSL at pipeline creation.
4. Choose the driver from that. If both ship, the loader lists both devices and `PickDevice` takes the first with the
   best score; shipping one JSON (`VULKAN_ICDS`) settles it.
