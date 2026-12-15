# Relay Market

Open `assets/levels/RelayMarket.dgl` in the Looper editor. Keep the matching `.editor.dgl` file beside it for groups. The player starts between the kiosk and the central crossing. The preview below shows base colors only. Eight editable strips in the Light strips group use Looper's built-in white texture and the level's lighting settings.

![Market layout without engine lighting](RelayMarket.png)

## Texture sets

The 59 entries in [manifest.json](../images/Relay/manifest.json) use paths relative to `assets/images/Relay/`. Each set has three maps at the same resolution.

| Map | Format | Interpretation |
| --- | --- | --- |
| Albedo | RGBA8 | sRGB color, straight alpha. No scene lights or cast shadows added. Some illustrated surface shading remains. |
| Height | R16 | Linear, higher values indicate raised details. Heights are relative to each asset, estimated from silhouettes, surface detail and modeled shapes. Use the albedo alpha for coverage. |
| Normal | RGB8 | Linear tangent-space normals derived from height, with +Y up. Decode each channel to the range −1 to 1 and normalize. |

The sample level uses albedo and engine lighting. The current default shader does not sample the height or normal maps.

## Placement

Each ground, road or walk tile spans 384 × 384 world units on a 512 × 512 texture. The central crossing is at (8256, 8256). North increases Y. Match the letters N, E, S and W in adjacent tile names. RoadNE opens north and east. RoadEWCrosswalk carries traffic east and west, with pedestrians crossing north and south. Put the perpendicular path on the same center, behind the road.

| Layer | Contents |
| --- | --- |
| 9 | Ground |
| 7 | Footpaths |
| 6 | Streets |
| 5 | Furniture and utilities |
| 4 | Four buildings and the kiosk, all solid |
| 3 | Trees, vehicles, drone, hound and cargo |
| 2 | Residents and engine light strips |
| 1 | Runner |

The runner faces right at zero rotation and north at π/2. NPCs face north at zero rotation. Characters are single poses. The courier is available as an additional NPC in the asset folder.
