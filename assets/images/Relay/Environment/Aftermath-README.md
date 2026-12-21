# Relay · Aftermath

[Preview poses and decals](Aftermath-Viewer.html) · [Placement catalog](aftermath.json) · [Poses](../Animation/Aftermath/sequences.json) · [Blood effects](../Animation/Blood/sequences.json)

The overhead poses are the final resting states. Weapons and blood are separate, so the same pose works with either weapon or no weapon. The two robot wrecks have no blood. These are art assets and placement data. They do not change health, damage, death handling or either mission.

## Death and destruction

[Play the transitions](../Animation/Collapse/Viewer.html) · [Animation library](../Animation/Collapse/sequences.json)

Each actor key in `actorStates` now has a `transition` entry. Choose the active key before changing equipment. Use its `sprite_animation` on a separate nonblocking sprite at the actor's current position and base draw size. Pause locomotion on the defeated actor. Keep the existing collision proxy out of the resting scene. The engine applies the clip's size multiplier.

All 23 clips are north-facing one-shots. The first frame uses the idle or hover pose. Apply `adjustRotationRadians` to the live sprite rotation once to preserve facing. Only the Runner variants need a correction, because their source sheets face east. Keep this corrected rotation on the final sprite.

The 6 × 4 sheets contain 24 frames at 24 fps with 512 × 512 cells. Frame 23 is identical to the existing resting sprite on all three maps. Hold it or swap to the corresponding one-frame pose. The catalog also records the impact frame and, for armed variants, the frame where the hands release the weapon. The separate pickup can use the provided placement cues. UV coordinates are relative to the transition cell, measured from the top left. The optional release rotation is clockwise in image coordinates starting with the muzzle pointed up. Decals and pickups stay independent of the body.

The extra cues are for game integration. The Looper sprite player handles the clips themselves. Missions, damage processing and automatic spawning are unchanged.

## Placing a body

1. Look up the current character key in `actorStates` in the catalog. This covers the nine base models and fourteen armed humans.
2. Use the specified tile from the 4 × 4 Aftermath atlas, or the tile's `sprite_animation` config for the one-frame pose. The latter uses the actor's original draw size and applies the size multiplier automatically. For a static atlas placement, multiply the actor's base draw size by the tile's `sizeMultiplier` once. The head end points north in the artwork. Use a square draw area and a centered pivot.
3. Put the resting sprite on layer 5 with collision and light occlusion off. Place blood on layer 6. Keep these objects independent of the living actor so the actor's walking animation cannot override the resting pose.
4. To align a blood decal with the torso, use the normalized `contact` coordinates in the two tiles. Transform the body's contact point to world space, then subtract the decal's transformed offset from its own center. For Looper's Y-up world the local offset before rotation is `((u - 0.5) * width, (0.5 - v) * height)`. Vary the angle and footprint of the spray independently of the pool.

## Playback

| Tile IDs | Content | Timing |
| --- | --- | --- |
| 0–6 | Runner, Hacker, Courier, Mechanic, Chef, Commuter, Medic | Fixed poses |
| 7–8 | Robot Hound and Delivery Drone wrecks | Fixed poses |
| 9–11 | Fan, burst, diagonal spray | 16 frames at 48 fps |
| 12 | Droplet trail | 16 frames at 16 fps |
| 13–15 | Pool, drag mark, connected runoff | 16 frames at 8, 12 and 6 fps |

Blood clips run once and hold their final frame. The static atlas contains the fully settled versions. The small droplets accumulate in travel order. Pool fronts spread through the connected footprint. The preview combines these layers and adds contact shadows for readability.

## Files and materials

The Aftermath atlas uses 512 × 512 cells in row-major order. The loose tile triplets are in Tiles. The nine resting models also appear in the main Relay manifest. Tiled can import Aftermath.tsj. Blood animation sheets use 256 × 256 cells on a 4 × 4 grid. The albedo is straight-alpha sRGB. Use its alpha for linear R16 height and RGB8 tangent normals, with positive Y up. The height is estimated from the silhouettes, gear, surface detail and fluid thickness. Decal heights are intentionally shallow. The base color maps contain no preview floor or external shadow.
