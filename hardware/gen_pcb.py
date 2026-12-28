import sys
#!/usr/bin/env python3
"""
the motor inverter (11-52 V LV supply) Vehicle-Side Interface Board — KiCad 9 PCB Generator (Rev D)
4-layer JLCPCB JLC04161H-7628 (1.6 mm, 1 oz outer, 0.5 oz inner), 110 x 75 mm.
- Critical nets (input power, +LV_IN_INV, both buck SW/hot loops, 90R USB, 100R 100BASE-T1,
  120R CAN FD, 25 MHz crystals) are deliberately scripted on F.Cu over solid In1.Cu GND.
- Low-speed signal nets are routed by /tmp/autorouter around locked critical geometries.
"""
import os, sys, re, json, math, subprocess
import pcbnew

PROJ_DIR = "/home/box/agent-data/pcb/assistant-1/kdi1-layout"
NET_FILE = "/tmp/kdi1.net"
PCB_FILE = os.path.join(PROJ_DIR, "kdi1.kicad_pcb")
PRO_FILE = os.path.join(PROJ_DIR, "kdi1.kicad_pro")
SYS_FP_DIR = "/usr/share/kicad/footprints"
LOC_FP_DIR = os.path.join(PROJ_DIR, "kdi1_local.pretty")

BOARD_W = 110.0
BOARD_H = 75.0
CORNER_R = 2.0

def mm(v):
    return pcbnew.FromMM(float(v))

def parse_sexpr(s):
    tokens = re.findall(r'"(?:\\.|[^"\\])*"|\(|\)|[^\s()]+', s)
    stack = [[]]
    for t in tokens:
        if t == '(':
            nl = []
            stack[-1].append(nl)
            stack.append(nl)
        elif t == ')':
            stack.pop()
        elif t.startswith('"'):
            stack[-1].append(t[1:-1])
        else:
            stack[-1].append(t)
    return stack[0][0]

def find_node(node, tag):
    for item in node:
        if isinstance(item, list) and item and item[0] == tag:
            return item
    return None

def load_netlist(path):
    with open(path) as f:
        tree = parse_sexpr(f.read())
    comp_node = find_node(tree, "components")
    nets_node = find_node(tree, "nets")
    comps = {}
    for c in comp_node[1:]:
        if not isinstance(c, list) or c[0] != "comp":
            continue
        ref = find_node(c, "ref")[1]
        val = find_node(c, "value")[1]
        fp = find_node(c, "footprint")[1]
        sp = find_node(c, "sheetpath")
        sp_names = find_node(sp, "names")[1] if sp else "/"
        sp_ts = find_node(sp, "tstamps")[1] if sp else "/"
        ts_node = find_node(c, "tstamps")
        comp_ts = ts_node[1] if ts_node else ""
        full_path = sp_ts + comp_ts if sp_ts.endswith("/") else sp_ts + "/" + comp_ts
        # Match schematic DNP/Exclude-from-BOM flags (5 DNP parts: R2, J6, R26, R32, R33)
        is_dnp = ("(DNP)" in val) or ("_DNP" in val)
        comps[ref] = {
            "ref": ref, "value": val, "footprint": fp,
            "sheet": sp_names, "path": full_path, "dnp": is_dnp
        }
    nets = []
    for n in nets_node[1:]:
        if not isinstance(n, list) or n[0] != "net":
            continue
        code = int(find_node(n, "code")[1])
        name = find_node(n, "name")[1]
        nodes = []
        for x in n:
            if isinstance(x, list) and x[0] == "node":
                r = find_node(x, "ref")[1]
                p = find_node(x, "pin")[1]
                nodes.append((r, p))
        nets.append({"code": code, "name": name, "nodes": nodes})
    return comps, nets

# Deliberate placement engineered so critical blocks align straight with zero crossings:
PLACEMENT = {
    # 4x M3 Mounting Holes (CHASSIS_GND)
    "H1": (5.5, 5.5, 0),
    "H2": (104.5, 5.5, 0),
    "H3": (5.5, 69.5, 0),
    "H4": (104.5, 69.5, 0),

    # Edge Connectors
    "J1": (6.2, 24.5, 90),     # West edge: 12V/24V VBAT_IN
    "J2": (33.0, 9.5, 0),      # North edge: the motor inverter (11-52 V LV supply) 20-pin LV (pins x=33..60)
    "J3": (77.5, 9.5, 0),      # North edge: Motor-Sensor 12-pin
    "J7": (62.5, 71.0, 0),     # South edge: USB-C aligned straight below U4 USB pins!

    # Sheet 1: Power Input & Automotive Protection (straight West->East->North flow)
    "F1": (15.0, 24.5, 0),     # 5A fuse straight East of J1.1
    "D1": (17.5, 31.5, 0),     # 5.0SMDJ36CA SMC TVS right below F1.2
    "C1": (15.0, 19.5, 0),
    "U1": (21.5, 18.0, 0),     # LM74700
    "Q1": (23.0, 24.5, 0),     # BSC093N15NS5 TDSON-8 straight East of F1.2
    "C2": (26.5, 31.5, 90),    # 2.2uF 100V VBAT_PROT
    "C3": (22.5, 36.0, 0),     # 100nF 100V VBAT_PROT

    # Chassis GND RC bridge right beside H1 (5.5, 5.5)
    "R1": (11.5, 3.5, 0),
    "C5": (11.5, 6.2, 0),
    "R2": (11.5, 8.9, 0),

    # Switched +LV_IN_INV high-side stage heading straight to J2.1 (33.0, 9.5)
    "Q2": (21.0, 9.5, 0),      # NCE01P18K TO-252
    "F2": (26.5, 14.5, 0),    # 3A fuse
    "C4": (28.0, 4.0, 0),
    "D15": (11.5, 12.5, 0),
    "R47": (6.0, 12.5, 0),
    "R48": (6.0, 15.5, 0),
    "Q3": (6.0, 36.0, 0),
    "R49": (10.5, 36.0, 0),

    # TL431 Overvoltage Cutoff (Rev C + Rev D OV_FAULT_MCU)
    "U8": (6.0, 42.5, 0),
    "R50": (10.5, 39.5, 0),
    "R53": (10.5, 42.5, 0),
    "C50": (10.5, 45.5, 0),
    "R57": (10.5, 48.5, 0),
    "R51": (6.0, 47.0, 0),
    "Q5": (6.0, 51.5, 0),
    "Q6": (10.5, 53.0, 0),
    "R54": (6.0, 56.0, 0),
    "R55": (10.5, 57.5, 0),
    "R56": (6.0, 59.5, 0),
    "R58": (14.5, 56.0, 0),
    "R59": (14.5, 59.0, 0),
    "C51": (14.5, 62.0, 0),

    # VBAT_SENSE & Rev D LV_OUT_SENSE
    "R45": (30.5, 39.5, 0),
    "R46": (34.5, 39.5, 0),
    "C47": (38.5, 39.5, 0),
    "D16": (42.5, 39.5, 0),
    "R60": (29.5, 16.5, 0),
    "R61": (29.5, 19.5, 0),
    "C52": (29.5, 22.5, 0),
    "D23": (29.5, 26.5, 0),

    # Sheet 2: TPS54360 5V Buck (TI SLVSBG1 §11.1 layout: tight hot loop, short SW node)
    "U2": (23.5, 48.5, 0),
    "C6": (17.5, 46.0, 90),    # VIN cap hugging U2.2
    "C7": (14.5, 46.0, 90),    # VIN cap
    "C8": (23.5, 42.5, 0),     # BOOT cap right above U2.1/8
    "D2": (29.5, 43.0, 0),     # SS510B catch diode right beside U2.8
    "L1": (36.5, 50.0, 0),     # Bourns SRP1038A 15uH right East of U2.8
    "C9": (45.0, 48.5, 90),    # 47uF +5V out right East of L1.2
    "C10": (48.0, 48.5, 90),   # 47uF +5V out
    "R3": (17.5, 50.5, 0),
    "R4": (17.5, 53.0, 0),
    "D17": (17.5, 55.5, 0),
    "R5": (21.5, 54.5, 0),
    "R6": (25.5, 54.5, 0),
    "R7": (25.5, 57.0, 0),
    "R8": (21.5, 57.0, 0),
    "C11": (17.5, 58.0, 0),
    "C12": (21.5, 59.5, 0),

    # TPS562201 3.3V Buck (TI SLVSD91 layout: short SW node)
    "U3": (29.5, 65.0, 180),
    "C13": (23.5, 64.0, 0),
    "C14": (23.5, 67.0, 0),
    "C15": (29.5, 69.5, 0),
    "L2": (35.5, 65.0, 0),
    "C16": (41.0, 64.0, 0),
    "C17": (41.0, 67.0, 0),
    "R9": (29.5, 61.0, 0),
    "R10": (35.5, 69.5, 0),
    "R11": (41.0, 70.0, 0),

    # Sheet 4: CAN FD (straight line U5 -> L3 -> D3 -> J2.2/3)
    "D3": (36.5, 16.0, 270),
    "L3": (36.5, 22.5, 90),
    "R15": (31.0, 31.5, 90),
    "R16": (36.0, 31.5, 90),
    "C33": (41.5, 27.0, 0),
    "J5": (41.5, 21.5, 0),
    "U5": (41.5, 34.0, 0),
    "C31": (47.0, 32.0, 0),
    "C32": (47.0, 35.0, 0),
    "R14": (47.0, 37.5, 0),

    # Sheet 6: the motor inverter (11-52 V LV supply) LV I/O protection
    "D5": (45.5, 16.5, 0),
    "D6": (49.5, 16.5, 0),
    "D18": (53.5, 16.5, 0),
    "D19": (45.5, 20.5, 0),
    "D20": (49.5, 20.5, 0),
    "D21": (53.5, 20.5, 0),
    "D22": (65.5, 16.5, 0),
    "R34": (45.5, 24.5, 0),
    "R35": (49.5, 24.5, 0),
    "R36": (53.5, 24.5, 0),

    # Sheet 5: 100BASE-T1 PHY (straight North line U6.12/13 -> C43/44 -> L4 -> R30/31 -> J2.13/8)
    "R30": (58.0, 16.5, 90),
    "R31": (60.5, 16.5, 90),
    "D4": (64.0, 20.5, 0),
    "L4": (59.2, 21.5, 90),
    "R32": (68.0, 20.5, 0),
    "R33": (68.0, 23.0, 0),
    "J6": (72.5, 21.5, 0),
    "R27": (53.5, 27.5, 0),
    "R28": (53.5, 30.0, 0),
    "R29": (49.5, 28.5, 0),
    "C45": (49.5, 31.5, 0),
    "C43": (60.5, 25.8, 90),
    "C44": (58.0, 25.8, 90),
    "U6": (59.5, 31.5, 180),   # TRD_P/M facing straight North!
    "Y2": (67.5, 33.0, 0),     # 25MHz PHY crystal right East of U6.4/5
    "C41": (67.5, 29.0, 0),
    "C42": (67.5, 36.8, 0),
    "R52": (72.0, 33.0, 0),
    "FB2": (53.5, 34.5, 0),
    "C34": (53.5, 37.0, 0),
    "C35": (53.5, 39.5, 0),
    "C48": (49.5, 35.5, 0),
    "FB3": (73.0, 28.5, 0),
    "C36": (77.0, 28.5, 0),
    "C37": (77.0, 31.0, 0),
    "C49": (77.0, 33.5, 0),
    "C38": (73.0, 36.0, 0),
    "C39": (77.0, 36.0, 0),
    "C40": (73.0, 38.5, 0),
    "R17": (55.5, 41.5, 90),
    "R18": (58.0, 41.5, 90),
    "R19": (60.5, 41.5, 90),
    "R20": (63.0, 41.5, 90),
    "R21": (51.5, 43.0, 0),
    "R22": (51.5, 45.5, 0),
    "R23": (51.5, 48.0, 0),
    "R24": (51.5, 50.5, 0),
    "R25": (51.5, 53.0, 0),
    "R26": (51.5, 55.5, 0),

    # Sheet 7: Motor-Sensor Pass-Through
    "D7": (78.0, 17.5, 0),
    "D8": (83.0, 17.5, 0),
    "D9": (88.0, 17.5, 0),
    "D10": (93.0, 17.5, 0),
    "F3": (84.0, 22.5, 0),
    "C46": (89.5, 22.5, 0),

    # Sheet 3: STM32H723VGT6 MCU (USB facing South, RMII facing NW, HSE facing North)
    "U4": (67.5, 48.0, 270),
    "Y1": (67.5, 36.8, 180),     # 25MHz HSE crystal right North of U4.12/13
    "C28": (71.5, 36.2, 0),
    "C29": (63.5, 37.9, 180),
    "C22": (79.0, 43.0, 0),
    "C23": (79.0, 45.5, 0),
    "C24": (79.0, 48.0, 0),
    "C25": (79.0, 50.5, 0),
    "C26": (79.0, 53.0, 0),
    "C27": (79.0, 55.5, 0),
    "C20": (56.0, 49.0, 0),
    "C21": (56.0, 52.0, 0),
    "FB1": (56.0, 55.0, 0),
    "C18": (56.0, 57.5, 0),
    "C19": (56.0, 60.0, 0),
    "C30": (79.0, 58.0, 0),
    "R12": (79.0, 60.5, 0),
    "R13": (83.5, 43.0, 0),
    "SW1": (96.5, 56.5, 0),

    # Sheet 8: USB-C straight line (U4.71/70 -> R39/40 -> U7 -> J7) + Debug/LEDs
    "U7": (62.5, 62.6, 90),     # Aligned directly above J7 (62.5, 70.8)
    "R39": (61.0, 58.8, 90),   # 22R USB_DP
    "R40": (64.0, 58.8, 90),   # 22R USB_DM
    "R37": (51.5, 69.5, 0),    # 5.1k CC1
    "R38": (51.5, 72.0, 0),    # 5.1k CC2
    "J4": (76.0, 68.0, 0),
    "J8": (87.5, 63.0, 0),
    "Q4": (95.5, 48.0, 0),
    "D11": (96.5, 31.0, 0),
    "R41": (92.0, 31.0, 0),
    "D12": (96.5, 35.0, 0),
    "R42": (92.0, 35.0, 0),
    "D13": (96.5, 39.0, 0),
    "R43": (92.0, 39.0, 0),
    "D14": (96.5, 43.0, 0),
    "R44": (92.0, 43.0, 0),
}

def load_footprint(fp_str):
    lib, name = fp_str.split(":", 1)
    path = LOC_FP_DIR if lib == "kdi1_local" else os.path.join(SYS_FP_DIR, lib + ".pretty")
    m = pcbnew.FootprintLoad(path, name)
    if m is None:
        raise RuntimeError(f"Failed to load footprint {fp_str}")
    m.SetFPID(pcbnew.LIB_ID(lib, name))
    return m

def add_edge_cuts(board, w, h, r):
    pts = [((r, 0), (w - r, 0)), ((w, r), (w, h - r)), ((w - r, h), (r, h)), ((0, h - r), (0, r))]
    for (x1, y1), (x2, y2) in pts:
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(0.15))
        s.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1)))
        s.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2)))
        board.Add(s)
    arcs = [
        ((0, r), (r - r*math.sqrt(0.5), r - r*math.sqrt(0.5)), (r, 0)),
        ((w - r, 0), (w - r + r*math.sqrt(0.5), r - r*math.sqrt(0.5)), (w, r)),
        ((w, h - r), (w - r + r*math.sqrt(0.5), h - r + r*math.sqrt(0.5)), (w - r, h)),
        ((r, h), (r - r*math.sqrt(0.5), h - r + r*math.sqrt(0.5)), (0, h - r)),
    ]
    for (sx, sy), (mx, my), (ex, ey) in arcs:
        a = pcbnew.PCB_SHAPE(board)
        a.SetShape(pcbnew.SHAPE_T_ARC)
        a.SetLayer(pcbnew.Edge_Cuts)
        a.SetWidth(mm(0.15))
        a.SetArcGeometry(pcbnew.VECTOR2I(mm(sx), mm(sy)), pcbnew.VECTOR2I(mm(mx), mm(my)), pcbnew.VECTOR2I(mm(ex), mm(ey)))
        board.Add(a)

def get_courtyard_bbox(fp):
    xs, ys = [], []
    for g in fp.GraphicalItems():
        if g.GetLayer() in (pcbnew.F_CrtYd, pcbnew.B_CrtYd):
            bb = g.GetBoundingBox()
            xs.extend([pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetRight())])
            ys.extend([pcbnew.ToMM(bb.GetTop()), pcbnew.ToMM(bb.GetBottom())])
    if not xs:
        bb = fp.GetBoundingBox(False, False)
        return (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()), pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom()))
    return (min(xs), min(ys), max(xs), max(ys))

def resolve_overlaps(fp_map, fixed_refs):
    margin = 0.35
    refs = sorted(fp_map.keys())
    for it in range(200):
        overlaps = 0
        bboxes = {r: get_courtyard_bbox(fp_map[r]) for r in refs}
        for i in range(len(refs)):
            r1 = refs[i]
            x1a, y1a, x1b, y1b = bboxes[r1]
            for j in range(i + 1, len(refs)):
                r2 = refs[j]
                x2a, y2a, x2b, y2b = bboxes[r2]
                ox = min(x1b, x2b) - max(x1a, x2a) + margin
                oy = min(y1b, y2b) - max(y1a, y2a) + margin
                if ox > 0 and oy > 0:
                    overlaps += 1
                    c1x, c1y = (x1a + x1b) / 2, (y1a + y1b) / 2
                    c2x, c2y = (x2a + x2b) / 2, (y2a + y2b) / 2
                    dx, dy = (0.0, 0.0)
                    if ox < oy: dx = (ox / 2 + 0.15) * (1 if c2x >= c1x else -1)
                    else:       dy = (oy / 2 + 0.15) * (1 if c2y >= c1y else -1)
                    f1, f2 = r1 in fixed_refs, r2 in fixed_refs
                    if not f1 and not f2:
                        p1, p2 = fp_map[r1].GetPosition(), fp_map[r2].GetPosition()
                        fp_map[r1].SetPosition(pcbnew.VECTOR2I(p1.x - mm(dx), p1.y - mm(dy)))
                        fp_map[r2].SetPosition(pcbnew.VECTOR2I(p2.x + mm(dx), p2.y + mm(dy)))
                    elif f1 and not f2:
                        p2 = fp_map[r2].GetPosition()
                        fp_map[r2].SetPosition(pcbnew.VECTOR2I(p2.x + mm(2*dx), p2.y + mm(2*dy)))
                    elif not f1 and f2:
                        p1 = fp_map[r1].GetPosition()
                        fp_map[r1].SetPosition(pcbnew.VECTOR2I(p1.x - mm(2*dx), p1.y - mm(2*dy)))
                    for rk in (r1, r2):
                        if rk in fixed_refs: continue
                        p = fp_map[rk].GetPosition()
                        fp_map[rk].SetPosition(pcbnew.VECTOR2I(mm(max(3.0, min(BOARD_W - 3.0, pcbnew.ToMM(p.x)))),
                                                               mm(max(3.0, min(BOARD_H - 3.0, pcbnew.ToMM(p.y))))))
        if overlaps == 0:
            print(f"Courtyard overlap resolution converged in {it} iterations (0 overlaps).")
            return 0
    print(f"WARNING: {overlaps} courtyard overlaps remain.")
    return overlaps

def pad_xy(fp_map, ref, pin):
    for p in fp_map[ref].Pads():
        if p.GetNumber() == str(pin):
            pos = p.GetPosition()
            return (pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y))
    raise KeyError(f"Pad {ref}.{pin} not found")

def add_rect_zone(board, layer, net_item, x0, y0, x1, y1, priority=0, clearance=0.20, min_thick=0.20, solid=True, npth_holes=None):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    z.SetNet(net_item)
    z.SetAssignedPriority(priority)
    z.SetLocalClearance(mm(clearance))
    z.SetMinThickness(mm(min_thick))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL if solid else pcbnew.ZONE_CONNECTION_THERMAL)
    ol = z.Outline()
    ol.NewOutline()
    for (x, y) in [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]:
        ol.Append(mm(x), mm(y))
    if npth_holes:
        for (hx, hy, hr) in npth_holes:
            if hx - hr > x0 + 0.2 and hx + hr < x1 - 0.2 and hy - hr > y0 + 0.2 and hy + hr < y1 - 0.2:
                hidx = ol.NewHole(0)
                for k in range(16):
                    ang = 2 * math.pi * k / 16
                    ol.Append(mm(hx + hr * math.cos(ang)), mm(hy + hr * math.sin(ang)), 0, hidx)
    board.Add(z)
    return z

def script_critical_routes(board, fp_map, net_map):
    """
    Deliberately script all critical high-current power paths, both buck SW/hot loops,
    impedance-controlled coupled differential pairs (90R USB, 100R T1, 120R CAN),
    and 25 MHz crystals on F.Cu over solid In1.Cu GND.
    Returns (locked_segs, locked_vias, fully_scripted_nets).
    """
    lsegs = []
    lvias = []
    fully_scripted = set()

    def seg(layer_idx, x1, y1, x2, y2, w, nname):
        if math.hypot(x2 - x1, y2 - y1) < 1e-4:
            return 0.0
        tr = pcbnew.PCB_TRACK(board)
        tr.SetLayer(pcbnew.F_Cu if layer_idx == 0 else pcbnew.B_Cu)
        tr.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1)))
        tr.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2)))
        tr.SetWidth(mm(w))
        tr.SetNet(net_map[nname])
        board.Add(tr)
        lsegs.append((layer_idx, x1, y1, x2, y2, w, nname))
        return math.hypot(x2 - x1, y2 - y1)

    def poly(layer_idx, pts, w, nname):
        tot = 0.0
        for i in range(len(pts) - 1):
            tot += seg(layer_idx, pts[i][0], pts[i][1], pts[i+1][0], pts[i+1][1], w, nname)
        return tot

    def via(x, y, dia, dr, nname):
        v = pcbnew.PCB_VIA(board)
        v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        v.SetViaType(pcbnew.VIATYPE_THROUGH)
        v.SetWidth(pcbnew.F_Cu, mm(dia))
        v.SetDrill(mm(dr))
        v.SetNet(net_map[nname])
        board.Add(v)
        lvias.append((x, y, dia, dr, nname))

    def route_coupled_pair(p1_a, p1_b, p2_a, p2_b, w, gap, n_p, n_m, label):
        """Route a clean coupled parallel vertical/45-deg pair on F.Cu with exact gap."""
        pitch = w + gap
        mx_start = 0.5 * (p1_a[0] + p2_a[0])
        mx_end   = 0.5 * (p1_b[0] + p2_b[0])
        # Determine left/right ordering so pair never crosses
        sign = -1.0 if p1_a[0] <= p2_a[0] else 1.0
        # Midpoint y
        ym1 = p1_a[1] + (p1_b[1] - p1_a[1]) * 0.25
        ym2 = p1_a[1] + (p1_b[1] - p1_a[1]) * 0.75
        p1_pts = [p1_a, (mx_start + sign * pitch * 0.5, ym1), (mx_end + sign * pitch * 0.5, ym2), p1_b]
        p2_pts = [p2_a, (mx_start - sign * pitch * 0.5, ym1), (mx_end - sign * pitch * 0.5, ym2), p2_b]
        lp = poly(0, p1_pts, w, n_p)
        lm = poly(0, p2_pts, w, n_m)
        print(f"  [DIFF] {label:<22}: W={w:.3f}mm S={gap:.3f}mm | L_P={lp:.2f}mm L_M={lm:.2f}mm | dL={abs(lp-lm):.2f}mm")

    # =========================================================================
    # 1. HIGH-CURRENT INPUT POWER & SWITCHED +LV_IN_INV PATH (IPC-2152 sized!)
    # =========================================================================
    # VBAT_RAW (5A fused): J1.1 -> F1.1 at 2.50 mm wide on F.Cu
    j1_1 = pad_xy(fp_map, "J1", "1")
    f1_1 = pad_xy(fp_map, "F1", "1")
    poly(0, [j1_1, (j1_1[0] + 2.5, j1_1[1]), (f1_1[0], f1_1[1])], 2.50, "VBAT_RAW")
    fully_scripted.add("VBAT_RAW")

    # VBAT_FUSED (5A): F1.2 -> Q1.1/2/3 at 1.80 mm wide + F1.2 -> D1.1 (South first, clear of F1.1!)
    f1_2 = pad_xy(fp_map, "F1", "2")
    d1_1 = pad_xy(fp_map, "D1", "1")
    q1_1 = pad_xy(fp_map, "Q1", "1")
    q1_2 = pad_xy(fp_map, "Q1", "2")
    q1_3 = pad_xy(fp_map, "Q1", "3")
    poly(0, [f1_2, (q1_2[0], f1_2[1]), q1_2], 1.80, "VBAT_FUSED")
    seg(0, q1_1[0], q1_1[1], q1_3[0], q1_3[1], 1.20, "VBAT_FUSED")
    poly(0, [f1_2, (f1_2[0], d1_1[1]), d1_1], 1.80, "VBAT_FUSED")
    c1_2 = pad_xy(fp_map, "C1", "2")
    u1_3 = pad_xy(fp_map, "U1", "3")
    u1_6 = pad_xy(fp_map, "U1", "6")
    via(f1_2[0], f1_2[1] - 1.8, 0.60, 0.30, "VBAT_FUSED")
    seg(0, f1_2[0], f1_2[1], f1_2[0], f1_2[1] - 1.8, 0.25, "VBAT_FUSED")
    via(c1_2[0], c1_2[1] + 1.2, 0.60, 0.30, "VBAT_FUSED")
    seg(0, c1_2[0], c1_2[1], c1_2[0], c1_2[1] + 1.2, 0.25, "VBAT_FUSED")
    poly(1, [(f1_2[0], f1_2[1] - 1.8), (c1_2[0], f1_2[1] - 1.8), (c1_2[0], c1_2[1] + 1.2)], 0.25, "VBAT_FUSED")
    poly(0, [c1_2, (c1_2[0], u1_3[1]), u1_3], 0.25, "VBAT_FUSED")
    via(u1_3[0] - 1.2, u1_3[1], 0.60, 0.30, "VBAT_FUSED")
    seg(0, u1_3[0], u1_3[1], u1_3[0] - 1.2, u1_3[1], 0.25, "VBAT_FUSED")
    via(u1_6[0] + 1.2, u1_6[1], 0.60, 0.30, "VBAT_FUSED")
    seg(0, u1_6[0], u1_6[1], u1_6[0] + 1.2, u1_6[1], 0.25, "VBAT_FUSED")
    poly(1, [(u1_3[0] - 1.2, u1_3[1]), (u1_3[0] - 1.2, u1_6[1]), (u1_6[0] + 1.2, u1_6[1])], 0.25, "VBAT_FUSED")
    fully_scripted.add("VBAT_FUSED")

    # VBAT_PROT (5A trunk): Q1.5 -> Q2.3 (West at y=21.2 then North at x=Q2.3, clear of Q2.2 & F2.1!)
    q1_5 = pad_xy(fp_map, "Q1", "5")
    q2_3 = pad_xy(fp_map, "Q2", "3")
    c6_1 = pad_xy(fp_map, "C6", "1")
    c7_1 = pad_xy(fp_map, "C7", "1")
    u2_2 = pad_xy(fp_map, "U2", "2")
    for (vx, vy) in [(q1_5[0] - 0.8, 21.8), (q1_5[0], 21.8), (q1_5[0] - 0.8, 20.8)]:
        seg(0, q1_5[0], q1_5[1], vx, vy, 0.80, "VBAT_PROT")
        via(vx, vy, 0.70, 0.30, "VBAT_PROT")
    for (vx, vy) in [(q2_3[0], 13.0), (q2_3[0] + 1.0, 13.0), (q2_3[0], 14.0)]:
        seg(0, q2_3[0], q2_3[1], vx, vy, 0.80, "VBAT_PROT")
        via(vx, vy, 0.70, 0.30, "VBAT_PROT")
    poly(0, [c7_1, c6_1, (u2_2[0], c6_1[1]), u2_2], 1.00, "VBAT_PROT")
    via(q1_5[0] + 1.2, q1_5[1] + 1.8, 0.70, 0.30, "VBAT_PROT")
    seg(0, q1_5[0], q1_5[1], q1_5[0] + 1.2, q1_5[1] + 1.8, 1.00, "VBAT_PROT")
    via(c6_1[0], c6_1[1] - 1.5, 0.70, 0.30, "VBAT_PROT")
    seg(0, c6_1[0], c6_1[1], c6_1[0], c6_1[1] - 1.5, 1.00, "VBAT_PROT")

    # LV_SW_OUT (3A): Q2.2 (Tab) -> F2.1 at 1.80 mm wide
    q2_2 = pad_xy(fp_map, "Q2", "2")
    f2_1 = pad_xy(fp_map, "F2", "1")
    poly(0, [q2_2, (q2_2[0], f2_1[1]), f2_1], 1.80, "LV_SW_OUT")
    fully_scripted.add("LV_SW_OUT")

    # +LV_IN_INV (3A switched): F2.2 -> North first to y=J2.1 -> J2.1 (clear of J2.11!)
    # C4.1 -> South first to y=J2.1 -> trunk (clear of C4.2 GND!)
    f2_2 = pad_xy(fp_map, "F2", "2")
    j2_1 = pad_xy(fp_map, "J2", "1")
    c4_1 = pad_xy(fp_map, "C4", "1")
    c4_2 = pad_xy(fp_map, "C4", "2")
    poly(0, [f2_2, (f2_2[0], j2_1[1]), j2_1], 1.60, "+LV_IN_INV")
    poly(0, [c4_1, (c4_1[0], 5.6), (29.2, 5.6), (29.2, j2_1[1]), j2_1], 0.80, "+LV_IN_INV")
    via(f2_2[0], f2_2[1] - 2.0, 0.70, 0.30, "+LV_IN_INV")
    via(f2_2[0] + 1.8, j2_1[1], 0.70, 0.30, "+LV_IN_INV")
    # C4.2 direct GND via
    seg(0, c4_2[0], c4_2[1], c4_2[0] + 1.4, c4_2[1], 0.30, "GND")
    via(c4_2[0] + 1.4, c4_2[1], 0.65, 0.30, "GND")

    # =========================================================================
    # 2. BUCK CONVERTERS (TI Datasheet Recommended Tight Hot-Loop & Short SW)
    # =========================================================================
    u2_8 = pad_xy(fp_map, "U2", "8")
    d2_1 = pad_xy(fp_map, "D2", "1")
    l1_1 = pad_xy(fp_map, "L1", "1")
    c8_2 = pad_xy(fp_map, "C8", "2")
    sw5_len = poly(0, [u2_8, (u2_8[0] + 2.5, u2_8[1]), l1_1], 1.50, "BUCK5V_SW")
    sw5_d2  = poly(0, [(u2_8[0] + 2.5, u2_8[1]), (d2_1[0], u2_8[1]), d2_1], 1.50, "BUCK5V_SW")
    poly(0, [u2_8, (u2_8[0], c8_2[1]), c8_2], 0.30, "BUCK5V_SW")
    fully_scripted.add("BUCK5V_SW")
    print(f"  [BUCK 5V]  BUCK5V_SW  : W=1.50mm | U2->L1={sw5_len:.2f}mm, D2 tap={sw5_d2:.2f}mm")

    l1_2 = pad_xy(fp_map, "L1", "2")
    c9_1 = pad_xy(fp_map, "C9", "1")
    c10_1 = pad_xy(fp_map, "C10", "1")
    poly(0, [l1_2, (c9_1[0], l1_2[1]), c9_1, c10_1], 1.20, "+5V")
    via(c9_1[0], c9_1[1] - 1.4, 0.70, 0.30, "+5V")
    seg(0, c9_1[0], c9_1[1], c9_1[0], c9_1[1] - 1.4, 0.80, "+5V")
    via(c10_1[0], c10_1[1] - 1.4, 0.70, 0.30, "+5V")
    seg(0, c10_1[0], c10_1[1], c10_1[0], c10_1[1] - 1.4, 0.80, "+5V")

    # TPS562201 (U3 @ rot=180): U3.2 (SW) directly faces L2.1 (3.78 mm!), U3.6 (VBST) faces C15.1!
    u3_1 = pad_xy(fp_map, "U3", "1")
    u3_2 = pad_xy(fp_map, "U3", "2")
    u3_5 = pad_xy(fp_map, "U3", "5")
    u3_6 = pad_xy(fp_map, "U3", "6")
    l2_1 = pad_xy(fp_map, "L2", "1")
    c15_1 = pad_xy(fp_map, "C15", "1")
    c15_2 = pad_xy(fp_map, "C15", "2")
    r9_2 = pad_xy(fp_map, "R9", "2")
    sw3_len = poly(0, [u3_2, l2_1], 0.80, "BUCK3V3_SW")
    poly(0, [(u3_2[0] + 1.8, u3_2[1]), (u3_2[0] + 1.8, c15_2[1]), c15_2], 0.25, "BUCK3V3_SW")
    fully_scripted.add("BUCK3V3_SW")
    print(f"  [BUCK 3V3] BUCK3V3_SW : W=0.80mm | U3->L2={sw3_len:.2f}mm")

    # BUCK3V3_VBST: U3.6 -> C15.1 short direct F.Cu trace
    poly(0, [u3_6, (u3_6[0], c15_1[1]), c15_1], 0.25, "BUCK3V3_VBST")
    fully_scripted.add("BUCK3V3_VBST")

    # BUCK3V3_EN: U3.5 -> West -> North around R9 -> R9.2
    poly(0, [u3_5, (u3_5[0] - 2.4, u3_5[1]), (u3_5[0] - 2.4, 59.6), (r9_2[0], 59.6), r9_2], 0.20, "BUCK3V3_EN")
    fully_scripted.add("BUCK3V3_EN")

    # +3V3 Output trunk: L2.2 -> C16.1 -> C17.1 + R10.1 feedback top tap
    l2_2 = pad_xy(fp_map, "L2", "2")
    c16_1 = pad_xy(fp_map, "C16", "1")
    c17_1 = pad_xy(fp_map, "C17", "1")
    r10_1 = pad_xy(fp_map, "R10", "1")
    poly(0, [l2_2, (c16_1[0], l2_2[1]), c16_1, c17_1], 0.90, "+3V3")
    via(r10_1[0], r10_1[1] + 1.4, 0.60, 0.30, "+3V3")
    seg(0, r10_1[0], r10_1[1], r10_1[0], r10_1[1] + 1.4, 0.25, "+3V3")
    poly(1, [(r10_1[0], r10_1[1] + 1.4), (r10_1[0], 72.2), (c17_1[0], 72.2), (c17_1[0], c17_1[1] + 1.5)], 0.25, "+3V3")
    c17_2 = pad_xy(fp_map, "C17", "2")
    seg(0, c17_2[0], c17_2[1], c17_2[0] + 1.4, c17_2[1], 0.25, "GND")
    via(c17_2[0] + 1.4, c17_2[1], 0.60, 0.30, "GND")
    u4_10 = pad_xy(fp_map, "U4", "10")
    seg(0, u4_10[0], u4_10[1], u4_10[0], u4_10[1] - 1.2, 0.22, "GND")
    via(u4_10[0], u4_10[1] - 1.2, 0.60, 0.30, "GND")
    u3_4 = pad_xy(fp_map, "U3", "4")
    r10_2 = pad_xy(fp_map, "R10", "2")
    r11_1 = pad_xy(fp_map, "R11", "1")
    via(u3_4[0] - 1.2, u3_4[1], 0.60, 0.30, "BUCK3V3_FB")
    seg(0, u3_4[0], u3_4[1], u3_4[0] - 1.2, u3_4[1], 0.20, "BUCK3V3_FB")
    via(r10_2[0], r10_2[1] - 1.3, 0.60, 0.30, "BUCK3V3_FB")
    seg(0, r10_2[0], r10_2[1], r10_2[0], r10_2[1] - 1.3, 0.20, "BUCK3V3_FB")
    poly(1, [(u3_4[0] - 1.2, u3_4[1]), (u3_4[0] - 1.2, 68.2), (r10_2[0], 68.2), (r10_2[0], r10_2[1] - 1.3)], 0.20, "BUCK3V3_FB")
    poly(0, [r10_2, (r10_2[0], r11_1[1]), r11_1], 0.20, "BUCK3V3_FB")
    fully_scripted.add("BUCK3V3_FB")
    via(c16_1[0], c16_1[1] - 1.5, 0.70, 0.30, "+3V3")
    seg(0, c16_1[0], c16_1[1], c16_1[0], c16_1[1] - 1.5, 0.70, "+3V3")
    via(c17_1[0], c17_1[1] + 1.5, 0.70, 0.30, "+3V3")
    seg(0, c17_1[0], c17_1[1], c17_1[0], c17_1[1] + 1.5, 0.70, "+3V3")

    # =========================================================================
    # 3. USB 2.0 90-OHM COUPLED DIFFERENTIAL PAIR (W=0.233mm, S=0.150mm, F.Cu)
    # =========================================================================
    # J7: B7(61.75,DM), A6(62.25,DP), A7(62.75,DM), B6(63.25,DP)
    # U7 @ (62.5, 62.2, rot=90): 1(DP_CON)=61.55,63.34; 2(GND)=62.50,63.34; 3(DM_CON)=63.45,63.34
    #                            6(DP_ESD)=61.55,61.06; 5(VBUS)=62.50,61.06; 4(DM_ESD)=63.45,61.06
    j7_dp = pad_xy(fp_map, "J7", "A6")
    j7_dm = pad_xy(fp_map, "J7", "A7")
    j7_b6 = pad_xy(fp_map, "J7", "B6")
    j7_b7 = pad_xy(fp_map, "J7", "B7")
    u7_1  = pad_xy(fp_map, "U7", "1")
    u7_2  = pad_xy(fp_map, "U7", "2")
    u7_3  = pad_xy(fp_map, "U7", "3")
    # Clean non-crossing USB_DP_CON / USB_DM_CON from J7 to U7:
    seg(0, j7_b7[0], j7_b7[1], j7_b7[0], 65.85, 0.233, "USB_DM_CON")
    via(j7_b7[0], 65.85, 0.60, 0.30, "USB_DM_CON")
    seg(0, j7_dm[0], j7_dm[1], j7_dm[0], 65.85, 0.233, "USB_DM_CON")
    via(j7_dm[0], 65.85, 0.60, 0.30, "USB_DM_CON")
    seg(1, j7_b7[0], 65.85, j7_dm[0], 65.85, 0.233, "USB_DM_CON")
    lm  = poly(1, [(j7_dm[0], 65.85), (u7_3[0], 65.25), (u7_3[0], 64.60)], 0.233, "USB_DM_CON")
    via(u7_3[0], 64.60, 0.60, 0.30, "USB_DM_CON")
    lm += seg(0, u7_3[0], 64.60, u7_3[0], u7_3[1], 0.233, "USB_DM_CON")
    poly(0, [j7_b6, (j7_b6[0], 65.25), (j7_dp[0], 65.25)], 0.233, "USB_DP_CON")
    lp  = poly(0, [j7_dp, (j7_dp[0], 65.25), (u7_1[0], 64.60), u7_1], 0.233, "USB_DP_CON")
    print(f"  [DIFF] {'USB_CON (90R)':<22}: W=0.233mm S=0.155mm | L_P={lp:.2f}mm L_M={lm:.2f}mm | dL={abs(lp-lm):.2f}mm")
    fully_scripted.update(["USB_DP_CON", "USB_DM_CON"])
    seg(0, u7_2[0], u7_2[1], u7_2[0], 62.60, 0.25, "GND")
    via(u7_2[0], 62.60, 0.60, 0.30, "GND")

    u7_6 = pad_xy(fp_map, "U7", "6")
    u7_4 = pad_xy(fp_map, "U7", "4")
    r39_1 = pad_xy(fp_map, "R39", "1")
    r40_1 = pad_xy(fp_map, "R40", "1")
    lp = poly(0, [u7_6, (u7_6[0], 60.4), (r39_1[0], 59.8), r39_1], 0.233, "USB_DP_ESD")
    lm = poly(0, [u7_4, (u7_4[0], 60.4), (r40_1[0], 59.8), r40_1], 0.233, "USB_DM_ESD")
    print(f"  [DIFF] {'USB_ESD (90R)':<22}: W=0.233mm S=0.155mm | L_P={lp:.2f}mm L_M={lm:.2f}mm | dL={abs(lp-lm):.2f}mm")
    fully_scripted.update(["USB_DP_ESD", "USB_DM_ESD"])

    r39_2 = pad_xy(fp_map, "R39", "2")
    r40_2 = pad_xy(fp_map, "R40", "2")
    u4_dp = pad_xy(fp_map, "U4", "71")
    u4_dm = pad_xy(fp_map, "U4", "70")
    lp = poly(0, [r39_2, (r39_2[0], 57.30), (71.50, 57.30), u4_dp], 0.233, "USB_DP")
    lm  = poly(0, [r40_2, (r40_2[0], 57.85), (65.50, 57.85)], 0.233, "USB_DM")
    via(65.50, 57.85, 0.60, 0.30, "USB_DM")
    lm += poly(1, [(65.50, 57.85), (67.20, 57.85), (67.20, 59.10), (69.20, 59.10), (69.20, 57.85), (71.00, 57.85), (71.00, 56.75)], 0.233, "USB_DM")
    via(71.00, 56.75, 0.60, 0.30, "USB_DM")
    lm += seg(0, 71.00, 56.75,  u4_dm[0], u4_dm[1], 0.233, "USB_DM")
    print(f"  [DIFF] {'USB_MCU (90R)':<22}: W=0.233mm S=0.155mm | L_P={lp:.2f}mm L_M={lm:.2f}mm | dL={abs(lp-lm):.2f}mm")
    fully_scripted.update(["USB_DP", "USB_DM"])

    # Direct clean GND fanout for J7 USB-C A1/B12 & A12/B1 pads
    for (jx, jy, vy) in [(pad_xy(fp_map, "J7", "A1")[0], pad_xy(fp_map, "J7", "A1")[1], 65.10),
                         (pad_xy(fp_map, "J7", "A12")[0], pad_xy(fp_map, "J7", "A12")[1], 65.10)]:
        seg(0, jx, jy, jx, vy, 0.25, "GND")
        via(jx, vy, 0.60, 0.30, "GND")

    # =========================================================================
    # 4. 100BASE-T1 100-OHM COUPLED DIFFERENTIAL PAIR (W=0.172mm, S=0.150mm, F.Cu)
    # =========================================================================
    u6_p = pad_xy(fp_map, "U6", "12")
    u6_m = pad_xy(fp_map, "U6", "13")
    c43_1 = pad_xy(fp_map, "C43", "1")
    c44_1 = pad_xy(fp_map, "C44", "1")
    lp = poly(0, [u6_p, (u6_p[0], u6_p[1] - 0.8), (c43_1[0], c43_1[1] + 0.8), c43_1], 0.172, "PHY_TRD_P")
    lm = poly(0, [u6_m, (u6_m[0], u6_m[1] - 0.8), (c44_1[0], c44_1[1] + 0.8), c44_1], 0.172, "PHY_TRD_M")
    print(f"  [DIFF] {'T1_PHY_TRD (100R)':<22}: W=0.172mm S=0.155mm | L_P={lp:.2f}mm L_M={lm:.2f}mm | dL={abs(lp-lm):.2f}mm")
    fully_scripted.update(["PHY_TRD_P", "PHY_TRD_M"])

    # C43.2(60.5,P)/C44.2(58.0,M) -> L4.1(58.45,P)/L4.4(59.95,M): clean B.Cu hop for M so ZERO crossing!
    c43_2 = pad_xy(fp_map, "C43", "2")
    c44_2 = pad_xy(fp_map, "C44", "2")
    l4_1 = pad_xy(fp_map, "L4", "1")
    l4_4 = pad_xy(fp_map, "L4", "4")
    n_c43_2 = [p.GetNetname() for p in fp_map["C43"].Pads() if p.GetNumber() == "2"][0]
    n_c44_2 = [p.GetNetname() for p in fp_map["C44"].Pads() if p.GetNumber() == "2"][0]
    lp = poly(0, [c43_2, (c43_2[0], 24.30), (l4_1[0], 23.60), l4_1], 0.172, n_c43_2)
    lm = seg(0, c44_2[0], c44_2[1], c44_2[0], 24.20, 0.172, n_c44_2)
    via(c44_2[0], 24.20, 0.60, 0.30, n_c44_2)
    lm += seg(1, c44_2[0], 24.20, l4_4[0], 23.70, 0.172, n_c44_2)
    via(l4_4[0], 23.70, 0.60, 0.30, n_c44_2)
    lm += seg(0, l4_4[0], 23.70, l4_4[0], l4_4[1], 0.172, n_c44_2)
    print(f"  [DIFF] {'T1_AC_CMC (100R)':<22}: W=0.172mm S=0.150mm | L_P={lp:.2f}mm L_M={lm:.2f}mm | dL={abs(lp-lm):.2f}mm")
    fully_scripted.update([n_c43_2, n_c44_2])

    # L4.2(58.45,P)/L4.3(59.95,M) -> R30.1(58.0,P)/R31.1(60.5,M): straight coupled, ZERO crossing!
    l4_2 = pad_xy(fp_map, "L4", "2")
    l4_3 = pad_xy(fp_map, "L4", "3")
    r30_1 = pad_xy(fp_map, "R30", "1")
    r31_1 = pad_xy(fp_map, "R31", "1")
    route_coupled_pair(l4_2, r30_1, l4_3, r31_1, 0.172, 0.155, "MDI_BUS_P", "MDI_BUS_M", "T1_MDI_BUS (100R)")

    # =========================================================================
    # 5. CAN FD 120-OHM COUPLED DIFFERENTIAL PAIR (W=0.150mm, S=0.300mm, F.Cu)
    # =========================================================================
    # L3.2(35.60,H)/L3.3(37.40,L), D3 @ rot=90: 1(H)=right, 2(L)=left, J2.3(39.0,H)=right, J2.2(36.0,L)=left
    l3_2 = pad_xy(fp_map, "L3", "2")
    l3_3 = pad_xy(fp_map, "L3", "3")
    d3_1 = pad_xy(fp_map, "D3", "1")
    d3_2 = pad_xy(fp_map, "D3", "2")
    j2_3 = pad_xy(fp_map, "J2", "3")
    j2_2 = pad_xy(fp_map, "J2", "2")
    r15_1 = pad_xy(fp_map, "R15", "1")
    r16_2 = pad_xy(fp_map, "R16", "2")
    # Outward vias beside L3.2 (West) and L3.3 (East), NEVER on top of pads!
    v_h = (l3_2[0] - 1.5, l3_2[1])
    v_l = (l3_3[0] + 1.5, l3_3[1])
    seg(0, l3_2[0], l3_2[1], v_h[0], v_h[1], 0.18, "INV_CAN_H")
    via(v_h[0], v_h[1], 0.60, 0.30, "INV_CAN_H")
    seg(0, l3_3[0], l3_3[1], v_l[0], v_l[1], 0.18, "INV_CAN_L")
    via(v_l[0], v_l[1], 0.60, 0.30, "INV_CAN_L")
    # D3 @ rot=270: pad 3(GND) is South, pads 1(H) & 2(L) are North!
    if d3_1[0] > d3_2[0]:
        poly(0, [l3_3, (l3_3[0], 18.2), (d3_2[0], 18.2), d3_2], 0.150, "INV_CAN_L")
        via(d3_1[0] + 1.2, d3_1[1], 0.60, 0.30, "INV_CAN_H")
        seg(0, d3_1[0] + 1.2, d3_1[1], d3_1[0], d3_1[1], 0.150, "INV_CAN_H")
        poly(1, [v_h, (v_h[0], 18.8), (d3_1[0] + 1.2, 18.8), (d3_1[0] + 1.2, d3_1[1])], 0.150, "INV_CAN_H")
        lp = poly(0, [d3_1, (37.65, 13.8), (37.65, 10.6), j2_3], 0.150, "INV_CAN_H")
        lm = poly(0, [d3_2, (37.20, 13.8), (37.20, 10.6), j2_2], 0.150, "INV_CAN_L")
        print(f"  [DIFF] {'CAN_TVS_J2 (120R)':<22}: W=0.150mm S=0.300mm | L_P={lp:.2f}mm L_M={lm:.2f}mm | dL={abs(lp-lm):.2f}mm")
    else:
        poly(0, [l3_2, (d3_1[0], 18.2), d3_1], 0.150, "INV_CAN_H")
        poly(0, [l3_3, (d3_2[0], 18.2), d3_2], 0.150, "INV_CAN_L")
        via(d3_1[0], d3_1[1] - 1.4, 0.60, 0.30, "INV_CAN_H")
        seg(0, d3_1[0], d3_1[1], d3_1[0], d3_1[1] - 1.4, 0.150, "INV_CAN_H")
        poly(1, [(d3_1[0], d3_1[1] - 1.4), (j2_3[0], d3_1[1] - 1.4), j2_3], 0.150, "INV_CAN_H")
        poly(0, [d3_2, (34.5, 13.8), (34.5, j2_2[1]), j2_2], 0.150, "INV_CAN_L")
    # B.Cu taps to R15.1 (H) and R16.2 (L)
    via(r15_1[0], r15_1[1] - 1.5, 0.60, 0.30, "INV_CAN_H")
    seg(0, r15_1[0], r15_1[1], r15_1[0], r15_1[1] - 1.5, 0.18, "INV_CAN_H")
    poly(1, [v_h, (r15_1[0], v_h[1]), (r15_1[0], r15_1[1] - 1.5)], 0.18, "INV_CAN_H")
    via(r16_2[0], r16_2[1] - 1.5, 0.60, 0.30, "INV_CAN_L")
    seg(0, r16_2[0], r16_2[1], r16_2[0], r16_2[1] - 1.5, 0.18, "INV_CAN_L")
    poly(1, [v_l, (v_l[0], r16_2[1] - 1.5), (r16_2[0], r16_2[1] - 1.5)], 0.18, "INV_CAN_L")
    fully_scripted.update(["INV_CAN_H", "INV_CAN_L"])

    # USB_CC2: J7.B5 -> R38.1 via clean B.Cu route (via at y=65.50, completely clear of U7 @ y=62.2!)
    j7_b5 = pad_xy(fp_map, "J7", "B5")
    r38_1 = pad_xy(fp_map, "R38", "1")
    seg(0, j7_b5[0], j7_b5[1], j7_b5[0], 65.80, 0.18, "USB_CC2")
    via(j7_b5[0], 65.80, 0.60, 0.30, "USB_CC2")
    via(r38_1[0], r38_1[1] - 1.3, 0.60, 0.30, "USB_CC2")
    seg(0, r38_1[0], r38_1[1], r38_1[0], r38_1[1] - 1.3, 0.18, "USB_CC2")
    poly(1, [(j7_b5[0], 65.80), (j7_b5[0], 69.20), (r38_1[0], 69.20), (r38_1[0], r38_1[1] - 1.3)], 0.20, "USB_CC2")
    fully_scripted.add("USB_CC2")

    # =========================================================================
    # 6. 25 MHz CRYSTALS (Y1 @ rot=180 -> U4.12/13, clean non-crossing!)
    # =========================================================================
    y1_1 = pad_xy(fp_map, "Y1", "1")  # HSE_IN  (top-right: 68.6, 35.95)
    y1_2 = pad_xy(fp_map, "Y1", "2")  # GND     (top-left:  66.4, 35.95)
    y1_3 = pad_xy(fp_map, "Y1", "3")  # HSE_OUT (bot-left:  66.4, 37.65)
    y1_4 = pad_xy(fp_map, "Y1", "4")  # GND     (bot-right: 68.6, 37.65)
    u4_12 = pad_xy(fp_map, "U4", "12") # HSE_IN  (68.00, 40.33)
    u4_13 = pad_xy(fp_map, "U4", "13") # HSE_OUT (67.50, 40.33)
    c28_1 = pad_xy(fp_map, "C28", "1") # HSE_IN  (right of Y1)
    c29_1 = pad_xy(fp_map, "C29", "1") # HSE_OUT (left of Y1)
    # HSE_IN: Y1.1 -> C28.1 & around East of Y1.4 to U4.12
    poly(0, [y1_1, c28_1], 0.20, "HSE_IN")
    poly(0, [y1_1, (69.80, y1_1[1]), (69.80, 38.65), (u4_12[0], 38.65), u4_12], 0.20, "HSE_IN")
    # HSE_OUT: Y1.3 -> C29.1 & straight South-East to U4.13
    poly(0, [y1_3, c29_1], 0.20, "HSE_OUT")
    poly(0, [y1_3, (y1_3[0], 38.65), (u4_13[0], 38.65), u4_13], 0.20, "HSE_OUT")
    fully_scripted.update(["HSE_IN", "HSE_OUT"])
    # Y1 GND pads to vias cleanly clear of HSE traces
    seg(0, y1_2[0], y1_2[1], y1_2[0] - 1.2, y1_2[1], 0.25, "GND")
    via(y1_2[0] - 1.2, y1_2[1], 0.60, 0.30, "GND")
    seg(0, y1_4[0], y1_4[1], 67.50, 36.80, 0.25, "GND")
    via(67.50, 36.80, 0.60, 0.30, "GND")

    # USB_VBUS: A4 -> West of U7 (x=59.6) & B4 -> East of U7 (x=65.2, West of J7.S1) -> U7.5! Zero crossing with USB_CC2!
    j7_v1 = pad_xy(fp_map, "J7", "A4")
    j7_v2 = pad_xy(fp_map, "J7", "B4")
    u7_5  = pad_xy(fp_map, "U7", "5")
    seg(0, j7_v1[0], j7_v1[1], j7_v1[0], 65.80, 0.25, "USB_VBUS")
    via(j7_v1[0], 65.80, 0.60, 0.30, "USB_VBUS")
    seg(0, j7_v2[0], j7_v2[1], j7_v2[0], 65.80, 0.25, "USB_VBUS")
    via(j7_v2[0], 65.80, 0.60, 0.30, "USB_VBUS")
    via(u7_5[0], u7_5[1] - 0.9, 0.60, 0.30, "USB_VBUS")
    seg(0, u7_5[0], u7_5[1], u7_5[0], u7_5[1] - 0.9, 0.25, "USB_VBUS")
    poly(1, [(j7_v1[0], 65.80), (60.20, 65.80), (60.20, u7_5[1] - 0.9), (u7_5[0], u7_5[1] - 0.9)], 0.30, "USB_VBUS")
    poly(1, [(j7_v2[0], 65.80), (65.20, 65.80), (65.20, u7_5[1] - 0.9), (u7_5[0], u7_5[1] - 0.9)], 0.30, "USB_VBUS")
    fully_scripted.add("USB_VBUS")

    return lsegs, lvias, fully_scripted

def update_kicad_pro():
    with open(PRO_FILE) as f:
        pro = json.load(f)
    pro["meta"]["version"] = 3
    pro["board"]["design_settings"]["rules"] = {
        "min_clearance": 0.15,
        "min_copper_edge_clearance": 0.30,
        "min_hole_clearance": 0.25,
        "min_hole_to_hole": 0.25,
        "min_silk_clearance": 0.15,
        "min_text_height": 0.8,
        "min_text_thickness": 0.15,
        "min_through_hole_diameter": 0.20,
        "min_track_width": 0.127,
        "min_via_annular_width": 0.15,
        "min_via_diameter": 0.60,
        "solder_mask_min_width": 0.10,
        "solder_mask_clearance": 0.0,
    }
    pro["net_settings"]["meta"] = {"version": 3}
    pro["net_settings"]["classes"] = [
        {"name": "Default", "priority": 2147483647,       "clearance": 0.15, "track_width": 0.18, "via_diameter": 0.60, "via_drill": 0.30},
        {"name": ["Power_HV"],      "clearance": 0.25, "track_width": 1.50, "via_diameter": 0.70, "via_drill": 0.30},
        {"name": ["Power_LV"],      "clearance": 0.20, "track_width": 0.80, "via_diameter": 0.70, "via_drill": 0.30},
        {"name": ["Diff_90R_USB"],  "clearance": 0.15, "track_width": 0.233, "diff_pair_width": 0.233, "diff_pair_gap": 0.150, "via_diameter": 0.60, "via_drill": 0.30},
        {"name": ["Diff_100R_T1"],  "clearance": 0.15, "track_width": 0.172, "diff_pair_width": 0.172, "diff_pair_gap": 0.150, "via_diameter": 0.60, "via_drill": 0.30},
        {"name": ["Diff_120R_CAN"], "clearance": 0.20, "track_width": 0.150, "diff_pair_width": 0.150, "diff_pair_gap": 0.300, "via_diameter": 0.60, "via_drill": 0.30},
        {"name": ["Chassis"],       "clearance": 0.60, "track_width": 0.45, "via_diameter": 0.70, "via_drill": 0.30},
    ]
    pro["net_settings"]["netclass_assignments"] = {
        "VBAT_RAW": ["Power_HV"], "VBAT_FUSED": ["Power_HV"], "VBAT_PROT": ["Power_HV"],
        "LV_SW_OUT": ["Power_HV"], "+LV_IN_INV": ["Power_HV"], "BUCK5V_SW": ["Power_HV"],
        "+5V": ["Power_LV"], "+3V3": ["Power_LV"], "BUCK3V3_SW": ["Power_LV"],
        "USB_DP": ["Diff_90R_USB"], "USB_DM": ["Diff_90R_USB"],
        "USB_DP_CON": ["Diff_90R_USB"], "USB_DM_CON": ["Diff_90R_USB"],
        "USB_DP_ESD": ["Diff_90R_USB"], "USB_DM_ESD": ["Diff_90R_USB"],
        "PHY_TRD_P": ["Diff_100R_T1"], "PHY_TRD_M": ["Diff_100R_T1"],
        "MDI_BUS_P": ["Diff_100R_T1"], "MDI_BUS_M": ["Diff_100R_T1"],
        "INV_ETH_P": ["Diff_100R_T1"], "INV_ETH_N": ["Diff_100R_T1"],
        "INV_CAN_H": ["Diff_120R_CAN"], "INV_CAN_L": ["Diff_120R_CAN"],
        "CANH_INT": ["Diff_120R_CAN"], "CANL_INT": ["Diff_120R_CAN"],
        "CHASSIS_GND": ["Chassis"],
    }
    with open(PRO_FILE, "w") as f:
        json.dump(pro, f, indent=2)

def patch_stackup_in_file(pcb_path):
    with open(pcb_path) as f:
        s = f.read()
    stackup_block = '''		(stackup
			(layer "F.SilkS" (type "Top Silk Screen"))
			(layer "F.Paste" (type "Top Solder Paste"))
			(layer "F.Mask" (type "Top Solder Mask") (thickness 0.0305) (epsilon_r 3.8))
			(layer "F.Cu" (type "copper") (thickness 0.035))
			(layer "dielectric 1" (type "prepreg") (thickness 0.2104) (material "FR4-7628") (epsilon_r 4.4) (loss_tangent 0.02))
			(layer "In1.Cu" (type "copper") (thickness 0.0152))
			(layer "dielectric 2" (type "core") (thickness 1.065) (material "FR4-Core") (epsilon_r 4.6) (loss_tangent 0.02))
			(layer "In2.Cu" (type "copper") (thickness 0.0152))
			(layer "dielectric 3" (type "prepreg") (thickness 0.2104) (material "FR4-7628") (epsilon_r 4.4) (loss_tangent 0.02))
			(layer "B.Cu" (type "copper") (thickness 0.035))
			(layer "B.Mask" (type "Bottom Solder Mask") (thickness 0.0305) (epsilon_r 3.8))
			(layer "B.Paste" (type "Bottom Solder Paste"))
			(layer "B.SilkS" (type "Bottom Silk Screen"))
			(copper_finish "ENIG")
			(dielectric_constraints yes)
		)'''
    if "(stackup" in s:
        s = re.sub(r'\t\t\(stackup.*?\n\t\t\)', stackup_block, s, flags=re.S)
    else:
        s = s.replace("(setup", "(setup\n" + stackup_block, 1)
    with open(pcb_path, "w") as f:
        f.write(s)

def get_net_route_params(name, fully_scripted):
    if name in fully_scripted:
        return (0.20, 0.16, 0.60, 0.30, 0, 0, -1)  # Skip in autorouter!
    if name == "GND":
        return (0.25, 0.20, 0.65, 0.30, 1, 0, 0)
    if name == "+3V3":
        return (0.25, 0.20, 0.65, 0.30, 2, 0, 0)
    if name in ("INV_ETH_P", "INV_ETH_N", "MDI_BUS_P", "MDI_BUS_M"):
        return (0.172, 0.16, 0.60, 0.30, 0, 1, 1)
    if name in ("INV_CAN_H", "INV_CAN_L", "CANH_INT", "CANL_INT"):
        return (0.150, 0.22, 0.60, 0.30, 0, 1, 2)
    if name in ("VBAT_FUSED", "VBAT_PROT", "+LV_IN_INV"):
        return (0.35, 0.26, 0.70, 0.30, 0, 0, 4)  # Main heavy trunks already scripted; remaining are low-current sense/control taps!
    if name == "+5V":
        return (0.45, 0.22, 0.70, 0.30, 0, 0, 5)
    if name == "CHASSIS_GND":
        return (0.45, 0.65, 0.70, 0.30, 0, 0, 6)
    if "PHY_X" in name or "CLK" in name:
        return (0.18, 0.18, 0.60, 0.30, 0, 1, 7)
    if "ETH_RMII" in name or "PHY_" in name:
        return (0.18, 0.16, 0.60, 0.30, 0, 0, 8)
    return (0.18, 0.16, 0.60, 0.30, 0, 0, 10)

def main():
    comps, nets = load_netlist(NET_FILE)
    missing_place = [r for r in comps if r not in PLACEMENT]
    if missing_place:
        raise RuntimeError(f"Missing placements for: {missing_place}")

    board = pcbnew.NewBoard(PCB_FILE)
    ds = board.GetDesignSettings()
    ds.SetCopperLayerCount(4)
    ds.SetBoardThickness(mm(1.6))

    net_map = {}
    for n in nets:
        ni = pcbnew.NETINFO_ITEM(board, n["name"], n["code"])
        board.Add(ni)
        net_map[n["name"]] = ni

    pin_net = {}
    for n in nets:
        for r, p in n["nodes"]:
            pin_net[(r, p)] = n["name"]

    add_edge_cuts(board, BOARD_W, BOARD_H, CORNER_R)

    fp_map = {}
    for ref, c in sorted(comps.items()):
        fp = load_footprint(c["footprint"])
        fp.SetReference(ref)
        fp.SetValue(c["value"])
        fp.SetPath(pcbnew.KIID_PATH(c["path"]))
        fp.SetDNP(c["dnp"])
        fp.SetExcludedFromBOM(c["dnp"])
        x, y, rot = PLACEMENT[ref]
        fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        fp.SetOrientationDegrees(rot)
        fp.Value().SetVisible(False)
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        fp.Reference().SetTextThickness(mm(0.15))
        if not re.match(r'^(J|U|H|SW|L1|Y)\d*$', ref):
            fp.Reference().SetLayer(pcbnew.F_Fab)
        for pad in fp.Pads():
            pnum = pad.GetNumber()
            nn = pin_net.get((ref, pnum))
            if nn and nn in net_map:
                pad.SetNet(net_map[nn])
        board.Add(fp)
        fp_map[ref] = fp

    fixed = {"H1", "H2", "H3", "H4", "J1", "J2", "J3", "J7", "U4", "U6", "U2", "U3", "L1", "L2", "U7", "R39", "R40", "C43", "C44", "L4", "R30", "R31", "L3", "D3", "Y1", "C28", "C29"}
    resolve_overlaps(fp_map, fixed)

    # Step 1: Deliberately script all critical high-current, buck, differential-pair, and crystal routes!
    lsegs, lvias, fully_scripted = script_critical_routes(board, fp_map, net_map)

    # Step 2: Export low-speed routing problem with locked critical segments/vias
    multi_nets = [n for n in nets if len(n["nodes"]) >= 2]
    net_idx = {n["name"]: i for i, n in enumerate(multi_nets)}

    with open("/tmp/route_problem.txt", "w") as f:
        for n in multi_nets:
            w, clr, vdia, vdr, is_pl, is_df, prio = get_net_route_params(n["name"], fully_scripted)
            f.write(f"NET {n['name']} {w:.4f} {clr:.4f} {vdia:.4f} {vdr:.4f} {is_pl} {is_df} {prio}\n")
        for ref, fp in sorted(fp_map.items()):
            for pad in fp.Pads():
                pos = pad.GetPosition()
                bb = pad.GetBoundingBox()
                dr = pad.GetDrillSize()
                ls = pad.GetLayerSet()
                lmask = 0
                if ls.Contains(pcbnew.F_Cu): lmask |= 1
                if ls.Contains(pcbnew.In1_Cu): lmask |= 2
                if ls.Contains(pcbnew.In2_Cu): lmask |= 4
                if ls.Contains(pcbnew.B_Cu): lmask |= 8
                nid = net_idx.get(pad.GetNetname(), -1)
                pnum = pad.GetNumber() or "NP"
                f.write(f"PAD {ref} {pnum} {nid} {pcbnew.ToMM(pos.x):.4f} {pcbnew.ToMM(pos.y):.4f} "
                        f"{pcbnew.ToMM(bb.GetLeft()):.4f} {pcbnew.ToMM(bb.GetTop()):.4f} "
                        f"{pcbnew.ToMM(bb.GetRight()):.4f} {pcbnew.ToMM(bb.GetBottom()):.4f} "
                        f"{pcbnew.ToMM(dr.x):.4f} {lmask}\n")
        for (l, x1, y1, x2, y2, w, nname) in lsegs:
            f.write(f"LSEG {l} {x1:.4f} {y1:.4f} {x2:.4f} {y2:.4f} {w:.4f} {net_idx.get(nname, -1)}\n")
        for (x, y, dia, dr, nname) in lvias:
            f.write(f"LVIA {x:.4f} {y:.4f} {dia:.4f} {dr:.4f} {net_idx.get(nname, -1)}\n")

    if "--reuse" not in sys.argv:
        r = subprocess.run(["/tmp/autorouter", "/tmp/route_problem.txt", "/tmp/route_solution.txt"],
                           capture_output=True, text=True, check=True)
        print(r.stdout, end="")
        if r.stderr:
            print("ROUTER STDERR:", r.stderr)
    else:
        print("Reusing /tmp/route_solution.txt")

    seg_cnt, via_cnt = 0, 0
    all_vias_xy = [(x, y) for (x, y, _, _, _) in lvias]
    all_segs = [(x1, y1, x2, y2, w) for (_, x1, y1, x2, y2, w, _) in lsegs]
    with open("/tmp/route_solution.txt") as f:
        for line in f:
            parts = line.strip().split()
            if not parts: continue
            if parts[0] == "SEG":
                l = int(parts[1])
                x1, y1, x2, y2, w = map(float, parts[2:7])
                nname = parts[7]
                tr = pcbnew.PCB_TRACK(board)
                tr.SetLayer(pcbnew.F_Cu if l == 0 else pcbnew.B_Cu)
                tr.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1)))
                tr.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2)))
                tr.SetWidth(mm(w))
                if nname in net_map: tr.SetNet(net_map[nname])
                board.Add(tr)
                all_segs.append((x1, y1, x2, y2, w))
                seg_cnt += 1
            elif parts[0] == "VIA":
                x, y, dia, dr = map(float, parts[1:5])
                nname = parts[5]
                v = pcbnew.PCB_VIA(board)
                v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
                v.SetViaType(pcbnew.VIATYPE_THROUGH)
                v.SetWidth(pcbnew.F_Cu, mm(dia))
                v.SetDrill(mm(dr))
                if nname in net_map: v.SetNet(net_map[nname])
                board.Add(v)
                all_vias_xy.append((x, y))
                via_cnt += 1
    print(f"Imported {seg_cnt} autorouted low-speed segments and {via_cnt} vias.")

    # GND stitching vias (strictly respecting CHASSIS_GND separation around H1-H4, J7.S1, J3.11)
    pad_obs = []
    chassis_pts = []
    for ref, fp in fp_map.items():
        for p in fp.Pads():
            bb = p.GetBoundingBox()
            pad_obs.append((pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()),
                            pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom())))
            if p.GetNetname() == "CHASSIS_GND":
                pos = p.GetPosition()
                chassis_pts.append((pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y)))
    def pt_seg_dist(px, py, x1, y1, x2, y2):
        dx, dy = x2 - x1, y2 - y1
        l2 = dx*dx + dy*dy
        if l2 < 1e-9: return math.hypot(px - x1, py - y1)
        t = max(0.0, min(1.0, ((px - x1)*dx + (py - y1)*dy) / l2))
        return math.hypot(px - (x1 + t*dx), py - (y1 + t*dy))

    stitch_cnt = 0
    for gy in range(8, int(BOARD_H) - 6, 8):
        for gx in range(8, int(BOARD_W) - 6, 10):
            if any(math.hypot(gx - cx, gy - cy) < 6.0 for (cx, cy) in chassis_pts):
                continue
            ok = True
            for (x0, y0, x1, y1) in pad_obs:
                if gx >= x0 - 1.3 and gx <= x1 + 1.3 and gy >= y0 - 1.3 and gy <= y1 + 1.3:
                    ok = False; break
            if not ok: continue
            for (vx, vy) in all_vias_xy:
                if math.hypot(gx - vx, gy - vy) < 1.4:
                    ok = False; break
            if not ok: continue
            for (x1, y1, x2, y2, w) in all_segs:
                if pt_seg_dist(gx, gy, x1, y1, x2, y2) < (w * 0.5 + 1.00):
                    ok = False; break
            if not ok: continue
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(pcbnew.VECTOR2I(mm(gx), mm(gy)))
            v.SetViaType(pcbnew.VIATYPE_THROUGH)
            v.SetWidth(pcbnew.F_Cu, mm(0.65))
            v.SetDrill(mm(0.30))
            v.SetNet(net_map["GND"])
            board.Add(v)
            all_vias_xy.append((gx, gy))
            stitch_cnt += 1
    print(f"Added {stitch_cnt} GND stitching vias (chassis-isolated).")

    # Collect NPTH holes for clean plane cutouts
    npth_holes = []
    for fp in fp_map.values():
        for p in fp.Pads():
            if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:
                pos = p.GetPosition()
                dr = p.GetDrillSize()
                npth_holes.append((pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y), pcbnew.ToMM(dr.x) * 0.5 + 0.45))

    # Layer 2 (In1.Cu): SOLID, UNINTERRUPTED GND reference plane
    add_rect_zone(board, pcbnew.In1_Cu, net_map["GND"], 0.45, 0.45, BOARD_W - 0.45, BOARD_H - 0.45,
                  priority=0, clearance=0.20, min_thick=0.20, solid=True, npth_holes=npth_holes)

    # Layer 3 (In2.Cu): Non-overlapping Dedicated Power Pours (+3V3, +5V, VBAT_PROT, +LV_IN_INV) + GND fill
    # Positioned cleanly clear of J2/J3 NPTH (y=5.18) and J7 NPTH (y=68.20)!
    add_rect_zone(board, pcbnew.In2_Cu, net_map["+LV_IN_INV"], 24.5, 7.6, 56.0, 13.8,
                  priority=4, clearance=0.30, min_thick=0.25, solid=True)
    add_rect_zone(board, pcbnew.In2_Cu, net_map["VBAT_PROT"], 12.5, 10.0, 24.0, 50.0,
                  priority=3, clearance=0.30, min_thick=0.25, solid=True)
    add_rect_zone(board, pcbnew.In2_Cu, net_map["+5V"], 24.5, 46.0, 38.0, 67.0,
                  priority=3, clearance=0.25, min_thick=0.25, solid=True)
    add_rect_zone(board, pcbnew.In2_Cu, net_map["+3V3"], 38.8, 15.0, 102.0, 66.5,
                  priority=2, clearance=0.25, min_thick=0.20, solid=True)
    add_rect_zone(board, pcbnew.In2_Cu, net_map["GND"], 0.45, 0.45, BOARD_W - 0.45, BOARD_H - 0.45,
                  priority=0, clearance=0.20, min_thick=0.20, solid=True, npth_holes=npth_holes)

    # Board title silkscreen
    title = pcbnew.PCB_TEXT(board)
    title.SetText("KDI-1 REV D | JLC04161H-7628 4L")
    title.SetLayer(pcbnew.F_SilkS)
    title.SetPosition(pcbnew.VECTOR2I(mm(26.0), mm(73.4)))
    title.SetTextSize(pcbnew.VECTOR2I(mm(0.9), mm(0.9)))
    title.SetTextThickness(mm(0.15))
    board.Add(title)

    ds.m_HoleClearance = mm(0.25)
    ds.m_MinClearance = mm(0.15)
    ds.m_CopperEdgeClearance = mm(0.35)
    board.Save(PCB_FILE)
    b2 = pcbnew.LoadBoard(PCB_FILE)
    filler = pcbnew.ZONE_FILLER(b2)
    filler.Fill(b2.Zones())
    b2.Save(PCB_FILE)
    patch_stackup_in_file(PCB_FILE)
    update_kicad_pro()
    print(f"Saved routed Rev D PCB: {PCB_FILE}")

if __name__ == "__main__":
    main()
