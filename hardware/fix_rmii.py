#!/usr/bin/env python3
"""
fix_rmii.py — Deterministic DRC closure for KDI-1 rev D (kdi1.kicad_pcb).
Applies targeted clearance fixes and cleanly reroutes the autorouted RMII/PHY cluster,
CAN_STB, USB_CC1, VDDA_MCU, VBAT_SENSE, and the unconnected D23.2 (+3V3) pad on F.Cu/B.Cu
without modifying locked stackup, planes (In1/In2), diff-pair widths, buck hot loops,
crystals, or CMC keepouts.
"""
import heapq
import math
import os
import pcbnew

PROJ_DIR = os.path.dirname(os.path.abspath(__file__))
PCB_PATH = os.path.join(PROJ_DIR, "kdi1.kicad_pcb")
MM = 1_000_000

def to_nm(v): return int(round(v * MM))
def from_nm(v): return v / MM

def add_seg(board, layer, x1, y1, x2, y2, w, net):
    if abs(x1 - x2) < 1e-4 and abs(y1 - y2) < 1e-4:
        return None
    t = pcbnew.PCB_TRACK(board)
    t.SetLayer(layer)
    t.SetStart(pcbnew.VECTOR2I(to_nm(x1), to_nm(y1)))
    t.SetEnd(pcbnew.VECTOR2I(to_nm(x2), to_nm(y2)))
    t.SetWidth(to_nm(w))
    t.SetNet(net)
    board.Add(t)
    return t

def add_poly(board, layer, pts, w, net):
    for i in range(len(pts) - 1):
        add_seg(board, layer, pts[i][0], pts[i][1], pts[i+1][0], pts[i+1][1], w, net)

def add_via(board, x, y, dia, drill, net):
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(pcbnew.VECTOR2I(to_nm(x), to_nm(y)))
    v.SetWidth(pcbnew.F_Cu, to_nm(dia))
    v.SetDrill(to_nm(drill))
    v.SetViaType(pcbnew.VIATYPE_THROUGH)
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    v.SetNet(net)
    board.Add(v)
    return v

def remove_net_tracks_vias(board, net_names):
    to_del = [tr for tr in board.GetTracks() if tr.GetNetname() in net_names]
    for tr in to_del:
        board.Delete(tr)
    return len(to_del)

def apply_targeted_scripted_fixes(board, net_map):
    # 1. U2 VBAT_PROT vs Pad 1 [BUCK5V_BOOT]: step south to y=47.865 before approaching U2.2 (keeps W=1.00mm)
    rm = []
    for tr in board.GetTracks():
        if isinstance(tr, pcbnew.PCB_VIA) or tr.GetNetname() != "VBAT_PROT":
            continue
        s, e = tr.GetStart(), tr.GetEnd()
        sx, sy, ex, ey = from_nm(s.x), from_nm(s.y), from_nm(e.x), from_nm(e.y)
        if abs(sy - 47.475) < 0.05 and abs(ey - 47.475) < 0.05 and min(sx, ex) >= 17.4 and max(sx, ex) <= 20.9:
            rm.append(tr)
        elif abs(sx - 20.8) < 0.05 and abs(ex - 20.8) < 0.05 and min(sy, ey) >= 47.4 and max(sy, ey) <= 47.95:
            rm.append(tr)
    for tr in rm:
        board.Delete(tr)
    add_poly(board, pcbnew.F_Cu, [(17.5, 47.475), (18.8, 47.475), (19.2, 47.865), (20.8, 47.865)], 1.00, net_map["VBAT_PROT"])
    print(f"  Fixed U2 VBAT_PROT clearance (replaced {len(rm)} segs)")

    # 2. T1 MDI_P_PRE vs MDI_M_PRE via: reroute MDI_P_PRE F.Cu with 0.172mm width clear of both vias
    rm = [tr for tr in board.GetTracks() if tr.GetNetname() == "MDI_P_PRE"]
    for tr in rm:
        board.Delete(tr)
    add_poly(board, pcbnew.F_Cu,
             [(60.5, 25.025), (60.5, 24.55), (59.05, 24.55), (59.05, 23.40), (58.45, 22.85)],
             0.172, net_map["MDI_P_PRE"])
    print(f"  Fixed T1 MDI_P_PRE clearance (replaced {len(rm)} items)")

    # 3. USB_DP_CON / USB_DM_CON / USB_VBUS / USB_CC2 at J7 -> U7 (keep W=0.233mm for USB diff pair)
    remove_net_tracks_vias(board, {"USB_DP_CON", "USB_DM_CON", "USB_VBUS", "USB_CC2"})
    add_poly(board, pcbnew.F_Cu, [(62.25, 66.955), (62.25, 65.25), (61.75, 64.75), (61.55, 64.55), (61.55, 63.737)], 0.233, net_map["USB_DP_CON"])
    add_poly(board, pcbnew.F_Cu, [(63.25, 66.955), (63.25, 66.05), (63.65, 65.65), (63.65, 65.00), (63.40, 64.75), (61.75, 64.75)], 0.233, net_map["USB_DP_CON"])
    add_poly(board, pcbnew.F_Cu, [(61.75, 66.955), (61.75, 65.90), (61.45, 65.60), (61.45, 65.40)], 0.233, net_map["USB_DM_CON"])
    add_via(board, 61.45, 65.40, 0.60, 0.30, net_map["USB_DM_CON"])
    add_poly(board, pcbnew.F_Cu, [(62.75, 66.955), (62.75, 65.90), (62.90, 65.75), (62.90, 65.40)], 0.233, net_map["USB_DM_CON"])
    add_via(board, 62.90, 65.40, 0.60, 0.30, net_map["USB_DM_CON"])
    add_poly(board, pcbnew.B_Cu, [(61.45, 65.40), (62.90, 65.40), (64.05, 64.25), (64.05, 63.95)], 0.233, net_map["USB_DM_CON"])
    add_via(board, 64.05, 63.95, 0.60, 0.30, net_map["USB_DM_CON"])
    add_poly(board, pcbnew.F_Cu, [(64.05, 63.95), (63.85, 63.737), (63.45, 63.737)], 0.233, net_map["USB_DM_CON"])
    add_seg(board, pcbnew.F_Cu, 60.05, 66.955, 60.05, 65.50, 0.25, net_map["USB_VBUS"])
    add_via(board, 60.05, 65.50, 0.60, 0.30, net_map["USB_VBUS"])
    add_seg(board, pcbnew.F_Cu, 64.95, 66.955, 64.95, 65.25, 0.25, net_map["USB_VBUS"])
    add_via(board, 64.95, 65.25, 0.60, 0.30, net_map["USB_VBUS"])
    add_seg(board, pcbnew.F_Cu, 62.50, 61.462, 62.50, 60.56, 0.25, net_map["USB_VBUS"])
    add_via(board, 62.50, 60.56, 0.60, 0.30, net_map["USB_VBUS"])
    add_poly(board, pcbnew.B_Cu, [(60.05, 65.50), (60.05, 60.56), (62.50, 60.56)], 0.30, net_map["USB_VBUS"])
    add_poly(board, pcbnew.B_Cu, [(64.95, 65.25), (64.95, 60.56), (62.50, 60.56)], 0.30, net_map["USB_VBUS"])
    add_seg(board, pcbnew.F_Cu, 64.25, 66.955, 64.25, 65.85, 0.18, net_map["USB_CC2"])
    add_via(board, 64.25, 65.85, 0.60, 0.30, net_map["USB_CC2"])
    add_via(board, 50.675, 70.70, 0.60, 0.30, net_map["USB_CC2"])
    add_seg(board, pcbnew.F_Cu, 50.675, 72.0, 50.675, 70.70, 0.18, net_map["USB_CC2"])
    add_poly(board, pcbnew.B_Cu, [(64.25, 65.85), (64.25, 69.20), (50.675, 69.20), (50.675, 70.70)], 0.20, net_map["USB_CC2"])
    print("  Fixed J7 USB_DP_CON / USB_DM_CON / USB_VBUS / USB_CC2 clearances")

    # 4. USB_DP & USB_DM between R39/R40 and U4.71/U4.70 (keep W=0.233mm, clear of R40.2, U4.69 & vias)
    remove_net_tracks_vias(board, {"USB_DP", "USB_DM"})
    add_poly(board, pcbnew.F_Cu, [(61.0, 57.975), (61.0, 57.15), (68.0, 57.15), (68.35, 57.50), (71.60, 57.50), (71.60, 56.55), (71.50, 56.45), (71.50, 55.675)], 0.233, net_map["USB_DP"])
    add_poly(board, pcbnew.F_Cu, [(64.0, 57.975), (64.25, 58.25), (65.50, 58.25)], 0.233, net_map["USB_DM"])
    add_via(board, 65.50, 58.25, 0.60, 0.30, net_map["USB_DM"])
    add_poly(board, pcbnew.B_Cu, [(65.50, 58.25), (67.20, 58.25), (67.20, 59.30), (69.20, 59.30), (69.20, 58.25), (71.00, 58.25), (71.00, 56.85)], 0.233, net_map["USB_DM"])
    add_via(board, 71.00, 56.85, 0.60, 0.30, net_map["USB_DM"])
    add_seg(board, pcbnew.F_Cu, 71.00, 56.85, 71.00, 55.675, 0.233, net_map["USB_DM"])
    print("  Fixed USB_DP / USB_DM via clearances")

    # 5. HSE_IN horizontal segment vs GND via @(69.00, 39.125) and Y1.4: y=38.53 clears both by >=0.18mm
    for tr in list(board.GetTracks()):
        if isinstance(tr, pcbnew.PCB_VIA) or tr.GetNetname() != "HSE_IN":
            continue
        s, e = tr.GetStart(), tr.GetEnd()
        sy, ey = from_nm(s.y), from_nm(e.y)
        if abs(sy - 38.65) < 0.05:
            tr.SetStart(pcbnew.VECTOR2I(s.x, to_nm(38.53)))
        if abs(ey - 38.65) < 0.05:
            tr.SetEnd(pcbnew.VECTOR2I(e.x, to_nm(38.53)))
    print("  Nudged HSE_IN horizontal segment y=38.65 -> y=38.53")

    # 6. Silkscreen reference text nudges (J1, Y1, Y2)
    for ref, nx, ny in [("J1", 1.8, 21.96), ("Y1", 64.5, 34.2), ("Y2", 71.0, 30.74)]:
        fp = board.FindFootprintByReference(ref)
        if fp:
            fp.Reference().SetPosition(pcbnew.VECTOR2I(to_nm(nx), to_nm(ny)))
    print("  Nudged silkscreen reference labels J1, Y1, Y2")


class GridRouter:
    """2-layer (F.Cu / B.Cu) A* router on a 0.10 mm grid with exact obstacle inclusion."""
    def __init__(self, board, grid=0.10, clearance=0.165, track_w=0.18, via_d=0.60, via_dr=0.30):
        self.board = board
        self.g = grid
        self.clr = clearance
        self.tw = track_w
        self.vd = via_d
        self.vdr = via_dr
        self.nx = int(round(110.0 / grid)) + 1
        self.ny = int(round(75.0 / grid)) + 1
        self._load_board()

    def _load_board(self):
        self.pads = []  # (net_name, ref, pnum, x1, y1, x2, y2, cx, cy, is_th, drill)
        for fp in self.board.GetFootprints():
            ref = fp.GetReference()
            for p in fp.Pads():
                bb = p.GetBoundingBox()
                pos = p.GetPosition()
                cx, cy = from_nm(pos.x), from_nm(pos.y)
                is_th = (p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH))
                dr = from_nm(p.GetDrillSize().x) if is_th else 0.0
                self.pads.append((
                    p.GetNetname(), ref, p.GetNumber(),
                    from_nm(bb.GetLeft()), from_nm(bb.GetTop()),
                    from_nm(bb.GetRight()), from_nm(bb.GetBottom()),
                    cx, cy, is_th, dr
                ))
        self.segs = []   # (net_name, layer_idx, x1, y1, x2, y2, w)
        self.vias = []   # (net_name, x, y, dia, drill)
        for tr in self.board.GetTracks():
            if isinstance(tr, pcbnew.PCB_VIA):
                p = tr.GetPosition()
                self.vias.append((tr.GetNetname(), from_nm(p.x), from_nm(p.y), from_nm(tr.GetWidth(pcbnew.F_Cu)), from_nm(tr.GetDrillValue())))
            else:
                lay = 0 if tr.GetLayer() == pcbnew.F_Cu else (1 if tr.GetLayer() == pcbnew.B_Cu else -1)
                if lay >= 0:
                    s, e = tr.GetStart(), tr.GetEnd()
                    self.segs.append((tr.GetNetname(), lay, from_nm(s.x), from_nm(s.y), from_nm(e.x), from_nm(e.y), from_nm(tr.GetWidth())))

    def _net_obstacles(self, net_name, bbox):
        x1, y1, x2, y2 = bbox
        g = self.g
        ox1 = max(0, int(math.floor(x1 / g)))
        ox2 = min(self.nx - 1, int(math.ceil(x2 / g)))
        oy1 = max(0, int(math.floor(y1 / g)))
        oy2 = min(self.ny - 1, int(math.ceil(y2 / g)))
        w = ox2 - ox1 + 1
        h = oy2 - oy1 + 1
        tr_blk = [bytearray(w * h), bytearray(w * h)]
        via_blk = bytearray(w * h)
        hw = self.tw / 2.0
        vr = self.vd / 2.0
        clr = self.clr

        def m_rect(arr, rx1, ry1, rx2, ry2):
            if rx2 < x1 or rx1 > x2 or ry2 < y1 or ry1 > y2: return
            # Exact inclusion of grid points inside [rx1, rx2] x [ry1, ry2]
            ix1 = max(ox1, int(math.ceil(rx1 / g - 1e-6))) - ox1
            ix2 = min(ox2, int(math.floor(rx2 / g + 1e-6))) - ox1
            iy1 = max(oy1, int(math.ceil(ry1 / g - 1e-6))) - oy1
            iy2 = min(oy2, int(math.floor(ry2 / g + 1e-6))) - oy1
            for ix in range(ix1, ix2 + 1):
                base = ix * h
                for iy in range(iy1, iy2 + 1):
                    arr[base + iy] = 1

        def m_disc(arr, cx, cy, r):
            if cx + r < x1 or cx - r > x2 or cy + r < y1 or cy - r > y2: return
            r2 = r * r
            ix1 = max(ox1, int(math.ceil((cx - r) / g - 1e-6))) - ox1
            ix2 = min(ox2, int(math.floor((cx + r) / g + 1e-6))) - ox1
            iy1 = max(oy1, int(math.ceil((cy - r) / g - 1e-6))) - oy1
            iy2 = min(oy2, int(math.floor((cy + r) / g + 1e-6))) - oy1
            for ix in range(ix1, ix2 + 1):
                dx2 = ((ix + ox1) * g - cx) ** 2
                base = ix * h
                for iy in range(iy1, iy2 + 1):
                    if dx2 + ((iy + oy1) * g - cy) ** 2 <= r2:
                        arr[base + iy] = 1

        def m_seg(arr, sx1, sy1, sx2, sy2, r):
            if max(sx1, sx2) + r < x1 or min(sx1, sx2) - r > x2 or max(sy1, sy2) + r < y1 or min(sy1, sy2) - r > y2:
                return
            ix1 = max(ox1, int(math.ceil((min(sx1, sx2) - r) / g - 1e-6))) - ox1
            ix2 = min(ox2, int(math.floor((max(sx1, sx2) + r) / g + 1e-6))) - ox1
            iy1 = max(oy1, int(math.ceil((min(sy1, sy2) - r) / g - 1e-6))) - oy1
            iy2 = min(oy2, int(math.floor((max(sy1, sy2) + r) / g + 1e-6))) - oy1
            dx, dy = sx2 - sx1, sy2 - sy1
            l2 = dx * dx + dy * dy
            r2 = r * r
            for ix in range(ix1, ix2 + 1):
                px = (ix + ox1) * g
                base = ix * h
                for iy in range(iy1, iy2 + 1):
                    py = (iy + oy1) * g
                    if l2 < 1e-9:
                        d2 = (px - sx1) ** 2 + (py - sy1) ** 2
                    else:
                        t = max(0.0, min(1.0, ((px - sx1) * dx + (py - sy1) * dy) / l2))
                        d2 = (px - (sx1 + t * dx)) ** 2 + (py - (sy1 + t * dy)) ** 2
                    if d2 <= r2:
                        arr[base + iy] = 1

        # Board edges
        for L in (0, 1):
            m_rect(tr_blk[L], 0, 0, 110, 0.55)
            m_rect(tr_blk[L], 0, 74.45, 110, 75)
            m_rect(tr_blk[L], 0, 0, 0.55, 75)
            m_rect(tr_blk[L], 109.45, 0, 110, 75)
        m_rect(via_blk, 0, 0, 110, 0.85)
        m_rect(via_blk, 0, 74.15, 110, 75)
        m_rect(via_blk, 0, 0, 0.85, 75)
        m_rect(via_blk, 109.15, 0, 110, 75)

        # CMC keepout under L3 and L4
        for L in (0, 1):
            m_rect(tr_blk[L], 37.0, 15.0, 43.0, 22.0)
            m_rect(tr_blk[L], 57.5, 19.8, 61.0, 23.2)
        m_rect(via_blk, 36.8, 14.8, 43.2, 22.2)
        m_rect(via_blk, 57.3, 19.6, 61.2, 23.4)

        hv_nets = {"VBAT_RAW", "VBAT_FUSED", "VBAT_PROT", "LV_SW_OUT", "+LV_IN_INV", "BUCK5V_SW"}
        lv_nets = {"+5V", "+3V3"}
        can_nets = {"INV_CAN_H", "INV_CAN_L", "CAN_BUS_H", "CAN_BUS_L"}

        for pn, ref, pnum, px1, py1, px2, py2, cx, cy, is_th, dr in self.pads:
            if pn == net_name:
                m_rect(via_blk, px1 - 0.12, py1 - 0.12, px2 + 0.12, py2 + 0.12)
                continue
            c_req = 0.27 if pn in hv_nets else (0.22 if pn in lv_nets or pn in can_nets else clr)
            extra_tr = c_req + hw
            extra_via = max(c_req + vr, 0.265 + self.vdr / 2.0)
            m_rect(tr_blk[0], px1 - extra_tr, py1 - extra_tr, px2 + extra_tr, py2 + extra_tr)
            if is_th:
                m_rect(tr_blk[1], px1 - extra_tr, py1 - extra_tr, px2 + extra_tr, py2 + extra_tr)
                m_disc(via_blk, cx, cy, max(extra_via + (px2 - px1) / 2.0, (dr + self.vdr) / 2.0 + 0.28))
            else:
                m_rect(via_blk, px1 - extra_via, py1 - extra_via, px2 + extra_via, py2 + extra_via)

        for sn, lay, sx1, sy1, sx2, sy2, sw in self.segs:
            if sn == net_name:
                continue
            c_req = 0.27 if sn in hv_nets else (0.22 if sn in lv_nets or sn in can_nets else clr)
            m_seg(tr_blk[lay], sx1, sy1, sx2, sy2, sw / 2.0 + hw + c_req)
            m_seg(via_blk, sx1, sy1, sx2, sy2, sw / 2.0 + vr + c_req)

        for vn, vx, vy, vd, vdr in self.vias:
            if vn == net_name:
                m_disc(via_blk, vx, vy, (vdr + self.vdr) / 2.0 + 0.32)
                continue
            c_req = 0.27 if vn in hv_nets else (0.22 if vn in lv_nets or vn in can_nets else clr)
            r_tr = vd / 2.0 + hw + c_req
            r_via = max(vd / 2.0 + vr + c_req, (vdr + self.vdr) / 2.0 + 0.28)
            m_disc(tr_blk[0], vx, vy, r_tr)
            m_disc(tr_blk[1], vx, vy, r_tr)
            m_disc(via_blk, vx, vy, r_via)

        # Soft penalty on F.Cu in the 1.4mm collar around OTHER U4/U6 pads so routes don't bulldoze adjacent fine-pitch pins
        collar = bytearray(w * h)
        for pn, ref, pnum, px1, py1, px2, py2, cx, cy, is_th, dr in self.pads:
            if pn == net_name or ref not in ("U4", "U6"):
                continue
            m_rect(collar, px1 - 1.2, py1 - 1.2, px2 + 1.2, py2 + 1.2)
        return ox1, oy1, w, h, tr_blk, via_blk, collar

    def route_two_points(self, net_name, net_obj, p1, p2, margin=12.0, extra_sources=None):
        sources = [(0, p1[0], p1[1])] + (extra_sources or [])
        xs = [s[1] for s in sources] + [p2[0]]
        ys = [s[2] for s in sources] + [p2[1]]
        bbox = (
            max(0.0, min(xs) - margin),
            max(0.0, min(ys) - margin),
            min(110.0, max(xs) + margin),
            min(75.0, max(ys) + margin),
        )
        ox1, oy1, w, h, tr_blk, via_blk, collar = self._net_obstacles(net_name, bbox)
        g = self.g
        tx = max(0, min(w - 1, int(round(p2[0] / g)) - ox1))
        ty = max(0, min(h - 1, int(round(p2[1] / g)) - oy1))
        tr_blk[0][tx * h + ty] = 0
        # If there is already a same-net via at p2, allow reaching it on B.Cu too!
        has_via_p2 = any(vn == net_name and abs(vx - p2[0]) < 0.05 and abs(vy - p2[1]) < 0.05 for (vn, vx, vy, _, _) in self.vias)
        if has_via_p2:
            tr_blk[1][tx * h + ty] = 0

        total = 2 * w * h
        INF = 1e9
        dist = [INF] * total
        parent = [-1] * total

        def enc(lay, ix, iy): return (lay * w + ix) * h + iy
        goal_s = enc(0, tx, ty)
        goal_set = {goal_s, enc(1, tx, ty)} if has_via_p2 else {goal_s}
        pq = []
        src_map = {}
        # If there is a same-net via at p1, also seed B.Cu at p1!
        if any(vn == net_name and abs(vx - p1[0]) < 0.05 and abs(vy - p1[1]) < 0.05 for (vn, vx, vy, _, _) in self.vias):
            sources = sources + [(1, p1[0], p1[1])]
        for slay, px, py in sources:
            sx = max(0, min(w - 1, int(round(px / g)) - ox1))
            sy = max(0, min(h - 1, int(round(py / g)) - oy1))
            tr_blk[slay][sx * h + sy] = 0
            ss = enc(slay, sx, sy)
            if dist[ss] > 0.0:
                dist[ss] = 0.0
                src_map[ss] = (slay, px, py)
                h_est = max(abs(sx - tx), abs(sy - ty)) + 0.414 * min(abs(sx - tx), abs(sy - ty))
                heapq.heappush(pq, (h_est, 0.0, ss))

        dirs = [(-1,0,1.0), (1,0,1.0), (0,-1,1.0), (0,1,1.0),
                (-1,-1,1.414), (-1,1,1.414), (1,-1,1.414), (1,1,1.414)]
        via_cost = 6.0

        found = False
        while pq:
            f, d, s = heapq.heappop(pq)
            if s in goal_set:
                goal_s = s
                found = True
                break
            if d > dist[s]:
                continue
            iy = s % h
            tmp = s // h
            ix = tmp % w
            lay = tmp // w

            blk = tr_blk[lay]
            for dx, dy, step_c in dirs:
                nx, ny = ix + dx, iy + dy
                if 0 <= nx < w and 0 <= ny < h:
                    idx2 = nx * h + ny
                    if blk[idx2] == 0:
                        if dx != 0 and dy != 0:
                            if blk[(ix + dx) * h + iy] != 0 or blk[ix * h + (iy + dy)] != 0:
                                continue
                        ns = (lay * w + nx) * h + ny
                        nd = d + step_c + (0.04 if lay == 1 else (6.0 if collar[idx2] else 0.0))
                        if nd < dist[ns]:
                            dist[ns] = nd
                            parent[ns] = s
                            h_est = max(abs(nx - tx), abs(ny - ty)) + 0.414 * min(abs(nx - tx), abs(ny - ty))
                            heapq.heappush(pq, (nd + h_est, nd, ns))

            if via_blk[ix * h + iy] == 0:
                olay = 1 - lay
                if tr_blk[olay][ix * h + iy] == 0:
                    ns = (olay * w + ix) * h + iy
                    nd = d + via_cost + (35.0 if collar[ix * h + iy] else 0.0)
                    if nd < dist[ns]:
                        dist[ns] = nd
                        parent[ns] = s
                        h_est = max(abs(ix - tx), abs(iy - ty)) + 0.414 * min(abs(ix - tx), abs(iy - ty))
                        heapq.heappush(pq, (nd + h_est, nd, ns))

        if not found:
            return False, 0.0

        path = []
        cur = goal_s
        while cur != -1:
            iy = cur % h
            tmp = cur // h
            ix = tmp % w
            lay = tmp // w
            path.append((lay, (ix + ox1) * g, (iy + oy1) * g))
            cur = parent[cur]
        path.reverse()

        simplified = [path[0]]
        for pt in path[1:]:
            if len(simplified) >= 2 and simplified[-1][0] == pt[0] and simplified[-2][0] == pt[0]:
                dx1 = simplified[-1][1] - simplified[-2][1]
                dy1 = simplified[-1][2] - simplified[-2][2]
                dx2 = pt[1] - simplified[-1][1]
                dy2 = pt[2] - simplified[-1][2]
                if abs(dx1 * dy2 - dy1 * dx2) < 1e-6:
                    simplified[-1] = pt
                    continue
            simplified.append(pt)

        total_len = 0.0
        start_key = enc(simplified[0][0], int(round(simplified[0][1] / g)) - ox1, int(round(simplified[0][2] / g)) - oy1)
        s_lay, s_px, s_py = src_map.get(start_key, (0, p1[0], p1[1]))
        if math.hypot(s_px - simplified[0][1], s_py - simplified[0][2]) > 1e-3:
            kl0 = pcbnew.F_Cu if s_lay == 0 else pcbnew.B_Cu
            add_seg(self.board, kl0, s_px, s_py, simplified[0][1], simplified[0][2], self.tw, net_obj)
            self.segs.append((net_name, s_lay, s_px, s_py, simplified[0][1], simplified[0][2], self.tw))
            total_len += math.hypot(s_px - simplified[0][1], s_py - simplified[0][2])

        for i in range(len(simplified) - 1):
            l_a, xa, ya = simplified[i]
            l_b, xb, yb = simplified[i + 1]
            if l_a != l_b:
                add_via(self.board, xa, ya, self.vd, self.vdr, net_obj)
                self.vias.append((net_name, xa, ya, self.vd, self.vdr))
            else:
                klay = pcbnew.F_Cu if l_a == 0 else pcbnew.B_Cu
                add_seg(self.board, klay, xa, ya, xb, yb, self.tw, net_obj)
                self.segs.append((net_name, l_a, xa, ya, xb, yb, self.tw))
                total_len += math.hypot(xb - xa, yb - ya)

        if math.hypot(p2[0] - simplified[-1][1], p2[1] - simplified[-1][2]) > 1e-3:
            el = simplified[-1][0]
            kl1 = pcbnew.F_Cu if el == 0 else pcbnew.B_Cu
            add_seg(self.board, kl1, simplified[-1][1], simplified[-1][2], p2[0], p2[1], self.tw, net_obj)
            self.segs.append((net_name, el, simplified[-1][1], simplified[-1][2], p2[0], p2[1], self.tw))
            total_len += math.hypot(p2[0] - simplified[-1][1], p2[1] - simplified[-1][2])

        return True, total_len

    def route_net(self, net_name, net_obj, margin=12.0):
        ov = getattr(self, "fanout_overrides", {})
        pts = []
        for (pn, _, _, _, _, _, _, cx, cy, _, _) in self.pads:
            if pn == net_name:
                mapped = (cx, cy)
                for (on, op), ot in ov.items():
                    if on == net_name and abs(op[0] - cx) < 0.05 and abs(op[1] - cy) < 0.05:
                        mapped = ot
                        break
                pts.append(mapped)
        if len(pts) < 2:
            return True, 0.0
        used = {0}
        edges = []
        while len(used) < len(pts):
            best = None
            for i in used:
                for j in range(len(pts)):
                    if j in used: continue
                    d = math.hypot(pts[i][0] - pts[j][0], pts[i][1] - pts[j][1])
                    if best is None or d < best[0]:
                        best = (d, i, j)
            used.add(best[2])
            edges.append((pts[best[1]], pts[best[2]]))

        tot = 0.0
        connected = [pts[0]]
        net_segs_start = len(self.segs)
        for p1, p2 in edges:
            # Collect all already-routed pads and segment vertices on this net as Steiner-tree sources!
            extra = [(0, c[0], c[1]) for c in connected if c != p1]
            for sn, lay, sx1, sy1, sx2, sy2, _ in self.segs[net_segs_start:]:
                if sn == net_name:
                    extra.append((lay, sx1, sy1))
                    extra.append((lay, sx2, sy2))
            # Keep closest 25 sources to p2 to keep bbox tight and fast
            extra = sorted(extra, key=lambda s: math.hypot(s[1] - p2[0], s[2] - p2[1]))[:100]
            ok, l = self.route_two_points(net_name, net_obj, p1, p2, margin=margin, extra_sources=extra)
            if not ok:
                ok, l = self.route_two_points(net_name, net_obj, p1, p2, margin=margin + 15.0, extra_sources=extra)
            if not ok:
                old_tw, old_clr = self.tw, self.clr
                self.tw, self.clr = 0.14, 0.155
                ok, l = self.route_two_points(net_name, net_obj, p1, p2, margin=32.0, extra_sources=extra)
                self.tw, self.clr = old_tw, old_clr
            if not ok:
                print(f"  [FAIL] Could not route {net_name}: {p1} -> {p2}")
                return False, tot
            connected.append(p2)
            tot += l
        return True, tot


def main():
    print(f"Loading {PCB_PATH} ...")
    board = pcbnew.LoadBoard(PCB_PATH)
    net_map = {n.GetNetname(): n for n in board.GetNetsByName().values()}

    print("1. Applying targeted clearance fixes & silk nudges...")
    apply_targeted_scripted_fixes(board, net_map)

    reroute_nets = [
        # RMII clock & data first (priority order)
        "PHY_50M_CLK",
        "ETH_RMII_CRS_DV",
        "PHY_RXD0",
        "ETH_RMII_RXD0",
        "PHY_RXD1",
        "ETH_RMII_TX_EN",
        "ETH_RMII_TXD0",
        "ETH_RMII_TXD1",
        "PHY_PIN9_21",
        "PHY_LED0",
        "ETH_MDIO",
        "ETH_MDC",
        "VDDMAC_PHY",
        "VBAT_SENSE",
        "VDDA_MCU",
        # Low-speed nets
        "USB_CC1",
        "CAN_STB",
    ]
    n_rm = remove_net_tracks_vias(board, set(reroute_nets) | {"PHY_CRS_DV"})
    print(f"2. Ripped up {n_rm} tracks/vias across {len(reroute_nets)} nets.")

    d23_rm = []
    for tr in board.GetTracks():
        if tr.GetNetname() == "+3V3":
            p = tr.GetPosition()
            if abs(from_nm(p.x) - 28.3) < 1.0 and abs(from_nm(p.y) - 26.88) < 1.0:
                d23_rm.append(tr)
    for tr in d23_rm:
        board.Delete(tr)
    print(f"   Removed {len(d23_rm)} unconnected +3V3 stub items at D23.2.")

    print("3. Routing nets with 0.10mm A* router (clearance=0.165mm, W=0.18mm)...")
    # 4 short parallel 0.15mm escape stubs + B.Cu escape vias for PHY_PIN9_21 & PHY_LED0
    u6_fanout_polys = {
        ("VDDMAC_PHY",  (60.5, 34.3375)): [(60.5, 34.3375), (60.5, 35.60)],
        ("PHY_LED0",    (61.0, 34.3375)): [(61.0, 34.3375), (61.0, 35.10), (61.40, 35.50), (61.40, 36.10)],
        ("ETH_MDIO",    (61.5, 34.3375)): [(61.5, 34.3375), (61.5, 34.90), (62.20, 35.60), (62.80, 35.60)],
        ("PHY_PIN9_21", (56.6625, 30.5)): [(56.6625, 30.5), (55.80, 30.50)],
        ("VDDMAC_PHY",  (56.6625, 31.0)): [(56.6625, 31.0), (55.40, 31.00)],
    }
    u6_fanout = {}
    for (nname, p0), pts in u6_fanout_polys.items():
        add_poly(board, pcbnew.F_Cu, pts, 0.15, net_map[nname])
        u6_fanout[(nname, p0)] = pts[-1]
    add_via(board, 61.40, 36.10, 0.60, 0.30, net_map["PHY_LED0"])
    add_via(board, 55.40, 31.00, 0.60, 0.30, net_map["VDDMAC_PHY"])
    add_via(board, 62.80, 35.60, 0.60, 0.30, net_map["ETH_MDIO"])

    # Scripted clean escape for U6.15 [PHY_CRS_DV] between U6 top pads and PHY_TRD_M (W=0.15mm, >=0.16mm clr)
    add_poly(board, pcbnew.F_Cu,
             [(59.0, 28.6625), (59.0, 28.125), (58.65, 27.89), (58.00, 27.89), (57.45, 27.35), (56.20, 27.35)],
             0.15, net_map["PHY_CRS_DV"])
    router = GridRouter(board, grid=0.10, clearance=0.165, track_w=0.18, via_d=0.60, via_dr=0.30)
    router.fanout_overrides = u6_fanout
    ok_crs, len_crs = router.route_two_points("PHY_CRS_DV", net_map["PHY_CRS_DV"], (56.20, 27.35), (53.594234, 42.552499), margin=12.0)
    print(f"   [{'OK' if ok_crs else 'FAIL':4s}] {'PHY_CRS_DV':18s}: len={len_crs + 3.5:.2f} mm")
    for nname in reroute_nets:
        ok, length = router.route_net(nname, net_map[nname], margin=12.0)
        print(f"   [{'OK' if ok else 'FAIL':4s}] {nname:18s}: len={length:.2f} mm")

    v33_pads = [(cx, cy) for (pn, _, _, _, _, _, _, cx, cy, _, _) in router.pads if pn == "+3V3" and cx >= 39.5]
    d23_2 = (28.562, 26.835)
    target_3v3 = min(v33_pads, key=lambda p: math.hypot(p[0] - d23_2[0], p[1] - d23_2[1]))
    ok, length = router.route_two_points("+3V3", net_map["+3V3"], d23_2, target_3v3, margin=10.0)
    print(f"   [{'OK' if ok else 'FAIL':4s}] D23.2 (+3V3) -> {target_3v3}: len={length:.2f} mm")

    # Prune ETH_MDIO escape via at (62.8, 35.6) if no B.Cu track touches it
    bcu_at_mdio = any(
        t.Type() == pcbnew.PCB_TRACE_T and t.GetNetname() == "ETH_MDIO" and t.GetLayer() == pcbnew.B_Cu and
        (math.hypot(pcbnew.ToMM(t.GetStart().x) - 62.8, pcbnew.ToMM(t.GetStart().y) - 35.6) < 0.05 or
         math.hypot(pcbnew.ToMM(t.GetEnd().x) - 62.8, pcbnew.ToMM(t.GetEnd().y) - 35.6) < 0.05)
        for t in board.GetTracks()
    )
    if not bcu_at_mdio:
        for t in list(board.GetTracks()):
            if t.Type() == pcbnew.PCB_VIA_T and t.GetNetname() == "ETH_MDIO":
                p = t.GetPosition()
                if math.hypot(pcbnew.ToMM(p.x) - 62.8, pcbnew.ToMM(p.y) - 35.6) < 0.05:
                    board.Delete(t)
                    print("   Pruned unused ETH_MDIO escape via at (62.8, 35.6)")

    board.Save(PCB_PATH)
    print("4. Refilling copper zones in clean subprocess...")
    import subprocess, sys
    subprocess.run([sys.executable, "-c",
        f"import os, pcbnew; b=pcbnew.LoadBoard({PCB_PATH!r}); f=pcbnew.ZONE_FILLER(b); f.Fill(b.Zones()); b.Save({PCB_PATH!r}); os._exit(0)"],
        check=True)
    print(f"Saved {PCB_PATH}")

if __name__ == "__main__":
    main()
