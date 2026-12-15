# Relay character animation

The folder contains 45 clips for nine characters. Each pose has a transparent sRGB albedo, a linear 16-bit grayscale height map and a linear RGB tangent-space normal map (+Y up). Use the albedo alpha for all three. No scene lighting, glow or ground shadows were added. The original sprites retain some illustrated shading. Height is estimated from the original maps and the animated poses.

Open `Viewer.html` in a browser to preview the sheets. It runs locally. The numbered 512 × 512 PNGs are in `Frames/<character>/<clip>/`. Each sequence starts at 00. For example, the first runner walk pose is `Frames/Runner/Walk/Walk_00_Albedo.png`. The two companion filenames end in `_Height.png` and `_Normal.png`.

## Sheet layout

Each character has three 2048 × 1792 PNGs with the same layout. Use the zero-based frame number within a clip plus the start index below. Read across eight columns from the top left. The character pivot stays at the center of each 256 × 256 cell. The transparent margins accommodate reaching hands and the extended stride.

| Humans and hound | Drone | Start | Frames | Frames per second | Loop |
| --- | --- | ---: | ---: | ---: | --- |
| Idle | Hover | 0 | 12 | 6 (drone 12) | Yes |
| Walk | Cruise | 12 | 12 | 12 | Yes |
| Run | Boost | 24 | 12 | 18 | Yes |
| Interact | LandAndLift | 36 | 12 | 12 | No |
| Hit | Hit | 48 | 8 | 16 | No |

The first three clips loop without a duplicated endpoint. The last two return to rest. Interact is a reach for the humans and a head dip for the hound. The landing clip lowers the drone in height and lifts it again. The movement clips run in place. The game controls translation and facing.

## Looper coordinates

The runner faces east at zero rotation and all other characters face north. Apply the same transform to all three maps. Rotate the sampled normal's XY components with the sprite when lighting in world space. If the renderer expects negative Y, invert the green channel.

Use the sizeMultiplier in sequences.json on both dimensions of the static sprite's draw size to preserve character scale. A 120 × 120 runner becomes approximately 173 × 173, with its center unchanged. Keep the original collision footprint.

For sheet frame i, x = (i mod 8) × 256 and y = floor(i / 8) × 256. Sample the 256 × 256 region at (x, y). Use clamped sampling at cell edges. The sheets were rendered at game resolution from the same poses as the individual frames.

The pack contains art and playback metadata. It does not change Looper's renderer, character controllers, level or startup files.
