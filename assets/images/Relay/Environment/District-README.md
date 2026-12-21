# Relay outdoor district

[Browse the material library](District-Viewer.html) or open the [Last Mile map](../../../levels/RelayLastMile.png). The viewer runs offline. Select a channel to compare the artwork, height and normals, or open a card for a larger view. The fountain plays automatically.

## Legacy grid

District keeps all 128 existing tile IDs, the 8 × 16 grid, 256 px cells and original connection masks. The 384 PNGs in Tiles match the new atlas regions. Use the existing district.json, District.tsj and TMJ maps. The static fountain uses the first frame of Flow. See [the demo](District-Preview.jpg).

## Higher resolution

DistrictHD has eight columns and nine rows of 512 px cells. See district-hd.json for pixel bounds and the corresponding District IDs. Use DistrictHD.tsj to import the atlas in Tiled. Last Mile uses this page for props and connected structures, with the original District grid for terrain and road markings.

| Frames | Artwork |
| --- | --- |
| 0–31 | Yard and street props in District order |
| 32–35 | Fox, blue, refrigerated and port containers |
| 36–39 | Fish and wave awnings, beacon barrier and park bench |
| 40–55 | Concrete wall connections in mask order |
| 56–71 | Steam pipe connections in mask order |

The albedo uses straight alpha and sRGB color. Height is linear 16-bit grayscale derived from shaped relief and texture details. Normals are linear, tangent space, positive Y up. Use the albedo mask for coverage. Looper loads normal maps alongside albedo. Height maps are available for material workflows.

## Fountain

The [animation sheet](../Animation/district-fountain.json) contains the DistrictFountain character and Flow clip. Use 6 × 6 frames in row-major order, 512 px per frame, 18 frames per second, looping every two seconds. Each channel uses the same frame and a centered pivot. The basin remains stationary while the jet trajectory, droplet positions, impact foam and surface waves change. For Tiled, open [DistrictFountain.tsj](../Animation/DistrictFountain.tsj) and place tile 0.
