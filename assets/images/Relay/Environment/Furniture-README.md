# Relay indoor furniture and props

Open [the viewer](Furniture-Viewer.html) to search 64 sprites, compare material channels and open individual files. See [Cold Storage](../../../levels/RelayColdStorage.png) for room layouts. Keep the Tiles directory alongside the viewer. The game level only needs the atlases.

## Import

Use the three Furniture PNGs together. Each atlas is 4096 × 4096 with eight columns and eight rows. Frame numbers run from 0 to 63, left to right from the top. Each 512 × 512 frame includes transparent padding and a centered pivot. Scale uniformly by the visible bounds when sizing furniture. The frame dimensions include the empty area around wide furniture.

- Albedo uses straight alpha and sRGB color.
- Height is linear 16-bit grayscale. Transparent areas are zero. Relief combines modeled forms, edge bevels and surface details derived from the artwork.
- Normal is linear RGB with positive Y up, derived from the same relief. Empty pixels use neutral (128, 128, 255).

The manifest in furniture.json includes frame rectangles, local alpha bounds (x, y, width, height), normalized pivots and paths to the 192 individual textures. Use Furniture.tsj for Tiled. Its rectangles preserve the original placement footprints. When the overhead silhouette is smaller, placementBounds stores the old rectangle and bounds describes the current artwork. In Looper the Collision group controls walkability and visibility separately, so a parcel on a conveyor does not add a second obstacle.
