# Relay • Roof lights and street lighting

[Browse the materials offline](Neon-Viewer.html) or [see Last Mile](../../../levels/RelayLastMile.png).

The 8 × 4 Neon atlas contains 32 centered 512 × 512 sprites. IDs 0–15 are roof fixtures, 16–23 are linear fixtures and 24–31 are lamps and beacons. Use the same dimensions for both axes to preserve the artwork. The transparent margins vary with each silhouette. See [neon.json](neon.json) for the visible bounds, atlas regions and loose files in Tiles.

The [animation sheet](../Animation/neon-signs.json) uses one row per fixture with twelve 320 × 160 cells at 6 fps. Use character `NeonSigns`, the clip name from the manifest and a 2 to 1 world rectangle. Each clip lasts two seconds. The lights cycle while the hardware, height and normals stay fixed. Tiled users can import Neon.tsj or ../Animation/NeonSigns.tsj.

Albedo uses straight alpha and sRGB color. Height uses linear unsigned 16-bit grayscale with white high. Tangent normals use RGB with positive Y up. The height bake models the cases, bevels, tubes and lenses with additional fine relief sampled from the art. Looper loads the matching normal textures by filename. The height maps are supplied for authoring.

The camera looks straight down onto the housing and its light strip. Original sprite names, clip keys and frame indices are retained for existing maps. Last Mile uses five animated lights on roof edges. The fixtures have no collision.
