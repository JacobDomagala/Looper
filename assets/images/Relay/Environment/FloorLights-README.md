# Relay • Recessed lighting and floor paint

[Browse the materials](FloorLights-Viewer.html) or [see Cold Storage](../../../levels/RelayColdStorage.png).

Each inlay lies flat on the surface visible to the overhead camera. Narrow lighting strips occupy IDs 0–7. Floor stencils occupy IDs 8–15. Use the 8 × 2 static atlas with square cells. [Floor light metadata](floor-lights.json) lists the visible bounds and loose files.

The [animation sheet](../Animation/floor-signals.json) uses 12 columns and eight rows. Use a 5 to 1 rectangle for each animated 320 × 64 cell. The clips play at 6 fps and loop in two seconds. By default the light sequence travels to the right. Rotate counterclockwise by 90 degrees to follow a northbound belt.

The material set includes sRGB color with straight alpha, 16-bit grayscale height and RGB tangent normals with positive Y up. The shallow paint and countersunk hardware use different relief profiles. The indicator lenses light up beneath fixed glass.
