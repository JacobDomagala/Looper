# Cold Storage

Open `RelayColdStorage.dgl` in Looper with `RelayColdStorage.editor.dgl` beside it. This is the interior beyond bay 03 in [Last Mile](RelayLastMile.md).

![Receiving annex, sorting hall, records office, clean room and extraction stair](RelayColdStorage.png)

Start at the red freight shutter on the south wall. The destination is the green-lit staircase in the northeast corner. Paired green lights mark open doors. Look for the violet security console between the data cage and the chillers.

- **Staff entrance.** Turn west into the locker room. Cross check-in and the canteen, pass through the wash bay and dispatch, then cut east through the server racks. The chillers lead to the red-carpeted gallery and the stairwell.
- **Sorting floor.** Round the red entry screen. Head north between the intake belts, cross into the main sorting hall, and take the left aisle past the amber-lit conveyor to the data cage. Approach the gallery from the west.
- **Cold chain.** Turn east into drum staging, then north through returns and the white divider in cold storage. Go east past the heat exchangers and through the clean room to reach the stairs from below.
- **Backup power.** Cross drum staging into the generator room, use its eastern door to enter records, and continue through the clean room. The desks and service partitions break up long sightlines.

The wings have cross doors so you can switch routes. The stairs are a visual destination with no scripted exit trigger.

## Furniture and equipment

The three conveyors carry freight from receiving toward the data cage. The west wing has staff lockers, a check-in desk, a canteen and a wash bay. Follow the cold chain east from the vaccine chests to the analyzer, sample benches and medical carts. The records office overlooks the backup power room.

The [furniture viewer](../images/Relay/Environment/Furniture-Viewer.html) shows all 64 frames and their material maps. Each placement belongs to its room group. The cases on the belts share the belt collision footprint.

## Equipment lights

Amber strips run north along the conveyor edges. Green lights in the stair rails mark the destination. Smaller pairs of green lights identify open doorways. The editor groups **Equipment lights** and **Wayfinding** contain these nonblocking fixtures.

## Editor notes

The level spans 6528 × 4992 world units on a 51 × 39 layout grid. Looper subdivides it into 204 × 156 navigation cells. There are 22 enemies. Each wall module spans 384 world units. The **Collision** group defines solid cells underneath the floor, separately from the visible walls and door frames. Update the blockers if you move partitions or furniture. Glass blocks movement and AI sightlines under Looper's shared grid rules. Doors are fixed in the displayed state.

The map references FloorLights, FloorSignals, Furniture and the Indoor atlas pages alongside District and the original Relay art. It needs no loose tile exports. The offline preview approximates shadows and light spill.
