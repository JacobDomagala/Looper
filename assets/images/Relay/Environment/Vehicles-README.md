# Relay vehicles

[Open the offline vehicle viewer](Vehicles-Viewer.html) to search by name, compare albedo, height and normals, or open a standalone PNG. [Last Mile](../../../levels/RelayLastMile.png) shows all sixteen in use. The viewer reads the three atlases and links to the individual files in Tiles.

## Import

Use Vehicles_Albedo.png, Vehicles_Height.png and Vehicles_Normal.png together. The 2048 × 4096 atlases use a 4 × 4 grid of 512 × 1024 cells, numbered left to right from the top left. Vehicles face north and rotate about the center. Keep the 1:2 cell aspect ratio. Scale by the alpha bounds from vehicles.json to preserve the proportions of the cab and body.

| Frames | Class | Models |
| --- | --- | --- |
| 0–3 | Street cars | Ivory hatchback, red coupe, courier wagon, city taxi |
| 4–7 | Specialist cars | Executive sedan, port interceptor, violet racer, trail utility |
| 8–11 | Delivery vans | Fox parcel, cold chain, produce market, street maintenance |
| 12–15 | Freight trucks | Refrigerated box, loaded flatbed, container carrier, fuel tanker |

The albedo stores sRGB color and straight alpha. Height is linear 16-bit grayscale derived from shaped panels, cargo, edge bevels and surface details. Normal maps are linear tangent-space RGB with positive Y up. Use albedo alpha for coverage.

Vehicles.tsj is an object tileset for Tiled with approximate body rectangles. Looper uses separate collision rows in Last Mile. The cars and market van occupy two by four layout cells, the other vans two by five and the trucks two by seven. The placement code scales the art uniformly inside these footprints.
