#!/usr/bin/env python3
"""
KDI-1 Rev D Hardware Review Fix Pass (M1, M2, M3, R1, R3) — v3.
Runs reproducibly on top of /home/box/agent-data/pcb/assistant-2/kdi1-archive/kdi1_pre_review_fixes.kicad_pcb.
"""
import math, os, re, subprocess, sys
import pcbnew

DIR = "/home/box/agent-data/pcb/assistant-2/kdi1-layout"
PCB_PATH = os.path.join(DIR, "kdi1.kicad_pcb")
SCH_ETH  = os.path.join(DIR, "05_eth_100baset1.kicad_sch")

# M2: Ensure D4 in 05_eth_100baset1.kicad_sch is Nexperia PESD2ETH1G-TR (C2594873)
with open(SCH_ETH, "r", encoding="utf-8") as f:
    s_eth = f.read()
s_eth_new = s_eth.replace("PESD2ETH1GT-QR", "PESD2ETH1G-TR").replace("C20235764", "C2594873")
if s_eth_new != s_eth:
    with open(SCH_ETH, "w", encoding="utf-8") as f:
        f.write(s_eth_new)

board = pcbnew.LoadBoard(PCB_PATH)
net_map = {n.GetNetname(): n for n in board.GetNetsByName().values()}

def add_trk(net_name, layer, p1, p2, w_mm):
    tr = pcbnew.PCB_TRACK(board)
    tr.SetLayer(layer)
    tr.SetNet(net_map[net_name])
    tr.SetWidth(pcbnew.FromMM(w_mm))
    tr.SetStart(pcbnew.VECTOR2I(pcbnew.FromMM(p1[0]), pcbnew.FromMM(p1[1])))
    tr.SetEnd(pcbnew.VECTOR2I(pcbnew.FromMM(p2[0]), pcbnew.FromMM(p2[1])))
    board.Add(tr)
    return tr

def add_poly(net_name, layer, pts, w_mm):
    for a, b in zip(pts[:-1], pts[1:]):
        if math.hypot(b[0]-a[0], b[1]-a[1]) > 1e-4:
            add_trk(net_name, layer, a, b, w_mm)

def add_via(net_name, pt, d_mm=0.60, dr_mm=0.30):
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(pt[0]), pcbnew.FromMM(pt[1])))
    v.SetWidth(pcbnew.FromMM(d_mm))
    v.SetDrill(pcbnew.FromMM(dr_mm))
    v.SetViaType(pcbnew.VIATYPE_THROUGH)
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    v.SetNet(net_map[net_name])
    board.Add(v)
    return v

def del_net_tracks(net_names, layers=None):
    cnt = 0
    for t in list(board.GetTracks()):
        if t.GetNetname() in net_names:
            if layers is None or t.Type() == pcbnew.PCB_VIA_T or t.GetLayer() in layers:
                board.Delete(t)
                cnt += 1
    return cnt

def move_fp(ref, x, y, rot_deg=None):
    fp = board.FindFootprintByReference(ref)
    fp.SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y)))
    if rot_deg is not None:
        fp.SetOrientationDegrees(rot_deg)
    return fp

def pad_xy(ref, num):
    fp = board.FindFootprintByReference(ref)
    p = fp.FindPadByNumber(str(num))
    pos = p.GetPosition()
    return (pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y))

def poly_len(pts):
    return sum(math.hypot(b[0]-a[0], b[1]-a[1]) for a, b in zip(pts[:-1], pts[1:]))

# M2: Update D4 value on PCB (keep D4 at its clean original open spot (64.00, 20.50) rot=0!)
board.FindFootprintByReference("D4").SetValue("PESD2ETH1G-TR")

# ---------------------------------------------------------------------------
# M1: 100BASE-T1 Coupled Diff Pair (0.172mm width / 0.155mm gap -> pitch 0.327mm)
#     0 vias, F.Cu over solid In1.Cu GND, 4-layer copper void under L4, <=1mm skew
# ---------------------------------------------------------------------------
# 1a. 4-layer copper void directly under L4 CMC body (clear of VDDA_PHY via @(57.38,22.0))
ka = pcbnew.ZONE(board)
ka.SetIsRuleArea(True)
ka.SetDoNotAllowCopperPour(True)
ka.SetDoNotAllowTracks(True)
ka.SetDoNotAllowVias(True)
ka.SetDoNotAllowPads(False)
ka.SetDoNotAllowFootprints(False)
lset = pcbnew.LSET()
for lyr in (pcbnew.F_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu, pcbnew.B_Cu):
    lset.AddLayer(lyr)
ka.SetLayerSet(lset)
poly = ka.Outline()
poly.NewOutline()
for px, py in [(57.90, 20.85), (60.50, 20.85), (60.50, 22.15), (57.90, 22.15)]:
    poly.Append(pcbnew.FromMM(px), pcbnew.FromMM(py))
board.Add(ka)

# 1b. Place small T1 passives symmetrically with full courtyard clearance (U6, L4, J2, D4, R32, R33 clean!)
move_fp("C43", 58.45, 25.60, 90)
move_fp("C44", 59.95, 25.60, 90)
if pad_xy("C43", 1)[1] < pad_xy("C43", 2)[1]:
    move_fp("C43", 58.45, 25.60, -90)
    move_fp("C44", 59.95, 25.60, -90)

# Keep R30/R31 at clean y=16.50 (zero courtyard overlap with J2 or L4!)
move_fp("R30", 58.25, 16.50, 90)
move_fp("R31", 60.15, 16.50, 90)
if pad_xy("R30", 1)[1] < pad_xy("R30", 2)[1]:
    move_fp("R30", 58.25, 16.50, -90)
    move_fp("R31", 60.15, 16.50, -90)

# Move R27, R28, R29, C45 into open space east of R32/R33 (x=71..74, y=20.5..23.0, strictly between y=18.38 and y=25.50!)
# Nudge R32/R33 slightly north (y=20.20 / 22.20) so R28..R27 sit at y=24.80 cleanly above MCU_EXT_GPIO_0 (y=26.625)
move_fp("R32", 67.60, 20.20, 0)
if pad_xy("R32", 1)[0] > pad_xy("R32", 2)[0]:
    move_fp("R32", 67.60, 20.20, 180)
move_fp("R33", 67.60, 22.20, 0)
if pad_xy("R33", 1)[0] > pad_xy("R33", 2)[0]:
    move_fp("R33", 67.60, 22.20, 180)
# Re-route short AUX_ETH_P / AUX_ETH_N stubs cleanly from moved R32.2 / R33.2 to J6.1 / J6.2
_rm1 = [t for t in board.GetTracks() if t.GetNetname() in ("AUX_ETH_P", "AUX_ETH_N")]
for t in _rm1:
    board.Remove(t)
add_poly("AUX_ETH_P", pcbnew.F_Cu, [pad_xy("R32", 2), (69.75, 20.20), (71.05, 21.50), (72.50, 21.50)], 0.172)
v_aux_n = (69.80, 22.20)
add_trk("AUX_ETH_N", pcbnew.F_Cu, pad_xy("R33", 2), v_aux_n, 0.172)
add_via("AUX_ETH_N", v_aux_n)
add_poly("AUX_ETH_N", pcbnew.B_Cu, [v_aux_n, (70.66, 22.20), (72.50, 24.04)], 0.172)

# Vertical 0603 row in open pocket (x=61.75..68.65, y=23.30..26.30) — clears R33 (22.95) AND MCU_EXT_GPIO_0 (26.625):
move_fp("R29", 62.80, 24.80, 90)
if pad_xy("R29", 2)[1] > pad_xy("R29", 1)[1]:
    move_fp("R29", 62.80, 24.80, 270)
move_fp("C45", 64.60, 24.80, 90)
if pad_xy("C45", 2)[1] > pad_xy("C45", 1)[1]:
    move_fp("C45", 64.60, 24.80, 270)
move_fp("R28", 66.40, 24.80, 90)
if pad_xy("R28", 1)[1] > pad_xy("R28", 2)[1]:
    move_fp("R28", 66.40, 24.80, 270)
move_fp("R27", 68.20, 24.80, 90)
if pad_xy("R27", 1)[1] > pad_xy("R27", 2)[1]:
    move_fp("R27", 68.20, 24.80, 270)

# Rip up T1 nets + MDI_CM_NODE
del_net_tracks({"PHY_TRD_P", "PHY_TRD_M", "MDI_P_PRE", "MDI_M_PRE", "MDI_BUS_P", "MDI_BUS_M", "INV_ETH_P", "INV_ETH_N", "MDI_CM_NODE"})

W_T1 = 0.172
PITCH_T1 = 0.327
cx = 59.20
x_p = cx - PITCH_T1 / 2.0  # 59.0365
x_m = cx + PITCH_T1 / 2.0  # 59.3635

u6_p, u6_m = pad_xy("U6", 12), pad_xy("U6", 13)
c43_1, c43_2 = pad_xy("C43", 1), pad_xy("C43", 2)
c44_1, c44_2 = pad_xy("C44", 1), pad_xy("C44", 2)
l4_1, l4_4 = pad_xy("L4", 1), pad_xy("L4", 4)
l4_2, l4_3 = pad_xy("L4", 2), pad_xy("L4", 3)
d4_1, d4_2, d4_3 = pad_xy("D4", 1), pad_xy("D4", 2), pad_xy("D4", 3)
r30_1, r30_2 = pad_xy("R30", 1), pad_xy("R30", 2)
r31_1, r31_2 = pad_xy("R31", 1), pad_xy("R31", 2)
r27_1, r27_2 = pad_xy("R27", 1), pad_xy("R27", 2)
r28_1, r28_2 = pad_xy("R28", 1), pad_xy("R28", 2)
r29_1, r29_2 = pad_xy("R29", 1), pad_xy("R29", 2)
c45_1, c45_2 = pad_xy("C45", 1), pad_xy("C45", 2)
r32_1, r33_1 = pad_xy("R32", 1), pad_xy("R33", 1)
j2_13, j2_8 = pad_xy("J2", 13), pad_xy("J2", 8)

# Seg 1: PHY_TRD_P / PHY_TRD_M (0 vias, F.Cu, clear of C43/C44 pads, VDDA_PHY @(61.0,27.5), PHY_CRS_DV @(58.0,27.89))
pts_trd_p = [u6_p, (u6_p[0], 27.15), (60.90, 26.75), (60.90, 25.60), (59.225, 25.60), c43_1]
pts_trd_m = [u6_m, (u6_m[0], 27.85), (59.70, 27.55), (58.20, 27.55), (58.20, 27.20), (59.95, 27.20), c44_1]
add_poly("PHY_TRD_P", pcbnew.F_Cu, pts_trd_p, W_T1)
add_poly("PHY_TRD_M", pcbnew.F_Cu, pts_trd_m, W_T1)

# Seg 2: MDI_P_PRE / MDI_M_PRE (0 vias, F.Cu, coupled 0.172/0.155mm, 0.00mm skew)
pts_pre_p = [c43_2, (x_p, 24.24), (x_p, 23.44), l4_1]
pts_pre_m = [c44_2, (x_m, 24.24), (x_m, 23.44), l4_4]
add_poly("MDI_P_PRE", pcbnew.F_Cu, pts_pre_p, W_T1)
add_poly("MDI_M_PRE", pcbnew.F_Cu, pts_pre_m, W_T1)

# Seg 3: MDI_BUS_P / MDI_BUS_M (0 vias, F.Cu, coupled main trunk L4.2/3 -> R30.1/R31.1 + symmetric taps to D4, R32/R33, R27/R28)
pts_bus_p = [l4_2, (x_p, 19.56), (x_p, 17.91), r30_1]
pts_bus_m = [l4_3, (x_m, 19.56), (x_m, 17.91), r31_1]
add_poly("MDI_BUS_P", pcbnew.F_Cu, pts_bus_p, W_T1)
add_poly("MDI_BUS_M", pcbnew.F_Cu, pts_bus_m, W_T1)

# Planar zero-crossing symmetric equal-length stubs (0 vias on MDI_BUS_P/M, F.Cu!):
# (a) ESD stubs (trunk -> D4.1 / D4.2) — matched to <= 0.05 mm!
esd_p = [r30_1, (59.08, 16.50), (61.45, 16.50), (61.45, 19.55), d4_1]
len_esd_p = poly_len(esd_p)
# Base M ESD stub from R31.1 along coupled parallel corridor, with symmetric west/east jog to match len_esd_p
# R31.1 (60.15, 17.32) -> (60.80, 17.97) -> (60.80, 21.45) -> D4.2 (63.06, 21.45) = 0.92 + 3.48 + 2.26 = 6.66 mm
# Target len_esd_p ~ 7.38 mm -> add small symmetric meander along x=60.80..61.16
esd_m_base = [r31_1, (60.80, 17.97), (60.80, 21.45), d4_2]
extra_esd = max(0.0, (len_esd_p - poly_len(esd_m_base)) / 2.0)
esd_m = [r31_1, (60.80, 17.97), (60.80, 20.25), (60.80 + extra_esd, 20.25), (60.80 + extra_esd, 21.05), (60.80, 21.05), (60.80, 21.45), d4_2]

# (b) DNP J6 stubs (D4.1 -> R32.1, D4.2 -> R33.1) — minimized & matched!
j6_p = [d4_1, (66.12, 19.55), r32_1]
j6_m = [d4_2, (66.02, 21.45), r33_1]

# (c) CM termination stubs (R32.1 -> R27.1 through R33 gap x=67.60; R33.1 -> R28.1 matched!)
cm_p = [r32_1, (67.60, 21.03), (67.60, 23.38), r27_1]
len_cm_p = poly_len(cm_p)
# R33.1 (66.77, 22.20) -> west to x_jog -> south to y=23.60 -> R28.1 (66.40, 23.98)
# Base straight length ~ 2.15 mm; add symmetric west jog to match len_cm_p (~4.37 mm)
cm_m_base = [r33_1, (66.40, 22.57), r28_1]
extra_cm = max(0.0, (len_cm_p - poly_len(cm_m_base)) / 2.0)
x_cmm = 66.40 - extra_cm
cm_m = [r33_1, (66.40, 22.57), (x_cmm, 22.57), (x_cmm, 23.25), (66.40, 23.25), r28_1]

for seg in (esd_p, j6_p, cm_p):
    add_poly("MDI_BUS_P", pcbnew.F_Cu, seg, W_T1)
for seg in (esd_m, j6_m, cm_m):
    add_poly("MDI_BUS_M", pcbnew.F_Cu, seg, W_T1)
print(f"MDI_BUS stubs: ESD P={poly_len(esd_p):.2f}/M={poly_len(esd_m):.2f} | DNP_J6 P={poly_len(j6_p):.2f}/M={poly_len(j6_m):.2f} | CM P={poly_len(cm_p):.2f}/M={poly_len(cm_m):.2f}")

# Jog MCU_EXT_GPIO_2 F.Cu segment cleanly through the 0.74mm center gap of R28..R27 at y=24.80, keeping both vias untouched at y=25.50!
_rm2 = []
for t in board.GetTracks():
    if t.GetNetname() == "MCU_EXT_GPIO_2" and not isinstance(t, pcbnew.PCB_VIA) and t.GetLayerName() == "F.Cu":
        s, e = t.GetStart(), t.GetEnd()
        if abs(pcbnew.ToMM(s.y) - 25.50) < 0.05 and abs(pcbnew.ToMM(e.y) - 25.50) < 0.05 and min(pcbnew.ToMM(s.x), pcbnew.ToMM(e.x)) > 60:
            _rm2.append(t)
for t in _rm2:
    board.Remove(t)
add_poly("MCU_EXT_GPIO_2", pcbnew.F_Cu, [(61.625, 25.50), (62.10, 24.80), (69.05, 24.80), (69.75, 25.50), (74.25, 25.50)], 0.180)

# Local F.Cu MDI_CM_NODE bar along y=25.62 connecting R29.1 -> C45.1 -> R28.2 -> R27.2 (0 vias!)
add_poly("MDI_CM_NODE", pcbnew.F_Cu, [r29_1, c45_1, r28_2, r27_2], 0.25)

# Connect R29.2 (62.80) and C45.2 (64.60) to CHASSIS_GND via B.Cu to existing CHASSIS_GND via @(65.00, 20.50)
add_poly("CHASSIS_GND", pcbnew.F_Cu, [r29_2, c45_2], 0.45)
v_cm_cg = (63.70, 23.00)
add_poly("CHASSIS_GND", pcbnew.F_Cu, [r29_2, (62.80, 23.30), v_cm_cg], 0.45)
add_via("CHASSIS_GND", v_cm_cg)
add_poly("CHASSIS_GND", pcbnew.B_Cu, [v_cm_cg, (65.00, 21.70), (65.00, 20.50)], 0.80)

# Seg 4: INV_ETH_P / INV_ETH_N (R30.2/R31.2 -> J2.13/J2.8), 0 vias, F.Cu, coupled 0.172/0.155mm, <=0.1mm skew!
# R30.2 is at (58.25, 15.675), R31.2 is at (60.15, 15.675) -> well clear of y_n=13.85, y_p=14.177!
y_n = 13.850
y_p = y_n + PITCH_T1  # 14.177
pts_eth_p = [
    r30_2,
    (58.25, 14.50),
    (57.93, y_p),
    (39.60, y_p),
    (39.00, 13.58),
    j2_13,
]
len_eth_p = poly_len(pts_eth_p)
pts_eth_n = [
    r31_2,
    (60.15, 14.40),
    (59.60, y_n),
    (55.50, y_n),
    (55.50, 7.20),
    (51.50, 7.20),
    (51.50, 6.60),
    (54.00, 6.60),
    j2_8,
]
diff = len_eth_p - poly_len(pts_eth_n)
x_w = min(53.50, max(48.00, 51.50 - diff / 2.0))
pts_eth_n[5] = (x_w, 7.20)
pts_eth_n[6] = (x_w, 6.60)
add_poly("INV_ETH_P", pcbnew.F_Cu, pts_eth_p, W_T1)
add_poly("INV_ETH_N", pcbnew.F_Cu, pts_eth_n, W_T1)
print(f"M1 trunk lengths: PHY_TRD P={poly_len(pts_trd_p):.2f}/M={poly_len(pts_trd_m):.2f} | MDI_PRE P={poly_len(pts_pre_p):.2f}/M={poly_len(pts_pre_m):.2f} | MDI_BUS trunk P={poly_len(pts_bus_p):.2f}/M={poly_len(pts_bus_m):.2f} | INV_ETH P={poly_len(pts_eth_p):.2f}/N={poly_len(pts_eth_n):.2f}")

# ---------------------------------------------------------------------------
# R1a: USB_DP / USB_DM coupled 90 ohm pair (0.233 / 0.155mm, pitch 0.388mm), 0 vias, F.Cu
#      y_dm=56.80, y_dp=57.188 clears U4 pads (bottom 56.45) by 0.23mm AND VBAT_SENSE via (top 57.50) by 0.20mm!
# ---------------------------------------------------------------------------
del_net_tracks({"USB_DP", "USB_DM"})
W_USB = 0.233
PITCH_USB = 0.388
r39_2, r40_2 = pad_xy("R39", 2), pad_xy("R40", 2)
u4_71, u4_70 = pad_xy("U4", 71), pad_xy("U4", 70)
y_dm = 56.800
y_dp = y_dm + PITCH_USB  # 57.188
pts_usb_dp = [r39_2, (61.82, 58.80), (64.75, 58.80), (66.36, y_dp), (71.50, y_dp), u4_71]
pts_usb_dm = [r40_2, (65.18, y_dm), (71.00, y_dm), u4_70]
add_poly("USB_DP", pcbnew.F_Cu, pts_usb_dp, W_USB)
add_poly("USB_DM", pcbnew.F_Cu, pts_usb_dm, W_USB)
print(f"R1 USB_DP={poly_len(pts_usb_dp):.2f}mm (0 vias), USB_DM={poly_len(pts_usb_dm):.2f}mm (0 vias)")

# ---------------------------------------------------------------------------
# R1b: Fix INV_CAN_L crossing In2.Cu +3V3/GND split at x=38.80 (shift to x=37.80, remove old stub)
# ---------------------------------------------------------------------------
for t in list(board.GetTracks()):
    if t.GetNetname() == "INV_CAN_L":
        if t.Type() == pcbnew.PCB_VIA_T:
            p = t.GetPosition()
            if abs(pcbnew.ToMM(p.x) - 38.9) < 0.2 and abs(pcbnew.ToMM(p.y) - 20.27) < 0.3:
                board.Delete(t)
        elif t.Type() == pcbnew.PCB_TRACE_T:
            s, e = t.GetStart(), t.GetEnd()
            sx, sy, ex, ey = pcbnew.ToMM(s.x), pcbnew.ToMM(s.y), pcbnew.ToMM(e.x), pcbnew.ToMM(e.y)
            if t.GetLayer() == pcbnew.B_Cu and (abs(sx - 38.9) < 0.2 or abs(ex - 38.9) < 0.2):
                board.Delete(t)
            elif t.GetLayer() == pcbnew.F_Cu and abs(sy - 20.27) < 0.1 and abs(ey - 20.27) < 0.1 and max(sx, ex) > 38.5:
                board.Delete(t)
v_canl = (37.80, 20.27)
add_trk("INV_CAN_L", pcbnew.F_Cu, pad_xy("L3", 3), v_canl, 0.150)
add_via("INV_CAN_L", v_canl)
add_poly("INV_CAN_L", pcbnew.B_Cu, [v_canl, (37.80, 27.04), (34.91, 27.04)], 0.150)

# ---------------------------------------------------------------------------
# R3: Q2 4 thermal vias + B.Cu LV_SW_OUT thermal pours (split north/south of B.Cu CHASSIS_GND @y=9.75!)
#     + widen open CHASSIS_GND perimeter/return trunks to 1.50mm
# ---------------------------------------------------------------------------
for vx, vy in [(21.00, 7.80), (23.50, 7.80), (21.00, 11.20), (23.50, 11.20)]:
    add_via("LV_SW_OUT", (vx, vy), d_mm=0.60, dr_mm=0.30)

for (y1, y2) in [(6.60, 9.00), (10.50, 12.10)]:
    q2z = pcbnew.ZONE(board)
    q2z.SetLayer(pcbnew.B_Cu)
    q2z.SetNet(net_map["LV_SW_OUT"])
    q2z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
    q2z.SetLocalClearance(pcbnew.FromMM(0.20))
    qp = q2z.Outline()
    qp.NewOutline()
    for px, py in [(19.50, y1), (25.00, y1), (25.00, y2), (19.50, y2)]:
        qp.Append(pcbnew.FromMM(px), pcbnew.FromMM(py))
    board.Add(q2z)

widened = 0
for t in board.GetTracks():
    if t.GetNetname() == "CHASSIS_GND" and t.Type() == pcbnew.PCB_TRACE_T:
        s, e = t.GetStart(), t.GetEnd()
        sx, sy, ex, ey = pcbnew.ToMM(s.x), pcbnew.ToMM(s.y), pcbnew.ToMM(e.x), pcbnew.ToMM(e.y)
        ln = math.hypot(ex-sx, ey-sy)
        if ln >= 5.0 and ((abs(sy-73.5)<0.3 and abs(ey-73.5)<0.3) or
                          (abs(sy-72.5)<0.3 and abs(ey-72.5)<0.3) or
                          (abs(sy-14.38)<0.3 and abs(ey-14.38)<0.3) or
                          (abs(sx-102.75)<0.3 and abs(ex-102.75)<0.3) or
                          (abs(sx-65.0)<0.3 and abs(ex-65.0)<0.3)):
            t.SetWidth(pcbnew.FromMM(1.50))
            widened += 1
print(f"R3: Q2 4 thermal vias + 2 B.Cu LV_SW_OUT pours; widened {widened} CHASSIS_GND trunk segs to 1.50mm")

# ---------------------------------------------------------------------------
# M3: ALL visible silkscreen texts >= 1.0mm height & >= 0.15mm stroke + clean refdes placement
# ---------------------------------------------------------------------------
for fp in board.GetFootprints():
    for t in [fp.Reference(), fp.Value()]:
        if "Silk" in t.GetLayerName() and t.IsVisible():
            h = pcbnew.ToMM(t.GetTextHeight())
            sw = pcbnew.ToMM(t.GetTextThickness())
            if h < 1.0 - 1e-4 or sw < 0.15 - 1e-4:
                t.SetTextHeight(pcbnew.FromMM(max(1.0, h)))
                t.SetTextWidth(pcbnew.FromMM(max(1.0, pcbnew.ToMM(t.GetTextWidth()))))
                t.SetTextThickness(pcbnew.FromMM(max(0.15, sw)))
for d in board.GetDrawings():
    if "Silk" in d.GetLayerName() and hasattr(d, "GetTextHeight"):
        h = pcbnew.ToMM(d.GetTextHeight())
        sw = pcbnew.ToMM(d.GetTextThickness())
        if h < 1.0 - 1e-4 or sw < 0.15 - 1e-4:
            d.SetTextHeight(pcbnew.FromMM(max(1.0, h)))
            d.SetTextWidth(pcbnew.FromMM(max(1.0, pcbnew.ToMM(d.GetTextWidth()))))
            d.SetTextThickness(pcbnew.FromMM(max(0.15, sw)))

board.FindFootprintByReference("J2").Reference().SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(30.50), pcbnew.FromMM(9.50)))
board.FindFootprintByReference("J3").Reference().SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(72.00), pcbnew.FromMM(9.50)))
board.FindFootprintByReference("U3").Reference().SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(29.50), pcbnew.FromMM(67.85)))

board.Save(PCB_PATH)
subprocess.run(["/usr/bin/python3", "-c", f"""
import os, pcbnew
b = pcbnew.LoadBoard({PCB_PATH!r})
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save({PCB_PATH!r})
os._exit(0)
"""], check=True)
print("Zones refilled and saved.")
os._exit(0)
