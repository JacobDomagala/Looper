# Last Mile

Open `RelayLastMile.dgl` in Looper with `RelayLastMile.editor.dgl` beside it. North is up. This is the outdoor approach to [Cold Storage](RelayColdStorage.md).

![Fountain plaza, night market, repair sheds and freight yards](RelayLastMile.png)

Start by the bikes in the southwest corner, just below the fountain plaza. Find **bay 03**, the green-lit shutter at the far northeast dock. Head east past the amber-lit loading bays. The two refrigerated docks have ivory roofs with blue snowflakes. The right-hand shutter has green edge lights.

- **Market.** Pass the fountain, cross the bike court and weave between the covered stalls. The market van sits beside the food stalls. Head east at the upper crossing past the yellow taxi. Use the staggered barriers to reach the customs lane, then round the north end of the container yard through the gap below the dividing wall.
- **Freight yard.** Leave the plaza through the east gate. Turn north past the patrol car to the crossing by the garage, enter the pallet yard and take the central opening into the container stacks. Cut north between the two short walls.
- **Cross street.** Follow the road east, using the parked sedan and the service entrances along the repair sheds as cover. At the drone pad turn north through the easternmost gate, then follow the arrows up the outside loading lane.

The three approaches meet at several gates. The shutter marks the end of the map. Open `RelayColdStorage.dgl` manually for the interior.

## Vehicles

The orange parcel van serves the fox-logo loading bays. The insulated truck and pharmacy van line opposite sides of the divider near cold storage. The container truck faces the customs lane, with a clear apron ahead of the cab. The low sports cars mark the repair bays directly south of the cross street.

All 16 vehicles are parked cover. Browse the [vehicle materials](../images/Relay/Environment/Vehicles-Viewer.html). The groups Motor court, Street parking, Repair bays, Deliveries and Freight vehicles contain vehicle artwork. If moving one, update the corresponding Collision rows and the corresponding lights in Wayfinding. The police car and service van each have a separate animated emitter. Keep **Patrol lightbar** and **Service beacon** aligned with their roofs.

## Street and roof lighting

Pink lanterns lead into the market. Blue markers pick out gaps in the freight walls. Five narrow light strips sit on the shop and freight roofs. The **Roof lights**, **Street lighting** and **Dock lights** groups contain these fixtures. [Browse the lights](../images/Relay/Environment/Neon-Viewer.html).

The patrol car flashes blue and red by the crossing. An amber beacon turns over the maintenance van. The barricade lamps sweep in pairs, the power yard alarms pulse and five exhaust fans spin on the freight roofs. [Preview the street animations](../images/Relay/Animation/Street-Viewer.html).

## Street clutter and decals

Rain forms circular ripples in nine shallow puddles. Market lanterns, blue plaza lights and amber work lamps give each area a different reflection. Traffic arrows and stop lines mark vehicle lanes. The bike court has flyers and a courier bag. Look for an overturned service drone beside the southern landing pad.

The **Market clutter**, **Service gear**, **Painted markings** and **Street wear** groups hold the [street props and decals](../images/Relay/Environment/Clutter-Viewer.html). These details leave movement and sightlines unchanged.

## Editor notes

The level spans 7808 × 5504 world units on a 61 × 43 layout grid with 244 × 172 navigation cells. There are 21 enemies. Collision uses aligned rectangles in the **Collision** group beneath the paving. Move the relevant blockers when moving solid scenery. Only the vehicle accents in Wayfinding use the engine's white texture. The offline preview approximates shadows and light spill.

The map uses the original Relay sprites, District, DistrictHD, Vehicles, Neon, Clutter and the Indoor atlases. The plaza fountain plays the Flow clip from [district-fountain.json](../images/Relay/Animation/district-fountain.json) at 18 fps. Browse the [district materials](../images/Relay/Environment/District-Viewer.html) offline. It leaves weapon behavior, damage and completion logic to Looper.
