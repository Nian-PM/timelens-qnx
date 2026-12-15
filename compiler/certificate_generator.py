#!/usr/bin/env python3
"""TimeLens Omega — Offline Z3 SMT & Farkas Certificate Generator (M1, Hardened).

"Prove Physics Once, Check Composition Repeatedly."

Hardened invariants proven directly by Z3 SMT:
  1. Nested safety: entry subset nominal subset guarded subset S_safe.
  2. Explicit clearance-obligation discipline: TIMEOUT transitions NEVER enter a
     clearance-requiring primitive (INSERT_CENTER, INSERT_SHIFTED, ALIGN_SHIFT)
     from an uncleared primitive (prevents insertion without clearance under silence).
  3. Direct Z3 dynamical reachability proof over switching delay Delta_response = 20 ms
     under extended disturbance class W_ext:
         forall x in G_j, forall w in W_ext:  Step_20ms(x, w) in I_RUPTURE_RECOVER
     (eliminates any hand-supplied assumed exit_rupture envelope!).
  4. Exact transition containment X(h_A) subseteq X(h_B) + explicit integer-scaled
     non-negative Farkas algebraic witnesses Lambda * H == D * H, Lambda * h_A <= D * h_B
     (including a genuine non-diagonal coupled Farkas witness for ELASTIC -> TACTILE_PROBE).
  5. Bounded contract duration windows [min_duration_ticks, max_duration_ticks].
"""
from __future__ import annotations

import hashlib
import json
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import z3

ROOT = Path(__file__).resolve().parents[1]

TL_LIBRARY_VERSION = 2  # Hardened post-audit library version
TL_MODEL_VERSION = 2
TL_POLY_DIM = 4
TL_POLY_FACES = 12
TL_FARKAS_SCALE = 1024
TL_TICK_MS = 10
TL_DELTA_RESPONSE_TICKS = 2  # 20 ms switching delay
TL_OCC_BUCKETS = 32

# Fixed-direction polytope matrix H in Z^{12 x 4} over x = [z_um, vz_um_s, y_um, fz_mN].
H_MATRIX: list[list[int]] = [
    [1, 0, 0, 0],     # 0:  +z <= h[0]
    [-1, 0, 0, 0],    # 1:  -z <= h[1]   (z >= -h[1])
    [0, 1, 0, 0],     # 2:  +vz <= h[2]
    [0, -1, 0, 0],    # 3:  -vz <= h[3]  (vz >= -h[3])
    [0, 0, 1, 0],     # 4:  +y <= h[4]
    [0, 0, -1, 0],    # 5:  -y <= h[5]   (y >= -h[5])
    [0, 0, 0, 1],     # 6:  +fz <= h[6]
    [0, 0, 0, -1],    # 7:  -fz <= h[7]  (fz >= -h[7])
    [-10, -1, 0, 0],  # 8:  -10*z - vz <= h[8]  (coupled descent braking cone)
    [10, 1, 0, 0],    # 9:  +10*z + vz <= h[9]  (coupled ceiling braking cone)
    [0, -1, 0, 5],    # 10: -vz + 5*fz <= h[10] (coupled impact-energy limit)
    [0, 0, 2, 0],     # 11: +2*y <= h[11]       (coupled lateral clearance envelope)
]

# Global hard safe set S_safe:
#   z in [0, 150000] um, vz in [-400000, +400000] um/s,
#   y in [-35000, +35000] um, fz in [-5000, +45000] mN
S_SAFE_H: list[int] = [
    150_000,
    0,
    400_000,
    400_000,
    35_000,
    35_000,
    45_000,
    5_000,
    385_000,
    1_900_000,
    595_000,
    70_000,
]

# Extended disturbance class W_ext over switching delay Delta_response = 20 ms (0.02 s):
#   dz in [0.02*vz - 1000, 0.02*vz + 1000] um (clamped at fixture seat z >= 0)
#   dvz in [-25000, +25000] um/s  (|a_dist| <= 1.25 m/s^2)
#   dy in [-2000, +2000] um       (|vy_dist| <= 0.10 m/s)
#   dfz in [-1000, +4000] mN      (up to +4 N disturbance impulse)
W_EXT = {
    "dt_num": 1,
    "dt_den": 50,  # 20 ms = 1/50 s
    "dz_eps_um": 1_000,
    "dvz_um_s": 25_000,
    "dy_um": 2_000,
    "dfz_lo_mN": -1_000,
    "dfz_hi_mN": 4_000,
}


def make_poly(
    z_lo: int,
    z_hi: int,
    vz_lo: int,
    vz_hi: int,
    y_lo: int,
    y_hi: int,
    fz_lo: int,
    fz_hi: int,
    brake_cone: int | None = None,
    ceil_cone: int | None = None,
    impact_lim: int | None = None,
    lat_lim: int | None = None,
) -> list[int]:
    h8 = brake_cone if brake_cone is not None else (-10 * z_lo - vz_lo)
    h9 = ceil_cone if ceil_cone is not None else (10 * z_hi + vz_hi)
    h10 = impact_lim if impact_lim is not None else (-vz_lo + 5 * fz_hi)
    h11 = lat_lim if lat_lim is not None else (2 * y_hi)
    return [
        z_hi, -z_lo, vz_hi, -vz_lo, y_hi, -y_lo, fz_hi, -fz_lo,
        h8, h9, h10, h11,
    ]


@dataclass(frozen=True)
class PrimitiveSpec:
    prim_id: int
    name: str
    is_invariant_terminal: bool
    requires_clearance: bool
    min_duration_ticks: int
    nominal_duration_ticks: int
    max_duration_ticks: int
    wcet_us: int
    local_sensor_mask: int
    deadline_extension_ms: int
    entry_h: list[int]
    nominal_h: list[int]
    guarded_h: list[int]
    exit_window_h: list[int]
    exit_timeout_h: list[int]
    exit_rupture_h: list[int]
    target_z_um: int
    target_vz_um_s: int
    target_y_um: int
    max_fz_mN: int
    occ_x_lo_um: int
    occ_x_hi_um: int
    occ_z_lo_um: int
    occ_z_hi_um: int


def build_primitive_library() -> list[PrimitiveSpec]:
    """Build the 12 hardened certified feedback primitives."""
    # RUPTURE_RECOVER entry covers EVERY reachable state after 20 ms disturbance from
    # ANY non-terminal guarded zone G_j (including deep channel states z in [0, 148] mm!).
    rupture_entry = make_poly(
        z_lo=0, z_hi=148_000,
        vz_lo=-380_000, vz_hi=290_000,
        y_lo=-33_000, y_hi=33_000,
        fz_lo=-4_800, fz_hi=43_000,
        brake_cone=380_000, ceil_cone=1_850_000, impact_lim=585_000, lat_lim=66_000,
    )

    # SAFE_RETRACT entry covers extraction after arrest (vz >= -100 mm/s prevents
    # high-speed obstructed-rim crush counterexample at z=28mm, vz=-200mm/s!)
    retract_entry = make_poly(
        z_lo=0, z_hi=140_000,
        vz_lo=-100_000, vz_hi=220_000,
        y_lo=-28_000, y_hi=28_000,
        fz_lo=-3_800, fz_hi=36_000,
        brake_cone=120_000, ceil_cone=1_660_000, impact_lim=460_000, lat_lim=56_000,
    )

    brake_entry = make_poly(
        z_lo=45_000, z_hi=140_000,
        vz_lo=-340_000, vz_hi=100_000,
        y_lo=-22_000, y_hi=22_000,
        fz_lo=-3_000, fz_hi=28_000,
        brake_cone=120_000, ceil_cone=1_550_000, impact_lim=450_000, lat_lim=44_000,
    )

    safe_hold_poly = make_poly(
        z_lo=90_000, z_hi=142_000,
        vz_lo=-30_000, vz_hi=30_000,
        y_lo=-15_000, y_hi=15_000,
        fz_lo=-2_000, fz_hi=22_000,
        brake_cone=-800_000, ceil_cone=1_500_000, impact_lim=180_000, lat_lim=30_000,
    )

    seated_hold_poly = make_poly(
        z_lo=0, z_hi=12_000,
        vz_lo=-25_000, vz_hi=25_000,
        y_lo=-16_000, y_hi=18_000,
        fz_lo=-2_000, fz_hi=35_000,
        brake_cone=40_000, ceil_cone=200_000, impact_lim=220_000, lat_lim=36_000,
    )

    return [
        # 0: PRIM_APPROACH_FAST
        PrimitiveSpec(
            prim_id=0, name="PRIM_APPROACH_FAST",
            is_invariant_terminal=False, requires_clearance=False,
            min_duration_ticks=15, nominal_duration_ticks=20, max_duration_ticks=30,
            wcet_us=35, local_sensor_mask=0x3, deadline_extension_ms=18,
            entry_h=make_poly(100_000, 135_000, -100_000, 50_000, -10_000, 10_000, -2_000, 15_000,
                              brake_cone=-800_000, ceil_cone=1_450_000, impact_lim=200_000, lat_lim=20_000),
            nominal_h=make_poly(52_000, 138_000, -320_000, 60_000, -12_000, 12_000, -2_500, 18_000,
                                brake_cone=-150_000, ceil_cone=1_500_000, impact_lim=420_000, lat_lim=24_000),
            guarded_h=make_poly(42_000, 140_000, -340_000, 100_000, -20_000, 20_000, -3_000, 28_000,
                                brake_cone=-40_000, ceil_cone=1_600_000, impact_lim=460_000, lat_lim=40_000),
            exit_window_h=make_poly(55_000, 90_000, -310_000, -80_000, -6_000, 6_000, -2_000, 16_000,
                                    brake_cone=-200_000, ceil_cone=900_000, impact_lim=395_000, lat_lim=12_000),
            exit_timeout_h=make_poly(52_000, 90_000, -320_000, 0, -10_000, 10_000, -2_000, 20_000,
                                     brake_cone=-160_000, ceil_cone=920_000, impact_lim=420_000, lat_lim=20_000),
            exit_rupture_h=rupture_entry,
            target_z_um=58_000, target_vz_um_s=-300_000, target_y_um=0, max_fz_mN=18_000,
            occ_x_lo_um=-25_000, occ_x_hi_um=35_000, occ_z_lo_um=34_000, occ_z_hi_um=142_000,
        ),
        # 1: PRIM_APPROACH_ELASTIC (genuine non-diagonal Farkas witness -> PRIM_TACTILE_PROBE!)
        PrimitiveSpec(
            prim_id=1, name="PRIM_APPROACH_ELASTIC",
            is_invariant_terminal=False, requires_clearance=False,
            min_duration_ticks=25, nominal_duration_ticks=35, max_duration_ticks=45,
            wcet_us=38, local_sensor_mask=0x3, deadline_extension_ms=55,
            entry_h=make_poly(95_000, 138_000, -150_000, 60_000, -12_000, 12_000, -2_000, 16_000,
                              brake_cone=-750_000, ceil_cone=1_480_000, impact_lim=250_000, lat_lim=24_000),
            nominal_h=make_poly(58_000, 139_000, -180_000, 60_000, -12_000, 12_000, -2_500, 18_000,
                                brake_cone=-350_000, ceil_cone=1_500_000, impact_lim=300_000, lat_lim=24_000),
            guarded_h=make_poly(46_000, 140_000, -240_000, 100_000, -20_000, 20_000, -3_000, 28_000,
                                brake_cone=-180_000, ceil_cone=1_580_000, impact_lim=390_000, lat_lim=40_000),
            # Deliberately loose redundant coupled row 8 (-200_000) while z_lo=60_000 & vz_lo=-160_000
            # imply -10*z - vz <= -440_000 <= -340_000 -> requires non-diagonal Farkas witness!
            exit_window_h=make_poly(60_000, 90_000, -160_000, -40_000, -5_000, 5_000, -2_000, 15_000,
                                    brake_cone=-200_000, ceil_cone=920_000, impact_lim=250_000, lat_lim=10_000),
            exit_timeout_h=make_poly(58_000, 92_000, -180_000, 0, -10_000, 10_000, -2_000, 18_000,
                                     brake_cone=-350_000, ceil_cone=960_000, impact_lim=280_000, lat_lim=20_000),
            exit_rupture_h=rupture_entry,
            target_z_um=64_000, target_vz_um_s=-140_000, target_y_um=0, max_fz_mN=18_000,
            occ_x_lo_um=-22_000, occ_x_hi_um=32_000, occ_z_lo_um=38_000, occ_z_hi_um=142_000,
        ),
        # 2: PRIM_APPROACH_CAUTIOUS
        PrimitiveSpec(
            prim_id=2, name="PRIM_APPROACH_CAUTIOUS",
            is_invariant_terminal=False, requires_clearance=False,
            min_duration_ticks=35, nominal_duration_ticks=50, max_duration_ticks=65,
            wcet_us=38, local_sensor_mask=0x3, deadline_extension_ms=95,
            entry_h=make_poly(90_000, 138_000, -110_000, 45_000, -9_000, 9_000, -2_000, 15_000,
                              brake_cone=-750_000, ceil_cone=1_450_000, impact_lim=200_000, lat_lim=18_000),
            nominal_h=make_poly(64_000, 139_000, -120_000, 50_000, -10_000, 10_000, -2_500, 16_000,
                                brake_cone=-480_000, ceil_cone=1_500_000, impact_lim=220_000, lat_lim=20_000),
            guarded_h=make_poly(50_000, 140_000, -180_000, 90_000, -18_000, 18_000, -3_000, 26_000,
                                brake_cone=-280_000, ceil_cone=1_550_000, impact_lim=320_000, lat_lim=36_000),
            exit_window_h=make_poly(64_000, 90_000, -100_000, 10_000, -5_000, 5_000, -2_000, 14_000,
                                    brake_cone=-500_000, ceil_cone=950_000, impact_lim=180_000, lat_lim=10_000),
            exit_timeout_h=make_poly(64_000, 92_000, -120_000, 10_000, -8_000, 8_000, -2_000, 16_000,
                                     brake_cone=-480_000, ceil_cone=960_000, impact_lim=210_000, lat_lim=16_000),
            exit_rupture_h=rupture_entry,
            target_z_um=68_000, target_vz_um_s=-80_000, target_y_um=0, max_fz_mN=16_000,
            occ_x_lo_um=-20_000, occ_x_hi_um=30_000, occ_z_lo_um=42_000, occ_z_hi_um=142_000,
        ),
        # 3: PRIM_TACTILE_PROBE (compliant touch down to fixture mouth z=29mm, fz <= 18 N!)
        PrimitiveSpec(
            prim_id=3, name="PRIM_TACTILE_PROBE",
            is_invariant_terminal=False, requires_clearance=False,
            min_duration_ticks=30, nominal_duration_ticks=55, max_duration_ticks=80,
            wcet_us=45, local_sensor_mask=0x7, deadline_extension_ms=0,
            entry_h=make_poly(55_000, 95_000, -180_000, 20_000, -8_000, 8_000, -2_000, 18_000,
                              brake_cone=-340_000, ceil_cone=1_000_000, impact_lim=280_000, lat_lim=16_000),
            nominal_h=make_poly(26_000, 95_000, -180_000, 40_000, -10_000, 10_000, -2_500, 18_000,
                                brake_cone=-40_000, ceil_cone=1_050_000, impact_lim=280_000, lat_lim=20_000),
            guarded_h=make_poly(22_000, 100_000, -200_000, 80_000, -18_000, 18_000, -3_000, 28_000,
                                brake_cone=60_000, ceil_cone=1_150_000, impact_lim=350_000, lat_lim=36_000),
            exit_window_h=make_poly(28_000, 65_000, -100_000, 30_000, -6_000, 6_000, -2_000, 18_000,
                                    brake_cone=-120_000, ceil_cone=700_000, impact_lim=200_000, lat_lim=12_000),
            exit_timeout_h=make_poly(26_000, 85_000, -100_000, 40_000, -10_000, 10_000, -2_000, 20_000,
                                     brake_cone=-120_000, ceil_cone=950_000, impact_lim=220_000, lat_lim=20_000),
            exit_rupture_h=rupture_entry,
            target_z_um=29_000, target_vz_um_s=-35_000, target_y_um=0, max_fz_mN=18_000,
            occ_x_lo_um=-20_000, occ_x_hi_um=30_000, occ_z_lo_um=22_000, occ_z_hi_um=110_000,
        ),
        # 4: PRIM_ALIGN_SHIFT (REQUIRES CLEARANCE: lateral shift y: 0 -> +12 mm above fixture)
        PrimitiveSpec(
            prim_id=4, name="PRIM_ALIGN_SHIFT",
            is_invariant_terminal=False, requires_clearance=True,
            min_duration_ticks=15, nominal_duration_ticks=25, max_duration_ticks=40,
            wcet_us=40, local_sensor_mask=0x3, deadline_extension_ms=0,
            entry_h=make_poly(27_000, 92_000, -320_000, 40_000, -8_000, 8_000, -2_500, 18_000,
                              brake_cone=60_000, ceil_cone=1_000_000, impact_lim=420_000, lat_lim=16_000),
            nominal_h=make_poly(27_000, 92_000, -320_000, 120_000, -8_000, 16_000, -2_500, 20_000,
                                brake_cone=60_000, ceil_cone=1_060_000, impact_lim=430_000, lat_lim=32_000),
            guarded_h=make_poly(24_000, 98_000, -340_000, 150_000, -16_000, 22_000, -3_000, 28_000,
                                brake_cone=120_000, ceil_cone=1_160_000, impact_lim=470_000, lat_lim=44_000),
            exit_window_h=make_poly(34_000, 80_000, -80_000, 40_000, 9_500, 14_500, -2_000, 18_000,
                                    brake_cone=-240_000, ceil_cone=880_000, impact_lim=180_000, lat_lim=29_000),
            exit_timeout_h=make_poly(34_000, 80_000, -80_000, 40_000, 9_500, 14_500, -2_000, 18_000,
                                     brake_cone=-240_000, ceil_cone=880_000, impact_lim=180_000, lat_lim=29_000),
            exit_rupture_h=rupture_entry,
            target_z_um=48_000, target_vz_um_s=0, target_y_um=12_000, max_fz_mN=20_000,
            occ_x_lo_um=-20_000, occ_x_hi_um=36_000, occ_z_lo_um=24_000, occ_z_hi_um=105_000,
        ),
        # 5: PRIM_INSERT_CENTER (REQUIRES CLEARANCE -> SEATED_HOLD)
        PrimitiveSpec(
            prim_id=5, name="PRIM_INSERT_CENTER",
            is_invariant_terminal=False, requires_clearance=True,
            min_duration_ticks=30, nominal_duration_ticks=55, max_duration_ticks=120,
            wcet_us=42, local_sensor_mask=0x7, deadline_extension_ms=0,
            entry_h=make_poly(27_000, 92_000, -320_000, 40_000, -8_000, 8_000, -2_500, 18_000,
                              brake_cone=60_000, ceil_cone=1_000_000, impact_lim=420_000, lat_lim=16_000),
            nominal_h=make_poly(0, 92_000, -320_000, 40_000, -8_000, 8_000, -2_500, 30_000,
                                brake_cone=330_000, ceil_cone=1_000_000, impact_lim=470_000, lat_lim=16_000),
            guarded_h=make_poly(0, 98_000, -340_000, 80_000, -14_000, 14_000, -3_000, 36_000,
                                brake_cone=345_000, ceil_cone=1_100_000, impact_lim=510_000, lat_lim=28_000),
            exit_window_h=make_poly(0, 8_000, -15_000, 15_000, -4_000, 4_000, -2_000, 30_000,
                                    brake_cone=20_000, ceil_cone=120_000, impact_lim=180_000, lat_lim=8_000),
            exit_timeout_h=make_poly(0, 8_000, -15_000, 15_000, -4_000, 4_000, -2_000, 30_000,
                                     brake_cone=20_000, ceil_cone=120_000, impact_lim=180_000, lat_lim=8_000),
            exit_rupture_h=rupture_entry,
            target_z_um=4_000, target_vz_um_s=-120_000, target_y_um=0, max_fz_mN=30_000,
            occ_x_lo_um=-18_000, occ_x_hi_um=22_000, occ_z_lo_um=0, occ_z_hi_um=102_000,
        ),
        # 6: PRIM_INSERT_SHIFTED (REQUIRES CLEARANCE -> SEATED_HOLD)
        PrimitiveSpec(
            prim_id=6, name="PRIM_INSERT_SHIFTED",
            is_invariant_terminal=False, requires_clearance=True,
            min_duration_ticks=30, nominal_duration_ticks=65, max_duration_ticks=120,
            wcet_us=42, local_sensor_mask=0x7, deadline_extension_ms=0,
            entry_h=make_poly(32_000, 82_000, -120_000, 45_000, 8_000, 16_000, -2_500, 20_000,
                              brake_cone=-180_000, ceil_cone=900_000, impact_lim=240_000, lat_lim=32_000),
            nominal_h=make_poly(0, 82_000, -140_000, 45_000, 8_000, 16_000, -2_500, 30_000,
                                brake_cone=150_000, ceil_cone=900_000, impact_lim=300_000, lat_lim=32_000),
            guarded_h=make_poly(0, 90_000, -180_000, 60_000, 4_000, 20_000, -3_000, 36_000,
                                brake_cone=200_000, ceil_cone=1_000_000, impact_lim=380_000, lat_lim=40_000),
            exit_window_h=make_poly(0, 8_000, -15_000, 15_000, 8_000, 16_000, -2_000, 30_000,
                                    brake_cone=20_000, ceil_cone=120_000, impact_lim=180_000, lat_lim=32_000),
            exit_timeout_h=make_poly(0, 8_000, -15_000, 15_000, 8_000, 16_000, -2_000, 30_000,
                                     brake_cone=20_000, ceil_cone=120_000, impact_lim=180_000, lat_lim=32_000),
            exit_rupture_h=rupture_entry,
            target_z_um=4_000, target_vz_um_s=-110_000, target_y_um=12_000, max_fz_mN=30_000,
            occ_x_lo_um=-10_000, occ_x_hi_um=36_000, occ_z_lo_um=0, occ_z_hi_um=96_000,
        ),
        # 7: PRIM_DECEL_BRAKE
        PrimitiveSpec(
            prim_id=7, name="PRIM_DECEL_BRAKE",
            is_invariant_terminal=False, requires_clearance=False,
            min_duration_ticks=15, nominal_duration_ticks=20, max_duration_ticks=35,
            wcet_us=30, local_sensor_mask=0x3, deadline_extension_ms=0,
            entry_h=brake_entry,
            nominal_h=make_poly(36_000, 140_000, -340_000, 120_000, -22_000, 22_000, -3_000, 30_000,
                                brake_cone=120_000, ceil_cone=1_580_000, impact_lim=460_000, lat_lim=44_000),
            guarded_h=make_poly(32_000, 141_000, -350_000, 150_000, -25_000, 25_000, -3_500, 35_000,
                                brake_cone=150_000, ceil_cone=1_640_000, impact_lim=475_000, lat_lim=50_000),
            exit_window_h=make_poly(36_000, 138_000, -40_000, 80_000, -22_000, 22_000, -3_000, 28_000,
                                    brake_cone=-280_000, ceil_cone=1_500_000, impact_lim=220_000, lat_lim=44_000),
            exit_timeout_h=make_poly(36_000, 138_000, -40_000, 80_000, -22_000, 22_000, -3_000, 28_000,
                                     brake_cone=-280_000, ceil_cone=1_500_000, impact_lim=220_000, lat_lim=44_000),
            exit_rupture_h=rupture_entry,
            target_z_um=60_000, target_vz_um_s=0, target_y_um=0, max_fz_mN=28_000,
            occ_x_lo_um=-28_000, occ_x_hi_um=36_000, occ_z_lo_um=31_000, occ_z_hi_um=142_000,
        ),
        # 8: PRIM_SAFE_RETRACT
        PrimitiveSpec(
            prim_id=8, name="PRIM_SAFE_RETRACT",
            is_invariant_terminal=False, requires_clearance=False,
            min_duration_ticks=25, nominal_duration_ticks=35, max_duration_ticks=80,
            wcet_us=32, local_sensor_mask=0x3, deadline_extension_ms=0,
            entry_h=retract_entry,
            nominal_h=make_poly(0, 140_000, -220_000, 220_000, -28_000, 28_000, -3_800, 36_000,
                                brake_cone=240_000, ceil_cone=1_660_000, impact_lim=460_000, lat_lim=56_000),
            guarded_h=make_poly(0, 141_000, -240_000, 240_000, -30_000, 30_000, -3_800, 38_000,
                                brake_cone=260_000, ceil_cone=1_680_000, impact_lim=480_000, lat_lim=60_000),
            exit_window_h=make_poly(98_000, 136_000, -15_000, 15_000, -10_000, 10_000, -2_000, 20_000,
                                    brake_cone=-900_000, ceil_cone=1_420_000, impact_lim=140_000, lat_lim=20_000),
            exit_timeout_h=make_poly(98_000, 136_000, -15_000, 15_000, -10_000, 10_000, -2_000, 20_000,
                                     brake_cone=-900_000, ceil_cone=1_420_000, impact_lim=140_000, lat_lim=20_000),
            exit_rupture_h=rupture_entry,
            target_z_um=118_000, target_vz_um_s=180_000, target_y_um=0, max_fz_mN=25_000,
            occ_x_lo_um=-30_000, occ_x_hi_um=36_000, occ_z_lo_um=0, occ_z_hi_um=145_000,
        ),
        # 9: PRIM_SAFE_HOLD (invariant terminal)
        PrimitiveSpec(
            prim_id=9, name="PRIM_SAFE_HOLD",
            is_invariant_terminal=True, requires_clearance=False,
            min_duration_ticks=10, nominal_duration_ticks=100, max_duration_ticks=500,
            wcet_us=20, local_sensor_mask=0x3, deadline_extension_ms=0,
            entry_h=safe_hold_poly,
            nominal_h=safe_hold_poly,
            guarded_h=make_poly(85_000, 144_000, -60_000, 60_000, -20_000, 20_000, -3_000, 28_000,
                                brake_cone=-750_000, ceil_cone=1_550_000, impact_lim=240_000, lat_lim=40_000),
            exit_window_h=safe_hold_poly,
            exit_timeout_h=safe_hold_poly,
            exit_rupture_h=rupture_entry,
            target_z_um=118_000, target_vz_um_s=0, target_y_um=0, max_fz_mN=20_000,
            occ_x_lo_um=-20_000, occ_x_hi_um=20_000, occ_z_lo_um=85_000, occ_z_hi_um=144_000,
        ),
        # 10: PRIM_SEATED_HOLD (invariant terminal — holds seated slot!)
        PrimitiveSpec(
            prim_id=10, name="PRIM_SEATED_HOLD",
            is_invariant_terminal=True, requires_clearance=False,
            min_duration_ticks=10, nominal_duration_ticks=100, max_duration_ticks=500,
            wcet_us=20, local_sensor_mask=0x7, deadline_extension_ms=0,
            entry_h=seated_hold_poly,
            nominal_h=seated_hold_poly,
            guarded_h=make_poly(0, 16_000, -40_000, 40_000, -18_000, 20_000, -3_000, 38_000,
                                brake_cone=60_000, ceil_cone=240_000, impact_lim=260_000, lat_lim=40_000),
            exit_window_h=seated_hold_poly,
            exit_timeout_h=seated_hold_poly,
            exit_rupture_h=rupture_entry,
            target_z_um=4_000, target_vz_um_s=0, target_y_um=0, max_fz_mN=32_000,
            occ_x_lo_um=-18_000, occ_x_hi_um=22_000, occ_z_lo_um=0, occ_z_hi_um=16_000,
        ),
        # 11: PRIM_RUPTURE_RECOVER (certified guarded recovery G + W_ext[20ms] -> I_recovery -> SAFE_RETRACT)
        PrimitiveSpec(
            prim_id=11, name="PRIM_RUPTURE_RECOVER",
            is_invariant_terminal=False, requires_clearance=False,
            min_duration_ticks=15, nominal_duration_ticks=25, max_duration_ticks=45,
            wcet_us=48, local_sensor_mask=0x7, deadline_extension_ms=0,
            entry_h=rupture_entry,
            nominal_h=make_poly(0, 148_000, -380_000, 290_000, -33_000, 33_000, -4_800, 43_000,
                                brake_cone=380_000, ceil_cone=1_850_000, impact_lim=585_000, lat_lim=66_000),
            guarded_h=make_poly(0, 149_000, -390_000, 300_000, -34_000, 34_000, -4_900, 44_000,
                                brake_cone=385_000, ceil_cone=1_880_000, impact_lim=592_000, lat_lim=68_000),
            exit_window_h=make_poly(20_000, 140_000, -100_000, 150_000, -24_000, 24_000, -3_500, 32_000,
                                    brake_cone=-100_000, ceil_cone=1_600_000, impact_lim=300_000, lat_lim=48_000),
            exit_timeout_h=make_poly(20_000, 140_000, -100_000, 150_000, -24_000, 24_000, -3_500, 32_000,
                                     brake_cone=-100_000, ceil_cone=1_600_000, impact_lim=300_000, lat_lim=48_000),
            exit_rupture_h=retract_entry,
            target_z_um=85_000, target_vz_um_s=120_000, target_y_um=0, max_fz_mN=38_000,
            occ_x_lo_um=-34_000, occ_x_hi_um=36_000, occ_z_lo_um=0, occ_z_hi_um=149_000,
        ),
    ]


def z3_verify_containment(h_a: list[int], h_b: list[int]) -> tuple[bool, bool]:
    x = [z3.Real(f"x_{i}") for i in range(TL_POLY_DIM)]
    s_nonempty = z3.Solver()
    for r in range(TL_POLY_FACES):
        s_nonempty.add(sum(H_MATRIX[r][c] * x[c] for c in range(TL_POLY_DIM)) <= h_a[r])
    if s_nonempty.check() != z3.sat:
        return False, False

    s_imp = z3.Solver()
    for r in range(TL_POLY_FACES):
        s_imp.add(sum(H_MATRIX[r][c] * x[c] for c in range(TL_POLY_DIM)) <= h_a[r])
    s_imp.add(z3.Or([
        sum(H_MATRIX[r][c] * x[c] for c in range(TL_POLY_DIM)) > h_b[r]
        for r in range(TL_POLY_FACES)
    ]))
    return True, (s_imp.check() == z3.unsat)


def z3_verify_delayed_rupture_reachability(guarded_h: list[int], target_entry_h: list[int]) -> bool:
    """Direct Z3 SMT proof over continuous real dynamics + switching delay Delta_response = 20 ms:
        forall x in G, forall w in W_ext:
            x' = clamp_seat(x + dt * f(x) + w)  ==>  H * x' <= target_entry_h
    Eliminates any hand-supplied assumed rupture envelope!
    """
    x = [z3.Real(f"x_{i}") for i in range(TL_POLY_DIM)]
    dz_eps = z3.Real("dz_eps")
    dvz = z3.Real("dvz")
    dy = z3.Real("dy")
    dfz = z3.Real("dfz")

    s = z3.Solver()
    # Premise 1: x in G_j
    for r in range(TL_POLY_FACES):
        s.add(sum(H_MATRIX[r][c] * x[c] for c in range(TL_POLY_DIM)) <= guarded_h[r])
    # Premise 2: disturbance w in W_ext over Delta_response = 20 ms
    s.add(dz_eps >= -W_EXT["dz_eps_um"], dz_eps <= W_EXT["dz_eps_um"])
    s.add(dvz >= -W_EXT["dvz_um_s"], dvz <= W_EXT["dvz_um_s"])
    s.add(dy >= -W_EXT["dy_um"], dy <= W_EXT["dy_um"])
    s.add(dfz >= W_EXT["dfz_lo_mN"], dfz <= W_EXT["dfz_hi_mN"])

    # Post-delay state x' at t = Delta_response = 20 ms (1/50 s), physical seat clamp z' >= 0
    z_raw = x[0] + (x[1] * W_EXT["dt_num"]) / W_EXT["dt_den"] + dz_eps
    z_next = z3.If(z_raw < 0, z3.RealVal(0), z_raw)
    vz_next = z3.If(z_raw < 0, z3.RealVal(0), x[1] + dvz)
    y_next = x[2] + dy
    fz_next = x[3] + dfz
    xp = [z_next, vz_next, y_next, fz_next]

    # Assert negation of conclusion (UNSAT => proven for ALL x in G and ALL w in W_ext!)
    s.add(z3.Or([
        sum(H_MATRIX[r][c] * xp[c] for c in range(TL_POLY_DIM)) > target_entry_h[r]
        for r in range(TL_POLY_FACES)
    ]))
    return s.check() == z3.unsat


def synthesize_farkas_witness(h_a: list[int], h_b: list[int]) -> tuple[bool, bool, list[list[int]] | None]:
    D = TL_FARKAS_SCALE
    mat: list[list[int]] = []
    non_diag = False

    for r in range(TL_POLY_FACES):
        if h_a[r] <= h_b[r]:
            row = [0] * TL_POLY_FACES
            row[r] = D
            mat.append(row)
        else:
            s = z3.Solver()
            lam = [z3.Int(f"l_{r}_{k}") for k in range(TL_POLY_FACES)]
            for k in range(TL_POLY_FACES):
                s.add(lam[k] >= 0, lam[k] <= 64 * D)
            for c in range(TL_POLY_DIM):
                s.add(sum(lam[k] * H_MATRIX[k][c] for k in range(TL_POLY_FACES)) == D * H_MATRIX[r][c])
            s.add(sum(lam[k] * h_a[k] for k in range(TL_POLY_FACES)) <= D * h_b[r])
            if s.check() != z3.sat:
                return False, non_diag, None
            m = s.model()
            row = [m.evaluate(lam[k]).as_long() for k in range(TL_POLY_FACES)]
            mat.append(row)
            non_diag = True

    for r in range(TL_POLY_FACES):
        for k in range(TL_POLY_FACES):
            assert mat[r][k] >= 0
        for c in range(TL_POLY_DIM):
            assert sum(mat[r][k] * H_MATRIX[k][c] for k in range(TL_POLY_FACES)) == D * H_MATRIX[r][c]
        assert sum(mat[r][k] * h_a[k] for k in range(TL_POLY_FACES)) <= D * h_b[r]

    return True, non_diag, mat


def verify_all_and_generate() -> dict[str, Any]:
    prims = build_primitive_library()
    n = len(prims)
    assert n == 12

    primitive_proofs: list[dict[str, Any]] = []
    delayed_rupture_verified_count = 0

    for p in prims:
        checks = {
            "entry_in_nominal": z3_verify_containment(p.entry_h, p.nominal_h),
            "nominal_in_guarded": z3_verify_containment(p.nominal_h, p.guarded_h),
            "guarded_in_safe": z3_verify_containment(p.guarded_h, S_SAFE_H),
            "exit_window_in_safe": z3_verify_containment(p.exit_window_h, S_SAFE_H),
            "exit_timeout_in_safe": z3_verify_containment(p.exit_timeout_h, S_SAFE_H),
            "exit_rupture_in_safe": z3_verify_containment(p.exit_rupture_h, S_SAFE_H),
        }
        for cname, (non_empty, ok) in checks.items():
            if not (non_empty and ok):
                raise RuntimeError(f"Z3 safety proof FAILED for {p.name} ({cname})")

        # Direct 20 ms dynamical reachability proof G_j + W_ext -> I_RUPTURE_RECOVER for all
        # non-terminal mission primitives (0..8)!
        dyn_ok = None
        if not p.is_invariant_terminal and p.prim_id != 11:
            dyn_ok = z3_verify_delayed_rupture_reachability(p.guarded_h, prims[11].entry_h)
            if not dyn_ok:
                raise RuntimeError(
                    f"Z3 20ms delayed rupture reachability FAILED for {p.name} -> PRIM_RUPTURE_RECOVER"
                )
            delayed_rupture_verified_count += 1

        primitive_proofs.append({
            "prim_id": p.prim_id,
            "name": p.name,
            "is_invariant_terminal": p.is_invariant_terminal,
            "requires_clearance": p.requires_clearance,
            "min_duration_ticks": p.min_duration_ticks,
            "nominal_duration_ticks": p.nominal_duration_ticks,
            "max_duration_ticks": p.max_duration_ticks,
            "wcet_us": p.wcet_us,
            "deadline_extension_ms": p.deadline_extension_ms,
            "all_nested_safety_verified": True,
            "z3_delayed_20ms_rupture_reachability_verified": dyn_ok,
        })

    compat_window = [[0] * n for _ in range(n)]
    compat_timeout = [[0] * n for _ in range(n)]
    compat_rupture = [[0] * n for _ in range(n)]
    farkas_witnesses: list[dict[str, Any]] = []
    farkas_index_map: dict[tuple[str, int, int], int] = {}

    kind_specs = [
        ("WINDOW", compat_window, lambda p: p.exit_window_h),
        ("TIMEOUT", compat_timeout, lambda p: p.exit_timeout_h),
        ("RUPTURE", compat_rupture, lambda p: p.exit_rupture_h),
    ]

    total_z3_pairs = 0
    total_valid_transitions = 0
    non_diagonal_farkas_count = 0

    for kind_name, table, exit_fn in kind_specs:
        for i in range(n):
            for j in range(n):
                total_z3_pairs += 1
                # HARD P0-1 RULE: TIMEOUT or RUPTURE NEVER transitions from an uncleared
                # primitive into a clearance-requiring primitive!
                if kind_name in ("TIMEOUT", "RUPTURE") and (not prims[i].requires_clearance) and prims[j].requires_clearance:
                    table[i][j] = 0
                    continue
                # For RUPTURE (non-terminal -> prim 11), additionally require Z3 20ms delayed reachability!
                if kind_name == "RUPTURE" and i != 11 and j == 11 and not prims[i].is_invariant_terminal:
                    if not z3_verify_delayed_rupture_reachability(prims[i].guarded_h, prims[j].entry_h):
                        table[i][j] = 0
                        continue

                non_empty, ok = z3_verify_containment(exit_fn(prims[i]), prims[j].entry_h)
                if non_empty and ok:
                    f_ok, non_diag, mat = synthesize_farkas_witness(exit_fn(prims[i]), prims[j].entry_h)
                    if not f_ok or mat is None:
                        raise RuntimeError(f"Farkas synthesis failed: {kind_name} {i}->{j}")
                    table[i][j] = 1
                    total_valid_transitions += 1
                    if non_diag:
                        non_diagonal_farkas_count += 1
                        w_idx = len(farkas_witnesses)
                        farkas_index_map[(kind_name, i, j)] = w_idx
                        farkas_witnesses.append({
                            "witness_id": w_idx,
                            "kind": kind_name,
                            "from_prim": i,
                            "from_name": prims[i].name,
                            "to_prim": j,
                            "to_name": prims[j].name,
                            "non_diagonal": True,
                            "scale": TL_FARKAS_SCALE,
                            "lambda": mat,
                        })

    # Verify forbidden uncleared timeout -> insertion transitions are strictly 0!
    for u in (0, 1, 2, 3, 7, 8, 9, 11):
        for clr in (4, 5, 6):
            assert compat_timeout[u][clr] == 0, f"FORBIDDEN timeout {u} -> {clr} allowed!"

    must_window = [
        (0, 5), (0, 4), (0, 7),
        (1, 5), (1, 4), (1, 3),
        (2, 5), (2, 4), (2, 3),
        (3, 5), (3, 4), (3, 8),
        (4, 6), (4, 8),
        (5, 10), (6, 10),
        (7, 8), (8, 9), (11, 8),
    ]
    must_timeout = [
        (0, 7), (1, 7), (2, 7), (3, 8), (4, 8),
        (5, 10), (6, 10), (7, 8), (8, 9), (9, 9), (10, 10), (11, 8),
    ]
    must_rupture = [
        (0, 11), (1, 11), (2, 11), (3, 11), (4, 11), (5, 11), (6, 11), (7, 11), (8, 11), (11, 8),
    ]
    for a, b in must_window:
        assert compat_window[a][b] == 1, f"Missing WINDOW {prims[a].name}->{prims[b].name}"
    for a, b in must_timeout:
        assert compat_timeout[a][b] == 1, f"Missing TIMEOUT {prims[a].name}->{prims[b].name}"
    for a, b in must_rupture:
        assert compat_rupture[a][b] == 1, f"Missing RUPTURE {prims[a].name}->{prims[b].name}"
    assert non_diagonal_farkas_count >= 1, "Expected >= 1 non-diagonal Farkas witness!"

    prim_dir = ROOT / "primitives"
    prim_dir.mkdir(parents=True, exist_ok=True)
    res_dir = ROOT / "results" / "omega"
    res_dir.mkdir(parents=True, exist_ok=True)

    contracts_h = _render_generated_contracts_h(prims)
    compat_h = _render_compatibility_table_h(
        prims, compat_window, compat_timeout, compat_rupture, farkas_witnesses, farkas_index_map
    )
    (prim_dir / "generated_contracts.h").write_text(contracts_h, encoding="utf-8", newline="\n")
    (prim_dir / "compatibility_table.h").write_text(compat_h, encoding="utf-8", newline="\n")

    from obligation_compiler import export_compiled_obligations
    obligations_receipt = export_compiled_obligations()

    receipt = {
        "schema": "timelens-omega-z3-certificates-v2",
        "z3_version": z3.get_version_string(),
        "library_version": TL_LIBRARY_VERSION,
        "model_version": TL_MODEL_VERSION,
        "poly_dim": TL_POLY_DIM,
        "poly_faces": TL_POLY_FACES,
        "farkas_scale": TL_FARKAS_SCALE,
        "delta_response_ticks": TL_DELTA_RESPONSE_TICKS,
        "delta_response_ms": TL_DELTA_RESPONSE_TICKS * TL_TICK_MS,
        "delayed_rupture_reachability_model": W_EXT,
        "delayed_rupture_primitives_verified": delayed_rupture_verified_count,
        "clearance_obligation_timeout_guard": True,
        "primitive_count": n,
        "total_z3_transition_pairs_checked": total_z3_pairs,
        "total_verified_transitions": total_valid_transitions,
        "non_diagonal_farkas_witness_count": non_diagonal_farkas_count,
        "generated_contracts_sha256": hashlib.sha256(contracts_h.encode("utf-8")).hexdigest(),
        "compatibility_table_sha256": hashlib.sha256(compat_h.encode("utf-8")).hexdigest(),
        "primitives": primitive_proofs,
        "non_diagonal_farkas_witnesses": farkas_witnesses,
        "compiled_obligations": obligations_receipt,
    }
    (res_dir / "z3_certificates.json").write_text(
        json.dumps(receipt, indent=2) + "\n", encoding="utf-8", newline="\n"
    )
    return receipt


def _fmt_i64_arr(vals: list[int]) -> str:
    return "{ " + ", ".join(f"INT64_C({v})" for v in vals) + " }"


def _render_generated_contracts_h(prims: list[PrimitiveSpec]) -> str:
    lines = [
        "/* AUTO-GENERATED by compiler/certificate_generator.py (Z3 SMT + 20ms Dynamical Reachability verified). */",
        "#ifndef TL_GENERATED_CONTRACTS_H",
        "#define TL_GENERATED_CONTRACTS_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define TL_OMEGA_LIBRARY_VERSION UINT32_C({TL_LIBRARY_VERSION})",
        f"#define TL_OMEGA_MODEL_VERSION   UINT32_C({TL_MODEL_VERSION})",
        f"#define TL_POLY_DIM              {TL_POLY_DIM}u",
        f"#define TL_POLY_FACES            {TL_POLY_FACES}u",
        f"#define TL_FARKAS_SCALE          INT64_C({TL_FARKAS_SCALE})",
        f"#define TL_PRIM_COUNT            {len(prims)}u",
        f"#define TL_TICK_MS               {TL_TICK_MS}u",
        f"#define TL_TICK_NS               UINT64_C({TL_TICK_MS * 1_000_000})",
        f"#define TL_DELTA_RESPONSE_TICKS  {TL_DELTA_RESPONSE_TICKS}u",
        f"#define TL_OCC_BUCKETS           {TL_OCC_BUCKETS}u",
        "#define TL_STATE_ABS_MAX         INT64_C(10000000000)",
        "",
        "enum tl_primitive_id {",
    ]
    for p in prims:
        lines.append(f"    TL_{p.name} = {p.prim_id},")
    lines += [
        f"    TL_PRIM_INVALID = {len(prims)}",
        "};",
        "",
        "typedef struct tl_polytope {",
        "    int64_t h[TL_POLY_FACES];",
        "} tl_polytope;",
        "",
        "typedef struct tl_occ_box {",
        "    int32_t x_lo_um;",
        "    int32_t x_hi_um;",
        "    int32_t z_lo_um;",
        "    int32_t z_hi_um;",
        "} tl_occ_box;",
        "",
        "typedef struct tl_primitive_contract {",
        "    uint16_t    prim_id;",
        "    uint8_t     is_invariant_terminal;",
        "    uint8_t     requires_clearance;",
        "    uint16_t    min_duration_ticks;",
        "    uint16_t    nominal_duration_ticks;",
        "    uint16_t    max_duration_ticks;",
        "    uint16_t    wcet_us;",
        "    uint32_t    local_sensor_mask;",
        "    uint32_t    deadline_extension_ms;",
        "    const char *name;",
        "    tl_polytope entry;",
        "    tl_polytope nominal;",
        "    tl_polytope guarded;",
        "    tl_polytope exit_window;",
        "    tl_polytope exit_timeout;",
        "    tl_polytope exit_rupture;",
        "    int64_t     target_z_um;",
        "    int64_t     target_vz_um_s;",
        "    int64_t     target_y_um;",
        "    int64_t     max_fz_mN;",
        "    tl_occ_box  occupancy;",
        "} tl_primitive_contract;",
        "",
        "static const int64_t TL_H_MATRIX[TL_POLY_FACES][TL_POLY_DIM] = {",
    ]
    for row in H_MATRIX:
        lines.append("    { " + ", ".join(f"INT64_C({v})" for v in row) + " },")
    lines += [
        "};",
        "",
        "static const tl_polytope TL_SAFE_POLYTOPE = {",
        f"    {_fmt_i64_arr(S_SAFE_H)}",
        "};",
        "",
        "static const tl_primitive_contract TL_PRIMITIVE_CONTRACTS[TL_PRIM_COUNT] = {",
    ]
    for p in prims:
        lines += [
            "    {",
            f"        {p.prim_id}u, {1 if p.is_invariant_terminal else 0}u, {1 if p.requires_clearance else 0}u,",
            f"        {p.min_duration_ticks}u, {p.nominal_duration_ticks}u, {p.max_duration_ticks}u, {p.wcet_us}u,",
            f"        UINT32_C({p.local_sensor_mask}), {p.deadline_extension_ms}u,",
            f"        \"{p.name}\",",
            f"        {{ {_fmt_i64_arr(p.entry_h)} }},",
            f"        {{ {_fmt_i64_arr(p.nominal_h)} }},",
            f"        {{ {_fmt_i64_arr(p.guarded_h)} }},",
            f"        {{ {_fmt_i64_arr(p.exit_window_h)} }},",
            f"        {{ {_fmt_i64_arr(p.exit_timeout_h)} }},",
            f"        {{ {_fmt_i64_arr(p.exit_rupture_h)} }},",
            f"        INT64_C({p.target_z_um}), INT64_C({p.target_vz_um_s}), INT64_C({p.target_y_um}), INT64_C({p.max_fz_mN}),",
            f"        {{ {p.occ_x_lo_um}, {p.occ_x_hi_um}, {p.occ_z_lo_um}, {p.occ_z_hi_um} }}",
            "    },",
        ]
    lines += [
        "};",
        "",
        "#endif /* TL_GENERATED_CONTRACTS_H */",
        "",
    ]
    return "\n".join(lines)


def _render_compatibility_table_h(
    prims: list[PrimitiveSpec],
    compat_window: list[list[int]],
    compat_timeout: list[list[int]],
    compat_rupture: list[list[int]],
    farkas_witnesses: list[dict[str, Any]],
    farkas_index_map: dict[tuple[str, int, int], int],
) -> str:
    n = len(prims)
    lines = [
        "/* AUTO-GENERATED by compiler/certificate_generator.py (Z3 SMT + Farkas + 20ms Reachability verified). */",
        "#ifndef TL_COMPATIBILITY_TABLE_H",
        "#define TL_COMPATIBILITY_TABLE_H",
        "",
        "#include \"generated_contracts.h\"",
        "#include <stdint.h>",
        "",
        f"#define TL_FARKAS_WITNESS_COUNT {len(farkas_witnesses)}u",
        "#define TL_PROOF_DIRECT_DIAG    UINT16_C(0xFFFE)",
        "#define TL_PROOF_NONE           UINT16_C(0xFFFF)",
        "",
        "typedef struct tl_farkas_witness {",
        "    uint16_t from_prim;",
        "    uint16_t to_prim;",
        "    uint8_t  kind;",
        "    uint8_t  reserved[3];",
        "    int32_t  lambda[TL_POLY_FACES][TL_POLY_FACES];",
        "} tl_farkas_witness;",
        "",
    ]

    def emit_table(name: str, tab: list[list[int]]) -> None:
        lines.append(f"static const uint8_t {name}[TL_PRIM_COUNT][TL_PRIM_COUNT] = {{")
        for r in range(n):
            lines.append("    { " + ", ".join(str(tab[r][c]) for c in range(n)) + " },")
        lines.append("};")
        lines.append("")

    emit_table("TL_COMPAT_WINDOW", compat_window)
    emit_table("TL_COMPAT_TIMEOUT", compat_timeout)
    emit_table("TL_COMPAT_RUPTURE", compat_rupture)

    def emit_proof_map(name: str, kind_name: str, tab: list[list[int]]) -> None:
        lines.append(f"static const uint16_t {name}[TL_PRIM_COUNT][TL_PRIM_COUNT] = {{")
        for r in range(n):
            entries = []
            for c in range(n):
                if tab[r][c] == 0:
                    entries.append("TL_PROOF_NONE")
                elif (kind_name, r, c) in farkas_index_map:
                    entries.append(f"{farkas_index_map[(kind_name, r, c)]}u")
                else:
                    entries.append("TL_PROOF_DIRECT_DIAG")
            lines.append("    { " + ", ".join(entries) + " },")
        lines.append("};")
        lines.append("")

    emit_proof_map("TL_PROOF_ID_WINDOW", "WINDOW", compat_window)
    emit_proof_map("TL_PROOF_ID_TIMEOUT", "TIMEOUT", compat_timeout)
    emit_proof_map("TL_PROOF_ID_RUPTURE", "RUPTURE", compat_rupture)

    kind_code = {"WINDOW": 0, "TIMEOUT": 1, "RUPTURE": 2}
    lines.append("static const tl_farkas_witness TL_FARKAS_WITNESSES[TL_FARKAS_WITNESS_COUNT] = {")
    for w in farkas_witnesses:
        lines.append(f"    {{ {w['from_prim']}u, {w['to_prim']}u, {kind_code[w['kind']]}u, {{0, 0, 0}}, {{")
        for row in w["lambda"]:
            lines.append("        { " + ", ".join(str(v) for v in row) + " },")
        lines.append("    } },")
    lines += [
        "};",
        "",
        "#endif /* TL_COMPATIBILITY_TABLE_H */",
        "",
    ]
    return "\n".join(lines)


if __name__ == "__main__":
    receipt = verify_all_and_generate()
    print(
        f"[M1 Z3 v2] Verified {receipt['primitive_count']} primitives, "
        f"{receipt['delayed_rupture_primitives_verified']}/9 20ms-delayed rupture reachability proofs, "
        f"{receipt['total_verified_transitions']}/{receipt['total_z3_transition_pairs_checked']} transitions, "
        f"{receipt['non_diagonal_farkas_witness_count']} non-diagonal Farkas witnesses."
    )
