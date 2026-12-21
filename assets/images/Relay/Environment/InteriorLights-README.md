# Relay • Indoor lighting

[Browse the animated lights and material maps](InteriorLights-Viewer.html) or [see Cold Storage](../../../levels/RelayColdStorage.png).

The static InteriorLights sheets use 8 columns and 4 rows of centered 512 × 512 sprites. IDs 0–15 are steady versions of the recessed fixtures. IDs 16–23 are linear fixtures. IDs 24–31 are lamps, directional markers and access controls. Use the same width and height in world space. See [interior-lights.json](interior-lights.json) for the visible bounds, atlas regions and loose textures in Tiles.

For animation, use [interior-signs.json](../Animation/interior-signs.json), character `InteriorSigns` and the matching clip name. Each row has twelve 320 × 160 cells at 6 fps. Use a world rectangle twice as wide as it is high. The lit segments pulse along the light strips while the bezel, normals, height and silhouette remain stationary. For Tiled, import InteriorLights.tsj or ../Animation/InteriorSigns.tsj.

Albedo is straight-alpha sRGB. The linear 16-bit grayscale height bake models the glass, guards, frames and lenses with white high. Tangent normals use RGB with positive Y up. Looper loads matching normal maps by filename. The height textures are authoring assets.

The camera looks straight down onto the housing and its light strip. Original sprite names, clip keys and frame indices are retained for existing maps. Cold Storage uses the smaller surface inlays from the FloorLights kit.
