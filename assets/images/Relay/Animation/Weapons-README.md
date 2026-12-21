# Relay weapons

[Preview the two pickups and all fourteen armed variants](Weapons-Viewer.html) offline. Use the controls to switch clips, weapons and material maps. The preview repeats one-shot clips for review.

## Floor pickups

Choose [Pickups/sequences.json](Pickups/sequences.json) in the animation inspector, select Kestrel or Mastiff and play Spin. Keep the sprite square with its center on the pickup location. For a character drawn at 120 world units, try 58 × 58 for the pistol and 152 × 152 for the rifle. The loose pickup rests on its side. A rotation about the floor normal and a small rocking motion change which edges the overhead camera sees. No shadow or floor is baked into the texture.

Each atlas has 8 × 8 cells of 256 × 256 pixels. Spin lasts 64 frames at 24 fps with no duplicate endpoint. For a still object, use the matching image in the parent Albedo directory.

## Armed humans

Choose [Armed/sequences.json](Armed/sequences.json) and select the actor and weapon together, for example RunnerKestrel or MedicMastiff. Keep the original character size, pivot and collision proxy. The animation scale compensates for transparent space around outstretched arms. Runner faces east at zero rotation. Medic, Mechanic, Hacker, Chef, Commuter and Courier face north. Each holds the weapon upright, so the top edge is visible from above.

The 8 × 10 character atlases use 384 × 384 cells. Frames 0–55 retain the original layout and playback rates. Idle, Walk and Run loop. Interact lowers the held item briefly. Hit plays a flinch. Both one-shots return to ready. The original unarmed sheets remain available.

### Shooting and reloading

Both clips play once and finish in the ready pose. Call Shoot once per shot. It starts with a bright muzzle flash on the first frame, then a smaller flare, sparks and recoil recovery. The rifle moves into the shoulder and the pistol kicks at the wrists. Reload moves the support hand to the belt, seats a fresh magazine and returns to a two-handed hold. The overhead camera and body pivot stay fixed.

| Clip | Zero-based frames | Kestrel | Mastiff |
| --- | --- | --- | --- |
| Shoot | 56–61 | 24 fps, 0.25 s | 24 fps, 0.25 s |
| Reload | 62–79 | 15 fps, 1.20 s | 12 fps, 1.50 s |

The flash, ejected casing and magazines are part of the sprite. A world-space light would need a separate game effect. The viewer adds a pause between shots for review. In both-weapons mode, pause to compare corresponding reload frames at the two different playback rates.

Both libraries use row-major cells with a centered pivot, sRGB straight-alpha color, linear unsigned 16-bit grayscale height and tangent-space RGB normals with positive Y up. Use color alpha as coverage. Heights are estimated from modeled forms and illustrated surface detail. The 512 × 512 source frames live under each library's Frames directory.

## Example animation entries

Use one of these values for the object's sprite_animation field. The character and pickup libraries are separate so they appear in the editor without modifying the original animation sheet.

```json
{"enabled":true,"sheet":"Relay/Animation/Pickups/sequences.json","character":"Kestrel","clip":"Spin","playing":true,"speed":1.0}
```

```json
{"enabled":true,"sheet":"Relay/Animation/Armed/sequences.json","character":"RunnerMastiff","clip":"Shoot","playing":true,"speed":1.0}
```

The assets do not change level placements or implement pickup, combat or inventory logic.
