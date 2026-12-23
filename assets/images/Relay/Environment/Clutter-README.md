# Relay • Street clutter and decals

[Browse the materials](Clutter-Viewer.html) or [see Last Mile](../../../levels/RelayLastMile.png).

The 4096 × 2048 Clutter sheets use an eight-column grid with 512 × 512 cells and centered pivots. IDs run left to right from the top left. The matching individual textures are in Tiles. Import Clutter.tsj for Tiled or read [clutter.json](clutter.json) for exact crops, visible bounds and filenames.

| IDs | Contents | Placement in Last Mile |
| --- | --- | --- |
| 0–7 | Market food, parcels, flyers and litter | Tables, storefronts and bike racks |
| 8–15 | Service equipment, cone, drone and cargo gear | Garage edges, freight stacks, wall mounts and drone pad |
| 16–23 | Painted markings and graffiti | Traffic lanes and entries to the cold docks |
| 24–31 | Tire marks, spills, cracks, petals, leaves, tracks and glass | Road surfaces, work yards and tree canopies |

The original art was generated using Relay material references. The bake uses object profiles, edge bevels and surface detail for linear 16-bit grayscale height. Raised geometry has more relief than paint and spills, so shallow decals appear very dark in the unscaled height files. Tangent normals use RGB with positive Y up. Transparent texels have zero height and neutral normals. The color sheets use sRGB and straight alpha. Tile 27 is still water. Last Mile uses three [animated rain pools](../Animation/Street-Viewer.html) with circular waves and moving surface normals.

In Looper, use Relay/Environment/Clutter_Albedo.png with eight columns and four rows. The engine resolves the matching normal sheet by name. Height is for authoring. Keep decals on layer 6 over the paving, small props on 5 and wall fixtures on 3. The placements in Last Mile have no collision. The lighting opacity field controls light occlusion. Decal coverage comes from texture alpha.
