# Looper • Relay district

Open Demo.tmj or Large.tmj in Tiled. The first map has 34 × 26 cells. The second has 170 × 104 cells in 80 city blocks. Both reference District.tsj and the albedo atlas. District.tsj includes approximate collision shapes for walls and solid props. The preview uses offset shadows for readability. The maps leave scene lighting to the game.

## Rendering

The three 2048 × 4096 atlases share the same 8 × 16 layout. Each cell measures 256 × 256 pixels. Use district.json for names, pixel rectangles and connection masks. Tile IDs start at zero. In the example maps, GID equals tile ID plus one. Zero is empty. The Tiles directory contains the same assets as individual PNGs.

- Albedo uses sRGB with straight alpha. Use its alpha as coverage for all three channels.
- Height uses linear 16-bit grayscale with white high. Prop heights are estimates from silhouettes and surface details. Paint height is relative to the ground.
- Normal uses linear tangent-space RGB with +Y up. Flip green if your renderer uses +Y down.
- The cell size is a texture resolution. Adjust world scale to your character and camera. Object layers in Tiled use bottom-left coordinates. Individual sprites have centered pivots.
- Use nearest sampling at the atlas boundaries or clamp UVs to the interior half texel. Build padded copies before mipmapping. Draw ground, paint, services, walls, street objects, actors and canopy in that order. Use the collision shapes as a starting point for your controller.

## Tile rules

| IDs | Function |
| --- | --- |
| 0–15 | Freight yard and utility props |
| 16–31 | Trees, garden furniture, market and street props |
| 32–47 | Asphalt, concrete, gravel and grass, four variants each |
| 48–63 | Asphalt to concrete |
| 64–79 | Gravel to grass |
| 80–95 | Concrete walls |
| 96–111 | Pipe network |
| 112–127 | Lane markings, crossings, arrows and landing pad |

For curbs and paths add 1 for the top-left corner, 2 for top-right, 4 for bottom-right and 8 for bottom-left wherever the second material is present. Add this sum to 48 or 64. Use plain ground variants for all-empty and all-filled corners. Masks 0 and 15 are special island and inset decorations with uniform outer edges. Ensure adjacent tiles agree on shared vertices.

For walls or pipes add 1 if connected north, 2 east, 4 south and 8 west. Add the sum to 80 or 96. Use the matching reciprocal bit in the next cell. The full set includes a stand-alone joint, four ends, two straights, four corners, four tees and a crossing.

## Larger layouts

With Node.js installed, run the following command in this directory to create a 12 × 8 block map with seed 37. Use a fresh output name to preserve existing maps.

    node make-district.cjs 12 8 37 MyDistrict.tmj

The generator repeats four editable block layouts on a road grid. The seed varies props and surface details. Each block adds 17 × 13 cells. The generator supports up to 1024 blocks per output. It does not configure engine-specific streaming or navigation.
