# Last Mile • Street motion

[Play the loops](Street-Viewer.html) · [Last Mile](../../../levels/RelayLastMile.md) · [Street sequences](Street/sequences.json) · [Vehicle sequences](Vehicles/sequences.json)

All frames have a centered pivot, top-left origin and row-major order. The color maps use straight-alpha sRGB. Height is linear R16 with white high and normals are tangent RGB8 with positive Y up. Use the same frame index for all three channels. The .tsj files provide matching Tiled timing. Looper reads the two sequences.json files.

| Art | Clip | Frames | Frames per second |
| --- | --- | ---: | ---: |
| PortInterceptor + PatrolLightbar | Patrol | 12 | 12 |
| MaintenanceVan + ServiceBeacon | Service | 12 | 12 |
| VentFan | Spin | 24 | 24 |
| AmberBeacon | Sweep | 24 | 12 |
| RedAlarm | Pulse | 24 | 12 |
| RainMarket, RainPlaza, RainYard | Rain | 24 | 12 |

## Placement

The vehicle sheets use 512 × 1024 cells. The street sheets use 256 × 256 cells. The emitter sheets repeat the one-second cycle on their second half to share the street grid. The clips play the first 12 cells.

Both vehicles have the changing roof reflections baked into their color frames. Their solid panels keep the original height and normals. For dynamic lighting, place the matching emitter from Street above the vehicle, at the same rotation, speed and start time. The emitter is a cropped mask of the lenses and has no collision or light occlusion. Use white emission at strength 5.5 for the patrol car or 3.7 for the van. At the vehicle's source scale the centers are (256, 526) and (256, 316), measured from the top left. Scale the square with the vehicle. Last Mile stores the emitters in Wayfinding.

Use square footprints for the rain so the wavefronts stay circular. RainMarket catches pink lanterns, RainPlaza catches cool blue light and RainYard catches amber work lights. These are authored colors. Surface normals follow the waves and respond to local light. The static Clutter tile 27 shows still water. Barricade lights in each pair face opposite ways and share a speed.
