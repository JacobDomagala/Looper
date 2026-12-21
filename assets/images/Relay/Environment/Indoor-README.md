# Relay indoor kit

Open [Indoor-Viewer.html](Indoor-Viewer.html) offline to filter the 160 sprites by name, group or map channel. Select a sprite to inspect it at 512 × 512 and open individual maps. [Indoor-Preview.png](Indoor-Preview.png) shows [Indoor-Demo.tmj](Indoor-Demo.tmj) at quarter resolution with contact shadows for readability. Open the map in Tiled. Keep the three TSJ files beside the atlases.

## Inventory

| IDs | Group | Contents |
| --- | --- | --- |
| 0–7 | Floor | Steel, screed, porcelain, studded rubber, oak, black marble, brocade carpet, office carpet |
| 8–15 | Inset | Fan, mesh, conduit, louver, steel and concrete stairs, lift platform, hatch |
| 16–31 | Armor | Worn steel with service panels |
| 32–47 | Clinic | Enamel, red stripes and medical junction plates |
| 48–63 | Concrete | Braced concrete |
| 64–79 | Walnut | Wood and brass |
| 80–95 | Bulkhead | Red steel |
| 96–111 | Glass | Wired glass with metal framing, partial alpha |
| 112–127 | CableTray | Walkable channel with cables and pipes |
| 128–151 | Door | Freight, lift, security and shutter doors, each in three states and two orientations |
| 152–159 | Threshold | Hazard, brass, rail and sill in two orientations |

## Placement and collision

Use a square world cell. Each sprite has a centered pivot, with +X right and +Y down for placement. Floor and floor inset layers in the demo have a half-cell offset (256 px on both axes) so each material change falls under a wall centerline. Draw floor, insets, cable trays, thresholds, walls, doors and actors in sequence. The demo has no actors.

For each wall or tray, add the connected directions to the first ID in its group. North contributes 1, east 2, south 4 and west 8. Use reciprocal bits in adjacent cells. Mask 0 is a standalone post, 5 a north–south straight, 10 an east–west straight and 15 a cross. Connector edges match within each family. Different materials meet with visible changes in finish. All walls are 144 px wide and junction caps are 156 px wide. The cable tray is 104 px wide.

Door names give the wall axis. An EW door connects to the west and east, and actors cross it north–south. A closed door has no passage. Half and open have 192 and 384 px clearance respectively. Swap the sprite and collision rectangles together. Each state includes the jambs. Door tracks are walkable. Check actor diameter against the clear opening. These are state sprites. The game controls timing, locking and traversal.

Collision uses local rectangles in cell pixels from the top left. The manifest and tilesets include the same blockers. Glass blocks movement. Visibility, penetration, destructibility and stair or lift destinations are game decisions. The static insets have no automatic level transitions.

## Texture conventions

- Use Albedo as straight-alpha sRGB RGBA8. Read coverage for all three maps from this channel.
- Use Height as linear unsigned R16, white high. Nominal floor is 0.414 and walls are around 0.86. Values model relative relief. They do not measure physical elevation. Surface detail is estimated from image contrast on top of modeled shapes and bevels.
- Use Normal as linear RGB8 tangent space, +Y up, decoded with 2 × RGB − 1. Invert green for a +Y-down normal convention. Rotate the tangent XY vector when rotating a tile in world space. NS and EW variants are pre-oriented.
- Each map has three unpadded atlas pages, 4096 × 4096, 4096 × 4096 and 4096 × 2048. Read page and rect [left, top, width, height] in indoor.json. Atlas IDs are zero-based. In the demo, Tiled GID equals ID plus one, and zero is empty.
- Clamp atlas samples to the interior half texel. Build extruded borders or use texture arrays before mipmapping. The individual floors wrap in both axes. Opposite boundary texels match in every channel. Repetition can still be visible on large expanses, especially marble.
