#!/usr/bin/env python3
"""Generate the large Relay District benchmark level for Looper.

Produces:
  - assets/levels/RelayDistrictBenchmark.dgl
  - assets/levels/RelayDistrictBenchmark.editor.dgl

The generated 32768x32768 city spans 7x9 blocks (128x128 tiles at 256 world units)
and exercises 100% of Relay and Environment assets:
  - All 128 tiles in assets/images/Relay/Environment/District_Albedo.png (8x16 atlas)
  - All 59 classic textures in assets/images/Relay/Albedo/
  - All 9 animated character sheets in assets/images/Relay/Animation/sequences.json
  - Dense patrolling Courier enemies on avenues and Radiance Cascades emissive lights
"""

from __future__ import annotations

import json
import math
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = REPO_ROOT / "assets"
IMAGES_DIR = ASSETS_DIR / "images"
LEVELS_DIR = ASSETS_DIR / "levels"

DISTRICT_ATLAS = "Relay/Environment/District_Albedo.png"
DISTRICT_COLS = 8
DISTRICT_ROWS = 16
ANIM_SHEET = "Relay/Animation/sequences.json"

WORLD_SIZE = 32768
CELL_SIZE = 256
GRID_W = WORLD_SIZE // CELL_SIZE  # 128
GRID_H = WORLD_SIZE // CELL_SIZE  # 128

# 7x9 city blocks of 17x13 cells (119x117) centered inside the 128x128 tile grid
BLOCKS_X = 7
BLOCKS_Y = 9
BLOCK_W = 17
BLOCK_H = 13
ORIGIN_GX = 4
ORIGIN_GY = 5

# Central Relay Quarter sits in Block (3, 4) as a seamless 12x9 District-cell cutout
# tiled exactly by 8x6 classic Relay tiles (12*256 == 8*384 == 3072, 9*256 == 6*384 == 2304).
CENTER_BX = 3
CENTER_BY = 4
RELAY_CUTOUT_X0 = ORIGIN_GX + CENTER_BX * BLOCK_W + 2  # 57
RELAY_CUTOUT_Y0 = ORIGIN_GY + CENTER_BY * BLOCK_H + 2  # 59
RELAY_CUTOUT_W = 12  # 12 District cells == 8 Relay 384-unit tiles
RELAY_CUTOUT_H = 9   # 9 District cells  == 6 Relay 384-unit tiles
RELAY_STEP = 384.0

EDITOR_GROUPS = [
    "Create New",
    "Default",
    "Ground",
    "Road paint",
    "Footpaths",
    "Services",
    "Streets",
    "Walls",
    "Buildings",
    "Yard props",
    "Street furniture",
    "Courier service",
    "Canopy",
    "Residents",
    "Light strips",
    "Enemies",
]


class LCG:
    """Deterministic PRNG matching make-district.cjs."""

    def __init__(self, seed: int) -> None:
        self.s = seed & 0xFFFFFFFF

    def rand(self, m: int) -> int:
        self.s = (self.s * 1664525 + 1013904223) & 0xFFFFFFFF
        return int((self.s / 4294967296.0) * m)


def grid_to_world(gx: float, gy: float) -> tuple[float, float]:
    """Convert top-left Tiled-style cell coordinates (gx, gy) to Looper world coords (+Y north)."""
    wx = (gx + 0.5) * CELL_SIZE
    wy = (GRID_H - 1.0 - gy + 0.5) * CELL_SIZE
    return (round(wx, 2), round(wy, 2))


def in_relay_cutout(gx: int, gy: int) -> bool:
    return (
        RELAY_CUTOUT_X0 <= gx < RELAY_CUTOUT_X0 + RELAY_CUTOUT_W
        and RELAY_CUTOUT_Y0 <= gy < RELAY_CUTOUT_Y0 + RELAY_CUTOUT_H
    )


def make_lighting(
    opacity: float = 0.0,
    emission_color: tuple[float, float, float] = (1.0, 1.0, 1.0),
    emission_strength: float = 0.0,
    receives_light: bool = True,
) -> dict[str, Any]:
    return {
        "emission_color": [emission_color[0], emission_color[1], emission_color[2]],
        "emission_strength": emission_strength,
        "opacity": opacity,
        "receives_light": receives_light,
    }


def make_object(
    name: str,
    pos: tuple[float, float],
    size: tuple[float, float],
    texture: str,
    render_layer: int,
    editor_group: str,
    *,
    has_collision: bool = False,
    rotation: float = 0.0,
    lighting: dict[str, Any] | None = None,
    atlas_frame: int | None = None,
    sprite_animation: dict[str, Any] | None = None,
) -> dict[str, Any]:
    obj: dict[str, Any] = {
        "editor_group": editor_group,
        "has collision": has_collision,
        "lighting": lighting if lighting is not None else make_lighting(),
        "name": name,
        "position": [pos[0], pos[1]],
        "render_layer": render_layer,
        "rotation": rotation,
        "size": [size[0], size[1]],
        "texture": texture,
    }
    if atlas_frame is not None:
        obj["atlas_frame"] = {
            "columns": DISTRICT_COLS,
            "rows": DISTRICT_ROWS,
            "frame": atlas_frame,
        }
    if sprite_animation is not None:
        obj["sprite_animation"] = sprite_animation
    return obj


def make_anim(character: str, clip: str, speed: float = 1.0) -> dict[str, Any]:
    return {
        "character": character,
        "clip": clip,
        "enabled": True,
        "playing": True,
        "sheet": ANIM_SHEET,
        "speed": speed,
    }


def build_district_benchmark() -> tuple[dict[str, Any], dict[str, Any]]:
    district_meta = json.loads(
        (IMAGES_DIR / "Relay" / "Environment" / "district.json").read_text(encoding="utf-8")
    )
    tiles_by_id = {t["id"]: t for t in district_meta["tiles"]}

    rng = LCG(424242)

    ground: list[list[int]] = [[32 for _ in range(GRID_W)] for _ in range(GRID_H)]
    paint: list[list[int | None]] = [[None for _ in range(GRID_W)] for _ in range(GRID_H)]
    pipes_mask: list[list[int]] = [[0 for _ in range(GRID_W)] for _ in range(GRID_H)]
    walls_mask: list[list[int]] = [[0 for _ in range(GRID_W)] for _ in range(GRID_H)]

    def is_road_cell(gx: int, gy: int) -> bool:
        lx = gx - ORIGIN_GX
        ly = gy - ORIGIN_GY
        if lx < 0 or ly < 0 or lx >= BLOCKS_X * BLOCK_W or ly >= BLOCKS_Y * BLOCK_H:
            return True
        a = lx % BLOCK_W
        b = ly % BLOCK_H
        return a >= 14 or a < 2 or b >= 11 or b < 2

    def dual_mask(gx: int, gy: int, pred) -> int:
        return (
            int(pred(gx, gy))
            + 2 * int(pred(gx + 1, gy))
            + 4 * int(pred(gx + 1, gy + 1))
            + 8 * int(pred(gx, gy + 1))
        )

    # 1) Base road/curb/concrete grid + road paint across the entire 128x128 city
    for gy in range(GRID_H):
        for gx in range(GRID_W):
            v = dual_mask(gx, gy, lambda x, y: not is_road_cell(x, y))
            if v == 0:
                ground[gy][gx] = 32 + rng.rand(4)  # Asphalt_0..3
            elif v == 15:
                ground[gy][gx] = 36 + rng.rand(4)  # Concrete_0..3
            else:
                ground[gy][gx] = 48 + v  # Curb_1..E

            lx = gx - ORIGIN_GX
            ly = gy - ORIGIN_GY
            if 0 <= lx < BLOCKS_X * BLOCK_W and 0 <= ly < BLOCKS_Y * BLOCK_H:
                a = lx % BLOCK_W
                b = ly % BLOCK_H
                if 2 <= a <= 12:
                    if b == 12:
                        paint[gy][gx] = 117 if (a % 2 == 0) else 115  # DoubleEW / DashEW
                    elif b == 11 and a == 12:
                        paint[gy][gx] = 113  # StripeEW
                    if a in (3, 11) and b in (0, 11, 12):
                        paint[gy][gx] = 118  # ZebraNS
                    if b == 11 and a == 6:
                        paint[gy][gx] = 123  # ArrowW
                    if b == 0 and a == 8:
                        paint[gy][gx] = 121  # ArrowE
                    if b == 1 and a in (4, 10):
                        paint[gy][gx] = 127  # StopLine
                if 2 <= b <= 9:
                    if a == 16:
                        paint[gy][gx] = 116 if (b % 2 == 0) else 114  # DoubleNS / DashNS
                    elif a == 15 and b == 9:
                        paint[gy][gx] = 112  # StripeNS
                    if b in (3, 8) and a in (0, 15, 16):
                        paint[gy][gx] = 119  # ZebraEW
                    if b == 6 and a == 15:
                        paint[gy][gx] = 122  # ArrowS
                    if b == 5 and a == 0:
                        paint[gy][gx] = 120  # ArrowN

    # Perimeter ring boulevard markings
    for gx in range(2, GRID_W - 2):
        if gx % 3 == 0:
            paint[2][gx] = 115  # DashEW
            paint[GRID_H - 3][gx] = 113  # StripeEW
    for gy in range(2, GRID_H - 2):
        if gy % 3 == 0:
            paint[gy][2] = 114  # DashNS
            paint[gy][GRID_W - 3] = 112  # StripeNS

    objects: list[dict[str, Any]] = []
    enemies: list[dict[str, Any]] = []
    counts: dict[str, int] = {}

    def next_name(prefix: str) -> str:
        counts[prefix] = counts.get(prefix, 0) + 1
        return f"{prefix} {counts[prefix]}"

    def add_district_prop(
        gx: float,
        gy: float,
        tile_id: int,
        scale: float = 1.0,
        *,
        canopy: bool = False,
        rotation: float = 0.0,
    ) -> None:
        meta = tiles_by_id[tile_id]
        name = meta["name"]
        group = meta["group"]
        blocking = bool(meta.get("blocking", False))
        px = round((gx + 0.5) * CELL_SIZE, 2)
        py = round((GRID_H - 1.0 - gy + 0.5) * CELL_SIZE, 2)
        sz = round(scale * CELL_SIZE, 2)

        if canopy:
            layer = 3
            editor_group = "Canopy"
            opacity = 0.55
            collision = tile_id in (16, 17, 18, 19)
        elif tile_id in (11, 15):  # Manhole, Grate
            layer = 7
            editor_group = "Services"
            opacity = 0.0
            collision = False
        elif group == "Yard":
            layer = 5
            editor_group = "Yard props"
            opacity = 0.65 if blocking else 0.0
            collision = blocking
        else:
            layer = 5
            editor_group = "Street furniture"
            opacity = 0.5 if blocking else 0.0
            collision = blocking

        objects.append(
            make_object(
                next_name(name),
                (px, py),
                (sz, sz),
                DISTRICT_ATLAS,
                layer,
                editor_group,
                has_collision=collision,
                rotation=rotation,
                lighting=make_lighting(opacity=opacity),
                atlas_frame=tile_id,
            )
        )

    def add_light_strip(
        name: str,
        pos: tuple[float, float],
        size: tuple[float, float],
        color: tuple[float, float, float],
        strength: float,
        rotation: float = 0.0,
    ) -> None:
        objects.append(
            make_object(
                name,
                pos,
                size,
                "white.png",
                2,
                "Light strips",
                has_collision=False,
                rotation=rotation,
                lighting=make_lighting(
                    opacity=0.0,
                    emission_color=color,
                    emission_strength=strength,
                    receives_light=False,
                ),
            )
        )

    def add_animated_npc(
        character: str,
        pos: tuple[float, float],
        clip: str,
        *,
        rotation: float = 0.0,
        size: float = 112.0,
        speed: float = 1.0,
        layer: int = 2,
        editor_group: str = "Residents",
    ) -> None:
        objects.append(
            make_object(
                next_name(character),
                pos,
                (size, size),
                f"Relay/Albedo/{character}_Albedo.png",
                layer,
                editor_group,
                has_collision=False,
                rotation=rotation,
                lighting=make_lighting(opacity=0.45),
                sprite_animation=make_anim(character, clip, speed),
            )
        )

    def draw_line(grid: list[list[int]], x0: int, y0: int, x1: int, y1: int) -> None:
        dx = 0 if x0 == x1 else (1 if x1 > x0 else -1)
        dy = 0 if y0 == y1 else (1 if y1 > y0 else -1)
        x, y = x0, y0
        while True:
            grid[y][x] = 1
            if x == x1 and y == y1:
                break
            x += dx
            y += dy

    LIGHT_AMBER = (1.0, 0.42, 0.08)
    LIGHT_CYAN = (0.06, 0.85, 1.0)
    LIGHT_MAGENTA = (1.0, 0.08, 0.42)
    LIGHT_EMERALD = (0.12, 1.0, 0.52)
    LIGHT_GOLD = (1.0, 0.82, 0.28)
    LIGHT_VIOLET = (0.58, 0.25, 1.0)

    # 2) Populate 62 surrounding city blocks (center block 3,4 is the classic Relay Quarter)
    for by in range(BLOCKS_Y):
        for bx in range(BLOCKS_X):
            if bx == CENTER_BX and by == CENTER_BY:
                continue

            X = ORIGIN_GX + bx * BLOCK_W + 2
            Y = ORIGIN_GY + by * BLOCK_H + 2
            zone = (bx + by * 2 + 12 + 4 * rng.rand(5)) & 3

            if zone == 0:
                # Freight & Logistics Yard
                draw_line(walls_mask, X, Y, X + 10, Y)
                draw_line(walls_mask, X, Y + 1, X, Y + 5)
                draw_line(walls_mask, X + 10, Y + 1, X + 10, Y + 3)
                draw_line(walls_mask, X + 1, Y + 7, X + 3, Y + 7)
                draw_line(walls_mask, X + 8, Y + 7, X + 10, Y + 7)

                for py_off in (1, 2):
                    for px_off in range(1, 5):
                        add_district_prop(
                            X + px_off, Y + py_off, [0, 2, 9, 3][rng.rand(4)], 1.0
                        )
                add_district_prop(X + 8.7, Y + 1.8, 7, 1.45)  # Generator
                add_district_prop(X + 7.0, Y + 1.5, 5, 1.2)   # DrumPallet
                add_district_prop(X + 9.3, Y + 5.9, 8, 1.05)  # Dumpster
                add_district_prop(X + 8.3, Y + 6.0, 28, 0.76) # TrashBags
                add_district_prop(X + 2.0, Y + 5.0, 12, 1.35) # Barrier
                add_district_prop(X + 3.2, Y + 5.0, 4, 0.72)  # OilDrum
                add_district_prop(X + 1.0, Y + 6.0, 13, 0.83) # Tires
                add_district_prop(X + 6.0, Y + 4.0, 11, 0.65) # Manhole
                add_district_prop(X + 5.0, Y + 1.0, 14, 0.67) # Toolbox
                for px_off in range(4, 8):
                    paint[Y + 7][X + px_off] = 124 if px_off in (5, 6) else 125

                if (bx + by) % 2 == 0:
                    objects.append(
                        make_object(
                            next_name("Garage"),
                            grid_to_world(X + 5.5, Y + 4.0),
                            (640.0, 640.0),
                            "Relay/Albedo/Garage_Albedo.png",
                            4,
                            "Buildings",
                            has_collision=True,
                            lighting=make_lighting(opacity=1.0),
                        )
                    )
                    objects.append(
                        make_object(
                            next_name("Motorbike"),
                            grid_to_world(X + 5.5, Y + 6.2),
                            (220.0, 220.0),
                            "Relay/Albedo/Motorbike_Albedo.png",
                            3,
                            "Courier service",
                            rotation=1.57,
                            lighting=make_lighting(opacity=0.45),
                        )
                    )
                    objects.append(
                        make_object(
                            next_name("CargoCase"),
                            grid_to_world(X + 4.2, Y + 5.8),
                            (96.0, 96.0),
                            "Relay/Albedo/CargoCase_Albedo.png",
                            3,
                            "Courier service",
                            lighting=make_lighting(opacity=0.45),
                        )
                    )

                add_animated_npc(
                    "Mechanic",
                    grid_to_world(X + 6.8, Y + 5.4),
                    "Walk" if (bx + by) % 2 == 0 else "Idle",
                    rotation=0.4 * ((bx + by) % 4),
                )
                if (bx + by) % 2 == 1:
                    add_animated_npc(
                        "DeliveryDrone",
                        grid_to_world(X + 5.0, Y + 3.5),
                        "Cruise",
                        size=132.0,
                        speed=1.1,
                        layer=3,
                        editor_group="Courier service",
                    )
                add_light_strip(
                    next_name("Yard Flood"),
                    grid_to_world(X + 5.5, Y + 7.4),
                    (190.0, 8.0),
                    LIGHT_AMBER,
                    9.5,
                )
                add_light_strip(
                    next_name("Yard Beacon"),
                    grid_to_world(X + 8.7, Y + 2.8),
                    (96.0, 7.0),
                    LIGHT_GOLD,
                    6.5,
                )

            elif zone == 1:
                # Street Market & Cafe Plaza
                for px_off in (1, 5, 9):
                    add_district_prop(X + px_off, Y + 1.0, 25, 1.8)
                    add_district_prop(X + px_off - 0.5, Y + 2.25, 26, 0.69)
                    add_district_prop(
                        X + px_off + 0.4, Y + 2.25, 9 if px_off == 5 else 26, 0.69
                    )
                for px_off in (0.2, 2.6, 7.4, 9.8):
                    add_district_prop(X + px_off, Y + 5.0, 27, 1.04)
                    add_district_prop(X + px_off - 0.15, Y + 4.75, 24, 1.52, canopy=True)
                for px_off in (0, 3, 7, 10):
                    add_district_prop(X + px_off, Y + 7.0, 21, 0.82)
                add_district_prop(X + 5.0, Y + 6.6, 23, 1.13)
                add_district_prop(X + 5.0, Y + 4.0, 11, 0.65)
                add_district_prop(X + 10.2, Y + 2.1, 29, 0.72)

                if (bx + by) % 2 == 0:
                    objects.append(
                        make_object(
                            next_name("RamenKiosk"),
                            grid_to_world(X + 5.0, Y + 3.4),
                            (420.0, 420.0),
                            "Relay/Albedo/RamenKiosk_Albedo.png",
                            4,
                            "Buildings",
                            has_collision=True,
                            lighting=make_lighting(opacity=1.0),
                        )
                    )
                else:
                    objects.append(
                        make_object(
                            next_name("Arcade"),
                            grid_to_world(X + 5.0, Y + 3.5),
                            (620.0, 620.0),
                            "Relay/Albedo/Arcade_Albedo.png",
                            4,
                            "Buildings",
                            has_collision=True,
                            lighting=make_lighting(opacity=1.0),
                        )
                    )

                add_animated_npc("Chef", grid_to_world(X + 3.6, Y + 3.4), "Idle", rotation=-0.8)
                add_animated_npc(
                    "Commuter",
                    grid_to_world(X + 6.4, Y + 5.8),
                    "Walk" if (bx % 2 == 0) else "Idle",
                    rotation=0.5,
                )
                add_animated_npc("Hacker", grid_to_world(X + 8.6, Y + 3.4), "Idle", rotation=1.1)
                add_light_strip(
                    next_name("Market Neon"),
                    grid_to_world(X + 5.0, Y + 4.3),
                    (184.0, 7.0),
                    LIGHT_CYAN if (bx + by) % 2 == 0 else LIGHT_MAGENTA,
                    12.5,
                )
                add_light_strip(
                    next_name("Stall Strip"),
                    grid_to_world(X + 1.0, Y + 2.5),
                    (130.0, 6.0),
                    LIGHT_GOLD,
                    7.0,
                )
                add_light_strip(
                    next_name("Stall Strip"),
                    grid_to_world(X + 9.0, Y + 2.5),
                    (130.0, 6.0),
                    LIGHT_MAGENTA,
                    7.0,
                )

            elif zone == 2:
                # Botanical Park & Fountain Plaza
                for py_off in range(8):
                    for px_off in range(11):
                        f = dual_mask(
                            px_off,
                            py_off,
                            lambda i, j: i not in (5, 6) and j not in (4, 5),
                        )
                        if f == 0:
                            ground[Y + py_off][X + px_off] = 40 + rng.rand(4)
                        elif f == 15:
                            ground[Y + py_off][X + px_off] = 44 + rng.rand(4)
                        else:
                            ground[Y + py_off][X + px_off] = 64 + f

                tree_idx = 0
                for px_off in (0.6, 2.9, 7.1, 9.4):
                    for py_off in (0.7, 6.35):
                        tree_tile = 16 + ((bx + by + tree_idx) % 4)
                        tree_idx += 1
                        add_district_prop(
                            X + px_off,
                            Y + py_off,
                            tree_tile,
                            2.0 + rng.rand(3) * 0.12,
                            canopy=True,
                        )
                for px_off in (2.4, 7.6):
                    add_district_prop(X + px_off, Y + 3.55, 23, 1.4)
                add_district_prop(X + 5.0, Y + 3.6, 31, 2.25)
                add_district_prop(X + 5.0, Y + 0.0, 21, 1.0)
                add_district_prop(X + 5.0, Y + 7.0, 20, 1.0)
                for py_off in (2.5, 4.6):
                    for px_off in (0.0, 10.0):
                        add_district_prop(X + px_off, Y + py_off, 22, 1.05)

                if (bx + by) % 2 == 0:
                    objects.append(
                        make_object(
                            next_name("GardenHouse"),
                            grid_to_world(X + 1.8, Y + 1.8),
                            (580.0, 580.0),
                            "Relay/Albedo/GardenHouse_Albedo.png",
                            4,
                            "Buildings",
                            has_collision=True,
                            lighting=make_lighting(opacity=1.0),
                        )
                    )
                else:
                    objects.append(
                        make_object(
                            next_name("Clinic"),
                            grid_to_world(X + 8.4, Y + 1.8),
                            (580.0, 580.0),
                            "Relay/Albedo/Clinic_Albedo.png",
                            4,
                            "Buildings",
                            has_collision=True,
                            lighting=make_lighting(opacity=1.0),
                        )
                    )

                add_animated_npc("Medic", grid_to_world(X + 5.2, Y + 5.6), "Idle", rotation=-0.4)
                add_animated_npc(
                    "RobotHound",
                    grid_to_world(X + 4.1, Y + 5.5),
                    "Walk" if (bx % 2 == 0) else "Idle",
                    size=136.0,
                    speed=1.1,
                    layer=3,
                    editor_group="Courier service",
                )
                add_light_strip(
                    next_name("Park Lamp"),
                    grid_to_world(X + 5.0, Y + 2.4),
                    (72.0, 7.0),
                    LIGHT_EMERALD,
                    8.5,
                )
                add_light_strip(
                    next_name("Park Lamp"),
                    grid_to_world(X + 5.0, Y + 4.8),
                    (72.0, 7.0),
                    LIGHT_CYAN,
                    7.5,
                )

            else:
                # Industrial Utility Compound & Drone Helipad
                draw_line(walls_mask, X, Y, X, Y + 6)
                draw_line(walls_mask, X + 1, Y, X + 4, Y)
                draw_line(walls_mask, X + 7, Y, X + 10, Y)
                draw_line(walls_mask, X + 10, Y + 1, X + 10, Y + 7)
                draw_line(walls_mask, X + 4, Y + 4, X + 4, Y + 7)

                draw_line(pipes_mask, X + 1, Y + 1, X + 8, Y + 1)
                draw_line(pipes_mask, X + 2, Y + 1, X + 2, Y + 5)
                draw_line(pipes_mask, X + 8, Y + 1, X + 8, Y + 3)
                draw_line(pipes_mask, X + 6, Y + 1, X + 6, Y + 3)
                draw_line(pipes_mask, X + 2, Y + 3, X + 8, Y + 3)

                add_district_prop(X + 2.0, Y + 5.0, 7, 1.65)
                add_district_prop(X + 8.0, Y + 3.0, 6, 1.5)
                add_district_prop(X + 6.0, Y + 3.0, 6, 1.5)
                add_district_prop(X + 1.0, Y + 6.5, 30, 1.0)
                add_district_prop(X + 3.0, Y + 6.5, 10, 0.88)
                add_district_prop(X + 9.0, Y + 6.0, 4, 0.83)
                add_district_prop(X + 9.0, Y + 5.0, 4, 0.83)
                add_district_prop(X + 5.3, Y + 6.5, 1, 0.75)
                paint[Y + 6][X + 7] = 126  # LandingPad
                add_district_prop(X + 3.3, Y + 3.0, 15, 0.7)

                add_animated_npc(
                    "DeliveryDrone",
                    grid_to_world(X + 7.0, Y + 6.0),
                    "Boost" if (bx % 2 == 0) else "Hover",
                    size=142.0,
                    speed=1.2,
                    layer=3,
                    editor_group="Courier service",
                )
                add_animated_npc("Hacker", grid_to_world(X + 1.8, Y + 6.0), "Walk", rotation=0.8)
                add_light_strip(
                    next_name("Pad Strobe"),
                    grid_to_world(X + 7.0, Y + 5.3),
                    (140.0, 6.0),
                    LIGHT_CYAN,
                    11.0,
                )
                add_light_strip(
                    next_name("Substation Strip"),
                    grid_to_world(X + 2.0, Y + 6.0),
                    (96.0, 6.0),
                    LIGHT_VIOLET,
                    8.0,
                )

            # Street manhole & drainage grate along outer block edges
            add_district_prop(X + 11.9, Y + 6.5, 11, 0.65)
            add_district_prop(X + 5.4, Y + 9.2, 15, 0.56)

    # 3) Guarantee ALL 16 bitmasks for Wall (80..95), Pipe (96..111), Curb (48..63), Meadow (64..79)
    def stamp_all_16_bitmasks(grid: list[list[int]], ox: int, oy: int) -> None:
        for dy in range(8):
            for dx in range(11):
                grid[oy + dy][ox + dx] = 0
        # Solo (0)
        grid[oy + 0][ox + 0] = 1
        # Vertical bar: S(4), NS(5), N(1)
        for dy in range(3):
            grid[oy + dy][ox + 2] = 1
        # Horizontal bar: E(2), EW(10), W(8)
        for dx in range(3):
            grid[oy + 0][ox + 4 + dx] = 1
        # Solid 3x3: produces ES(6), ESW(14), SW(12), NES(7), NESW(15), NSW(13), NE(3), NEW(11), NW(9)
        for dy in range(3):
            for dx in range(3):
                grid[oy + 4 + dy][ox + 1 + dx] = 1

    stamp_all_16_bitmasks(walls_mask, ORIGIN_GX + 2, ORIGIN_GY + 2)
    stamp_all_16_bitmasks(pipes_mask, ORIGIN_GX + BLOCK_W + 2, ORIGIN_GY + 2)

    def stamp_all_16_transitions(base_id: int, ox: int, oy: int) -> None:
        for mask_val in range(16):
            tx = ox + (mask_val % 8)
            ty = oy + (mask_val // 8) * 2
            ground[ty][tx] = base_id + mask_val

    stamp_all_16_transitions(48, ORIGIN_GX + 6 * BLOCK_W + 3, ORIGIN_GY + 2)
    stamp_all_16_transitions(64, ORIGIN_GX + 6 * BLOCK_W + 3, ORIGIN_GY + BLOCK_H + 2)

    # 4) Emit District ground, paint, pipe, and wall tile layers (skipping the Relay Quarter cutout)
    for gy in range(GRID_H):
        for gx in range(GRID_W):
            if in_relay_cutout(gx, gy):
                continue
            pos = grid_to_world(gx, gy)
            gid = ground[gy][gx]
            objects.append(
                make_object(
                    next_name(tiles_by_id[gid]["name"]),
                    pos,
                    (float(CELL_SIZE), float(CELL_SIZE)),
                    DISTRICT_ATLAS,
                    9,
                    "Ground",
                    has_collision=False,
                    lighting=make_lighting(opacity=0.0),
                    atlas_frame=gid,
                )
            )

            pid = paint[gy][gx]
            if pid is not None:
                objects.append(
                    make_object(
                        next_name(tiles_by_id[pid]["name"]),
                        pos,
                        (float(CELL_SIZE), float(CELL_SIZE)),
                        DISTRICT_ATLAS,
                        8,
                        "Road paint",
                        has_collision=False,
                        lighting=make_lighting(opacity=0.0),
                        atlas_frame=pid,
                    )
                )

    for gy in range(GRID_H):
        for gx in range(GRID_W):
            if in_relay_cutout(gx, gy):
                continue
            pos = grid_to_world(gx, gy)
            if pipes_mask[gy][gx]:
                n = 1 if (gy > 0 and pipes_mask[gy - 1][gx]) else 0
                e = 2 if (gx < GRID_W - 1 and pipes_mask[gy][gx + 1]) else 0
                s = 4 if (gy < GRID_H - 1 and pipes_mask[gy + 1][gx]) else 0
                w = 8 if (gx > 0 and pipes_mask[gy][gx - 1]) else 0
                tid = 96 + n + e + s + w
                objects.append(
                    make_object(
                        next_name(tiles_by_id[tid]["name"]),
                        pos,
                        (float(CELL_SIZE), float(CELL_SIZE)),
                        DISTRICT_ATLAS,
                        7,
                        "Services",
                        has_collision=False,
                        lighting=make_lighting(opacity=0.15),
                        atlas_frame=tid,
                    )
                )
            if walls_mask[gy][gx]:
                n = 1 if (gy > 0 and walls_mask[gy - 1][gx]) else 0
                e = 2 if (gx < GRID_W - 1 and walls_mask[gy][gx + 1]) else 0
                s = 4 if (gy < GRID_H - 1 and walls_mask[gy + 1][gx]) else 0
                w = 8 if (gx > 0 and walls_mask[gy][gx - 1]) else 0
                tid = 80 + n + e + s + w
                objects.append(
                    make_object(
                        next_name(tiles_by_id[tid]["name"]),
                        pos,
                        (float(CELL_SIZE), float(CELL_SIZE)),
                        DISTRICT_ATLAS,
                        4,
                        "Walls",
                        has_collision=True,
                        lighting=make_lighting(opacity=1.0),
                        atlas_frame=tid,
                    )
                )

    # 5) Seamless Central Relay Market Quarter inside the 12x9 cutout (8x6 Relay tiles at 384x384)
    #    Bottom-left world corner of the cutout:
    cutout_left = RELAY_CUTOUT_X0 * CELL_SIZE
    cutout_bottom = (GRID_H - (RELAY_CUTOUT_Y0 + RELAY_CUTOUT_H)) * CELL_SIZE

    def relay_cell(rx: float, ry: float) -> tuple[float, float]:
        """Relay Quarter tile coordinates: rx in [0..7], ry in [0..5] (+Y north)."""
        return (
            round(cutout_left + (rx + 0.5) * RELAY_STEP, 2),
            round(cutout_bottom + (ry + 0.5) * RELAY_STEP, 2),
        )

    # 5a) Exact 8x6 classic Ground tiles (zero overlap with District ground!)
    ground_cycle = [
        "Relay/Albedo/GroundAsphalt_Albedo.png",
        "Relay/Albedo/GroundConcrete_Albedo.png",
        "Relay/Albedo/GroundBrick_Albedo.png",
        "Relay/Albedo/GroundSteel_Albedo.png",
    ]
    for ry in range(6):
        for rx in range(8):
            tex = ground_cycle[(rx + ry) & 3]
            if 2 <= rx <= 5 and 2 <= ry <= 3:
                tex = "Relay/Albedo/GroundBrick_Albedo.png"
            elif rx in (0, 7) or ry in (0, 5):
                tex = "Relay/Albedo/GroundConcrete_Albedo.png"
            objects.append(
                make_object(
                    next_name(Path(tex).stem.replace("_Albedo", "")),
                    relay_cell(rx, ry),
                    (RELAY_STEP, RELAY_STEP),
                    tex,
                    9,
                    "Ground",
                    has_collision=False,
                    lighting=make_lighting(opacity=0.0),
                )
            )

    # 5b) ALL 17 classic Relay Road tiles arranged cleanly inside the 8x6 Relay Quarter
    relay_roads: list[tuple[int, int, str]] = [
        # Main E-W street along ry = 2
        (0, 2, "RoadE"),
        (1, 2, "RoadNESW"),
        (2, 2, "RoadEWCrosswalk"),
        (3, 2, "RoadNESW"),
        (4, 2, "RoadEWCrosswalk"),
        (5, 2, "RoadNESW"),
        (6, 2, "RoadEW"),
        (7, 2, "RoadW"),
        # North branches (ry = 3..5)
        (1, 3, "RoadNSCrosswalk"),
        (1, 4, "RoadNES"),
        (2, 4, "RoadESW"),
        (3, 4, "RoadSW"),
        (1, 5, "RoadS"),
        (2, 3, "RoadN"),
        (3, 3, "RoadNS"),
        (5, 3, "RoadNSW"),
        (5, 4, "RoadES"),
        (6, 4, "RoadSW"),
        (6, 3, "RoadN"),
        # South branches (ry = 0..1)
        (1, 1, "RoadNS"),
        (1, 0, "RoadNE"),
        (2, 0, "RoadNEW"),
        (3, 1, "RoadNSCrosswalk"),
        (3, 0, "RoadNW"),
        (5, 1, "RoadNS"),
        (5, 0, "RoadNW"),
    ]
    for rx, ry, rname in relay_roads:
        objects.append(
            make_object(
                next_name(rname),
                relay_cell(rx, ry),
                (RELAY_STEP, RELAY_STEP),
                f"Relay/Albedo/{rname}_Albedo.png",
                6,
                "Streets",
                has_collision=False,
                lighting=make_lighting(opacity=0.0),
            )
        )

    # 5c) ALL 16 classic Relay Walk tiles woven across crosswalks & plazas
    relay_walks: list[tuple[int, int, str]] = [
        (0, 3, "WalkE"),
        (1, 3, "WalkEW"),
        (2, 3, "WalkNESW"),
        (3, 3, "WalkEW"),
        (4, 3, "WalkNESW"),
        (5, 3, "WalkEW"),
        (6, 3, "WalkW"),
        (2, 4, "WalkS"),
        (4, 4, "WalkES"),
        (5, 4, "WalkSW"),
        (2, 2, "WalkNSPlaza"),
        (4, 2, "WalkNS"),
        (2, 1, "WalkNE"),
        (3, 1, "WalkNEW"),
        (4, 1, "WalkNW"),
        (0, 1, "WalkES"),
        (1, 1, "WalkESW"),
        (0, 0, "WalkNES"),
        (6, 1, "WalkNSW"),
        (6, 0, "WalkN"),
    ]
    for rx, ry, wname in relay_walks:
        objects.append(
            make_object(
                next_name(wname),
                relay_cell(rx, ry),
                (RELAY_STEP, RELAY_STEP),
                f"Relay/Albedo/{wname}_Albedo.png",
                7,
                "Footpaths",
                has_collision=False,
                lighting=make_lighting(opacity=0.0),
            )
        )

    # 5d) All 5 classic Relay Buildings + street furniture + vehicles + trees + neon strips
    relay_landmarks = [
        ("Garage", (0.5, 4.6), (620.0, 620.0), LIGHT_AMBER, (0.0, -300.0)),
        ("Clinic", (6.5, 4.6), (620.0, 620.0), LIGHT_CYAN, (0.0, -300.0)),
        ("GardenHouse", (0.6, 0.7), (620.0, 620.0), LIGHT_EMERALD, (0.0, 300.0)),
        ("Arcade", (6.5, 0.7), (620.0, 620.0), LIGHT_MAGENTA, (0.0, 300.0)),
        ("RamenKiosk", (3.5, 4.7), (420.0, 420.0), LIGHT_CYAN, (0.0, -210.0)),
    ]
    for bname, (rx, ry), bsize, lcol, (lx_off, ly_off) in relay_landmarks:
        bpos = relay_cell(rx, ry)
        objects.append(
            make_object(
                next_name(bname),
                bpos,
                bsize,
                f"Relay/Albedo/{bname}_Albedo.png",
                4,
                "Buildings",
                has_collision=True,
                lighting=make_lighting(opacity=1.0),
            )
        )
        add_light_strip(
            next_name(f"{bname} Neon"),
            (bpos[0] + lx_off, bpos[1] + ly_off),
            (196.0, 8.0),
            lcol,
            14.0,
        )

    classic_props = [
        ("Bench", (2.7, 3.6), (176.0, 176.0), 5, True, 0.0),
        ("Bench", (4.3, 3.6), (176.0, 176.0), 5, True, 0.0),
        ("Planter", (2.7, 4.2), (210.0, 210.0), 5, True, 0.0),
        ("Planter", (4.3, 4.2), (210.0, 210.0), 5, True, 0.0),
        ("Dumpster", (0.4, 3.5), (150.0, 150.0), 5, True, 0.05),
        ("Transformer", (6.8, 3.5), (128.0, 128.0), 5, True, 0.0),
        ("Manhole", (3.5, 1.5), (96.0, 96.0), 5, False, 0.0),
        ("Motorbike", (1.6, 3.5), (220.0, 220.0), 3, False, 1.57),
        ("CargoCase", (1.2, 3.3), (96.0, 96.0), 3, False, -0.1),
        ("Tree", (2.2, 4.9), (280.0, 280.0), 3, True, 0.0),
        ("Tree", (4.8, 4.9), (280.0, 280.0), 3, True, 0.0),
        ("Tree", (2.2, 0.4), (280.0, 280.0), 3, True, 0.0),
        ("Tree", (4.8, 0.4), (280.0, 280.0), 3, True, 0.0),
    ]
    for pname, (rx, ry), psize, layer, col, rot in classic_props:
        objects.append(
            make_object(
                next_name(f"Relay {pname}"),
                relay_cell(rx, ry),
                psize,
                f"Relay/Albedo/{pname}_Albedo.png",
                layer,
                "Street furniture" if layer == 5 else "Courier service",
                has_collision=col,
                rotation=rot,
                lighting=make_lighting(opacity=0.45),
            )
        )

    # Animated residents right in the central Relay Market Quarter (all 7 NPC types visible near spawn)
    central_npcs = [
        ("Chef", (3.2, 4.05), "Idle", -1.2, 112.0, 2, "Residents"),
        ("Commuter", (3.85, 3.95), "Walk", 0.2, 112.0, 2, "Residents"),
        ("Mechanic", (1.1, 3.85), "Idle", 0.5, 116.0, 2, "Residents"),
        ("Medic", (5.8, 3.85), "Idle", -0.4, 112.0, 2, "Residents"),
        ("Hacker", (5.8, 1.45), "Idle", 0.6, 112.0, 2, "Residents"),
        ("RobotHound", (4.2, 3.9), "Idle", 0.3, 144.0, 3, "Courier service"),
        ("DeliveryDrone", (4.5, 2.7), "Hover", -0.25, 138.0, 3, "Courier service"),
    ]
    for cname, (rx, ry), clip, rot, sz, layer, group in central_npcs:
        add_animated_npc(
            cname,
            relay_cell(rx, ry),
            clip,
            rotation=rot,
            size=sz,
            layer=layer,
            editor_group=group,
        )

    plaza_center = relay_cell(3.5, 2.5)
    add_light_strip(
        next_name("Central Crossing Light"),
        (plaza_center[0] - 180.0, plaza_center[1] + 140.0),
        (56.0, 7.0),
        LIGHT_CYAN,
        10.0,
    )
    add_light_strip(
        next_name("Central Crossing Light"),
        (plaza_center[0] + 180.0, plaza_center[1] - 140.0),
        (56.0, 7.0),
        LIGHT_MAGENTA,
        10.0,
    )

    # 6) Street-level arterial lighting & 64 patrolling Courier enemies strictly along open avenues
    enemy_id = 0
    for by in range(BLOCKS_Y):
        for bx in range(BLOCKS_X):
            # Avenue coordinates bordering block (bx, by) on the West (x0) / East (x1) / North (y0) / South (y1)
            x0 = ORIGIN_GX + bx * BLOCK_W + 0.5
            y0 = ORIGIN_GY + by * BLOCK_H + 0.5
            x1 = min(x0 + BLOCK_W - 1.5, GRID_W - 2.0)
            y1 = min(y0 + BLOCK_H - 1.5, GRID_H - 2.0)

            start_pos = grid_to_world(x0, y0)
            if (bx + by) % 2 == 0:
                # Full perimeter loop around the city block along its open arterial avenues
                wp1 = grid_to_world(x1, y0)
                wp2 = grid_to_world(x1, y1)
                wp3 = grid_to_world(x0, y1)
                waypoints = [
                    {"end position": [wp1[0], wp1[1]], "time duration": 6.0},
                    {"end position": [wp2[0], wp2[1]], "time duration": 5.0},
                    {"end position": [wp3[0], wp3[1]], "time duration": 6.0},
                ]
                anim_type = "Loop"
            else:
                # L-shaped avenue patrol (South along West avenue, then East along South avenue)
                wp1 = grid_to_world(x0, y1)
                wp2 = grid_to_world(x1, y1)
                waypoints = [
                    {"end position": [wp1[0], wp1[1]], "time duration": 5.0},
                    {"end position": [wp2[0], wp2[1]], "time duration": 6.0},
                ]
                anim_type = "Reversable"

            enemy_id += 1
            enemies.append(
                {
                    "animate positions": waypoints,
                    "animation type": anim_type,
                    "editor_group": "Enemies",
                    "lighting": make_lighting(opacity=0.45),
                    "name": f"District Courier {enemy_id}",
                    "position": [start_pos[0], start_pos[1]],
                    "render_layer": 1,
                    "rotation": 0.0,
                    "size": [120.0, 120.0],
                    "sprite_animation": make_anim(
                        "Courier",
                        "Walk" if (enemy_id % 3 != 0) else "Run",
                        speed=0.9 + 0.15 * (enemy_id % 4),
                    ),
                    "texture": "Relay/Albedo/Courier_Albedo.png",
                }
            )

            if (bx + by) % 2 == 0:
                add_light_strip(
                    next_name("Avenue Lamp"),
                    grid_to_world(x0 + 0.5, y0 + 0.5),
                    (28.0, 28.0),
                    LIGHT_CYAN if (bx % 2 == 0) else LIGHT_AMBER,
                    7.5,
                )

    # Central Relay Quarter street courier patrolling along ry = 2 street
    c_start = relay_cell(2.0, 2.0)
    c_wp1 = relay_cell(5.0, 2.0)
    c_wp2 = relay_cell(5.0, 3.0)
    enemies.append(
        {
            "animate positions": [
                {"end position": [c_wp1[0], c_wp1[1]], "time duration": 4.5},
                {"end position": [c_wp2[0], c_wp2[1]], "time duration": 2.5},
            ],
            "animation type": "Reversable",
            "editor_group": "Enemies",
            "lighting": make_lighting(opacity=0.45),
            "name": "Plaza Courier",
            "position": [c_start[0], c_start[1]],
            "render_layer": 1,
            "rotation": 0.0,
            "size": [120.0, 120.0],
            "sprite_animation": make_anim("Courier", "Walk", speed=1.0),
            "texture": "Relay/Albedo/Courier_Albedo.png",
        }
    )

    # 7) Player spawns on clear walkable pavement in the heart of Relay Market Quarter
    player_spawn = relay_cell(3.5, 3.0)
    player = {
        "editor_group": "Default",
        "lighting": make_lighting(opacity=0.45),
        "name": "Runner",
        "position": [player_spawn[0], player_spawn[1]],
        "render_layer": 1,
        "rotation": round(math.pi / 2.0, 6),
        "size": [120.0, 120.0],
        "sprite_animation": make_anim("Runner", "Idle", speed=1.0),
        "texture": "Relay/Albedo/Runner_Albedo.png",
        "weapons": ["sniper rifle", "glock"],
    }

    level_json: dict[str, Any] = {
        "BACKGROUND": {
            "size": [float(WORLD_SIZE), float(WORLD_SIZE)],
            "texture": "Relay/Albedo/GroundAsphalt_Albedo.png",
        },
        "ENEMIES": enemies,
        "LIGHTING": {
            "ambient": 0.2,
            "bounce": 0.15,
            "enabled": True,
            "intensity": 4.5,
            "offscreen_margin": 2.0,
        },
        "OBJECTS": objects,
        "PLAYER": player,
    }
    editor_json = {"GROUPS": EDITOR_GROUPS}
    return level_json, editor_json


def verify_coverage(level_json: dict[str, Any]) -> None:
    district_meta = json.loads(
        (IMAGES_DIR / "Relay" / "Environment" / "district.json").read_text(encoding="utf-8")
    )
    all_district_ids = {t["id"] for t in district_meta["tiles"]}
    all_relay_albedo = {
        f"Relay/Albedo/{p.name}"
        for p in (IMAGES_DIR / "Relay" / "Albedo").glob("*.png")
    }
    anim_meta = json.loads((IMAGES_DIR / ANIM_SHEET).read_text(encoding="utf-8"))
    all_anim_chars = set(anim_meta["characters"].keys())

    used_district_ids: set[int] = set()
    used_textures: set[str] = {level_json["BACKGROUND"]["texture"]}
    used_anim_chars: set[str] = set()
    animated_count = 0
    emissive_count = 0
    collision_count = 0
    layer_counts: dict[int, int] = {}

    all_entities = [level_json["PLAYER"], *level_json["ENEMIES"], *level_json["OBJECTS"]]
    for ent in all_entities:
        x, y = ent["position"]
        assert 0.0 <= x < WORLD_SIZE and 0.0 <= y < WORLD_SIZE, f"Out of bounds: {ent['name']} at {(x, y)}"
        tex = ent["texture"]
        used_textures.add(tex)
        assert (IMAGES_DIR / tex).exists(), f"Missing texture: {tex}"
        if tex == DISTRICT_ATLAS and "atlas_frame" in ent:
            used_district_ids.add(ent["atlas_frame"]["frame"])
        if "sprite_animation" in ent and ent["sprite_animation"].get("enabled"):
            used_anim_chars.add(ent["sprite_animation"]["character"])
            animated_count += 1
        if ent.get("lighting", {}).get("emission_strength", 0.0) > 0.0:
            emissive_count += 1
        if ent.get("has collision", False):
            collision_count += 1
        layer = ent["render_layer"]
        layer_counts[layer] = layer_counts.get(layer, 0) + 1

    missing_district = sorted(all_district_ids - used_district_ids)
    missing_relay = sorted(all_relay_albedo - used_textures)
    missing_anim = sorted(all_anim_chars - used_anim_chars)

    assert not missing_district, f"Missing district atlas frames: {missing_district}"
    assert not missing_relay, f"Missing Relay/Albedo textures: {missing_relay}"
    assert not missing_anim, f"Missing animated characters: {missing_anim}"

    print(f"Generated RelayDistrictBenchmark.dgl ({WORLD_SIZE}x{WORLD_SIZE}):")
    print(f"  Objects:            {len(level_json['OBJECTS']):,}")
    print(f"  Enemies:            {len(level_json['ENEMIES']):,}")
    print(f"  Total entities:     {len(all_entities):,}")
    print(f"  Animated entities:  {animated_count:,} ({len(used_anim_chars)}/{len(all_anim_chars)} characters)")
    print(f"  Emissive lights:    {emissive_count:,}")
    print(f"  Colliding objects:  {collision_count:,}")
    print(f"  District atlas IDs: {len(used_district_ids)}/{len(all_district_ids)}")
    print(f"  Relay/Albedo files: {len(all_relay_albedo & used_textures)}/{len(all_relay_albedo)}")
    print(f"  Unique diffuse tex: {len(used_textures)}")
    print(f"  Sprites per layer:  {dict(sorted(layer_counts.items()))}")


def main() -> None:
    level_json, editor_json = build_district_benchmark()
    verify_coverage(level_json)

    dgl_path = LEVELS_DIR / "RelayDistrictBenchmark.dgl"
    editor_path = LEVELS_DIR / "RelayDistrictBenchmark.editor.dgl"

    dgl_path.write_text(json.dumps(level_json, separators=(",", ":")), encoding="utf-8")
    editor_path.write_text(json.dumps(editor_json, separators=(",", ":")), encoding="utf-8")

    print(f"Wrote {dgl_path.relative_to(REPO_ROOT)} ({dgl_path.stat().st_size / (1024 * 1024):.2f} MiB)")
    print(f"Wrote {editor_path.relative_to(REPO_ROOT)} ({editor_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
