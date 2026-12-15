# Radiance cascades

Open `assets/levels/RadianceDemo.dgl` in the editor for a scene with warm and blue
emitters, a blocking wall, and a moving player light. The level has lighting enabled.

For another level:

1. Expand **Level → Lighting** and enable **Radiance cascades**.
2. Select an object and expand **Lighting**. Set its emission color and increase
   **Emission strength** (try 8).
3. Use **Light blocking** to control occlusion and **Receives light** to control
   whether the sprite is shaded. Backgrounds receive light without blocking it.
4. Adjust ambient light and light intensity in the level panel, then save. The
   same settings and materials are used in game mode.
5. **Off-screen margin** controls how far beyond the camera lighting is captured.
   The default `0.5` adds half a view width on the left/right and half a view height
   above/below. `1.0` adds a full view on each side; `0` limits capture to the viewport.
   Both emitters and blockers in this margin affect visible lighting. Sources past
   the margin are excluded. Larger margins reduce lighting detail at the same texture size.
6. **Bounce GI** controls optional single-frame-feedback diffuse bounce lighting from
   lit occluders (`0` disables bounce GI for zero temporal lag).

Selecting multiple objects (including a named group) exposes the same **Lighting**
controls under **Selected Objects**. Fields with different values are marked
**mixed**. Editing a field applies that field to every selected object and preserves
their other lighting settings. Save the level to persist these changes.

Lighting is disabled for old levels unless explicitly enabled. Game objects block
and receive light by default; gizmos, pathfinder markers, grid lines, and ImGui
remain unlit. An emitter with light blocking set to zero emits light additively
without casting shadows on other lights. Emission is tinted by the sprite's texture,
mask, and color; transparent texels and hidden sprites do not emit or occlude.
Collision and light blocking are independent settings. Sprites with companion
tangent-space normal maps (such as `Relay/Albedo/*_Albedo.png` →
`Relay/Normal/*_Normal.png`) automatically receive directional shading.

## C++ API

```cpp
level.SetLightingSettings({true, 0.15f, 1.0f, 0.5f, 0.0f}); // off-screen margin, bounce GI.

auto material = object.GetSprite().GetLightingMaterial();
material.emissionColor = {1.0f, 0.35f, 0.1f};
material.emissionStrength = 8.0f;
material.opacity = 1.0f;
material.receivesLight = true;
object.GetSprite().SetLightingMaterial(material);
```

Settings are stored in the level's optional `LIGHTING` object (`enabled`,
`ambient`, `intensity`, `offscreen_margin`, `bounce`). Each player, enemy, or object has an optional `lighting`
object (`emission_color`, `emission_strength`, `opacity`, `receives_light`).
Missing fields preserve defaults. Values are bounded and non-finite values are
replaced before they reach shaders. Sprite lighting is included in rewind state.

## Rendering

The implementation follows the 2D interval hierarchy described in
[Alexander Sannikov's radiance cascades paper](https://github.com/Raikiri/RadianceCascadesPaper).

* A separate raster pass (`radiance_scene.vert`/`frag`) captures premultiplied
  emission and opacity from the current sprites, back to front. Non-blocking,
  non-emissive, and invisible sprites are culled in the vertex shader before
  rasterization. Sub-texel emissive strips are dilated to at least ~1.15 lighting
  texels with matching inverse-area energy scaling so thin lights remain stable
  at high off-screen margins. When `bounce > 0`, lit occluders reproject the
  previous frame's irradiance to inject diffuse bounce radiance.
  Capture translation is snapped to lighting texels; a matching UV offset keeps
  the visible light map aligned while the camera moves smoothly.
* A compact `RG16_UINT` jump-flood (JFA+1) pass seeds both blockers and
  non-blocking emitters, then converts the result to a single-channel `R16_SFLOAT`
  Euclidean distance field for empty-space skipping. Near geometry, rays use
  integer Amanatides–Woo DDA with exact chord-length Beer–Lambert attenuation
  and homogeneous emission integration.
* Cascade zero has four stored directions and probes two lighting pixels apart,
  with base interval `4.5` lighting texels. Each successive cascade doubles probe
  spacing and quadruples directional resolution and interval length. Every
  cascade's probe grid is anchored to the world with extra boundary probes.
* Cascades merge from far to near using the **Bilinear Fix**: each probe traces
  continuous segments directly to the exact ray start points of its four
  bilinearly-neighboring upper probes for each child angle, compositing
  `L = Lnear + Tnear * Lfar` before spatial blending to prevent thin-wall light
  leaking and cascade-boundary ringing.
* Cascade zero resolves to both isotropic irradiance (`E0`) and full-color 2D L1
  directional moments (`Ex`, `Ey`). The regular sprite shader evaluates normal-map
  directional lighting when a normal map is bound, applies
  `albedo * (ambient + intensity * irradiance + emission)`, and compresses HDR
  highlights with a highlight-preserving filmic shoulder tone mapper.
  UI rendering occurs afterward with its own shader.

The lighting texture is sized up to two-thirds of the viewport resolution, with
the longest axis capped at 1280 pixels, covering the expanded camera area.
Changing the margin or bounce strength reuses the same resources; memory and
dispatch sizes stay bounded. All per-frame lighting images and descriptor sets
are owned per frame slot, transitioned into `SHADER_READ_ONLY_OPTIMAL` for
sampling, and released through VMA. Disabling lighting skips the capture and
compute dispatches.

This is camera-centered 2D emissive light transport with a finite off-screen
margin and optional 1-frame-feedback diffuse bounces. Occluders are 2D
silhouettes, so their interiors remain dark apart from ambient/emission unless
authored with partial opacity. Panning is stabilized at a fixed zoom and camera
rotation; changing zoom/rotation still changes the sampling grid, and emitters
crossing the outer capture boundary can change the result.

## Build and verification

The Vulkan SDK's `glslc` is required. CMake compiles shaders into the build tree,
tracks source/include changes, and stops the build on shader errors. It does not
overwrite the legacy SPIR-V files in `assets/shaders`.

```bash
cmake --build build
ctest --test-dir build --output-on-failure
```

With `BUILD_TESTING=ON` (the default), tests cover settings persistence, legacy
defaults, invalid values, and cascade coverage at small, odd, and large viewport
sizes. A headless Vulkan test checks colored emission, wall occlusion, hidden
emitters, empty scenes, frame reuse, enable/disable, and resource recreation at
different sizes. It also checks emitters and blockers beyond all four viewport
edges, margin changes, camera movement/zoom, and the production sprite shader's
mapping from the visible viewport to the expanded light map.
Sub-texel camera-pan tests track brightness at a fixed world position across
frame slots and probe-grid boundaries to detect light pulsing.
It uses synchronization validation when the Khronos layer is
installed, and skips if there is no Vulkan runtime/device. It can run on Mesa's
software Vulkan implementation without a window.
