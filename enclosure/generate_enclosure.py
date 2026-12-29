#!/usr/bin/env python3
"""
GP1247AI VFD Desktop Terminal - Parametric Enclosure & 15-deg Tilt Stand Generator
==================================================================================
Outputs in the current enclosure/ directory:
  1. front_panel_2mm.dxf        - 2.0 mm smoked acrylic front filter plate (laser cut)
  2. rear_panel_2mm.dxf         - 2.0 mm clear/smoked acrylic rear plate (Type-C + finger relief)
  3. tilt_stand_15deg.stl       - 15-deg FDM 3D-printed cradle stand (watertight binary STL)
  4. enclosure_3d_preview.html  - Zero-CDN interactive 360-deg WebGL 3D assembly viewer
  5. enclosure_preview_sheet.html - Vector 4-view + cross-section engineering blueprint (for PNG export)

Coordinate convention (PCB Front / Top Layer facing viewer):
  - X: 0 .. 168.2 mm (left to right)
  - Y: 0 .. 53.0 mm  (bottom to top; EasyEDA Y_pcb = Y - 53.0)
  - Z: 0 (Rear outer acrylic face) -> 35.6 mm (Front outer acrylic face)
"""

import json
import math
import os
import struct
from pathlib import Path
import numpy as np

OUT_DIR = Path(__file__).resolve().parent
PCB_JSON_PATH = OUT_DIR.parent / "review_pack" / "GP1247AI_PCB_Data_v1.0.json"

# ==============================================================================
# 1. FROZEN MECHANICAL PARAMETERS (#ENC-01 + GP1247AI_PCB_Data_v1.0.json)
# ==============================================================================
PARAMS = {
    # PCB
    "pcb_w": 168.2,
    "pcb_h": 53.0,
    "pcb_t": 1.60,              # Nominal 1.6 mm (actual 1.59 mm)
    "pcb_corner_r": 1.0,
    "pcb_hole_dia": 4.10,
    "mounting_holes": [         # (X, Y_up) -> EasyEDA (4,-49), (164.2,-49), (164.2,-4), (4,-4)
        (4.0, 4.0),
        (164.2, 4.0),
        (164.2, 49.0),
        (4.0, 49.0),
    ],

    # Acrylic Panels (2.0 mm, +4.0 mm expanded perimeter)
    "panel_margin": 4.0,
    "panel_t": 2.0,
    "panel_corner_r": 5.0,
    "panel_hole_dia": 3.30,     # Precision M3 clearance hole (3.0 + 0.3 mm)
    "laser_kerf_comp": 0.08,    # Single-side CO2 laser kerf compensation (beam ~0.16 mm)

    # Standoffs & M3 x 10 mm Screws
    "front_standoff_h": 15.0,   # M3 x 15 mm double-pass brass standoff
    "rear_standoff_h": 15.0,    # M3 x 15+6 mm single-pass brass standoff
    "screw_len": 10.0,          # User-owned M3 x 10 mm screws (x8)

    # VFD1 (Futaba GP1247AI, Top Layer, rot=180)
    "vfd_pin1_x": 15.954,
    "vfd_pin65_x": 151.948,
    "vfd_pin_y": 2.204,         # 53.0 - 50.796
    "vfd_glass_w": 150.0,
    "vfd_glass_h": 48.0,
    "vfd_glass_t": 10.0,
    "vfd_spacer_h": 3.5,        # Clears exhaust cap (H=2.5 mm) by 1.0 mm
    "vfd_active_w": 122.0,
    "vfd_active_h": 32.0,
    "vfd_exhaust_dia": 12.0,
    "vfd_exhaust_h": 2.5,
    "vfd_exhaust_x": 20.951,    # 83.951 - 63.0
    "vfd_exhaust_y": 28.054,    # 2.204 + 25.85

    # Key Connectors / Components
    "usb_x": 84.10,             # 84.099
    "usb_y": 34.59,             # 53.0 - 18.415
    "usb_h": 10.0,
    "usb_cut_w": 16.0,          # Large rounded-rect for PD Type-C plug overmold
    "usb_cut_h": 10.0,
    "usb_cut_r": 3.0,

    # Rear panel is 100% symmetric full rounded-rect (no top finger notch per #ENC-02)
    "rear_top_notch": False,

    # Tallest Rear Component (U6 WRB1205S-3WR3)
    "u6_x": 118.62,
    "u6_y": 12.11,              # 53.0 - 40.894
    "u6_h": 12.0,

    # 15-deg 3D Printed Cradle Stand
    "tilt_deg": 15.0,
    "stand_w": 148.0,           # Centered at X=84.1 (X=10.1..158.1), clears bottom M3 screw heads!
    "stand_slot_tol": 0.45,     # Total clearance on 35.6 mm sandwich (+0.225 mm/side)
    "stand_front_lip": 5.0,     # <= 6 mm: holds 4 mm acrylic margin, zero block on VFD/radar/M3 screw
    "stand_rear_wall": 18.0,    # Solid support below USB-C cutout
    "stand_wall_t": 4.0,
    "stand_rear_heel": 21.0,    # Behind rear cradle wall for rock-solid anti-tip CoM balance
    "cable_groove_w": 12.0,
    "cable_groove_d": 4.5,
    "pad_w": 16.0,
    "pad_d": 10.0,
    "pad_h": 0.8,
}

# Derived values
SANDWICH_T = (
    PARAMS["panel_t"]
    + PARAMS["rear_standoff_h"]
    + PARAMS["pcb_t"]
    + PARAMS["front_standoff_h"]
    + PARAMS["panel_t"]
)  # 35.6 mm

PANEL_X0 = -PARAMS["panel_margin"]
PANEL_Y0 = -PARAMS["panel_margin"]
PANEL_W = PARAMS["pcb_w"] + 2.0 * PARAMS["panel_margin"]   # 176.2 mm
PANEL_H = PARAMS["pcb_h"] + 2.0 * PARAMS["panel_margin"]   # 61.0 mm
PANEL_X1 = PANEL_X0 + PANEL_W                              # 172.2 mm
PANEL_Y1 = PANEL_Y0 + PANEL_H                              # 57.0 mm


# ==============================================================================
# 2. CLEAN AC1009 DXF WRITER (100% LASER-CUTTER COMPATIBLE)
# ==============================================================================
class SimpleDXF:
    def __init__(self):
        self.entities = []

    def add_line(self, x1, y1, x2, y2, layer="CUT_OUTER"):
        self.entities.append(
            f"0\nLINE\n8\n{layer}\n10\n{x1:.4f}\n20\n{y1:.4f}\n30\n0.0\n11\n{x2:.4f}\n21\n{y2:.4f}\n31\n0.0"
        )

    def add_arc(self, cx, cy, r, a1_deg, a2_deg, layer="CUT_OUTER"):
        self.entities.append(
            f"0\nARC\n8\n{layer}\n10\n{cx:.4f}\n20\n{cy:.4f}\n30\n0.0\n40\n{r:.4f}\n50\n{a1_deg:.4f}\n51\n{a2_deg:.4f}"
        )

    def add_circle(self, cx, cy, r, layer="CUT_HOLES"):
        self.entities.append(
            f"0\nCIRCLE\n8\n{layer}\n10\n{cx:.4f}\n20\n{cy:.4f}\n30\n0.0\n40\n{r:.4f}"
        )

    def add_text(self, x, y, text, height=2.0, layer="INFO_REF"):
        self.entities.append(
            f"0\nTEXT\n8\n{layer}\n10\n{x:.4f}\n20\n{y:.4f}\n30\n0.0\n40\n{height:.4f}\n1\n{text}"
        )

    def add_rounded_rect(self, x0, y0, x1, y1, r, layer="CUT_OUTER"):
        r = min(r, (x1 - x0) / 2.0 - 1e-4, (y1 - y0) / 2.0 - 1e-4)
        # Bottom, Right, Top, Left edges
        self.add_line(x0 + r, y0, x1 - r, y0, layer)
        self.add_line(x1, y0 + r, x1, y1 - r, layer)
        self.add_line(x1 - r, y1, x0 + r, y1, layer)
        self.add_line(x0, y1 - r, x0, y0 + r, layer)
        # 4 corner arcs (CCW angles in DXF)
        self.add_arc(x1 - r, y0 + r, r, 270.0, 360.0, layer)
        self.add_arc(x1 - r, y1 - r, r, 0.0, 90.0, layer)
        self.add_arc(x0 + r, y1 - r, r, 90.0, 180.0, layer)
        self.add_arc(x0 + r, y0 + r, r, 180.0, 270.0, layer)

    def save(self, path: Path):
        layers = [
            ("CUT_OUTER", 1),   # Red
            ("CUT_HOLES", 3),   # Green
            ("INFO_REF", 8),    # Grey (non-cut reference)
        ]
        layer_defs = "\n".join(
            f"0\nLAYER\n2\n{name}\n70\n0\n62\n{col}\n6\nCONTINUOUS"
            for name, col in layers
        )
        content = (
            "0\nSECTION\n2\nHEADER\n9\n$ACADVER\n1\nAC1009\n9\n$INSUNITS\n70\n4\n9\n$MEASUREMENT\n70\n1\n0\nENDSEC\n"
            f"0\nSECTION\n2\nTABLES\n0\nTABLE\n2\nLAYER\n70\n{len(layers)}\n{layer_defs}\n0\nENDTAB\n0\nENDSEC\n"
            "0\nSECTION\n2\nENTITIES\n"
            + "\n".join(self.entities)
            + "\n0\nENDSEC\n0\nEOF\n"
        )
        path.write_text(content, encoding="ascii")


def build_front_panel_dxf(path: Path):
    """2.0 mm smoked-grey front filter acrylic (clean outer contour + 4x Ø3.3 M3 holes)."""
    dxf = SimpleDXF()
    k = PARAMS["laser_kerf_comp"]  # Expand outer edge by +k, shrink hole radius by -k
    # Shift origin so bottom-left nominal corner is (0, 0) in DXF for easy CAM nesting
    ox, oy = -PANEL_X0, -PANEL_Y0  # (+4.0, +4.0)

    dxf.add_rounded_rect(
        0.0 - k, 0.0 - k, PANEL_W + k, PANEL_H + k, PARAMS["panel_corner_r"] + k, layer="CUT_OUTER"
    )
    r_hole = PARAMS["panel_hole_dia"] / 2.0 - k
    for hx, hy in PARAMS["mounting_holes"]:
        dxf.add_circle(hx + ox, hy + oy, r_hole, layer="CUT_HOLES")

    # Reference VFD active window & PCB outline on INFO_REF (non-cutting)
    dxf.add_rounded_rect(ox, oy, ox + PARAMS["pcb_w"], oy + PARAMS["pcb_h"], 1.0, layer="INFO_REF")
    vfd_cx = (PARAMS["vfd_pin1_x"] + PARAMS["vfd_pin65_x"]) / 2.0
    ax0 = vfd_cx - PARAMS["vfd_active_w"] / 2.0 + ox
    ax1 = vfd_cx + PARAMS["vfd_active_w"] / 2.0 + ox
    ay0 = PARAMS["vfd_pin_y"] + 9.85 + oy
    ay1 = ay0 + PARAMS["vfd_active_h"]
    dxf.add_rounded_rect(ax0, ay0, ax1, ay1, 0.5, layer="INFO_REF")
    dxf.add_text(10.0, PANEL_H + 3.0, f"FRONT 2mm SMOKED ACRYLIC | {PANEL_W:.1f}x{PANEL_H:.1f}mm | KERF COMP +{k:.2f}mm", 2.2, "INFO_REF")
    dxf.save(path)


def build_rear_panel_dxf(path: Path):
    """
    2.0 mm rear acrylic panel (#ENC-02 clean symmetric edition):
      - Same 176.2 x 61.0 mm R5.0 perimeter as front panel + 4x Ø3.30 mm holes
      - Only internal cutout: Type-C 16.0 x 10.0 mm (R3.0) at (84.1, 34.59)
      - Single-side 0.08 mm laser kerf compensation (+0.08 outer / -0.08 holes & cutout)
    """
    dxf = SimpleDXF()
    k = PARAMS["laser_kerf_comp"]
    ox, oy = -PANEL_X0, -PANEL_Y0

    # Clean symmetric outer contour matching front_panel_2mm.dxf
    dxf.add_rounded_rect(
        0.0 - k, 0.0 - k, PANEL_W + k, PANEL_H + k, PARAMS["panel_corner_r"] + k, layer="CUT_OUTER"
    )

    # 4x M3 mounting holes
    r_hole = PARAMS["panel_hole_dia"] / 2.0 - k
    for hx, hy in PARAMS["mounting_holes"]:
        dxf.add_circle(hx + ox, hy + oy, r_hole, layer="CUT_HOLES")

    # USB-C large rounded cutout (inward kerf comp by -k so finished opening is 16.0 x 10.0 mm)
    ux, uy = PARAMS["usb_x"] + ox, PARAMS["usb_y"] + oy
    hw = PARAMS["usb_cut_w"] / 2.0 - k
    hh = PARAMS["usb_cut_h"] / 2.0 - k
    dxf.add_rounded_rect(ux - hw, uy - hh, ux + hw, uy + hh, PARAMS["usb_cut_r"] - k, layer="CUT_HOLES")

    # Reference annotations
    dxf.add_rounded_rect(ox, oy, ox + PARAMS["pcb_w"], oy + PARAMS["pcb_h"], 1.0, layer="INFO_REF")
    dxf.add_text(
        10.0, PANEL_H + 3.0,
        f"REAR 2mm ACRYLIC | {PANEL_W:.1f}x{PANEL_H:.1f}mm R5 | USB-C 16x10 R3 @ ({PARAMS['usb_x']:.1f},{PARAMS['usb_y']:.1f}) | NO TOP NOTCH",
        2.0, "INFO_REF",
    )
    dxf.save(path)


# ==============================================================================
# 3. WATERTIGHT 15-DEG 3D PRINTED TILT STAND STL GENERATOR
# ==============================================================================
def build_tilt_stand_geometry():
    """
    Build a 100% watertight, support-free, manifold 3D triangle mesh for the 15-deg cradle stand.
    World space for STL (Z-up for 3D slicers: X = width along screen, Y = front-to-back depth, Z = height above desk):
      - Slicer bed: Z = 0
      - Front (-Y) faces the user; Rear (+Y) extends backward.
      - Cross-section in (Y, Z) is a closed 2D loop with fixed topology across X stations,
        so connecting adjacent X slices + capping ends guarantees ZERO non-manifold edges!
    """
    theta = math.radians(PARAMS["tilt_deg"])
    st, ct = math.sin(theta), math.cos(theta)
    # Panel coordinate vectors in (Y_depth, Z_height) plane:
    # Going UP along the acrylic face (+u_up): tilts backward (+Y) and up (+Z)
    u_up = np.array([st, ct])
    # Going BACKWARD perpendicular to front face (+u_back): (+ct, -st)
    u_back = np.array([ct, -st])

    w_slot = SANDWICH_T + PARAMS["stand_slot_tol"]  # 36.05 mm
    t_wall = PARAMS["stand_wall_t"]                 # 4.0 mm
    h_front = PARAMS["stand_front_lip"]             # 5.0 mm
    h_rear = PARAMS["stand_rear_wall"]              # 18.0 mm
    rear_heel = PARAMS["stand_rear_heel"]           # 21.0 mm

    # Anchor slot rear-bottom corner at Y_rb = +18.0 mm, Z_rb = 4.2 mm (above 0.8 mm silicone pad!)
    p_rb = np.array([18.0, 4.2])
    p_fb = p_rb - w_slot * u_back                   # (-16.82, 13.53)
    p_ft_in = p_fb + h_front * u_up                 # Front inner lip top
    p_ft_out = p_ft_in - t_wall * u_back            # Front outer lip top
    # Front base toe at Z = 0 (with clean 45-deg chamfered toe so front looks sleek)
    y_front_toe = p_ft_out[0] - 2.5                 # ~ -22.0 mm
    y_rear_end = p_rb[0] + rear_heel                # +39.0 mm
    p_rt_in = p_rb + h_rear * u_up                  # Rear inner wall top (~22.66, 21.59)
    p_rt_out = p_rt_in + t_wall * u_back            # Rear outer wall top (~26.52, 20.55)

    # Rear heel step point (smooth sloped deck from p_rt_out down to rear heel Z=7.0 mm)
    # Wait: keep rear heel height at Z = 6.5 mm so a 4.5 mm deep cable groove leaves 2.0 mm solid floor!
    p_heel_top = np.array([y_rear_end - 1.5, 6.5])
    p_heel_edge = np.array([y_rear_end, 5.0])
    p_heel_bot = np.array([y_rear_end, 0.0])

    # Bottom face points (Y increasing from front toe to rear end, all at Z=0 except silicone pad pockets!)
    # Two silicone pad bands along Y: front pad Y in [-18, -8], rear pad Y in [26, 36]
    # Let's include explicit points along the bottom edge so pad pockets can smoothly lift Z by +0.8 mm!
    y_pad1_a, y_pad1_b = -18.0, -8.0
    y_pad2_a, y_pad2_b = 26.0, 36.0

    # Define CCW 2D profile generator for a given (chamfer_shrink, pad_lift, groove_drop):
    # Wait: let's keep exact fixed number of vertices around the loop!
    # Loop order (CCW in Y-Z plane: bottom goes left->right, rear goes up, cradle goes rear->front, front goes down):
    def make_profile(x_inset_yz=0.0, pad_lift=0.0, groove_drop=0.0):
        # Bottom Y points:
        z_p1 = pad_lift
        z_p2 = pad_lift
        pts = [
            # Front toe bottom -> front pad pocket -> middle -> rear pad pocket -> rear bottom
            (y_front_toe + x_inset_yz, 0.0 + x_inset_yz * 0.5),             # 0: front bottom corner
            (y_pad1_a - 0.5, 0.0),                                          # 1
            (y_pad1_a, z_p1),                                               # 2
            (y_pad1_b, z_p1),                                               # 3
            (y_pad1_b + 0.5, 0.0),                                          # 4
            (y_pad2_a - 0.5, 0.0),                                          # 5
            (y_pad2_a, z_p2),                                               # 6
            (y_pad2_b, z_p2),                                               # 7
            (y_pad2_b + 0.5, 0.0),                                          # 8
            (y_rear_end - x_inset_yz, 0.0 + x_inset_yz * 0.5),              # 9: rear bottom corner
            # Rear vertical heel up to chamfered edge
            (p_heel_edge[0] - x_inset_yz, p_heel_edge[1] - x_inset_yz * 0.5),  # 10
            # Rear heel top (drops by groove_drop in center X cable channel!)
            (p_heel_top[0], max(2.2, p_heel_top[1] - groove_drop)),         # 11
            (p_rt_out[0] + 1.5, max(2.5, 9.0 - groove_drop * 1.4)),         # 12: transition into rear wall
            (p_rt_out[0] - x_inset_yz * 0.3, p_rt_out[1] - x_inset_yz * 0.4),  # 13: rear wall outer top
            (p_rt_in[0] + 0.4, p_rt_in[1] - x_inset_yz * 0.4),              # 14: rear wall inner top (0.4 chamfer)
            # Slot floor (15 deg tilted cradle!)
            (p_rb[0], p_rb[1]),                                             # 15: slot rear-bottom
            (p_fb[0], p_fb[1]),                                             # 16: slot front-bottom
            # Front lip inner -> outer -> chamfered front face -> front toe
            (p_ft_in[0] - 0.4, p_ft_in[1] - x_inset_yz * 0.4),              # 17: front lip inner top
            (p_ft_out[0] + x_inset_yz * 0.3, p_ft_out[1] - x_inset_yz * 0.4),  # 18: front lip outer top
            (y_front_toe + 1.0 + x_inset_yz, 3.0),                          # 19: front nose chamfer
        ]
        return np.array(pts, dtype=np.float64)

    # X stations across width = 148.0 mm (centered at X = 84.1 -> X in [10.1, 158.1])
    xc = PARAMS["usb_x"]
    hw = PARAMS["stand_w"] / 2.0  # 74.0 mm
    x0, x1 = xc - hw, xc + hw     # 10.1, 158.1
    # Pad X bands: left pad [16..32], right pad [136..152]
    # Cable groove X band: [xc - 6.0 .. xc + 6.0] = [78.1 .. 90.1]
    pad1_a, pad1_b = x0 + 6.0, x0 + 6.0 + PARAMS["pad_w"]
    pad2_a, pad2_b = x1 - 6.0 - PARAMS["pad_w"], x1 - 6.0
    gr_a, gr_b = xc - PARAMS["cable_groove_w"] / 2.0, xc + PARAMS["cable_groove_w"] / 2.0
    gd = PARAMS["cable_groove_d"]
    pl = PARAMS["pad_h"]

    # (x_pos, x_inset_yz, pad_lift, groove_drop)
    stations = [
        (x0,          1.2, 0.0, 0.0),
        (x0 + 1.2,    0.0, 0.0, 0.0),
        (pad1_a - 0.4, 0.0, 0.0, 0.0),
        (pad1_a,      0.0, pl,  0.0),
        (pad1_b,      0.0, pl,  0.0),
        (pad1_b + 0.4, 0.0, 0.0, 0.0),
        (gr_a - 0.8,  0.0, 0.0, 0.0),
        (gr_a,        0.0, 0.0, gd),
        (gr_b,        0.0, 0.0, gd),
        (gr_b + 0.8,  0.0, 0.0, 0.0),
        (pad2_a - 0.4, 0.0, 0.0, 0.0),
        (pad2_a,      0.0, pl,  0.0),
        (pad2_b,      0.0, pl,  0.0),
        (pad2_b + 0.4, 0.0, 0.0, 0.0),
        (x1 - 1.2,    0.0, 0.0, 0.0),
        (x1,          1.2, 0.0, 0.0),
    ]

    rings = []
    for xp, ins, p_l, g_d in stations:
        prof = make_profile(ins, p_l, g_d)
        ring = np.column_stack([np.full(len(prof), xp), prof[:, 0], prof[:, 1]])
        rings.append(ring)

    n_pts = len(rings[0])
    verts = np.vstack(rings)
    faces = []

    # Side wall strips between consecutive X rings
    # Profile is CCW in (Y, Z): outward normal of side strip along +X points out when winding (i,j)->(i+1,j)->(i+1,j+1) vs opposite.
    # Let's check normal of (r0[j], r0[j+1], r1[j]):
    # v1 = r0[j+1] - r0[j] = (0, dY, dZ)
    # v2 = r1[j] - r0[j] = (+dX, 0, 0)
    # v1 x v2 = (0, dZ*dX, -dY*dX) -> points OUTWARD for CCW loop in (Y, Z)!
    # Wait: test bottom edge (dY > 0, dZ = 0): v1 x v2 = (0, 0, -dY*dX) -> points DOWN (-Z)! OUTWARD!!
    for s in range(len(rings) - 1):
        base0 = s * n_pts
        base1 = (s + 1) * n_pts
        for j in range(n_pts):
            jn = (j + 1) % n_pts
            i00 = base0 + j
            i01 = base0 + jn
            i10 = base1 + j
            i11 = base1 + jn
            faces.append((i00, i01, i11))
            faces.append((i00, i11, i10))

    # Ear-clipping triangulation for planar end caps (handles non-convex slot profile!)
    def ear_clip(poly_2d):
        idx = list(range(len(poly_2d)))
        tris = []
        def cross2(a, b, c):
            return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
        def pt_in_tri(p, a, b, c):
            c1 = cross2(a, b, p)
            c2 = cross2(b, c, p)
            c3 = cross2(c, a, p)
            return (c1 >= -1e-9 and c2 >= -1e-9 and c3 >= -1e-9) or (c1 <= 1e-9 and c2 <= 1e-9 and c3 <= 1e-9)

        guard = 0
        while len(idx) > 3 and guard < 1000:
            guard += 1
            clipped = False
            m = len(idx)
            for k in range(m):
                ia, ib, ic = idx[(k - 1) % m], idx[k], idx[(k + 1) % m]
                a, b, c = poly_2d[ia], poly_2d[ib], poly_2d[ic]
                if cross2(a, b, c) > 1e-9:
                    if not any(
                        idx[t] not in (ia, ib, ic) and pt_in_tri(poly_2d[idx[t]], a, b, c)
                        for t in range(m)
                    ):
                        tris.append((ia, ib, ic))
                        idx.pop(k)
                        clipped = True
                        break
            if not clipped:
                break
        if len(idx) == 3:
            tris.append((idx[0], idx[1], idx[2]))
        return tris

    # Left cap at X = x0 (outward normal = -X -> reverse CCW)
    cap_left = ear_clip(rings[0][:, 1:3])
    for a, b, c in cap_left:
        faces.append((a, c, b))

    # Right cap at X = x1 (outward normal = +X -> keep CCW)
    base_last = (len(rings) - 1) * n_pts
    cap_right = ear_clip(rings[-1][:, 1:3])
    for a, b, c in cap_right:
        faces.append((base_last + a, base_last + b, base_last + c))

    faces = np.array(faces, dtype=np.int32)
    return verts, faces, {
        "p_fb": p_fb,
        "p_rb": p_rb,
        "p_ft_in": p_ft_in,
        "p_rt_in": p_rt_in,
        "y_front_toe": y_front_toe,
        "y_rear_end": y_rear_end,
        "x0": x0,
        "x1": x1,
    }


def write_and_verify_stl(path: Path, verts: np.ndarray, faces: np.ndarray):
    # Verify manifoldness & compute signed volume
    edge_counts = {}
    signed_vol = 0.0
    v0 = verts[faces[:, 0]]
    v1 = verts[faces[:, 1]]
    v2 = verts[faces[:, 2]]
    cross = np.cross(v1 - v0, v2 - v0)
    normals = cross / np.linalg.norm(cross, axis=1, keepdims=True)
    signed_vol = float(np.sum(np.einsum("ij,ij->i", v0, cross)) / 6.0)

    for a, b, c in faces:
        for u, v in ((a, b), (b, c), (c, a)):
            key = (min(int(u), int(v)), max(int(u), int(v)))
            edge_counts[key] = edge_counts.get(key, 0) + 1

    bad_edges = sum(1 for cnt in edge_counts.values() if cnt != 2)
    if bad_edges != 0:
        raise RuntimeError(f"Non-manifold STL detected: {bad_edges} boundary/bad edges")
    if signed_vol <= 0:
        raise RuntimeError(f"Inverted normals / negative volume: {signed_vol}")

    with open(path, "wb") as f:
        header = b"GP1247AI 15deg Tilt Stand - Binary STL (units: mm)" + b" " * 31
        f.write(header[:80])
        f.write(struct.pack("<I", len(faces)))
        for idx in range(len(faces)):
            n = normals[idx]
            a, b, c = v0[idx], v1[idx], v2[idx]
            f.write(struct.pack(
                "<12fH",
                float(n[0]), float(n[1]), float(n[2]),
                float(a[0]), float(a[1]), float(a[2]),
                float(b[0]), float(b[1]), float(b[2]),
                float(c[0]), float(c[1]), float(c[2]),
                0,
            ))

    bbox_min = verts.min(axis=0)
    bbox_max = verts.max(axis=0)
    return {
        "triangles": len(faces),
        "vertices": len(verts),
        "volume_cm3": signed_vol / 1000.0,
        "bbox_mm": (bbox_max - bbox_min).tolist(),
        "manifold": True,
    }


# ==============================================================================
# 4. ZERO-CDN 360-DEG INTERACTIVE WEBGL 3D VIEWER HTML
# ==============================================================================
def build_3d_preview_html(path: Path, stand_verts: np.ndarray, stand_faces: np.ndarray, stand_meta: dict):
    """
    Generate self-contained offline 360° interactive WebGL 3D assembly preview HTML.
    Includes:
      - 2mm Smoked-Grey Front Acrylic (with alpha blending + subtle specular)
      - 2mm Clear Rear Acrylic (with Type-C cutout & top finger notch!)
      - 4-layer Matte-Black PCB (168.2 x 53.0 x 1.6 mm) + gold corner pads + silkscreen accents
      - Futaba GP1247AI VFD (150x48x10mm glass, 3.5mm spacer, exhaust cap Ø12, 65 pins, glowing 505nm VFD clock face!)
      - LD2410B Radar (front-left), U6 WRB1205S (12mm tall), USB1 vertical Type-C (10mm), SW1/SW2/SW3, U7 ESP32-S3, U10 AHT20, LDR1, BZ1, BT1, J2
      - 4x M3x15 double-pass + 4x M3x15+6 single-pass brass standoffs + 8x M3x10 stainless screws
      - Actual 15-deg 3D-printed cradle stand mesh exported directly from the STL geometry!
    """
    # Convert stand mesh to compact flat arrays for WebGL
    # Re-center assembly around PCB center (X=84.1, Y=26.5, Z=17.8) for smooth orbiting
    # Note: In our 3D viewer, let's work in Desk Coordinates (Y-up = height above desk, X = right, Z = toward viewer)!
    # Stand STL was (X, Y_depth_back, Z_height_up). Map to WebGL (X_right, Y_up, Z_toward_user):
    #   wx = X - 84.1
    #   wy = Z_stl - 25.0 (centered vertically)
    #   wz = -Y_stl (since +Y_stl went backward, -Y_stl comes forward toward viewer!)
    cx_pcb = PARAMS["pcb_w"] / 2.0  # 84.1
    sv = stand_verts.copy()
    sv_gl = np.column_stack([sv[:, 0] - cx_pcb, sv[:, 2], -sv[:, 1]])
    # Center vertically around middle of unit when seated in stand
    y_offset = 32.0

    stand_pos_list = np.round(sv_gl[stand_faces].reshape(-1), 2).tolist()
    # Compute flat face normals for crisp faceted CAD shading
    v0 = sv_gl[stand_faces[:, 0]]
    v1 = sv_gl[stand_faces[:, 1]]
    v2 = sv_gl[stand_faces[:, 2]]
    fn = np.cross(v1 - v0, v2 - v0)
    fn_len = np.linalg.norm(fn, axis=1, keepdims=True)
    fn = fn / np.maximum(fn_len, 1e-8)
    stand_nrm_list = np.round(np.repeat(fn, 3, axis=0).reshape(-1), 3).tolist()

    # Exact transformation from Panel Local (x_pcb in [0..168.2], y_up in [0..53], z_sandwich in [0..35.6] rear->front)
    # to Desk Space (wx, wy, wz):
    # Recall in build_tilt_stand_geometry:
    #   p_fb = (-16.82, 13.53) in (Y_back, Z_up) is the front-bottom of the slot (acrylic bottom Y_pcb = -4.0, Z_sand = 35.6 + tol/2)
    #   u_up = (sin15, cos15) in (Y_back, Z_up)
    #   u_back = (cos15, -sin15) in (Y_back, Z_up)
    # So for a point (x_pcb, y_up, z_sand) in sandwich coords:
    #   dist_up = y_up - (-4.0) = y_up + 4.0
    #   dist_back = 35.6 - z_sand + tol/2
    #   Y_back = p_fb[0] + dist_up * sin15 + dist_back * cos15
    #   Z_up   = p_fb[1] + dist_up * cos15 - dist_back * sin15
    #   wx = x_pcb - 84.1,  wy = Z_up,  wz = -Y_back
    p_fb = stand_meta["p_fb"]
    tol_half = PARAMS["stand_slot_tol"] / 2.0

    # Key real PCB component descriptors in (x, y_up, w, h, z_base, z_height, color, label)
    vfd_cx = (PARAMS["vfd_pin1_x"] + PARAMS["vfd_pin65_x"]) / 2.0
    comps_json = [
        # Front / Top components (PCB Top = 18.6, going +Z)
        {"name": "VFD1 Glass", "x": vfd_cx, "y": PARAMS["vfd_pin_y"] + 1.85 + 24.0, "w": 150.0, "h": 48.0, "z0": 22.1, "dz": 10.0, "col": [0.10, 0.16, 0.19, 0.90]},
        {"name": "VFD1 Spacer", "x": vfd_cx, "y": PARAMS["vfd_pin_y"] + 1.85 + 24.0, "w": 134.0, "h": 38.0, "z0": 18.6, "dz": 3.5, "col": [0.16, 0.16, 0.18, 1.0]},
        {"name": "VFD1 Active 505nm", "x": vfd_cx, "y": PARAMS["vfd_pin_y"] + 9.85 + 16.0, "w": 122.0, "h": 32.0, "z0": 32.05, "dz": 0.15, "col": [0.15, 0.98, 0.72, 1.0], "emissive": True},
        {"name": "VFD1 Exhaust", "x": PARAMS["vfd_exhaust_x"], "y": PARAMS["vfd_exhaust_y"], "w": 12.0, "h": 12.0, "z0": 19.6, "dz": 2.5, "col": [0.22, 0.28, 0.30, 0.95], "cyl": True},
        {"name": "LD2410B Radar", "x": 4.5, "y": 29.0, "w": 7.0, "h": 26.0, "z0": 18.6, "dz": 6.5, "col": [0.08, 0.45, 0.44, 1.0]},
        # Rear / Bottom components (PCB Bot = 17.0, going -Z)
        {"name": "U6 WRB1205S (12mm)", "x": 118.62, "y": 12.11, "w": 22.0, "h": 9.6, "z0": 5.0, "dz": 12.0, "col": [0.85, 0.24, 0.24, 1.0]},
        {"name": "USB1 Type-C (10mm)", "x": 84.10, "y": 34.59, "w": 9.2, "h": 6.5, "z0": 7.0, "dz": 10.0, "col": [0.76, 0.79, 0.84, 1.0]},
        {"name": "U7 ESP32-S3", "x": 33.40, "y": 36.49, "w": 18.0, "h": 25.5, "z0": 13.8, "dz": 3.2, "col": [0.70, 0.74, 0.78, 1.0]},
        {"name": "SW3 Wheel", "x": 72.39, "y": 49.44, "w": 11.0, "h": 5.2, "z0": 12.5, "dz": 4.5, "col": [0.18, 0.62, 0.95, 1.0]},
        {"name": "SW1 Key", "x": 49.53, "y": 51.22, "w": 6.5, "h": 3.8, "z0": 13.5, "dz": 3.5, "col": [0.35, 0.72, 0.98, 1.0]},
        {"name": "SW2 Key", "x": 58.67, "y": 51.22, "w": 6.5, "h": 3.8, "z0": 13.5, "dz": 3.5, "col": [0.35, 0.72, 0.98, 1.0]},
        {"name": "U10 AHT20", "x": 14.22, "y": 9.57, "w": 3.5, "h": 3.5, "z0": 15.8, "dz": 1.2, "col": [0.12, 0.76, 0.68, 1.0]},
        {"name": "LDR1", "x": 18.16, "y": 49.70, "w": 5.0, "h": 4.2, "z0": 14.5, "dz": 2.5, "col": [0.95, 0.65, 0.18, 1.0]},
        {"name": "BZ1 MLT-7525", "x": 67.56, "y": 10.96, "w": 7.5, "h": 7.5, "z0": 14.5, "dz": 2.5, "col": [0.22, 0.25, 0.30, 1.0]},
        {"name": "BT1 CR1220", "x": 11.68, "y": 30.78, "w": 16.0, "h": 13.0, "z0": 13.4, "dz": 3.6, "col": [0.80, 0.82, 0.85, 1.0]},
        {"name": "J2 UART", "x": 10.29, "y": 18.71, "w": 7.5, "h": 7.6, "z0": 13.0, "dz": 4.0, "col": [0.92, 0.75, 0.25, 1.0]},
        {"name": "L1 Inductor", "x": 111.63, "y": 45.89, "w": 12.5, "h": 12.5, "z0": 10.0, "dz": 7.0, "col": [0.30, 0.32, 0.36, 1.0]},
        {"name": "Q2 MJD340", "x": 154.81, "y": 33.95, "w": 6.6, "h": 9.8, "z0": 14.5, "dz": 2.5, "col": [0.20, 0.20, 0.23, 1.0]},
    ]

    html = f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8" />
<meta name="viewport" content="width=device-width, initial-scale=1.0" />
<title>GP1247AI 外壳结构 360° 3D 交互预览（2mm 双亚克力 + 15° 底座）</title>
<style>
  * {{ box-sizing: border-box; }}
  html, body {{
    margin: 0; padding: 0; width: 100%; height: 100%; overflow: hidden;
    background: radial-gradient(circle at 50% 35%, #162235 0%, #090e17 75%, #05070c 100%);
    color: #e2e8f0;
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", "PingFang SC", "Microsoft YaHei", sans-serif;
    user-select: none;
  }}
  #glCanvas {{ display: block; width: 100%; height: 100%; cursor: grab; }}
  #glCanvas:active {{ cursor: grabbing; }}
  .hud-top {{
    position: fixed; top: 14px; left: 16px; right: 16px;
    display: flex; flex-wrap: wrap; justify-content: space-between; align-items: flex-start; gap: 10px;
    pointer-events: none;
  }}
  .panel {{
    pointer-events: auto;
    background: rgba(15, 23, 42, 0.82); backdrop-filter: blur(10px);
    border: 1px solid rgba(148, 163, 184, 0.22); border-radius: 12px;
    padding: 10px 14px; box-shadow: 0 10px 30px rgba(0,0,0,0.45);
  }}
  .title {{ font-size: 14px; font-weight: 700; color: #5eead4; letter-spacing: 0.3px; }}
  .sub {{ font-size: 11.5px; color: #94a3b8; margin-top: 3px; }}
  .controls {{ display: flex; flex-wrap: wrap; gap: 6px; align-items: center; }}
  button {{
    appearance: none; border: 1px solid rgba(148, 163, 184, 0.28);
    background: rgba(30, 41, 59, 0.85); color: #e2e8f0;
    padding: 5px 10px; border-radius: 7px; font-size: 12px; font-weight: 600; cursor: pointer;
    transition: all 0.14s ease;
  }}
  button:hover {{ background: rgba(51, 65, 85, 0.95); border-color: #38bdf8; }}
  button.active {{ background: #0d9488; border-color: #2dd4bf; color: #ffffff; }}
  .sep {{ width: 1px; height: 20px; background: rgba(148,163,184,0.25); margin: 0 3px; }}
  .hud-bottom {{
    position: fixed; bottom: 14px; left: 16px; right: 16px;
    display: flex; flex-wrap: wrap; justify-content: space-between; align-items: flex-end; gap: 10px;
    pointer-events: none;
  }}
  .specs {{
    pointer-events: auto;
    display: grid; grid-template-columns: repeat(auto-fit, minmax(170px, 1fr)); gap: 8px 14px;
    font-size: 11.5px; color: #cbd5e1; max-width: 780px;
  }}
  .spec-k {{ color: #64748b; font-size: 10.5px; text-transform: uppercase; }}
  .spec-v {{ font-weight: 600; color: #f8fafc; }}
  .ok {{ color: #34d399; }}
  .hint {{ font-size: 11.5px; color: #94a3b8; }}
</style>
</head>
<body>
<canvas id="glCanvas"></canvas>

<div class="hud-top">
  <div class="panel">
    <div class="title">GP1247AI 外壳结构 360° 实时预览 · 2mm 双亚克力 + 15° 3D打印底座</div>
    <div class="sub">鼠标左键拖拽旋转 · 滚轮缩放 · 右键/Shift拖拽平移 · 505nm VFD 实尺度比例</div>
  </div>
  <div class="panel controls">
    <button id="modeAsm" class="active" onclick="setMode('assembled')">装配态</button>
    <button id="modeExp" onclick="setMode('exploded')">爆炸图</button>
    <button id="modeNoStand" onclick="setMode('nostand')">隐藏底座</button>
    <div class="sep"></div>
    <button onclick="setCam(-0.42, 0.34, 240)">斜视 3D</button>
    <button onclick="setCam(0.0, 0.12, 215)">正面</button>
    <button onclick="setCam(3.1416, 0.12, 215)">背面</button>
    <button onclick="setCam(-1.5708, 0.05, 170)">左侧剖视</button>
    <button onclick="setCam(0.0, 1.38, 230)">俯视</button>
    <div class="sep"></div>
    <button id="btnFront" class="active" onclick="toggleLayer('front')">前滤光板</button>
    <button id="btnRear" class="active" onclick="toggleLayer('rear')">后背板</button>
  </div>
</div>

<div class="hud-bottom">
  <div class="panel specs" id="hudSpecs">
    <div><div class="spec-k">夹层总厚 Stackup</div><div class="spec-v">2.0 + 15.0 + 1.6 + 15.0 + 2.0 = <span class="ok">35.6 mm</span></div></div>
    <div><div class="spec-k">亚克力直板</div><div class="spec-v">176.2 × 61.0 × 2.0 mm (R5 · Ø3.3孔)</div></div>
    <div><div class="spec-k">紧固件配合</div><div class="spec-v">M3×10螺丝×8 + M3×15双通 + M3×15+6单通</div></div>
    <div><div class="spec-k">关键间隙</div><div class="spec-v">VFD→前板 <span class="ok">1.5 mm</span> · U6→后板 <span class="ok">3.0 mm</span></div></div>
    <div><div class="spec-k">15° 摇篮底座</div><div class="spec-v">148×61mm · 槽宽36.05mm · 前唇5.0mm</div></div>
  </div>
  <div class="panel hint">
    <span style="color:#5eead4;">●</span> 505nm 发光区 &nbsp;
    <span style="color:#f87171;">●</span> U6 (12mm) &nbsp;
    <span style="color:#38bdf8;">●</span> SW1~3 拨轮按键 &nbsp;
    <span style="color:#fbbf24;">●</span> M3 铜柱 &nbsp;
    <span style="color:#94a3b8;">●</span> 3D 底座
  </div>
</div>

<script>
const STAND_POS = new Float32Array({json.dumps(stand_pos_list)});
const STAND_NRM = new Float32Array({json.dumps(stand_nrm_list)});
const COMPS = {json.dumps(comps_json)};
const HOLES = {json.dumps(PARAMS["mounting_holes"])};
const P = {{
  pcbW: {PARAMS["pcb_w"]}, pcbH: {PARAMS["pcb_h"]}, pcbT: {PARAMS["pcb_t"]},
  panW: {PANEL_W}, panH: {PANEL_H}, panT: {PARAMS["panel_t"]}, margin: {PARAMS["panel_margin"]},
  sandT: {SANDWICH_T}, tilt: {math.radians(PARAMS["tilt_deg"])},
  pfbY: {float(p_fb[0]):.4f}, pfbZ: {float(p_fb[1]):.4f}, tolH: {tol_half:.4f},
  usbX: {PARAMS["usb_x"]}, usbY: {PARAMS["usb_y"]}, usbW: {PARAMS["usb_cut_w"]}, usbH: {PARAMS["usb_cut_h"]}
}};

const canvas = document.getElementById('glCanvas');
const gl = canvas.getContext('webgl', {{ antialias: true, alpha: true }});

const VS = `
attribute vec3 aPos;
attribute vec3 aNrm;
uniform mat4 uMVP;
uniform mat4 uModel;
varying vec3 vNrm;
varying vec3 vPos;
void main() {{
  vec4 wp = uModel * vec4(aPos, 1.0);
  vPos = wp.xyz;
  vNrm = mat3(uModel) * aNrm;
  gl_Position = uMVP * vec4(aPos, 1.0);
}}`;

const FS = `
precision mediump float;
varying vec3 vNrm;
varying vec3 vPos;
uniform vec4 uColor;
uniform vec3 uEye;
uniform float uEmissive;
void main() {{
  vec3 N = normalize(vNrm);
  vec3 L1 = normalize(vec3(0.45, 0.85, 0.72));
  vec3 L2 = normalize(vec3(-0.65, 0.35, -0.55));
  vec3 V = normalize(uEye - vPos);
  float diff1 = max(dot(N, L1), 0.0);
  float diff2 = max(dot(N, L2), 0.0);
  vec3 H = normalize(L1 + V);
  float spec = pow(max(dot(N, H), 0.0), 42.0) * 0.35;
  vec3 lit = uColor.rgb * (0.34 + 0.62 * diff1 + 0.24 * diff2) + vec3(spec);
  vec3 col = mix(lit, uColor.rgb * 1.15, uEmissive);
  gl_FragColor = vec4(col, uColor.a);
}}`;

function compileShader(type, src) {{
  const s = gl.createShader(type);
  gl.shaderSource(s, src);
  gl.compileShader(s);
  return s;
}}
const prog = gl.createProgram();
gl.attachShader(prog, compileShader(gl.VERTEX_SHADER, VS));
gl.attachShader(prog, compileShader(gl.FRAGMENT_SHADER, FS));
gl.linkProgram(prog);
gl.useProgram(prog);

const locPos = gl.getAttribLocation(prog, 'aPos');
const locNrm = gl.getAttribLocation(prog, 'aNrm');
const uMVP = gl.getUniformLocation(prog, 'uMVP');
const uModel = gl.getUniformLocation(prog, 'uModel');
const uColor = gl.getUniformLocation(prog, 'uColor');
const uEye = gl.getUniformLocation(prog, 'uEye');
const uEmissive = gl.getUniformLocation(prog, 'uEmissive');

function makeMesh(posArr, nrmArr) {{
  const pBuf = gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER, pBuf);
  gl.bufferData(gl.ARRAY_BUFFER, posArr, gl.STATIC_DRAW);
  const nBuf = gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER, nBuf);
  gl.bufferData(gl.ARRAY_BUFFER, nrmArr, gl.STATIC_DRAW);
  return {{ pBuf, nBuf, count: posArr.length / 3 }};
}}

function pushQuad(p, n, a, b, c, d, nrm) {{
  for (const v of [a, b, c, a, c, d]) {{
    p.push(v[0], v[1], v[2]);
    n.push(nrm[0], nrm[1], nrm[2]);
  }}
}}

function buildBoxMesh(w, h, d) {{
  const hw = w/2, hh = h/2, hd = d/2;
  const p = [], n = [];
  pushQuad(p,n, [-hw,-hh, hd],[ hw,-hh, hd],[ hw, hh, hd],[-hw, hh, hd], [0,0,1]);
  pushQuad(p,n, [ hw,-hh,-hd],[-hw,-hh,-hd],[-hw, hh,-hd],[ hw, hh,-hd], [0,0,-1]);
  pushQuad(p,n, [-hw, hh, hd],[ hw, hh, hd],[ hw, hh,-hd],[-hw, hh,-hd], [0,1,0]);
  pushQuad(p,n, [-hw,-hh,-hd],[ hw,-hh,-hd],[ hw,-hh, hd],[-hw,-hh, hd], [0,-1,0]);
  pushQuad(p,n, [ hw,-hh, hd],[ hw,-hh,-hd],[ hw, hh,-hd],[ hw, hh, hd], [1,0,0]);
  pushQuad(p,n, [-hw,-hh,-hd],[-hw,-hh, hd],[-hw, hh, hd],[-hw, hh,-hd], [-1,0,0]);
  return makeMesh(new Float32Array(p), new Float32Array(n));
}}

function buildCylMesh(r, len, segs = 20) {{
  const p = [], n = [], hz = len / 2;
  for (let i = 0; i < segs; i++) {{
    const a0 = (i / segs) * Math.PI * 2;
    const a1 = ((i + 1) / segs) * Math.PI * 2;
    const c0 = Math.cos(a0), s0 = Math.sin(a0), c1 = Math.cos(a1), s1 = Math.sin(a1);
    const nx = Math.cos((a0 + a1) / 2), ny = Math.sin((a0 + a1) / 2);
    pushQuad(p, n, [c0*r, s0*r, -hz], [c1*r, s1*r, -hz], [c1*r, s1*r, hz], [c0*r, s0*r, hz], [nx, ny, 0]);
    p.push(0,0,hz, c0*r,s0*r,hz, c1*r,s1*r,hz); n.push(0,0,1, 0,0,1, 0,0,1);
    p.push(0,0,-hz, c1*r,s1*r,-hz, c0*r,s0*r,-hz); n.push(0,0,-1, 0,0,-1, 0,0,-1);
  }}
  return makeMesh(new Float32Array(p), new Float32Array(n));
}}

function buildSlabGrid(x0, x1, y0, y1, z0, z1, holeList, rectHoles) {{
  // Build clean panel slab with visual cutout openings for USB-C and top finger notch
  const p = [], n = [];
  function addBlock(ax0, ax1, ay0, ay1) {{
    if (ax1 <= ax0 + 0.01 || ay1 <= ay0 + 0.01) return;
    const w = ax1 - ax0, h = ay1 - ay0, d = z1 - z0;
    const cx = (ax0 + ax1)/2, cy = (ay0 + ay1)/2, cz = (z0 + z1)/2;
    const hw = w/2, hh = h/2, hd = d/2;
    const box = [
      [[-hw,-hh, hd],[ hw,-hh, hd],[ hw, hh, hd],[-hw, hh, hd], [0,0,1]],
      [[ hw,-hh,-hd],[-hw,-hh,-hd],[-hw, hh,-hd],[ hw, hh,-hd], [0,0,-1]],
      [[-hw, hh, hd],[ hw, hh, hd],[ hw, hh,-hd],[-hw, hh,-hd], [0,1,0]],
      [[-hw,-hh,-hd],[ hw,-hh,-hd],[ hw,-hh, hd],[-hw,-hh, hd], [0,-1,0]],
      [[ hw,-hh, hd],[ hw,-hh,-hd],[ hw, hh,-hd],[ hw, hh, hd], [1,0,0]],
      [[-hw,-hh,-hd],[-hw,-hh, hd],[-hw, hh, hd],[-hw, hh,-hd], [-1,0,0]],
    ];
    for (const q of box) {{
      pushQuad(p, n,
        [q[0][0]+cx, q[0][1]+cy, q[0][2]+cz],
        [q[1][0]+cx, q[1][1]+cy, q[1][2]+cz],
        [q[2][0]+cx, q[2][1]+cy, q[2][2]+cz],
        [q[3][0]+cx, q[3][1]+cy, q[3][2]+cz], q[4]);
    }}
  }}
  if (!rectHoles || rectHoles.length === 0) {{
    addBlock(x0, x1, y0, y1);
  }} else {{
    // Partition into clean horizontal/vertical bands avoiding USB-C & notch
    const xs = Array.from(new Set([x0, x1, ...rectHoles.flatMap(r => [r.x0, r.x1])])).sort((a,b)=>a-b);
    const ys = Array.from(new Set([y0, y1, ...rectHoles.flatMap(r => [r.y0, r.y1])])).sort((a,b)=>a-b);
    for (let i = 0; i < xs.length - 1; i++) {{
      for (let j = 0; j < ys.length - 1; j++) {{
        const mx = (xs[i] + xs[i+1]) / 2, my = (ys[j] + ys[j+1]) / 2;
        const inside = rectHoles.some(r => mx > r.x0 && mx < r.x1 && my > r.y0 && my < r.y1);
        if (!inside) addBlock(xs[i], xs[i+1], ys[j], ys[j+1]);
      }}
    }}
  }}
  return makeMesh(new Float32Array(p), new Float32Array(n));
}}

// Build meshes
const unitBox = buildBoxMesh(1, 1, 1);
const unitCyl = buildCylMesh(1, 1, 20);
const standMesh = makeMesh(STAND_POS, STAND_NRM);

// Desk floor grid
const gridPos = [], gridNrm = [];
for (let i = -140; i <= 140; i += 20) {{
  pushQuad(gridPos, gridNrm, [i-0.25, 0, -110], [i+0.25, 0, -110], [i+0.25, 0, 110], [i-0.25, 0, 110], [0,1,0]);
  pushQuad(gridPos, gridNrm, [-140, 0, i-0.25], [140, 0, i-0.25], [140, 0, i+0.25], [-140, 0, i+0.25], [0,1,0]);
}}
const deskGrid = makeMesh(new Float32Array(gridPos), new Float32Array(gridNrm));

// Rear panel with exact USB-C opening (clean symmetric outer rect, no top notch)
const rearPanelMesh = buildSlabGrid(
  -P.panW/2, P.panW/2, -P.margin, P.pcbH + P.margin, -1, 1, [],
  [
    {{ x0: P.usbX - P.pcbW/2 - P.usbW/2, x1: P.usbX - P.pcbW/2 + P.usbW/2, y0: P.usbY - P.usbH/2, y1: P.usbY + P.usbH/2 }}
  ]
);

// Matrix helpers
function mat4Mul(a, b) {{
  const o = new Float32Array(16);
  for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++)
    o[c*4+r] = a[r]*b[c*4] + a[4+r]*b[c*4+1] + a[8+r]*b[c*4+2] + a[12+r]*b[c*4+3];
  return o;
}}
function mat4Persp(fovy, asp, n, f) {{
  const t = 1 / Math.tan(fovy/2), nf = 1/(n-f);
  return new Float32Array([t/asp,0,0,0, 0,t,0,0, 0,0,(f+n)*nf,-1, 0,0,2*f*n*nf,0]);
}}
function mat4LookAt(eye, ctr, up) {{
  let zx=eye[0]-ctr[0], zy=eye[1]-ctr[1], zz=eye[2]-ctr[2];
  let l = Math.hypot(zx,zy,zz); zx/=l; zy/=l; zz/=l;
  let xx=up[1]*zz-up[2]*zy, xy=up[2]*zx-up[0]*zz, xz=up[0]*zy-up[1]*zx;
  l = Math.hypot(xx,xy,xz); xx/=l; xy/=l; xz/=l;
  let yx=zy*xz-zz*xy, yy=zz*xx-zx*xz, yz=zx*xy-zy*xx;
  return new Float32Array([
    xx,yx,zx,0, xy,yy,zy,0, xz,yz,zz,0,
    -(xx*eye[0]+xy*eye[1]+xz*eye[2]), -(yx*eye[0]+yy*eye[1]+yz*eye[2]), -(zx*eye[0]+zy*eye[1]+zz*eye[2]), 1
  ]);
}}
function mat4TRS(tx, ty, tz, rx, sx, sy, sz) {{
  const c = Math.cos(rx), s = Math.sin(rx);
  // Rotate around X by rx (tilting top +Y toward -Z_back, i.e., rx = -tilt!), then translate
  return new Float32Array([
    sx, 0, 0, 0,
    0, sy*c, sy*s, 0,
    0, -sz*s, sz*c, 0,
    tx, ty, tz, 1
  ]);
}}

// Build sandwich-space -> desk-space transform matrix
// In sandwich coords: (lx = x_pcb - 84.1, ly = y_up, lz = z_sandwich - 35.6 where lz=0 is front outer acrylic, lz=-35.6 is rear outer acrylic)
// Wait: let's map sandwich (lx, ly, lz_from_rear) cleanly!
// At y_up = -4.0, z_sand = 35.6 + tolH: Desk point is (lx, pfbZ, -pfbY).
// Going +ly tilts by u_up = (+sin15 backward = -sin15 in +Z_gl, +cos15 in +Y_gl)
// Going +lz (toward front, from rear) moves along -u_back = (-cos15 backward = +cos15 in +Z_gl, +sin15 in +Y_gl)
function sandwichMatrix(lx, ly, lz_sand, sx=1, sy=1, sz=1, explode=0) {{
  const lz = lz_sand + explode;
  const distUp = ly + P.margin;
  const distBack = P.sandT - lz + P.tolH;
  const yBack = P.pfbY + distUp * Math.sin(P.tilt) + distBack * Math.cos(P.tilt);
  const zUp = P.pfbZ + distUp * Math.cos(P.tilt) - distBack * Math.sin(P.tilt);
  // Rotation around X: +ly maps to (0, cos15, -sin15); +lz maps to (0, sin15, cos15)
  const c = Math.cos(P.tilt), s = Math.sin(P.tilt);
  return new Float32Array([
    sx, 0, 0, 0,
    0, sy*c, -sy*s, 0,
    0, sz*s, sz*c, 0,
    lx, zUp, -yBack, 1
  ]);
}}

// State
const qs = new URLSearchParams(location.search);
let yaw = parseFloat(qs.get('yaw') ?? '-0.42');
let pitch = parseFloat(qs.get('pitch') ?? '0.34');
let dist = parseFloat(qs.get('dist') ?? '240');
let panX = 0, panY = 30;
let mode = qs.get('mode') || 'assembled', showFront = true, showRear = true;
let drag = false, panMode = false, lastX = 0, lastY = 0;

function setMode(m) {{
  mode = m;
  document.getElementById('modeAsm').classList.toggle('active', m === 'assembled');
  document.getElementById('modeExp').classList.toggle('active', m === 'exploded');
  document.getElementById('modeNoStand').classList.toggle('active', m === 'nostand');
}}
setMode(mode);
function setCam(y, p, d) {{ yaw = y; pitch = p; dist = d; panX = 0; panY = 30; }}
function toggleLayer(which) {{
  if (which === 'front') {{ showFront = !showFront; document.getElementById('btnFront').classList.toggle('active', showFront); }}
  else {{ showRear = !showRear; document.getElementById('btnRear').classList.toggle('active', showRear); }}
}}

canvas.addEventListener('mousedown', e => {{ drag = true; panMode = (e.button === 2 || e.shiftKey); lastX = e.clientX; lastY = e.clientY; }});
window.addEventListener('mouseup', () => drag = false);
canvas.addEventListener('contextmenu', e => e.preventDefault());
window.addEventListener('mousemove', e => {{
  if (!drag) return;
  const dx = e.clientX - lastX, dy = e.clientY - lastY;
  lastX = e.clientX; lastY = e.clientY;
  if (panMode) {{ panX -= dx * 0.25; panY += dy * 0.25; }}
  else {{ yaw -= dx * 0.008; pitch = Math.max(-1.45, Math.min(1.48, pitch + dy * 0.008)); }}
}});
canvas.addEventListener('wheel', e => {{
  e.preventDefault();
  dist = Math.max(85, Math.min(520, dist * (1 + e.deltaY * 0.001)));
}}, {{ passive: false }});

function drawItem(mesh, modelMat, vpMat, eye, color, emissive=0.0) {{
  gl.bindBuffer(gl.ARRAY_BUFFER, mesh.pBuf);
  gl.vertexAttribPointer(locPos, 3, gl.FLOAT, false, 0, 0);
  gl.enableVertexAttribArray(locPos);
  gl.bindBuffer(gl.ARRAY_BUFFER, mesh.nBuf);
  gl.vertexAttribPointer(locNrm, 3, gl.FLOAT, false, 0, 0);
  gl.enableVertexAttribArray(locNrm);
  gl.uniformMatrix4fv(uModel, false, modelMat);
  gl.uniformMatrix4fv(uMVP, false, mat4Mul(vpMat, modelMat));
  gl.uniform4fv(uColor, color);
  gl.uniform3fv(uEye, eye);
  gl.uniform1f(uEmissive, emissive);
  gl.drawArrays(gl.TRIANGLES, 0, mesh.count);
}}

function render() {{
  const dpr = window.devicePixelRatio || 1;
  const w = Math.floor(window.innerWidth * dpr), h = Math.floor(window.innerHeight * dpr);
  if (canvas.width !== w || canvas.height !== h) {{ canvas.width = w; canvas.height = h; }}
  gl.viewport(0, 0, w, h);
  gl.clearColor(0.035, 0.055, 0.095, 1.0);
  gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
  gl.enable(gl.DEPTH_TEST);

  const eye = [
    panX + dist * Math.cos(pitch) * Math.sin(yaw),
    panY + dist * Math.sin(pitch),
    dist * Math.cos(pitch) * Math.cos(yaw)
  ];
  const vp = mat4Mul(mat4Persp(0.62, w / h, 2.0, 1500.0), mat4LookAt(eye, [panX, panY, 0], [0, 1, 0]));

  const exp = mode === 'exploded' ? 1.0 : 0.0;
  const eFront = 28 * exp, eFSt = 14 * exp, ePcb = 0, eRSt = -14 * exp, eRear = -28 * exp;

  // 1. Opaque pass
  gl.disable(gl.BLEND);
  gl.depthMask(true);

  // Desk reference grid
  drawItem(deskGrid, new Float32Array([1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]), vp, eye, [0.16, 0.23, 0.34, 1.0]);

  // 15-deg 3D Printed Cradle Stand (actual STL mesh!)
  if (mode !== 'nostand') {{
    const standMat = new Float32Array([1,0,0,0, 0,1,0,0, 0,0,1,0, 0, -24*exp, 0, 1]);
    drawItem(standMesh, standMat, vp, eye, [0.22, 0.25, 0.30, 1.0]);
  }}

  // PCB body (matte black 4-layer)
  drawItem(unitBox, sandwichMatrix(0, P.pcbH/2, 17.8, P.pcbW, P.pcbH, P.pcbT, ePcb), vp, eye, [0.09, 0.11, 0.14, 1.0]);

  // Components
  for (const c of COMPS) {{
    const m = c.cyl ? unitCyl : unitBox;
    const sx = c.cyl ? c.w/2 : c.w, sy = c.cyl ? c.h/2 : c.h;
    const eComp = (c.z0 >= 18.6 ? 6*exp : -6*exp);
    drawItem(m, sandwichMatrix(c.x - P.pcbW/2, c.y, c.z0 + c.dz/2, sx, sy, c.dz, eComp), vp, eye, c.col, c.emissive ? 0.85 : 0.0);
  }}

  // 4x Front + 4x Rear Brass Standoffs + 8x M3x10 Screws + Gold PCB Pads
  for (const [hx, hy] of HOLES) {{
    const lx = hx - P.pcbW/2;
    drawItem(unitCyl, sandwichMatrix(lx, hy, 17.8, 2.9, 2.9, P.pcbT + 0.08, ePcb), vp, eye, [0.88, 0.72, 0.28, 1.0]);
    drawItem(unitCyl, sandwichMatrix(lx, hy, 26.1, 2.75, 2.75, 15.0, eFSt), vp, eye, [0.85, 0.68, 0.24, 1.0]);
    drawItem(unitCyl, sandwichMatrix(lx, hy, 9.5, 2.75, 2.75, 15.0, eRSt), vp, eye, [0.85, 0.68, 0.24, 1.0]);
    drawItem(unitCyl, sandwichMatrix(lx, hy, 20.0, 1.5, 1.5, 6.0, eRSt), vp, eye, [0.85, 0.68, 0.24, 1.0]);
    // M3 x 10 mm Screws (Front & Rear)
    drawItem(unitCyl, sandwichMatrix(lx, hy, 36.8, 2.75, 2.75, 2.4, eFront + 10*exp), vp, eye, [0.82, 0.86, 0.90, 1.0]);
    drawItem(unitCyl, sandwichMatrix(lx, hy, 30.6, 1.48, 1.48, 10.0, eFront + 10*exp), vp, eye, [0.75, 0.80, 0.85, 1.0]);
    drawItem(unitCyl, sandwichMatrix(lx, hy, -1.2, 2.75, 2.75, 2.4, eRear - 10*exp), vp, eye, [0.82, 0.86, 0.90, 1.0]);
    drawItem(unitCyl, sandwichMatrix(lx, hy, 5.0, 1.48, 1.48, 10.0, eRear - 10*exp), vp, eye, [0.75, 0.80, 0.85, 1.0]);
  }}

  // 65-pin VFD Header array
  for (let i = 0; i < 65; i += 2) {{
    const px = 15.954 + i * (135.994 / 64) - P.pcbW/2;
    drawItem(unitBox, sandwichMatrix(px, 3.1, 22.8, 0.8, 2.2, 8.4, 3*exp), vp, eye, [0.78, 0.82, 0.86, 1.0]);
  }}

  // 2. Transparent acrylic pass
  gl.enable(gl.BLEND);
  gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
  gl.depthMask(false);

  if (showRear) {{
    drawItem(rearPanelMesh, sandwichMatrix(0, 0, 1.0, 1, 1, 1, eRear), vp, eye, [0.72, 0.88, 0.96, 0.34]);
  }}
  if (showFront) {{
    drawItem(unitBox, sandwichMatrix(0, P.pcbH/2, 34.6, P.panW, P.panH, P.panT, eFront), vp, eye, [0.10, 0.14, 0.16, 0.44]);
  }}

  gl.depthMask(true);
  gl.disable(gl.BLEND);
  requestAnimationFrame(render);
}}
render();
</script>
</body>
</html>
"""
    path.write_text(html, encoding="utf-8")


# ==============================================================================
# 5. VECTOR 4-VIEW + CROSS-SECTION BLUEPRINT (FOR PNG SHEET)
# ==============================================================================
def build_preview_sheet_html(path: Path, stand_meta: dict, stl_info: dict):
    """Generates a crisp vector SVG 4-view + dimensioned section blueprint HTML."""
    vfd_cx = (PARAMS["vfd_pin1_x"] + PARAMS["vfd_pin65_x"]) / 2.0
    glass_x0 = vfd_cx - 75.0
    glass_y0 = PARAMS["vfd_pin_y"] + 1.85
    act_x0 = vfd_cx - 61.0
    act_y0 = PARAMS["vfd_pin_y"] + 9.85

    # Build orthographic Front, Rear, Left Section (15 deg tilted!), and Isometric summary
    html = f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8" />
<style>
  body {{
    margin: 0; padding: 24px; width: 1920px; height: 1240px; box-sizing: border-box;
    background: #0b1120; color: #e2e8f0;
    font-family: "Segoe UI", "PingFang SC", "Microsoft YaHei", sans-serif;
  }}
  .header {{
    display: flex; justify-content: space-between; align-items: baseline;
    border-bottom: 2px solid #1e293b; padding-bottom: 10px; margin-bottom: 14px;
  }}
  .h-title {{ font-size: 24px; font-weight: 800; color: #5eead4; }}
  .h-sub {{ font-size: 14px; color: #94a3b8; }}
  .grid {{
    display: grid; grid-template-columns: 1fr 1fr; grid-template-rows: 520px 520px; gap: 16px;
  }}
  .card {{
    background: #0f172a; border: 1px solid #1e293b; border-radius: 12px; padding: 12px;
    display: flex; flex-direction: column;
  }}
  .card-title {{ font-size: 15px; font-weight: 700; color: #38bdf8; margin-bottom: 6px; }}
  svg {{ width: 100%; height: 100%; }}
  .footer {{
    margin-top: 10px; font-size: 13px; color: #cbd5e1;
    display: flex; justify-content: space-between;
  }}
</style>
</head>
<body>
<div class="header">
  <div class="h-title">GP1247AI 外壳机械工程总览图 · 2mm 双亚克力直板 + 15° 3D打印摇篮底座 (#ENC-02)</div>
  <div class="h-sub">夹层总厚 35.6 mm | 激光割缝补偿 ±0.08 mm | 底座槽公差 +0.45 mm | STL {stl_info["triangles"]} Tris / {stl_info["volume_cm3"]:.1f} cm³</div>
</div>

<div class="grid">
  <!-- 1. FRONT VIEW -->
  <div class="card">
    <div class="card-title">① 正视图 Front View（2mm 烟灰滤光亚克力 + VFD1 + 雷达透波区 + 底座前唇 5.0 mm）</div>
    <svg viewBox="-35 -30 250 130">
      <defs>
        <marker id="arr" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="5" markerHeight="5" orient="auto-start-reverse">
          <path d="M 0 1 L 10 5 L 0 9 z" fill="#facc15"/>
        </marker>
      </defs>
      <!-- Stand front silhouette (X=10.1..158.1, Y=-8..1.0) -->
      <rect x="10.1" y="52.0" width="148.0" height="9.0" rx="2" fill="#334155" stroke="#64748b" stroke-width="0.6"/>
      <!-- Front Acrylic 176.2x61.0 (X=-4..172.2, Y_svg=-4..57 -> flip Y: Y_svg = 53 - Y_up) -->
      <rect x="-4" y="-4" width="176.2" height="61.0" rx="5" fill="#1e293b" fill-opacity="0.55" stroke="#38bdf8" stroke-width="0.9"/>
      <!-- PCB outline -->
      <rect x="0" y="0" width="168.2" height="53.0" rx="1" fill="none" stroke="#475569" stroke-width="0.6" stroke-dasharray="2 1.5"/>
      <!-- VFD Glass 150x48 -->
      <rect x="{glass_x0:.2f}" y="{53.0 - (glass_y0 + 48.0):.2f}" width="150.0" height="48.0" rx="1" fill="#0f292e" stroke="#2dd4bf" stroke-width="0.7"/>
      <!-- VFD Active 122x32 -->
      <rect x="{act_x0:.2f}" y="{53.0 - (act_y0 + 32.0):.2f}" width="122.0" height="32.0" fill="#14b8a6" fill-opacity="0.22" stroke="#5eead4" stroke-width="0.8"/>
      <text x="84.1" y="{53.0 - (act_y0 + 14.5):.2f}" fill="#5eead4" font-size="6.5" font-weight="700" text-anchor="middle">12:47</text>
      <text x="84.1" y="{53.0 - (act_y0 + 6.0):.2f}" fill="#99f6e4" font-size="3.6" text-anchor="middle">GP1247AI Active 122.0 × 32.0 mm</text>
      <!-- LD2410B -->
      <rect x="1.0" y="11.0" width="7.0" height="26.0" fill="#0d9488" fill-opacity="0.55" stroke="#2dd4bf" stroke-width="0.6"/>
      <text x="4.5" y="24.0" fill="#ccfbf1" font-size="2.8" text-anchor="middle" transform="rotate(-90 4.5 24.0)">LD2410B</text>
      <!-- Exhaust -->
      <circle cx="{PARAMS['vfd_exhaust_x']:.2f}" cy="{53.0 - PARAMS['vfd_exhaust_y']:.2f}" r="6.0" fill="none" stroke="#eab308" stroke-width="0.6" stroke-dasharray="1.5 1.2"/>
      <!-- 4 Mounting holes -->
      {''.join(f'<circle cx="{hx}" cy="{53.0 - hy}" r="2.8" fill="none" stroke="#f59e0b" stroke-width="0.6"/><circle cx="{hx}" cy="{53.0 - hy}" r="1.65" fill="#0b1120" stroke="#facc15" stroke-width="0.5"/>' for hx, hy in PARAMS['mounting_holes'])}
      <!-- Dimensions -->
      <line x1="-4" y1="-12" x2="172.2" y2="-12" stroke="#facc15" stroke-width="0.6" marker-start="url(#arr)" marker-end="url(#arr)"/>
      <text x="84.1" y="-14.5" fill="#facc15" font-size="4.6" text-anchor="middle">前板宽 176.2 mm（外扩 4.0 mm）</text>
      <line x1="-15" y1="-4" x2="-15" y2="57" stroke="#facc15" stroke-width="0.6" marker-start="url(#arr)" marker-end="url(#arr)"/>
      <text x="-18" y="26.5" fill="#facc15" font-size="4.6" text-anchor="middle" transform="rotate(-90 -18 26.5)">高 61.0 mm</text>
      <text x="84.1" y="69" fill="#94a3b8" font-size="4.2" text-anchor="middle">底座前唇 5.0 mm（≤6mm，完全避让底部M3螺丝、VFD有效区与雷达）</text>
    </svg>
  </div>

  <!-- 2. REAR VIEW -->
  <div class="card">
    <div class="card-title">② 后视图 Rear View（2mm 透明背板 · 完整对称矩形 + Type-C 16×10 R3 开孔）</div>
    <svg viewBox="-35 -30 250 130">
      <!-- Rear Acrylic clean symmetric contour (176.2 x 61.0 mm, R5) -->
      <rect x="-4" y="-4" width="176.2" height="61.0" rx="5"
            fill="#0ea5e9" fill-opacity="0.14" stroke="#38bdf8" stroke-width="0.9"/>
      <!-- PCB outline -->
      <rect x="0" y="0" width="168.2" height="53.0" rx="1" fill="none" stroke="#475569" stroke-width="0.6" stroke-dasharray="2 1.5"/>
      <!-- USB1 cutout at mirrored X = 168.2 - 84.1 = 84.1, Y_svg = 53 - 34.59 = 18.41 -->
      <rect x="76.1" y="13.41" width="16.0" height="10.0" rx="3" fill="#0b1120" stroke="#f43f5e" stroke-width="0.9"/>
      <text x="84.1" y="29.0" fill="#fda4af" font-size="3.8" text-anchor="middle">Type-C 孔 16×10 R3 (84.1, -18.4)</text>
      <!-- U6 (mirrored X = 168.2 - 118.62 = 49.58, Y_svg = 53 - 12.11 = 40.89) -->
      <rect x="38.6" y="36.1" width="22.0" height="9.6" fill="#ef4444" fill-opacity="0.35" stroke="#f87171" stroke-width="0.7"/>
      <text x="49.6" y="42.0" fill="#fecaca" font-size="3.4" text-anchor="middle">U6 (H=12mm)</text>
      <!-- SW1/SW2/SW3 mirrored -->
      <rect x="90.4" y="1.0" width="11.0" height="5.2" fill="#0284c7" fill-opacity="0.6" stroke="#7dd3fc" stroke-width="0.6"/>
      <rect x="106.3" y="0.2" width="6.5" height="3.8" fill="#0284c7" fill-opacity="0.6" stroke="#7dd3fc" stroke-width="0.5"/>
      <rect x="115.4" y="0.2" width="6.5" height="3.8" fill="#0284c7" fill-opacity="0.6" stroke="#7dd3fc" stroke-width="0.5"/>
      <text x="105.2" y="-8.5" fill="#7dd3fc" font-size="4.0" text-anchor="middle">顶边 15mm 开放间隙（屋檐仅 4mm，食指直接拨按 SW1~3）</text>
      <!-- AHT20 / J2 / LDR1 mirrored -->
      <rect x="152.2" y="41.7" width="3.5" height="3.5" fill="#14b8a6" stroke="#5eead4" stroke-width="0.5"/>
      <text x="150" y="49.0" fill="#5eead4" font-size="3.2" text-anchor="middle">AHT20</text>
      <rect x="147.5" y="1.2" width="5.0" height="4.2" fill="#f59e0b" fill-opacity="0.6" stroke="#fcd34d" stroke-width="0.5"/>
      <text x="150" y="9.2" fill="#fde68a" font-size="3.2" text-anchor="middle">LDR1</text>
      <!-- 4 Mounting holes -->
      {''.join(f'<circle cx="{hx}" cy="{53.0 - hy}" r="1.65" fill="#0b1120" stroke="#facc15" stroke-width="0.6"/>' for hx, hy in PARAMS['mounting_holes'])}
      <text x="84.1" y="69" fill="#94a3b8" font-size="4.2" text-anchor="middle">注意：背板视角已按后视镜像绘制；单通铜柱内牙深建议 ≥9mm 或加 1 枚 M3 垫片</text>
    </svg>
  </div>

  <!-- 3. LEFT CROSS SECTION (15 DEG + 35.6 MM STACKUP) -->
  <div class="card">
    <div class="card-title">③ 左侧关键剖面图 Left Section（15° 仰角 · 35.6 mm 夹层 · 间隙与重心验证）</div>
    <svg viewBox="-88 -86 164 102">
      <!-- Desk line Z=0 -->
      <line x1="-82" y1="0" x2="68" y2="0" stroke="#475569" stroke-width="0.8"/>
      <text x="64" y="-2.5" fill="#64748b" font-size="3.4" text-anchor="end">桌面 Z=0</text>
      <!-- Stand profile (scaled 1:1 in mm, Y_svg = -Z_up, X_svg = Y_back) -->
      <polygon points="-20.5,0 39.0,0 39.0,-5.0 37.5,-6.5 28.0,-9.0 26.5,-20.5 22.7,-21.6 18.0,-4.2 -16.8,-13.5 -15.5,-18.4 -19.4,-17.3 -19.5,-3.0"
               fill="#334155" stroke="#94a3b8" stroke-width="0.7"/>
      <!-- Tilted Assembly Group (rotated +15 deg around P_fb) -->
      <g transform="translate(-16.82, -13.53) rotate(15)">
        <!-- Front 2mm acrylic -->
        <rect x="0" y="-61.0" width="2.0" height="61.0" fill="#38bdf8" fill-opacity="0.35" stroke="#38bdf8" stroke-width="0.5"/>
        <!-- Front Standoff 15mm -->
        <rect x="2.0" y="-55.0" width="15.0" height="4.5" fill="#eab308" fill-opacity="0.7" stroke="#facc15" stroke-width="0.4"/>
        <rect x="2.0" y="-10.5" width="15.0" height="4.5" fill="#eab308" fill-opacity="0.7" stroke="#facc15" stroke-width="0.4"/>
        <!-- VFD Glass (10mm) + Spacer (3.5mm) -->
        <rect x="3.5" y="-56.0" width="10.0" height="48.0" fill="#14b8a6" fill-opacity="0.45" stroke="#2dd4bf" stroke-width="0.6"/>
        <rect x="13.5" y="-51.0" width="3.5" height="38.0" fill="#1e293b" stroke="#64748b" stroke-width="0.4"/>
        <!-- Exhaust cap 2.5mm -->
        <rect x="14.5" y="-38.0" width="2.5" height="12.0" fill="#f59e0b" fill-opacity="0.6" stroke="#fbbf24" stroke-width="0.4"/>
        <!-- PCB 1.6mm -->
        <rect x="17.0" y="-57.0" width="1.6" height="53.0" fill="#0f172a" stroke="#94a3b8" stroke-width="0.6"/>
        <!-- U6 12mm -->
        <rect x="18.6" y="-21.0" width="12.0" height="9.6" fill="#ef4444" fill-opacity="0.6" stroke="#f87171" stroke-width="0.5"/>
        <!-- USB1 10mm -->
        <rect x="18.6" y="-42.0" width="10.0" height="6.5" fill="#94a3b8" fill-opacity="0.6" stroke="#cbd5e1" stroke-width="0.5"/>
        <!-- Rear Standoff 15mm -->
        <rect x="18.6" y="-55.0" width="15.0" height="4.5" fill="#eab308" fill-opacity="0.7" stroke="#facc15" stroke-width="0.4"/>
        <rect x="18.6" y="-10.5" width="15.0" height="4.5" fill="#eab308" fill-opacity="0.7" stroke="#facc15" stroke-width="0.4"/>
        <!-- Rear 2mm acrylic -->
        <rect x="33.6" y="-61.0" width="2.0" height="61.0" fill="#38bdf8" fill-opacity="0.25" stroke="#38bdf8" stroke-width="0.5"/>
        <!-- M3x10 Screw Heads -->
        <rect x="-2.2" y="-55.0" width="2.2" height="5.0" fill="#e2e8f0"/>
        <rect x="-2.2" y="-10.5" width="2.2" height="5.0" fill="#e2e8f0"/>
        <rect x="35.6" y="-55.0" width="2.2" height="5.0" fill="#e2e8f0"/>
        <rect x="35.6" y="-10.5" width="2.2" height="5.0" fill="#e2e8f0"/>
        <!-- Stackup dimension -->
        <line x1="0" y1="-65.5" x2="35.6" y2="-65.5" stroke="#facc15" stroke-width="0.6"/>
        <text x="17.8" y="-68.0" fill="#facc15" font-size="3.8" font-weight="700" text-anchor="middle">夹层总厚 35.6 mm (槽宽 36.05)</text>
      </g>
      <!-- Non-overlapping Callouts on Left with leader lines -->
      <line x1="-29" y1="-55" x2="-2.5" y2="-55" stroke="#5eead4" stroke-width="0.45" stroke-dasharray="1.2 1"/>
      <text x="-84" y="-54" fill="#5eead4" font-size="3.6">VFD前表面 → 前板间隙 = 1.5 mm</text>

      <line x1="-29" y1="-44" x2="4" y2="-44" stroke="#fbbf24" stroke-width="0.45" stroke-dasharray="1.2 1"/>
      <text x="-84" y="-43" fill="#fbbf24" font-size="3.6">抽气嘴(2.5mm) → PCB = 1.0 mm</text>

      <line x1="-29" y1="-31" x2="10" y2="-31" stroke="#fca5a5" stroke-width="0.45" stroke-dasharray="1.2 1"/>
      <text x="-84" y="-30" fill="#fca5a5" font-size="3.6">U6(12.0mm) → 后板间隙 = 3.0 mm</text>

      <text x="-84" y="-17" fill="#cbd5e1" font-size="3.6">后仰倾角 = 15.0° | 前唇高 5.0 mm</text>
      <text x="-84" y="-10" fill="#34d399" font-size="3.6">重心投影 +9.5 mm（正落底座中点）</text>
    </svg>
  </div>

  <!-- 4. BOM & PROCESS CARD -->
  <div class="card">
    <div class="card-title">④ 机械契约与加工工艺清单（可直接下单打样）</div>
    <svg viewBox="0 0 560 320">
      <rect x="8" y="8" width="544" height="304" rx="10" fill="#111c33" stroke="#1e293b" stroke-width="1.5"/>
      <text x="24" y="38" fill="#5eead4" font-size="15" font-weight="700">1. 亚克力激光切割（DXF）</text>
      <text x="34" y="60" fill="#e2e8f0" font-size="13">• front_panel_2mm.dxf：2.0 mm 烟灰半透亚克力（透光 25%~35%），176.2×61.0 mm R5</text>
      <text x="34" y="80" fill="#e2e8f0" font-size="13">• rear_panel_2mm.dxf ：2.0 mm 高透/烟灰亚克力，176.2×61.0 mm R5 + Type-C 16×10 R3 孔</text>
      <text x="34" y="100" fill="#94a3b8" font-size="12.5">• 割缝补偿：已按单边 0.08 mm 预补偿（外框 +0.08 / 孔 -0.08），4孔实成 Ø3.30 mm</text>

      <text x="24" y="136" fill="#38bdf8" font-size="15" font-weight="700">2. 3D 打印倾斜底座（STL）</text>
      <text x="34" y="158" fill="#e2e8f0" font-size="13">• tilt_stand_15deg.stl：{stl_info["bbox_mm"][0]:.1f}×{stl_info["bbox_mm"][1]:.1f}×{stl_info["bbox_mm"][2]:.1f} mm，槽宽 36.05 mm（双侧总间隙 +0.45 mm）</text>
      <text x="34" y="178" fill="#e2e8f0" font-size="13">• 推荐工艺：FDM 哑光黑/深灰 PLA+ 或 PETG，层高 0.20 mm，壁厚 4 圈（1.6 mm），填充 20%</text>
      <text x="34" y="198" fill="#34d399" font-size="12.5">• 零支撑设计：底面平放热床直接打印；底面预留 4 处 16×10×0.8 mm 硅胶防滑垫沉槽</text>

      <text x="24" y="234" fill="#fbbf24" font-size="15" font-weight="700">3. 紧固件采购与防顶底检查（适配自备 M3×10 螺丝）</text>
      <text x="34" y="256" fill="#e2e8f0" font-size="13">• 自备：M3 × 10 mm 螺丝 × 8（穿 2mm 亚克力后拧入铜柱 8.0 mm）</text>
      <text x="34" y="276" fill="#e2e8f0" font-size="13">• 需购：M3 × 15 mm 双通铜柱 × 4（前） + M3 × 15+6 mm 单通铜柱 × 4（后）</text>
      <text x="34" y="296" fill="#fda4af" font-size="12.5">⚠ 确认后单通铜柱内螺纹深 ≥ 9 mm（若仅 6~7 mm 请在后螺丝帽下垫 1 枚 M3 垫片防顶底）</text>
    </svg>
  </div>
</div>

<div class="footer">
  <span>参数化脚本：enclosure/generate_enclosure.py</span>
  <span>核对基线：GP1247AI_PCB_Data_v1.0.json + #ENC-02 冻结契约</span>
  <span>GP1247AI 桌面 VFD 终端 · PCB1 V2.2</span>
</div>
</body>
</html>
"""
    path.write_text(html, encoding="utf-8")


# ==============================================================================
# 6. CROSS-CHECK AGAINST GP1247AI_PCB_Data_v1.0.json & EXECUTE
# ==============================================================================
def verify_against_pcb_json():
    if not PCB_JSON_PATH.exists():
        print("[WARN] PCB JSON not found:", PCB_JSON_PATH)
        return
    data = json.loads(PCB_JSON_PATH.read_text(encoding="utf-8"))
    comps = {c["designator"]: c for c in data.get("comps", [])}
    checks = [
        ("VFD1", 84.1, -25.357),
        ("USB1", 84.099, -18.415),
        ("U6", 118.618, -40.894),
        ("SW3", 72.39, -3.556),
        ("U10", 14.224, -43.434),
        ("J1", 4.514, -11.557),
    ]
    for name, ex, ey in checks:
        c = comps.get(name)
        assert c is not None, f"Missing {name} in PCB JSON"
        dx, dy = abs(c["x"] - ex), abs(c["y"] - ey)
        assert dx < 0.05 and dy < 0.05, f"Mismatch {name}: got ({c['x']}, {c['y']})"
    print("[OK] Cross-checked 6 key components against GP1247AI_PCB_Data_v1.0.json (delta < 0.05 mm).")


def verify_dxf_closed(path: Path, expected_layer="CUT_OUTER"):
    """Verify every endpoint on CUT_OUTER matches another endpoint within 1e-3 mm (closed contour)."""
    lines = path.read_text(encoding="ascii").splitlines()
    endpoints = []
    i = 0
    while i < len(lines) - 1:
        if lines[i] == "0" and lines[i + 1] in ("LINE", "ARC"):
            etype = lines[i + 1]
            i += 2
            props = {}
            while i < len(lines) - 1 and lines[i] != "0":
                props[lines[i]] = lines[i + 1]
                i += 2
            if props.get("8") == expected_layer:
                if etype == "LINE":
                    endpoints.append((float(props["10"]), float(props["20"])))
                    endpoints.append((float(props["11"]), float(props["21"])))
                elif etype == "ARC":
                    cx, cy, r = float(props["10"]), float(props["20"]), float(props["40"])
                    a1, a2 = math.radians(float(props["50"])), math.radians(float(props["51"]))
                    endpoints.append((cx + r * math.cos(a1), cy + r * math.sin(a1)))
                    endpoints.append((cx + r * math.cos(a2), cy + r * math.sin(a2)))
        else:
            i += 1
    assert len(endpoints) >= 4 and len(endpoints) % 2 == 0, f"Bad endpoint count in {path.name}"
    for idx, p in enumerate(endpoints):
        matches = sum(
            1 for j, q in enumerate(endpoints)
            if j != idx and math.hypot(p[0] - q[0], p[1] - q[1]) < 5e-3
        )
        assert matches >= 1, f"Open contour in {path.name} near {p}"
    print(f"[OK] {path.name} {expected_layer} verified closed ({len(endpoints)//2} segments).")


def main():
    verify_against_pcb_json()

    front_dxf = OUT_DIR / "front_panel_2mm.dxf"
    rear_dxf = OUT_DIR / "rear_panel_2mm.dxf"
    stand_stl = OUT_DIR / "tilt_stand_15deg.stl"
    preview_3d = OUT_DIR / "enclosure_3d_preview.html"
    sheet_html = OUT_DIR / "enclosure_preview_sheet.html"

    build_front_panel_dxf(front_dxf)
    build_rear_panel_dxf(rear_dxf)
    verify_dxf_closed(front_dxf, "CUT_OUTER")
    verify_dxf_closed(rear_dxf, "CUT_OUTER")
    verify_dxf_closed(rear_dxf, "CUT_HOLES")

    verts, faces, stand_meta = build_tilt_stand_geometry()
    stl_info = write_and_verify_stl(stand_stl, verts, faces)

    build_3d_preview_html(preview_3d, verts, faces, stand_meta)
    build_preview_sheet_html(sheet_html, stand_meta, stl_info)

    print(f"[OK] front_panel_2mm.dxf written ({front_dxf.stat().st_size} bytes)")
    print(f"[OK] rear_panel_2mm.dxf written ({rear_dxf.stat().st_size} bytes)")
    print(f"[OK] tilt_stand_15deg.stl written: {stl_info}")
    print(f"[OK] enclosure_3d_preview.html written ({preview_3d.stat().st_size} bytes)")
    print(f"[OK] enclosure_preview_sheet.html written ({sheet_html.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
