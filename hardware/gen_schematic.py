#!/usr/bin/env python3
"""
KiCad 9 Hierarchical Schematic Generator for the motor inverter (11-52 V LV supply) Vehicle-Side Interface Board.
Generates a complete, self-contained, ERC-clean KiCad 9 project with datasheet-verified
symbols, footprints, LCSC part numbers, and readable schematic layouts.
"""
import os, re, uuid, json, math

PROJ_DIR = "/home/box/agent-data/pcb/assistant-1/kdi1-layout"
PROJ_NAME = "kdi1"
KICAD_SYM_DIR = "/usr/share/kicad/symbols"

def uid(seed=None):
    if seed is not None:
        return str(uuid.uuid5(uuid.NAMESPACE_DNS, f"kdi1.{seed}"))
    return str(uuid.uuid4())

def q(s):
    return '"' + str(s).replace('\\', '\\\\').replace('"', '\\"') + '"'

_LIB_CACHE = {}
def load_sys_sym(lib, name):
    key = (lib, name)
    if key in _LIB_CACHE:
        return _LIB_CACHE[key]
    path = os.path.join(KICAD_SYM_DIR, f"{lib}.kicad_sym")
    with open(path, "r", encoding="utf-8") as f:
        txt = f.read()
    token = f'(symbol "{name}"'
    idx = txt.find(token)
    if idx < 0:
        raise KeyError(f"Symbol {lib}:{name} not found in {path}")
    depth = 0
    in_str = False
    esc = False
    for i in range(idx, len(txt)):
        ch = txt[i]
        if esc:
            esc = False
            continue
        if ch == '\\':
            esc = True
            continue
        if ch == '"':
            in_str = not in_str
            continue
        if in_str:
            continue
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
            if depth == 0:
                raw = txt[idx:i+1]
                embedded = raw.replace(f'(symbol "{name}"', f'(symbol "{lib}:{name}"', 1)
                _LIB_CACHE[key] = (raw, embedded)
                return raw, embedded
    raise RuntimeError(f"Unbalanced parens for {lib}:{name}")

def parse_pins(sym_sexp):
    pins = {}
    for m in re.finditer(
        r'\(pin\s+(\w+)\s+\w+\s*\(at\s+([\d.-]+)\s+([\d.-]+)\s+([\d.-]+)\).*?\(name\s+"([^"]*)".*?\(number\s+"([^"]*)"',
        sym_sexp, re.S
    ):
        etype, x, y, ang, name, num = m.groups()
        pins[num] = (float(x), float(y), float(ang), name, etype)
    return pins

def make_box_symbol(name, ref_prefix, left_pins, right_pins, top_pins=None, bot_pins=None,
                    width=25.4, datasheet="", desc="", footprint=""):
    top_pins = top_pins or []
    bot_pins = bot_pins or []
    n_side = max(len(left_pins), len(right_pins), 2)
    pitch = 2.54
    half_h = ((n_side + 1) * pitch) / 2.0
    half_h = math.ceil(half_h / 2.54) * 2.54
    half_w = math.ceil((width / 2.0) / 2.54) * 2.54
    pin_len = 5.08

    lines = []
    lines.append(f'  (symbol "{name}"')
    lines.append('    (pin_names (offset 1.016))')
    lines.append('    (exclude_from_sim no)')
    lines.append('    (in_bom yes)')
    lines.append('    (on_board yes)')
    lines.append(f'    (property "Reference" {q(ref_prefix)} (at {-half_w:.2f} {half_h + 2.54:.2f} 0) (effects (font (size 1.27 1.27)) (justify left)))')
    lines.append(f'    (property "Value" {q(name)} (at {half_w:.2f} {half_h + 2.54:.2f} 0) (effects (font (size 1.27 1.27)) (justify right)))')
    lines.append(f'    (property "Footprint" {q(footprint)} (at 0 {-half_h - 5.08:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))')
    lines.append(f'    (property "Datasheet" {q(datasheet)} (at 0 {-half_h - 7.62:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))')
    lines.append(f'    (property "Description" {q(desc)} (at 0 {-half_h - 10.16:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))')

    lines.append(f'    (symbol "{name}_0_1"')
    lines.append(f'      (rectangle (start {-half_w:.2f} {half_h:.2f}) (end {half_w:.2f} {-half_h:.2f})')
    lines.append('        (stroke (width 0.254) (type default))')
    lines.append('        (fill (type background))')
    lines.append('      )')
    lines.append('    )')

    lines.append(f'    (symbol "{name}_1_1"')
    y_start = round(((len(left_pins) - 1) * pitch / 2.0) / 2.54) * 2.54
    for i, (num, pname, etype) in enumerate(left_pins):
        py = y_start - i * pitch
        px = -half_w - pin_len
        lines.append(f'      (pin {etype} line (at {px:.2f} {py:.2f} 0) (length {pin_len:.2f})')
        lines.append(f'        (name {q(pname)} (effects (font (size 1.27 1.27))))')
        lines.append(f'        (number {q(num)} (effects (font (size 1.27 1.27))))')
        lines.append('      )')
    y_start = round(((len(right_pins) - 1) * pitch / 2.0) / 2.54) * 2.54
    for i, (num, pname, etype) in enumerate(right_pins):
        py = y_start - i * pitch
        px = half_w + pin_len
        lines.append(f'      (pin {etype} line (at {px:.2f} {py:.2f} 180) (length {pin_len:.2f})')
        lines.append(f'        (name {q(pname)} (effects (font (size 1.27 1.27))))')
        lines.append(f'        (number {q(num)} (effects (font (size 1.27 1.27))))')
        lines.append('      )')
    x_start = round((-(len(top_pins) - 1) * pitch / 2.0) / 2.54) * 2.54
    for i, (num, pname, etype) in enumerate(top_pins):
        px = x_start + i * pitch
        py = half_h + pin_len
        lines.append(f'      (pin {etype} line (at {px:.2f} {py:.2f} 270) (length {pin_len:.2f})')
        lines.append(f'        (name {q(pname)} (effects (font (size 1.27 1.27))))')
        lines.append(f'        (number {q(num)} (effects (font (size 1.27 1.27))))')
        lines.append('      )')
    x_start = round((-(len(bot_pins) - 1) * pitch / 2.0) / 2.54) * 2.54
    for i, (num, pname, etype) in enumerate(bot_pins):
        px = x_start + i * pitch
        py = -half_h - pin_len
        lines.append(f'      (pin {etype} line (at {px:.2f} {py:.2f} 90) (length {pin_len:.2f})')
        lines.append(f'        (name {q(pname)} (effects (font (size 1.27 1.27))))')
        lines.append(f'        (number {q(num)} (effects (font (size 1.27 1.27))))')
        lines.append('      )')
    lines.append('    )')
    lines.append('  )')
    return "\n".join(lines)

LOCAL_SYMS = {}

LOCAL_SYMS["LM74700QDBVRQ1"] = make_box_symbol(
    "LM74700QDBVRQ1", "U",
    left_pins=[("6", "ANODE", "power_in"), ("3", "EN", "input"), ("2", "GND", "power_in")],
    right_pins=[("4", "CATHODE", "passive"), ("5", "GATE", "output"), ("1", "VCAP", "passive")],
    width=20.32,
    datasheet="https://www.ti.com/lit/ds/symlink/lm74700-q1.pdf",
    desc="Automotive 3.2-65V Ideal Diode Controller, SOT-23-6",
    footprint="Package_TO_SOT_SMD:SOT-23-6"
)

LOCAL_SYMS["TPS562201DDCR"] = make_box_symbol(
    "TPS562201DDCR", "U",
    left_pins=[("3", "VIN", "power_in"), ("5", "EN", "input"), ("1", "GND", "power_in")],
    right_pins=[("6", "VBST", "passive"), ("2", "SW", "power_out"), ("4", "VFB", "input")],
    width=20.32,
    datasheet="https://www.ti.com/lit/ds/symlink/tps562201.pdf",
    desc="4.5-17V Input, 2A Synchronous Step-Down Converter, TSOT-23-6",
    footprint="Package_TO_SOT_SMD:SOT-23-6"
)

LOCAL_SYMS["TCAN1044VDRQ1"] = make_box_symbol(
    "TCAN1044VDRQ1", "U",
    left_pins=[("1", "TXD", "input"), ("4", "RXD", "output"), ("8", "STB", "input"), ("2", "GND", "power_in")],
    right_pins=[("3", "VCC", "power_in"), ("5", "VIO", "power_in"), ("7", "CANH", "bidirectional"), ("6", "CANL", "bidirectional")],
    width=20.32,
    datasheet="https://www.ti.com/lit/ds/symlink/tcan1044-q1.pdf",
    desc="Automotive 8 Mbps CAN FD Transceiver with 3.3V VIO, SOIC-8",
    footprint="Package_SO:SOIC-8_3.9x4.9mm_P1.27mm"
)

LOCAL_SYMS["DP83TC812RRHARQ1"] = make_box_symbol(
    "DP83TC812RRHARQ1", "U",
    left_pins=[
        ("1", "MDC", "input"),
        ("36", "MDIO", "bidirectional"),
        ("2", "INT_N", "open_collector"),
        ("3", "RESET_N", "input"),
        ("29", "TX_EN", "input"),
        ("33", "TX_D0", "input"),
        ("32", "TX_D1", "input"),
        ("31", "TX_D2", "input"),
        ("30", "TX_D3", "input"),
        ("28", "TX_CLK", "bidirectional"),
        ("15", "RX_DV/CRS_DV", "output"),
        ("26", "RX_D0", "output"),
        ("25", "RX_D1", "output"),
        ("24", "RX_D2", "output"),
        ("23", "RX_D3/RMII_CLK", "output"),
        ("27", "RX_CLK", "output"),
        ("14", "RX_ER", "output"),
    ],
    right_pins=[
        ("12", "TRD_P", "bidirectional"),
        ("13", "TRD_M", "bidirectional"),
        ("5", "XI", "input"),
        ("4", "XO", "output"),
        ("16", "CLKOUT/GPIO2", "bidirectional"),
        ("35", "LED_0/GPIO0", "bidirectional"),
        ("6", "LED_1/GPIO1", "bidirectional"),
        ("8", "WAKE", "input"),
        ("10", "INH", "output"),
        ("9", "PIN_9", "passive"),
        ("21", "PIN_21", "passive"),
        ("19", "DNC_19", "no_connect"),
        ("20", "DNC_20", "no_connect"),
    ],
    top_pins=[
        ("11", "VDDA", "power_in"),
        ("34", "VDDIO", "power_in"),
        ("22", "VDDMAC", "power_in"),
        ("7", "VSLEEP", "power_in"),
    ],
    bot_pins=[
        ("17", "GND_ESC1", "power_in"),
        ("18", "GND_ESC2", "power_in"),
        ("37", "DAP_GND", "power_in"),
    ],
    width=35.56,
    datasheet="https://www.ti.com/lit/ds/symlink/dp83tc812r-q1.pdf",
    desc="Automotive 100BASE-T1 Ethernet PHY, RMII/RGMII, VQFN-36",
    footprint="Package_DFN_QFN:QFN-36-1EP_6x6mm_P0.5mm_EP4.1x4.1mm_ThermalVias"
)

LOCAL_SYMS["CMC_2Line"] = make_box_symbol(
    "CMC_2Line", "L",
    left_pins=[("1", "L1_IN", "passive"), ("4", "L2_IN", "passive")],
    right_pins=[("2", "L1_OUT", "passive"), ("3", "L2_OUT", "passive")],
    width=15.24,
    desc="2-Line Automotive Common Mode Choke",
    footprint="Inductor_SMD:L_CommonMode_Wuerth_WE-SL2"
)

LOCAL_SYMS["ESD_Dual_SOT23"] = make_box_symbol(
    "ESD_Dual_SOT23", "D",
    left_pins=[("1", "IO1", "passive"), ("2", "IO2", "passive")],
    right_pins=[("3", "GND", "passive")],
    width=12.7,
    desc="Dual Bidirectional Automotive ESD Protection Diode, SOT-23",
    footprint="Package_TO_SOT_SMD:SOT-23"
)


LOCAL_SYMS["Q_NMOS_GSD"] = make_box_symbol(
    "Q_NMOS_GSD", "Q",
    left_pins=[("2", "S", "passive"), ("1", "G", "input")],
    right_pins=[("3", "D", "passive")],
    width=12.7,
    desc="N-Channel MOSFET, SOT-23 (1=G, 2=S, 3=D per 2N7002 datasheet)",
    footprint="Package_TO_SOT_SMD:SOT-23"
)

LOCAL_SYMS["Q_NMOS_TDSON8"] = make_box_symbol(
    "Q_NMOS_TDSON8", "Q",
    left_pins=[("1", "S1", "passive"), ("2", "S2", "passive"), ("3", "S3", "passive"), ("4", "G", "input")],
    right_pins=[("5", "D", "passive")],
    width=15.24,
    desc="150V 9.3mR N-Channel MOSFET, Infineon PG-TDSON-8 (1-3=S, 4=G, 5=D tab)",
    footprint="Package_TO_SOT_SMD:TDSON-8-1"
)

LOCAL_SYMS["Q_PMOS_GDS"] = make_box_symbol(
    "Q_PMOS_GDS", "Q",
    left_pins=[("3", "S", "passive"), ("1", "G", "input")],
    right_pins=[("2", "D", "passive")],
    width=12.7,
    desc="100V 18A P-Channel MOSFET, TO-252-2 (1=G, 2=D/Tab, 3=S per NCE01P18K datasheet)",
    footprint="Package_TO_SOT_SMD:TO-252-2"
)

LOCAL_SYMS["TL431_DBZ"] = make_box_symbol(
    "TL431_DBZ", "U",
    left_pins=[("2", "REF", "input"), ("3", "A", "passive")],
    right_pins=[("1", "K", "passive")],
    width=12.7,
    datasheet="https://www.ti.com/lit/ds/symlink/tl431-q1.pdf",
    desc="AEC-Q100 Programmable Shunt Reference, SOT-23-3 DBZ (1=K, 2=REF, 3=A per TI SGLS302G)",
    footprint="Package_TO_SOT_SMD:SOT-23"
)

LOCAL_SYMS["Q_PNP_BEC"] = make_box_symbol(
    "Q_PNP_BEC", "Q",
    left_pins=[("1", "B", "input"), ("2", "E", "passive")],
    right_pins=[("3", "C", "passive")],
    width=12.7,
    desc="40V 200mA PNP Small-Signal Transistor, SOT-23 (1=B, 2=E, 3=C per MMBT3906)",
    footprint="Package_TO_SOT_SMD:SOT-23"
)

LOCAL_SYMS["BAT54S_Clamp"] = make_box_symbol(
    "BAT54S_Clamp", "D",
    left_pins=[("3", "MID", "passive")],
    right_pins=[("2", "K_TOP", "passive"), ("1", "A_BOT", "passive")],
    width=12.7,
    desc="Dual Series Schottky Clamp Diode, SOT-23 (1=A_GND, 2=K_3V3, 3=MID)",
    footprint="Package_TO_SOT_SMD:SOT-23"
)

LOCAL_SYMS["D_Zener_2P"] = make_box_symbol(
    "D_Zener_2P", "D",
    left_pins=[("1", "K", "passive")],
    right_pins=[("2", "A", "passive")],
    width=10.16,
    desc="12V 500mW Zener Gate Clamp Diode, SOD-123",
    footprint="Diode_SMD:D_SOD-123"
)

LOCAL_SYMS["USBLC6-2SC6"] = make_box_symbol(
    "USBLC6-2SC6", "U",
    left_pins=[("1", "IO1_IN", "passive"), ("3", "IO2_IN", "passive"), ("2", "GND", "power_in")],
    right_pins=[("6", "IO1_OUT", "passive"), ("4", "IO2_OUT", "passive"), ("5", "VBUS", "power_in")],
    width=17.78,
    datasheet="https://www.st.com/resource/en/datasheet/usblc6-2.pdf",
    desc="Very Low Capacitance USB 2.0 ESD Protection, SOT-23-6",
    footprint="Package_TO_SOT_SMD:SOT-23-6"
)

def write_local_sym_lib():
    path = os.path.join(PROJ_DIR, "kdi1_local.kicad_sym")
    out = ['(kicad_symbol_lib (version 20241209) (generator "kdi1_gen") (generator_version "1.0")']
    for name, sexp in LOCAL_SYMS.items():
        out.append(sexp)
    out.append(")")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")

    sym_table = '(sym_lib_table\n  (version 7)\n  (lib (name "kdi1_local")(type "KiCad")(uri "${KIPRJMOD}/kdi1_local.kicad_sym")(options "")(descr "the motor inverter (11-52 V LV supply) local verified IC symbols"))\n)\n'
    with open(os.path.join(PROJ_DIR, "sym-lib-table"), "w", encoding="utf-8") as f:
        f.write(sym_table)

    fp_dir = os.path.join(PROJ_DIR, "kdi1_local.pretty")
    os.makedirs(fp_dir, exist_ok=True)
    act45b_fp = '''(footprint "L_CommonMode_TDK_ACT45B_4532"
  (version 20241229)
  (generator "kdi1_gen")
  (layer "F.Cu")
  (descr "TDK ACT45B-510-2P-TL003 4.5x3.2mm 4-pad CAN CMC (datasheet p.3: outer 5.9mm, inner 3.0mm, pitch 1.8mm; non-polarized; pads 1-4 clockwise TL/TR/BR/BL vs TDK CCW numbering, windings run TL-TR and BL-BR)")
  (attr smd)
  (fp_rect (start -2.25 -1.6) (end 2.25 1.6) (stroke (width 0.12) (type solid)) (layer "F.Fab"))
  (fp_rect (start -3.2 -1.9) (end 3.2 1.9) (stroke (width 0.05) (type solid)) (layer "F.CrtYd"))
  (pad "1" smd roundrect (at -2.225 -0.9) (size 1.45 0.9) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
  (pad "2" smd roundrect (at 2.225 -0.9) (size 1.45 0.9) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
  (pad "3" smd roundrect (at 2.225 0.9) (size 1.45 0.9) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
  (pad "4" smd roundrect (at -2.225 0.9) (size 1.45 0.9) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
)
'''
    dlw32_fp = '''(footprint "L_CommonMode_Murata_DLW32MH_3225"
  (version 20241229)
  (generator "kdi1_gen")
  (layer "F.Cu")
  (descr "Murata DLW32MH201XK2L 3.2x2.5mm 4-pad 100BASE-T1 CMC (datasheet p.3: 1-2 & 4-3 windings)")
  (attr smd)
  (fp_rect (start -1.6 -1.25) (end 1.6 1.25) (stroke (width 0.12) (type solid)) (layer "F.Fab"))
  (fp_rect (start -2.1 -1.55) (end 2.1 1.55) (stroke (width 0.05) (type solid)) (layer "F.CrtYd"))
  (pad "1" smd roundrect (at -1.35 -0.75) (size 1.0 0.8) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
  (pad "2" smd roundrect (at 1.35 -0.75) (size 1.0 0.8) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
  (pad "3" smd roundrect (at 1.35 0.75) (size 1.0 0.8) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
  (pad "4" smd roundrect (at -1.35 0.75) (size 1.0 0.8) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))
)
'''
    with open(os.path.join(fp_dir, "L_CommonMode_TDK_ACT45B_4532.kicad_mod"), "w", encoding="utf-8") as f:
        f.write(act45b_fp)
    with open(os.path.join(fp_dir, "L_CommonMode_Murata_DLW32MH_3225.kicad_mod"), "w", encoding="utf-8") as f:
        f.write(dlw32_fp)
    fp_table = '(fp_lib_table\n  (version 7)\n  (lib (name "kdi1_local")(type "KiCad")(uri "${KIPRJMOD}/kdi1_local.pretty")(options "")(descr "Local datasheet-verified CMC footprints"))\n)\n'
    with open(os.path.join(PROJ_DIR, "fp-lib-table"), "w", encoding="utf-8") as f:
        f.write(fp_table)

def get_sym_embedded_and_pins(lib_id):
    lib, name = lib_id.split(":", 1)
    if lib == "kdi1_local":
        raw = LOCAL_SYMS[name]
        emb = raw.replace(f'(symbol "{name}"', f'(symbol "{lib_id}"', 1)
        return emb, parse_pins(raw)
    else:
        raw, emb = load_sys_sym(lib, name)
        return emb, parse_pins(raw)

class SheetBuilder:
    def __init__(self, filename, sheet_uuid, title, page_num, root_uuid, paper="A3"):
        self.filename = filename
        self.sheet_uuid = sheet_uuid
        self.root_uuid = root_uuid
        self.title = title
        self.page_num = page_num
        self.paper = paper
        self.lib_syms = {}
        self.pin_maps = {}
        self.items = []
        self.pwr_idx = 1

    def _ensure_lib(self, lib_id):
        if lib_id not in self.lib_syms:
            emb, pins = get_sym_embedded_and_pins(lib_id)
            self.lib_syms[lib_id] = emb
            self.pin_maps[lib_id] = pins

    def pin_pos(self, lib_id, sx, sy, rot, pin_num, mirror=None):
        self._ensure_lib(lib_id)
        px, py, _, _, _ = self.pin_maps[lib_id][str(pin_num)]
        if mirror == "x":
            py = -py
        elif mirror == "y":
            px = -px
        rad = math.radians(rot)
        c, s = round(math.cos(rad)), round(math.sin(rad))
        rx = px * c - py * s
        ry = px * s + py * c
        return round(sx + rx, 2), round(sy - ry, 2)

    def add_sym(self, lib_id, ref, val, x, y, rot=0, footprint="", mpn="", lcsc="",
                jlc_class="", alt="", datasheet="", mirror=None, dnp=False, hide_val=False):
        self._ensure_lib(lib_id)
        su = uid(f"{self.filename}.{ref}.{x}.{y}")
        path_str = f"/{self.root_uuid}" if self.sheet_uuid == self.root_uuid else f"/{self.root_uuid}/{self.sheet_uuid}"
        m_str = f" (mirror {mirror})" if mirror else ""
        dnp_str = "yes" if dnp else "no"
        in_bom = "no" if (lib_id.startswith("power:") or dnp) else "yes"
        on_board = "no" if lib_id.startswith("power:") else "yes"

        ref_hide = " (hide yes)" if lib_id.startswith("power:") else ""
        val_hide = " (hide yes)" if hide_val else ""

        props = [
            f'    (property "Reference" {q(ref)} (at {x:.2f} {y - 3.81:.2f} 0) (effects (font (size 1.27 1.27)){ref_hide}))',
            f'    (property "Value" {q(val)} (at {x:.2f} {y + 3.81:.2f} 0) (effects (font (size 1.27 1.27)){val_hide}))',
            f'    (property "Footprint" {q(footprint)} (at {x:.2f} {y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))',
            f'    (property "Datasheet" {q(datasheet)} (at {x:.2f} {y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))',
        ]
        if mpn:
            props.append(f'    (property "MPN" {q(mpn)} (at {x:.2f} {y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))')
        if lcsc:
            props.append(f'    (property "LCSC" {q(lcsc)} (at {x:.2f} {y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))')
        if jlc_class:
            props.append(f'    (property "JLCPCB_Class" {q(jlc_class)} (at {x:.2f} {y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))')
        if alt:
            props.append(f'    (property "Alternate" {q(alt)} (at {x:.2f} {y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))')

        pin_uuids = "\n".join(
            f'    (pin {q(pnum)} (uuid {q(uid(f"{su}.pin.{pnum}"))}))'
            for pnum in self.pin_maps[lib_id].keys()
        )

        sexp = f'''  (symbol (lib_id {q(lib_id)}) (at {x:.2f} {y:.2f} {rot}){m_str} (unit 1)
    (exclude_from_sim no) (in_bom {in_bom}) (on_board {on_board}) (dnp {dnp_str}) (fields_autoplaced yes)
    (uuid {q(su)})
{chr(10).join(props)}
{pin_uuids}
    (instances
      (project {q(PROJ_NAME)}
        (path {q(path_str)} (reference {q(ref)}) (unit 1))
      )
    )
  )'''
        self.items.append(sexp)
        return (lib_id, x, y, rot, mirror)

    def add_pwr(self, net, x, y, rot=0):
        ref = f"#PWR{self.page_num:02d}{self.pwr_idx:02d}"
        if net == "PWR_FLAG":
            ref = f"#FLG{self.page_num:02d}{self.pwr_idx:02d}"
        self.pwr_idx += 1
        lib_id = f"power:{net}"
        return self.add_sym(lib_id, ref, net, x, y, rot=rot, hide_val=(net == "PWR_FLAG"))

    def wire(self, x1, y1, x2, y2):
        if round(x1, 2) == round(x2, 2) and round(y1, 2) == round(y2, 2):
            return
        u = uid(f"{self.filename}.w.{x1}.{y1}.{x2}.{y2}.{len(self.items)}")
        self.items.append(f'  (wire (pts (xy {x1:.2f} {y1:.2f}) (xy {x2:.2f} {y2:.2f})) (stroke (width 0) (type default)) (uuid {q(u)}))')

    def glabel(self, text, x, y, shape="bidirectional", rot=0):
        u = uid(f"{self.filename}.gl.{text}.{x}.{y}.{len(self.items)}")
        just = "right" if rot == 180 else "left"
        self.items.append(f'  (global_label {q(text)} (shape {shape}) (at {x:.2f} {y:.2f} {rot}) (fields_autoplaced yes) (effects (font (size 1.27 1.27)) (justify {just})) (uuid {q(u)}))')

    def nc(self, x, y):
        u = uid(f"{self.filename}.nc.{x}.{y}.{len(self.items)}")
        self.items.append(f'  (no_connect (at {x:.2f} {y:.2f}) (uuid {q(u)}))')

    def text(self, s, x, y, size=2.032):
        u = uid(f"{self.filename}.t.{x}.{y}.{len(self.items)}")
        self.items.append(f'  (text {q(s)} (exclude_from_sim no) (at {x:.2f} {y:.2f} 0) (effects (font (size {size:.3f} {size:.3f}) (bold yes)) (justify left)) (uuid {q(u)}))')

    def connect_pin_glabel(self, sym_handle, pin_num, net_name, side="left", length=7.62, shape="bidirectional"):
        lib_id, sx, sy, rot, mirror = sym_handle
        px, py = self.pin_pos(lib_id, sx, sy, rot, pin_num, mirror)
        if side == "left":
            self.wire(px, py, px - length, py)
            self.glabel(net_name, px - length, py, shape=shape, rot=180)
        elif side == "right":
            self.wire(px, py, px + length, py)
            self.glabel(net_name, px + length, py, shape=shape, rot=0)
        elif side == "up":
            self.wire(px, py, px, py - length)
            self.glabel(net_name, px, py - length, shape=shape, rot=90)
        elif side == "down":
            self.wire(px, py, px, py + length)
            self.glabel(net_name, px, py + length, shape=shape, rot=270)
        return px, py

    def connect_pin_pwr(self, sym_handle, pin_num, pwr_net, side="down", length=5.08):
        lib_id, sx, sy, rot, mirror = sym_handle
        px, py = self.pin_pos(lib_id, sx, sy, rot, pin_num, mirror)
        if side == "down":
            self.wire(px, py, px, py + length)
            self.add_pwr(pwr_net, px, py + length, rot=0)
        elif side == "up":
            self.wire(px, py, px, py - length)
            self.add_pwr(pwr_net, px, py - length, rot=0)
        elif side == "left":
            self.wire(px, py, px - length, py)
            self.add_pwr(pwr_net, px - length, py, rot=0)
        elif side == "right":
            self.wire(px, py, px + length, py)
            self.add_pwr(pwr_net, px + length, py, rot=0)
        return px, py

    def connect_pin_nc(self, sym_handle, pin_num):
        lib_id, sx, sy, rot, mirror = sym_handle
        px, py = self.pin_pos(lib_id, sx, sy, rot, pin_num, mirror)
        self.nc(px, py)

    def add_decoupling_cap(self, ref, val, net, x, y, footprint="Capacitor_SMD:C_0603_1608Metric",
                           mpn="CC0603KRX7R9BB104", lcsc="C14663", jlc_class="Basic", alt="", pwr_sym=True):
        c = self.add_sym("Device:C", ref, val, x, y, rot=0, footprint=footprint, mpn=mpn, lcsc=lcsc, jlc_class=jlc_class, alt=alt)
        p1x, p1y = self.pin_pos("Device:C", x, y, 0, "1")
        p2x, p2y = self.pin_pos("Device:C", x, y, 0, "2")
        self.wire(p1x, p1y, p1x, p1y - 2.54)
        if pwr_sym and net in ("+3V3", "+5V"):
            self.add_pwr(net, p1x, p1y - 2.54)
        else:
            self.glabel(net, p1x, p1y - 2.54, shape="passive", rot=90)
        self.wire(p2x, p2y, p2x, p2y + 2.54)
        self.add_pwr("GND", p2x, p2y + 2.54)
        return c

    def add_res_to_net(self, ref, val, net1, net2, x, y, rot=0, footprint="Resistor_SMD:R_0603_1608Metric",
                       mpn="0603WAF1002T5E", lcsc="C25804", jlc_class="Basic", alt="", dnp=False):
        r = self.add_sym("Device:R", ref, val, x, y, rot=rot, footprint=footprint, mpn=mpn, lcsc=lcsc, jlc_class=jlc_class, alt=alt, dnp=dnp)
        p1x, p1y = self.pin_pos("Device:R", x, y, rot, "1")
        p2x, p2y = self.pin_pos("Device:R", x, y, rot, "2")
        if rot == 0:
            self.wire(p1x, p1y, p1x, p1y - 2.54)
            if net1 in ("+3V3", "+5V", "GND"):
                self.add_pwr(net1, p1x, p1y - 2.54)
            else:
                self.wire(p1x, p1y - 2.54, p1x + 5.08, p1y - 2.54)
                self.glabel(net1, p1x + 5.08, p1y - 2.54, rot=0)
            self.wire(p2x, p2y, p2x, p2y + 2.54)
            if net2 in ("+3V3", "+5V", "GND"):
                self.add_pwr(net2, p2x, p2y + 2.54)
            else:
                self.wire(p2x, p2y + 2.54, p2x + 5.08, p2y + 2.54)
                self.glabel(net2, p2x + 5.08, p2y + 2.54, rot=0)
        else:
            self.wire(p1x, p1y, p1x - 5.08, p1y)
            if net1 in ("+3V3", "+5V", "GND"):
                self.add_pwr(net1, p1x - 5.08, p1y)
            else:
                self.glabel(net1, p1x - 5.08, p1y, rot=180)
            self.wire(p2x, p2y, p2x + 5.08, p2y)
            if net2 in ("+3V3", "+5V", "GND"):
                self.add_pwr(net2, p2x + 5.08, p2y)
            else:
                self.glabel(net2, p2x + 5.08, p2y, rot=0)
        return r

    def write(self):
        out = [
            f'(kicad_sch (version 20250114) (generator "eeschema") (generator_version "9.0")',
            f'  (uuid {q(self.sheet_uuid)})',
            f'  (paper {q(self.paper)})',
            '  (title_block',
            f'    (title {q(self.title)})',
            '    (date "2026-12-28")',
            '    (rev "2.1")',
            '    (company "Osama Khalid - the motor inverter (11-52 V LV supply) Vehicle Interface")',
            '    (comment 1 "Target: the motor inverter (11-52 V LV supply) 1000V/500kW Inverter LV Interface")',
            '    (comment 2 "12V/24V Wide-Input | CAN FD + 100BASE-T1 | STM32H723VGT6")',
            '  )',
            '  (lib_symbols',
        ]
        for sexp in self.lib_syms.values():
            out.append(sexp)
        out.append('  )')
        out.extend(self.items)
        out.append(f'  (sheet_instances (path "/" (page "1")))')
        out.append(')')
        path = os.path.join(PROJ_DIR, self.filename)
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(out) + "\n")
        print(f"Wrote {self.filename} ({len(self.items)} items, {len(self.lib_syms)} lib symbols)")

ROOT_UUID = uid("root")
SHEETS = [
    ("01_power_input.kicad_sch",   uid("sh1"), "1. Power Input & Automotive Protection", 2),
    ("02_regulators.kicad_sch",    uid("sh2"), "2. DC-DC Regulators (+5V & +3V3)",       3),
    ("03_mcu.kicad_sch",           uid("sh3"), "3. MCU - STM32H723VGT6 (LQFP-100)",      4),
    ("04_can_fd.kicad_sch",        uid("sh4"), "4. CAN FD Interface (TCAN1044V-Q1)",     5),
    ("05_eth_100baset1.kicad_sch", uid("sh5"), "5. 100BASE-T1 PHY (DP83TC812R-Q1)",      6),
    ("06_inverter_lv_io.kicad_sch",  uid("sh6"), "6. the motor inverter (11-52 V LV supply) LV Connector & I/O",          7),
    ("07_motor_sensor.kicad_sch",  uid("sh7"), "7. Motor-Sensor Pass-Through",           8),
    ("08_debug_service.kicad_sch", uid("sh8"), "8. Debug, USB-C, UART & Status LEDs",    9),
]

def build_sheet1():
    s = SheetBuilder(*SHEETS[0], ROOT_UUID)
    s.text("SHEET 1: 12V / 24V AUTOMOTIVE POWER INPUT, REVERSE POLARITY & SURGE PROTECTION", 25.4, 20.32, 2.54)
    s.text("Accepts 9V-36V DC (12V & 24V vehicle systems). Supplies protected VBAT_PROT to board & +LV_IN_INV (11-52V, 0.5-1.5A) to the motor inverter (11-52 V LV supply).", 25.4, 27.94, 1.524)

    j1 = s.add_sym("Connector_Generic:Conn_01x02", "J1", "VBAT_IN_12V_24V", 50.8, 76.2, rot=180,
                   footprint="TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal",
                   mpn="WJ500V-5.08-2P", lcsc="C8465", jlc_class="Extended", alt="XY2500V-D-5.08-2P (C505788)")
    s.connect_pin_glabel(j1, "1", "VBAT_RAW", side="right", length=7.62)
    s.connect_pin_pwr(j1, "2", "GND", side="right", length=7.62)

    s.add_pwr("GND", 63.5, 91.44)
    s.add_pwr("PWR_FLAG", 63.5, 91.44)

    f1 = s.add_sym("Device:Fuse", "F1", "5A 63V", 91.44, 76.2, rot=90,
                   footprint="Fuse:Fuse_1206_3216Metric",
                   mpn="12H1500C", lcsc="C2980745", jlc_class="Extended", alt="0466005.NR")
    s.connect_pin_glabel(f1, "1", "VBAT_RAW", side="left", length=7.62)
    s.connect_pin_glabel(f1, "2", "VBAT_FUSED", side="right", length=7.62)

    d1 = s.add_sym("Device:D_TVS", "D1", "5.0SMDJ36CA", 121.92, 91.44, rot=270,
                   footprint="Diode_SMD:D_SMC",
                   mpn="5.0SMDJ36CA", lcsc="C152050", jlc_class="Extended", alt="SMDJ36CA/TR13 (C310126)")
    s.connect_pin_glabel(d1, "1", "VBAT_FUSED", side="up", length=5.08)
    s.connect_pin_pwr(d1, "2", "GND", side="down", length=5.08)

    u1 = s.add_sym("kdi1_local:LM74700QDBVRQ1", "U1", "LM74700QDBVRQ1", 177.8, 106.68,
                   footprint="Package_TO_SOT_SMD:SOT-23-6",
                   mpn="LM74700QDBVRQ1", lcsc="C2941042", jlc_class="Extended", alt="LM74700DBVR",
                   datasheet="https://www.ti.com/lit/ds/symlink/lm74700-q1.pdf")
    s.connect_pin_glabel(u1, "6", "VBAT_FUSED", side="left", length=7.62)
    s.connect_pin_glabel(u1, "3", "VBAT_FUSED", side="left", length=7.62)
    s.connect_pin_pwr(u1, "2", "GND", side="left", length=7.62)
    s.connect_pin_glabel(u1, "4", "VBAT_PROT", side="right", length=7.62)
    s.connect_pin_glabel(u1, "5", "IDEAL_GATE", side="right", length=7.62)
    s.connect_pin_glabel(u1, "1", "IDEAL_VCAP", side="right", length=7.62)

    s.glabel("VBAT_FUSED", 142.24, 68.58, shape="passive", rot=180)
    s.add_pwr("PWR_FLAG", 142.24, 68.58)

    c1 = s.add_sym("Device:C", "C1", "100nF 100V", 218.44, 119.38, rot=0,
                   footprint="Capacitor_SMD:C_0603_1608Metric",
                   mpn="CL10B104KC8NNNC", lcsc="C15725", jlc_class="Extended", alt="CC0603KRX7R0BB104")
    s.connect_pin_glabel(c1, "1", "IDEAL_VCAP", side="up", length=5.08)
    s.connect_pin_glabel(c1, "2", "VBAT_FUSED", side="down", length=5.08)

    q1 = s.add_sym("kdi1_local:Q_NMOS_TDSON8", "Q1", "BSC093N15NS5", 177.8, 76.2, rot=0,
                   footprint="Package_TO_SOT_SMD:TDSON-8-1",
                   mpn="BSC093N15NS5", lcsc="C454270", jlc_class="Extended", alt="BSC190N15NS3G (C114175)")
    s.connect_pin_glabel(q1, "1", "VBAT_FUSED", side="left", length=7.62)
    s.connect_pin_glabel(q1, "2", "VBAT_FUSED", side="left", length=7.62)
    s.connect_pin_glabel(q1, "3", "VBAT_FUSED", side="left", length=7.62)
    s.connect_pin_glabel(q1, "4", "IDEAL_GATE", side="left", length=7.62)
    s.connect_pin_glabel(q1, "5", "VBAT_PROT", side="right", length=7.62)

    s.add_decoupling_cap("C2", "2.2uF 100V", "VBAT_PROT", 243.84, 76.2,
                         footprint="Capacitor_SMD:C_1206_3216Metric", mpn="CC1206KKX7R0BB225", lcsc="C577211", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C3", "100nF 100V", "VBAT_PROT", 264.16, 76.2,
                         footprint="Capacitor_SMD:C_0603_1608Metric", mpn="CL10B104KC8NNNC", lcsc="C15725", jlc_class="Extended", pwr_sym=False)

    # MCU-Switchable High-Side 100V P-MOSFET for +LV_IN_INV (LV_EN, Default OFF + 47.0V HW Overvoltage Cutoff!)
    s.text("SWITCHABLE INVERTER LV FEED (LV_EN, Default OFF, 47.0V HW OV CUTOFF < 52V MAX) + VBAT_SENSE", 243.84, 106.68, 1.524)
    q2 = s.add_sym("kdi1_local:Q_PMOS_GDS", "Q2", "NCE01P18K", 304.8, 76.2, rot=0,
                   footprint="Package_TO_SOT_SMD:TO-252-2",
                   mpn="NCE01P18K", lcsc="C115990", jlc_class="Extended", alt="IRFR9120N (C5342378)")
    s.connect_pin_glabel(q2, "3", "VBAT_PROT", side="left", length=7.62)
    s.connect_pin_glabel(q2, "1", "LV_SW_GATE", side="left", length=7.62)
    s.connect_pin_glabel(q2, "2", "LV_SW_OUT", side="right", length=7.62)

    # Gate pull-up (10k) + 12V Zener clamp (BZT52C12) so |Vgs| <= 12V across 9-60V
    s.add_res_to_net("R47", "10k", "VBAT_PROT", "LV_SW_GATE", 264.16, 127.0, rot=0)
    d15 = s.add_sym("kdi1_local:D_Zener_2P", "D15", "BZT52C12", 294.64, 127.0, rot=0,
                    footprint="Diode_SMD:D_SOD-123", mpn="BZT52C12", lcsc="C2932744", jlc_class="Extended")
    s.connect_pin_glabel(d15, "1", "VBAT_PROT", side="left", length=5.08)
    s.connect_pin_glabel(d15, "2", "LV_SW_GATE", side="right", length=5.08)

    # Low-side N-MOSFET gate driver Q3 (2N7002 SOT-23 1=G,2=S,3=D) + 10k 1206 250mW R48 + R51 isolation + R49 100k PD
    s.add_res_to_net("R48", "10k 1206", "LV_SW_GATE", "LV_DRV_D", 327.66, 127.0, rot=0,
                     footprint="Resistor_SMD:R_1206_3216Metric", mpn="1206W4F1002T5E", lcsc="C17902", jlc_class="Basic")
    q3 = s.add_sym("kdi1_local:Q_NMOS_GSD", "Q3", "2N7002", 360.68, 127.0, rot=0,
                   footprint="Package_TO_SOT_SMD:SOT-23", mpn="2N7002", lcsc="C8545", jlc_class="Basic")
    s.connect_pin_pwr(q3, "2", "GND", side="left", length=5.08)
    s.connect_pin_glabel(q3, "1", "LV_EN_G", side="left", length=5.08)
    s.connect_pin_glabel(q3, "3", "LV_DRV_D", side="right", length=5.08)
    s.add_res_to_net("R51", "10k", "LV_EN", "LV_EN_G", 386.08, 127.0, rot=0)
    s.add_res_to_net("R49", "100k", "LV_EN", "GND", 398.78, 127.0, rot=0, mpn="0603WAF1003T5E", lcsc="C25803", jlc_class="Basic")

    # Hardware 47.05V Overvoltage Cutoff (M4): TL431AQDBZRQ1 -> MMBT3906 -> Q5 (2N7002) clamps LV_EN_G to 0V above 47.05V
    s.text("HW 46.5V OVERVOLTAGE CUTOFF w/ 3.1V HYSTERESIS (Trip 46.5V / Release 43.4V; < 52V the motor inverter (11-52 V LV supply) max)", 25.4, 215.9, 1.524)
    s.add_res_to_net("R50", "100k", "VBAT_PROT", "OV_REF", 38.1, 241.3, rot=0, mpn="0603WAF1003T5E", lcsc="C25803", jlc_class="Basic")
    s.add_res_to_net("R53", "5.9k", "OV_REF", "GND", 58.42, 241.3, rot=0, mpn="0603WAF5901T5E", lcsc="C23071", jlc_class="Extended", alt="0603WAF5601T5E (C23189)")
    s.add_decoupling_cap("C50", "10nF", "OV_REF", 76.2, 241.3, mpn="0603B103K500NT", lcsc="C57112", jlc_class="Basic", pwr_sym=False)
    s.add_res_to_net("R57", "150k", "OV_FAULT", "OV_REF", 266.7, 241.3, rot=0, mpn="0603WAF1503T5E", lcsc="C22807", jlc_class="Basic", alt="0603WAF1603T5E (C22813)")
    # Rev D: OV_FAULT_MCU readback divider (100k/150k -> 0.60x = 2.91V @ 4.85V trip, <=3.3V @ 5.5V; 250k load shifts V_high <0.04%)
    s.add_res_to_net("R58", "100k", "OV_FAULT", "OV_FAULT_MCU", 292.1, 241.3, rot=0, mpn="0603WAF1003T5E", lcsc="C25803", jlc_class="Basic")
    s.add_res_to_net("R59", "150k", "OV_FAULT_MCU", "GND", 317.5, 241.3, rot=0, mpn="0603WAF1503T5E", lcsc="C22807", jlc_class="Basic", alt="0603WAF1603T5E (C22813)")
    s.add_decoupling_cap("C51", "10nF", "OV_FAULT_MCU", 342.9, 241.3, mpn="0603B103K500NT", lcsc="C57112", jlc_class="Basic", pwr_sym=False)
    u8 = s.add_sym("kdi1_local:TL431_DBZ", "U8", "TL431AQDBZRQ1", 109.22, 241.3, rot=0,
                   footprint="Package_TO_SOT_SMD:SOT-23", mpn="TL431AQDBZRQ1", lcsc="C97741", jlc_class="Extended",
                   alt="TL431AQDBZR (C105255)", datasheet="https://www.ti.com/lit/ds/symlink/tl431-q1.pdf")
    s.connect_pin_glabel(u8, "2", "OV_REF", side="left", length=5.08)
    s.connect_pin_pwr(u8, "3", "GND", side="left", length=5.08)
    s.connect_pin_glabel(u8, "1", "OV_TRIG_N", side="right", length=5.08)
    s.add_res_to_net("R54", "2.2k", "+5V", "OV_TRIG_N", 144.78, 228.6, rot=0, mpn="0603WAF2201T5E", lcsc="C4190", jlc_class="Basic")
    s.add_res_to_net("R55", "10k", "OV_TRIG_N", "OV_PNP_B", 144.78, 254.0, rot=0)
    q6 = s.add_sym("kdi1_local:Q_PNP_BEC", "Q6", "MMBT3906", 182.88, 241.3, rot=0,
                   footprint="Package_TO_SOT_SMD:SOT-23", mpn="MMBT3906", lcsc="C7420354", jlc_class="Extended", alt="MMBT3906LT1G (C53444)")
    s.connect_pin_glabel(q6, "1", "OV_PNP_B", side="left", length=5.08)
    s.connect_pin_pwr(q6, "2", "+5V", side="left", length=5.08)
    s.connect_pin_glabel(q6, "3", "OV_FAULT", side="right", length=5.08)
    s.add_res_to_net("R56", "10k", "OV_FAULT", "GND", 213.36, 241.3, rot=0)
    q5 = s.add_sym("kdi1_local:Q_NMOS_GSD", "Q5", "2N7002", 243.84, 241.3, rot=0,
                   footprint="Package_TO_SOT_SMD:SOT-23", mpn="2N7002", lcsc="C8545", jlc_class="Basic")
    s.connect_pin_glabel(q5, "1", "OV_FAULT", side="left", length=5.08)
    s.connect_pin_pwr(q5, "2", "GND", side="left", length=5.08)
    s.connect_pin_glabel(q5, "3", "LV_EN_G", side="right", length=5.08)

    f2 = s.add_sym("Device:Fuse", "F2", "3A 63V", 355.6, 76.2, rot=90,
                   footprint="Fuse:Fuse_1206_3216Metric",
                   mpn="12H1300C", lcsc="C182445", jlc_class="Extended", alt="0466003.NR")
    s.connect_pin_glabel(f2, "1", "LV_SW_OUT", side="left", length=7.62)
    s.connect_pin_glabel(f2, "2", "+LV_IN_INV", side="right", length=7.62)

    # VBAT_SENSE: 100k / 5.1k divider (0.0485x -> 2.91V @ 60V max) + 100nF filter + BAT54S 3.3V/GND clamp
    s.add_res_to_net("R45", "100k", "VBAT_PROT", "VBAT_SENSE", 264.16, 177.8, rot=0, mpn="0603WAF1003T5E", lcsc="C25803", jlc_class="Basic")
    s.add_res_to_net("R46", "5.1k", "VBAT_SENSE", "GND", 294.64, 177.8, rot=0, mpn="0603WAF5101T5E", lcsc="C23186", jlc_class="Basic")
    s.add_decoupling_cap("C47", "100nF", "VBAT_SENSE", 322.58, 177.8, pwr_sym=False)
    d16 = s.add_sym("kdi1_local:BAT54S_Clamp", "D16", "BAT54S", 360.68, 177.8, rot=0,
                    footprint="Package_TO_SOT_SMD:SOT-23", mpn="BAT54S", lcsc="C7420333", jlc_class="Extended", alt="BAT54S (C408389)")
    s.connect_pin_glabel(d16, "3", "VBAT_SENSE", side="left", length=5.08)
    s.connect_pin_pwr(d16, "2", "+3V3", side="right", length=5.08)
    s.connect_pin_pwr(d16, "1", "GND", side="right", length=5.08)

    # Rev D: LV_OUT_SENSE (+LV_IN_INV readback post-F2, same 100k/5.1k + 100nF + BAT54S topology as VBAT_SENSE)
    s.add_res_to_net("R60", "100k", "+LV_IN_INV", "LV_OUT_SENSE", 264.16, 203.2, rot=0, mpn="0603WAF1003T5E", lcsc="C25803", jlc_class="Basic")
    s.add_res_to_net("R61", "5.1k", "LV_OUT_SENSE", "GND", 294.64, 203.2, rot=0, mpn="0603WAF5101T5E", lcsc="C23186", jlc_class="Basic")
    s.add_decoupling_cap("C52", "100nF", "LV_OUT_SENSE", 322.58, 203.2, pwr_sym=False)
    d23 = s.add_sym("kdi1_local:BAT54S_Clamp", "D23", "BAT54S", 360.68, 203.2, rot=0,
                    footprint="Package_TO_SOT_SMD:SOT-23", mpn="BAT54S", lcsc="C7420333", jlc_class="Extended", alt="BAT54S (C408389)")
    s.connect_pin_glabel(d23, "3", "LV_OUT_SENSE", side="left", length=5.08)
    s.connect_pin_pwr(d23, "2", "+3V3", side="right", length=5.08)
    s.connect_pin_pwr(d23, "1", "GND", side="right", length=5.08)

    s.add_decoupling_cap("C4", "100nF 100V", "+LV_IN_INV", 391.16, 76.2,
                         footprint="Capacitor_SMD:C_0603_1608Metric", mpn="CL10B104KC8NNNC", lcsc="C15725", jlc_class="Extended", pwr_sym=False)

    s.text("CHASSIS GROUNDING & MOUNTING HOLES (Weak Parallel RC per the motor inverter (11-52 V LV supply) Datasheet Rev 3 p.4)", 25.4, 152.4, 1.778)
    s.add_res_to_net("R1", "1M", "CHASSIS_GND", "GND", 50.8, 177.8, rot=0,
                     mpn="0603WAF1004T5E", lcsc="C22935", jlc_class="Basic")
    c5 = s.add_sym("Device:C", "C5", "4.7nF 100V", 76.2, 177.8, rot=0,
                   footprint="Capacitor_SMD:C_0603_1608Metric",
                   mpn="AC0603KRX7R0BB472", lcsc="C327158", jlc_class="Extended", alt="CC0805KRX7R0BB472 (C282077)")
    s.connect_pin_glabel(c5, "1", "CHASSIS_GND", side="up", length=5.08)
    s.connect_pin_pwr(c5, "2", "GND", side="down", length=5.08)
    s.add_res_to_net("R2", "0R (DNP)", "CHASSIS_GND", "GND", 101.6, 177.8, rot=0,
                     mpn="0603WAF0000T5E", lcsc="C21189", jlc_class="Basic", dnp=True)

    for i, mx in enumerate([139.7, 165.1, 190.5, 215.9], start=1):
        mh = s.add_sym("Mechanical:MountingHole_Pad", f"H{i}", "M3_CHASSIS", mx, 177.8,
                       footprint="MountingHole:MountingHole_3.2mm_M3_Pad_Via")
        s.connect_pin_glabel(mh, "1", "CHASSIS_GND", side="down", length=5.08)

    s.write()

def build_sheet2():
    s = SheetBuilder(*SHEETS[1], ROOT_UUID)
    s.text("SHEET 2: WIDE-INPUT +5V BUCK (TPS54360DDAR) & +3V3 BUCK (TPS562201DDCR)", 25.4, 20.32, 2.54)
    s.text("TPS54360DDAR: 8.5V-60V -> +5V @ 3.5A (360 kHz, EN 5.6V Zener per SLVSBB4G Sec 7.3.7). TPS562201DDCR: +5V -> +3V3 @ 2A (580 kHz).", 25.4, 27.94, 1.524)

    u2 = s.add_sym("Regulator_Switching:TPS54360DDA", "U2", "TPS54360DDAR", 127.0, 91.44,
                   footprint="Package_SO:TI_SO-PowerPAD-8_ThermalVias",
                   mpn="TPS54360DDAR", lcsc="C44377", jlc_class="Extended", alt="LMR36520FADDAR (C1858395)",
                   datasheet="https://www.ti.com/lit/ds/symlink/tps54360.pdf")
    s.connect_pin_glabel(u2, "2", "VBAT_PROT", side="left", length=10.16)
    s.connect_pin_glabel(u2, "3", "BUCK5V_EN", side="left", length=10.16)
    s.connect_pin_glabel(u2, "4", "BUCK5V_RT", side="left", length=10.16)
    s.connect_pin_pwr(u2, "7", "GND", side="down", length=7.62)
    s.connect_pin_pwr(u2, "9", "GND", side="down", length=7.62)
    s.connect_pin_glabel(u2, "1", "BUCK5V_BOOT", side="right", length=10.16)
    s.connect_pin_glabel(u2, "8", "BUCK5V_SW", side="right", length=10.16)
    s.connect_pin_glabel(u2, "5", "BUCK5V_FB", side="right", length=10.16)
    s.connect_pin_glabel(u2, "6", "BUCK5V_COMP", side="right", length=10.16)

    s.glabel("VBAT_PROT", 38.1, 63.5, shape="passive", rot=180)
    s.add_pwr("PWR_FLAG", 38.1, 63.5)

    s.add_decoupling_cap("C6", "2.2uF 100V", "VBAT_PROT", 55.88, 68.58,
                         footprint="Capacitor_SMD:C_1206_3216Metric", mpn="CC1206KKX7R0BB225", lcsc="C577211", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C7", "2.2uF 100V", "VBAT_PROT", 73.66, 68.58,
                         footprint="Capacitor_SMD:C_1206_3216Metric", mpn="CC1206KKX7R0BB225", lcsc="C577211", jlc_class="Extended", pwr_sym=False)

    s.add_res_to_net("R3", "523k", "VBAT_PROT", "BUCK5V_EN", 55.88, 104.14, rot=0, mpn="0603WAF5233T5E", lcsc="C23076", jlc_class="Extended")
    s.add_res_to_net("R4", "84.5k", "BUCK5V_EN", "GND", 55.88, 127.0, rot=0, mpn="0603WAF8452T5E", lcsc="C23118", jlc_class="Extended")
    d17 = s.add_sym("kdi1_local:D_Zener_2P", "D17", "BZT52C5V6", 30.48, 127.0, rot=0,
                    footprint="Diode_SMD:D_SOD-123", mpn="BZT52C5V6", lcsc="C173406", jlc_class="Extended", alt="BZT52C5V6S (C2932766)")
    s.connect_pin_glabel(d17, "1", "BUCK5V_EN", side="left", length=5.08)
    s.connect_pin_pwr(d17, "2", "GND", side="right", length=5.08)
    s.add_res_to_net("R5", "270k", "BUCK5V_RT", "GND", 81.28, 114.3, rot=0, mpn="0603WAF2703T5E", lcsc="C22965", jlc_class="Extended")

    c8 = s.add_sym("Device:C", "C8", "100nF", 177.8, 63.5, rot=0,
                   footprint="Capacitor_SMD:C_0603_1608Metric", mpn="CC0603KRX7R9BB104", lcsc="C14663", jlc_class="Basic")
    s.connect_pin_glabel(c8, "1", "BUCK5V_BOOT", side="up", length=5.08)
    s.connect_pin_glabel(c8, "2", "BUCK5V_SW", side="down", length=5.08)

    d2 = s.add_sym("Device:D_Schottky", "D2", "SS510B", 203.2, 91.44, rot=270,
                   footprint="Diode_SMD:D_SMB", mpn="SS510B", lcsc="C7420368", jlc_class="Extended", alt="SS510 (C65010)")
    s.connect_pin_glabel(d2, "1", "BUCK5V_SW", side="up", length=5.08)
    s.connect_pin_pwr(d2, "2", "GND", side="down", length=5.08)

    l1 = s.add_sym("Device:L", "L1", "15uH", 233.68, 73.66, rot=90,
                   footprint="Inductor_SMD:L_Bourns_SRP1038C_10.0x10.0mm",
                   mpn="SRP1038A-150M", lcsc="C780183", jlc_class="Extended", alt="FXL1040-150-M (C475916)")
    s.connect_pin_glabel(l1, "1", "BUCK5V_SW", side="left", length=7.62)
    s.connect_pin_pwr(l1, "2", "+5V", side="right", length=7.62)

    s.add_pwr("+5V", 254.0, 60.96)
    s.add_pwr("PWR_FLAG", 254.0, 60.96)

    s.add_decoupling_cap("C9", "47uF 10V", "+5V", 269.24, 83.82,
                         footprint="Capacitor_SMD:C_1206_3216Metric", mpn="CL31A476MPHNNNE", lcsc="C96123", jlc_class="Basic")
    s.add_decoupling_cap("C10", "47uF 10V", "+5V", 289.56, 83.82,
                         footprint="Capacitor_SMD:C_1206_3216Metric", mpn="CL31A476MPHNNNE", lcsc="C96123", jlc_class="Basic")

    s.add_res_to_net("R6", "53.6k", "+5V", "BUCK5V_FB", 314.96, 78.74, rot=0, mpn="0603WAF5362T5E", lcsc="C23074", jlc_class="Extended")
    s.add_res_to_net("R7", "10.2k", "BUCK5V_FB", "GND", 314.96, 101.6, rot=0, mpn="0603WAF1022T5E", lcsc="C22772", jlc_class="Extended")

    s.add_res_to_net("R8", "13k", "BUCK5V_COMP", "BUCK5V_COMP_MID", 177.8, 114.3, rot=0, mpn="0603WAF1302T5E", lcsc="C22797", jlc_class="Basic")
    c11 = s.add_sym("Device:C", "C11", "6.8nF", 177.8, 134.62, rot=0,
                    footprint="Capacitor_SMD:C_0603_1608Metric", mpn="0603B682K500NT", lcsc="C1631", jlc_class="Basic")
    s.connect_pin_glabel(c11, "1", "BUCK5V_COMP_MID", side="up", length=2.54)
    s.connect_pin_pwr(c11, "2", "GND", side="down", length=2.54)
    c12 = s.add_sym("Device:C", "C12", "39pF", 203.2, 124.46, rot=0,
                    footprint="Capacitor_SMD:C_0603_1608Metric", mpn="0603CG390J500NT", lcsc="C1666", jlc_class="Extended")
    s.connect_pin_glabel(c12, "1", "BUCK5V_COMP", side="up", length=2.54)
    s.connect_pin_pwr(c12, "2", "GND", side="down", length=2.54)

    s.text("+5V TO +3V3 SYNCHRONOUS BUCK (TPS562201DDCR, 2A MAX)", 25.4, 165.1, 1.778)
    u3 = s.add_sym("kdi1_local:TPS562201DDCR", "U3", "TPS562201DDCR", 127.0, 203.2,
                   footprint="Package_TO_SOT_SMD:SOT-23-6",
                   mpn="TPS562201DDCR", lcsc="C90061", jlc_class="Extended", alt="AMS1117-3.3 (C6186, LDO fallback)",
                   datasheet="https://www.ti.com/lit/ds/symlink/tps562201.pdf")
    s.connect_pin_pwr(u3, "3", "+5V", side="left", length=7.62)
    s.connect_pin_glabel(u3, "5", "BUCK3V3_EN", side="left", length=7.62)
    s.connect_pin_pwr(u3, "1", "GND", side="left", length=7.62)
    s.connect_pin_glabel(u3, "6", "BUCK3V3_VBST", side="right", length=7.62)
    s.connect_pin_glabel(u3, "2", "BUCK3V3_SW", side="right", length=7.62)
    s.connect_pin_glabel(u3, "4", "BUCK3V3_FB", side="right", length=7.62)

    s.add_decoupling_cap("C13", "10uF 10V", "+5V", 55.88, 198.12,
                         footprint="Capacitor_SMD:C_0805_2012Metric", mpn="CL21A106KPFNNNE", lcsc="C17024", jlc_class="Extended")
    s.add_decoupling_cap("C14", "100nF", "+5V", 73.66, 198.12)
    s.add_res_to_net("R9", "100k", "+5V", "BUCK3V3_EN", 88.9, 198.12, rot=0, mpn="0603WAF1003T5E", lcsc="C25803", jlc_class="Basic")

    c15 = s.add_sym("Device:C", "C15", "100nF", 177.8, 190.5, rot=0,
                    footprint="Capacitor_SMD:C_0603_1608Metric", mpn="CC0603KRX7R9BB104", lcsc="C14663", jlc_class="Basic")
    s.connect_pin_glabel(c15, "1", "BUCK3V3_VBST", side="up", length=2.54)
    s.connect_pin_glabel(c15, "2", "BUCK3V3_SW", side="down", length=2.54)

    l2 = s.add_sym("Device:L", "L2", "3.3uH", 213.36, 203.2, rot=90,
                   footprint="Inductor_SMD:L_1008_2520Metric",
                   mpn="FTC252012S3R3MBCA", lcsc="C5832373", jlc_class="Extended")
    s.connect_pin_glabel(l2, "1", "BUCK3V3_SW", side="left", length=7.62)
    s.connect_pin_pwr(l2, "2", "+3V3", side="right", length=7.62)

    s.add_pwr("+3V3", 236.22, 187.96)
    s.add_pwr("PWR_FLAG", 236.22, 187.96)

    s.add_decoupling_cap("C16", "22uF 10V", "+3V3", 254.0, 208.28,
                         footprint="Capacitor_SMD:C_0805_2012Metric", mpn="CL21A226MPQNNNE", lcsc="C29277", jlc_class="Extended")
    s.add_decoupling_cap("C17", "22uF 10V", "+3V3", 274.32, 208.28,
                         footprint="Capacitor_SMD:C_0805_2012Metric", mpn="CL21A226MPQNNNE", lcsc="C29277", jlc_class="Extended")

    s.add_res_to_net("R10", "33.2k", "+3V3", "BUCK3V3_FB", 304.8, 195.58, rot=0, mpn="0603WAF3322T5E", lcsc="C23003", jlc_class="Extended")
    s.add_res_to_net("R11", "10k", "BUCK3V3_FB", "GND", 304.8, 218.44, rot=0, mpn="0603WAF1002T5E", lcsc="C25804", jlc_class="Basic")

    s.write()

def build_sheet3():
    s = SheetBuilder(*SHEETS[2], ROOT_UUID, paper="A2")
    s.text("SHEET 3: HOST MCU - STM32H723VGT6 (Cortex-M7 550MHz, LQFP-100, FDCAN1 + ETH RMII + USB OTG)", 25.4, 20.32, 2.54)

    u4 = s.add_sym("MCU_ST_STM32H7:STM32H723VGTx", "U4", "STM32H723VGT6", 292.1, 215.9,
                   footprint="Package_QFP:LQFP-100_14x14mm_P0.5mm",
                   mpn="STM32H723VGT6", lcsc="C730142", jlc_class="Extended", alt="STM32H723VET6 (C730141, 512KB Flash)",
                   datasheet="https://www.st.com/resource/en/datasheet/stm32h723vg.pdf")

    pin_map = s.pin_maps["MCU_ST_STM32H7:STM32H723VGTx"]

    assigned = {
        "6":  ("PWR", "+3V3"),
        "11": ("PWR", "+3V3"),
        "27": ("PWR", "+3V3"),
        "50": ("PWR", "+3V3"),
        "75": ("PWR", "+3V3"),
        "100":("PWR", "+3V3"),
        "20": ("GL",  "VDDA_MCU"),
        "21": ("GL",  "VDDA_MCU"),
        "10": ("PWR", "GND"),
        "19": ("PWR", "GND"),
        "26": ("PWR", "GND"),
        "49": ("PWR", "GND"),
        "74": ("PWR", "GND"),
        "99": ("PWR", "GND"),
        "48": ("GL",  "MCU_VCAP1"),
        "73": ("GL",  "MCU_VCAP2"),
        "12": ("GL",  "HSE_IN"),
        "13": ("GL",  "HSE_OUT"),
        "14": ("GL",  "MCU_NRST"),
        "94": ("GL",  "MCU_BOOT0"),
        "23": ("GL",  "ETH_RMII_REF_CLK"),
        "24": ("GL",  "ETH_MDIO"),
        "16": ("GL",  "ETH_MDC"),
        "31": ("GL",  "ETH_RMII_CRS_DV"),
        "32": ("GL",  "ETH_RMII_RXD0"),
        "33": ("GL",  "ETH_RMII_RXD1"),
        "47": ("GL",  "ETH_RMII_TX_EN"),
        "51": ("GL",  "ETH_RMII_TXD0"),
        "52": ("GL",  "ETH_RMII_TXD1"),
        "34": ("GL",  "ETH_PHY_RST_N"),
        "35": ("GL",  "ETH_PHY_INT_N"),
        "81": ("GL",  "FDCAN1_RX"),
        "82": ("GL",  "FDCAN1_TX"),
        "83": ("GL",  "CAN_STB"),
        "84": ("GL",  "LV_EN"),
        "22": ("GL",  "VBAT_SENSE"),
        "30": ("GL",  "LV_OUT_SENSE"),   # PA6 (ADC12_INP3, fast channel)
        "86": ("GL",  "OV_FAULT_MCU"),   # PD5 (EXTI5, no collision with PB0/PE2-4)
        "70": ("GL",  "USB_DM"),
        "71": ("GL",  "USB_DP"),
        "55": ("GL",  "UART3_TX"),
        "56": ("GL",  "UART3_RX"),
        "72": ("GL",  "SWDIO"),
        "76": ("GL",  "SWCLK"),
        "89": ("GL",  "SWO"),
        "1":  ("GL",  "MCU_EXT_GPIO_0"),
        "2":  ("GL",  "MCU_EXT_GPIO_1"),
        "3":  ("GL",  "MCU_EXT_GPIO_2"),
        "4":  ("GL",  "LED_HEARTBEAT"),
        "5":  ("GL",  "LED_CAN_ACT"),
    }

    for pnum, (px, py, pang, pname, etype) in pin_map.items():
        if pang == 0:
            side = "left"
        elif pang == 180:
            side = "right"
        elif pang == 270:
            side = "up"
        else:
            side = "down"

        if pnum in assigned:
            kind, net = assigned[pnum]
            if kind == "PWR":
                s.connect_pin_pwr(u4, pnum, net, side=side, length=5.08)
            else:
                s.connect_pin_glabel(u4, pnum, net, side=side, length=10.16)
        else:
            s.connect_pin_nc(u4, pnum)

    fb1 = s.add_sym("Device:FerriteBead", "FB1", "600R@100MHz", 63.5, 63.5, rot=90,
                    footprint="Inductor_SMD:L_0603_1608Metric", mpn="BLM18KG601SH1D", lcsc="C710379", jlc_class="Extended")
    s.connect_pin_pwr(fb1, "1", "+3V3", side="left", length=5.08)
    s.connect_pin_glabel(fb1, "2", "VDDA_MCU", side="right", length=7.62)
    s.glabel("VDDA_MCU", 88.9, 55.88, rot=0)
    s.add_pwr("PWR_FLAG", 88.9, 55.88)

    s.add_decoupling_cap("C18", "2.2uF", "VDDA_MCU", 63.5, 91.44,
                         mpn="CL10A225KP8NNNC", lcsc="C1607", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C19", "100nF", "VDDA_MCU", 81.28, 91.44, pwr_sym=False)

    s.add_decoupling_cap("C20", "2.2uF", "MCU_VCAP1", 106.68, 91.44,
                         mpn="CL10A225KP8NNNC", lcsc="C1607", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C21", "2.2uF", "MCU_VCAP2", 124.46, 91.44,
                         mpn="CL10A225KP8NNNC", lcsc="C1607", jlc_class="Extended", pwr_sym=False)

    s.add_decoupling_cap("C22", "10uF 10V", "+3V3", 50.8, 134.62,
                         footprint="Capacitor_SMD:C_0805_2012Metric", mpn="CL21A106KPFNNNE", lcsc="C17024", jlc_class="Extended")
    for idx, cx in enumerate([68.58, 86.36, 104.14, 121.92, 139.7], start=23):
        s.add_decoupling_cap(f"C{idx}", "100nF", "+3V3", cx, 134.62)

    s.text("25 MHz HSE CRYSTAL", 45.72, 175.26, 1.524)
    y1 = s.add_sym("Device:Crystal_GND24", "Y1", "25MHz", 76.2, 193.04,
                   footprint="Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
                   mpn="X322525MOB4SI", lcsc="C9006", jlc_class="Basic", alt="X322525MSB4SI (C13740)")
    s.connect_pin_glabel(y1, "1", "HSE_IN", side="left", length=7.62)
    s.connect_pin_glabel(y1, "3", "HSE_OUT", side="right", length=7.62)
    s.connect_pin_pwr(y1, "2", "GND", side="up", length=5.08)
    s.connect_pin_pwr(y1, "4", "GND", side="down", length=5.08)

    s.add_decoupling_cap("C28", "18pF", "HSE_IN", 55.88, 223.52, mpn="CC0603JRNPO9BN180", lcsc="C107040", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C29", "18pF", "HSE_OUT", 96.52, 223.52, mpn="CC0603JRNPO9BN180", lcsc="C107040", jlc_class="Extended", pwr_sym=False)

    s.text("RESET & BOOT0", 45.72, 256.54, 1.524)
    s.add_res_to_net("R12", "10k", "+3V3", "MCU_NRST", 55.88, 279.4, rot=0)
    s.add_decoupling_cap("C30", "100nF", "MCU_NRST", 76.2, 279.4, pwr_sym=False)
    sw1 = s.add_sym("Switch:SW_Push", "SW1", "RESET", 101.6, 279.4,
                    footprint="Button_Switch_SMD:SW_SPST_TL3342",
                    mpn="TS-1187A-B-A-B", lcsc="C318884", jlc_class="Basic", alt="TS-1187A-B-A-B")
    s.connect_pin_glabel(sw1, "1", "MCU_NRST", side="left", length=5.08)
    s.connect_pin_pwr(sw1, "2", "GND", side="right", length=5.08)
    s.add_res_to_net("R13", "10k", "MCU_BOOT0", "GND", 132.08, 279.4, rot=0)

    s.write()

def build_sheet4():
    s = SheetBuilder(*SHEETS[3], ROOT_UUID)
    s.text("SHEET 4: CAN FD TRANSCEIVER (TI TCAN1044VDRQ1, 8 Mbps, 3.3V VIO, BACKWARD COMPATIBLE WITH CLASSIC CAN)", 25.4, 20.32, 2.286)

    u5 = s.add_sym("kdi1_local:TCAN1044VDRQ1", "U5", "TCAN1044VDRQ1", 101.6, 91.44,
                   footprint="Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
                   mpn="TCAN1044VDRQ1", lcsc="C1852061", jlc_class="Extended", alt="TJA1044GT/3 (C22387352, pin-compatible)",
                   datasheet="https://www.ti.com/lit/ds/symlink/tcan1044-q1.pdf")
    s.connect_pin_glabel(u5, "1", "FDCAN1_TX", side="left", length=10.16)
    s.connect_pin_glabel(u5, "4", "FDCAN1_RX", side="left", length=10.16)
    s.connect_pin_glabel(u5, "8", "CAN_STB", side="left", length=10.16)
    s.connect_pin_pwr(u5, "2", "GND", side="left", length=7.62)
    s.connect_pin_pwr(u5, "3", "+5V", side="right", length=7.62)
    s.connect_pin_pwr(u5, "5", "+3V3", side="right", length=7.62)
    s.connect_pin_glabel(u5, "7", "CANH_INT", side="right", length=10.16)
    s.connect_pin_glabel(u5, "6", "CANL_INT", side="right", length=10.16)

    s.add_res_to_net("R14", "10k", "+3V3", "CAN_STB", 55.88, 127.0, rot=0)
    s.add_decoupling_cap("C31", "100nF", "+5V", 88.9, 134.62)
    s.add_decoupling_cap("C32", "100nF", "+3V3", 109.22, 134.62)

    l3 = s.add_sym("kdi1_local:CMC_2Line", "L3", "ACT45B-510-2P", 182.88, 91.44,
                   footprint="kdi1_local:L_CommonMode_TDK_ACT45B_4532",
                   mpn="ACT45B-510-2P-TL003", lcsc="C76584", jlc_class="Extended", alt="ACT1210-510-2P-TL00 (C95572)")
    s.connect_pin_glabel(l3, "1", "CANH_INT", side="left", length=7.62)
    s.connect_pin_glabel(l3, "4", "CANL_INT", side="left", length=7.62)
    s.connect_pin_glabel(l3, "2", "INV_CAN_H", side="right", length=7.62)
    s.connect_pin_glabel(l3, "3", "INV_CAN_L", side="right", length=7.62)

    s.text("SPLIT 120R TERMINATION (J5 = Fit Jumper to Terminate Bus)", 228.6, 53.34, 1.524)
    s.add_res_to_net("R15", "62R 1W 2512", "INV_CAN_H", "CAN_TERM_J", 243.84, 78.74, rot=0, footprint="Resistor_SMD:R_2512_6332Metric",
                     mpn="FRC2512J620 TS", lcsc="C2960732", jlc_class="Extended", alt="2512 60.4R 1W")
    j5 = s.add_sym("Connector_Generic:Conn_01x02", "J5", "CAN_TERM_EN", 271.78, 93.98, rot=0,
                   footprint="Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
                   mpn="PZ254V-11-02P", lcsc="C492401", jlc_class="Extended", alt="PM254-1-02-S-8.5 (C2691446)")
    s.connect_pin_glabel(j5, "1", "CAN_TERM_J", side="left", length=5.08)
    s.connect_pin_glabel(j5, "2", "CAN_SPLIT", side="left", length=5.08)
    s.add_res_to_net("R16", "62R 1W 2512", "CAN_SPLIT", "INV_CAN_L", 243.84, 114.3, rot=0, footprint="Resistor_SMD:R_2512_6332Metric",
                     mpn="FRC2512J620 TS", lcsc="C2960732", jlc_class="Extended", alt="2512 60.4R 1W")
    c33 = s.add_sym("Device:C", "C33", "4.7nF 100V", 294.64, 114.3, rot=0,
                    footprint="Capacitor_SMD:C_0603_1608Metric", mpn="AC0603KRX7R0BB472", lcsc="C327158", jlc_class="Extended", alt="CC0805KRX7R0BB472 (C282077)")
    s.connect_pin_glabel(c33, "1", "CAN_SPLIT", side="up", length=5.08)
    s.connect_pin_pwr(c33, "2", "GND", side="down", length=5.08)

    d3 = s.add_sym("kdi1_local:ESD_Dual_SOT23", "D3", "PESD2CANFD36LT-QR", 340.36, 91.44,
                   footprint="Package_TO_SOT_SMD:SOT-23",
                   mpn="PESD2CANFD36LT-QR", lcsc="C7327370", jlc_class="Extended", alt="PESD2CAN (C2687131, 24V)")
    s.connect_pin_glabel(d3, "1", "INV_CAN_H", side="left", length=7.62)
    s.connect_pin_glabel(d3, "2", "INV_CAN_L", side="left", length=7.62)
    s.connect_pin_pwr(d3, "3", "GND", side="right", length=7.62)

    s.write()

def build_sheet5():
    s = SheetBuilder(*SHEETS[4], ROOT_UUID, paper="A3")
    s.text("SHEET 5: 100BASE-T1 AUTOMOTIVE ETHERNET PHY (TI DP83TC812RRHARQ1, RMII LEADER 50MHz OUT)", 25.4, 20.32, 2.286)

    u6 = s.add_sym("kdi1_local:DP83TC812RRHARQ1", "U6", "DP83TC812RRHARQ1", 177.8, 127.0,
                   footprint="Package_DFN_QFN:QFN-36-1EP_6x6mm_P0.5mm_EP4.1x4.1mm_ThermalVias",
                   mpn="DP83TC812RRHARQ1", lcsc="C3225810", jlc_class="Extended", alt="TJA1101BHN/0Z (C3225782, req. respin)",
                   datasheet="https://www.ti.com/lit/ds/symlink/dp83tc812r-q1.pdf")

    s.connect_pin_glabel(u6, "1",  "ETH_MDC", side="left", length=10.16)
    s.connect_pin_glabel(u6, "36", "ETH_MDIO", side="left", length=10.16)
    s.connect_pin_glabel(u6, "2",  "ETH_PHY_INT_N", side="left", length=10.16)
    s.connect_pin_glabel(u6, "3",  "ETH_PHY_RST_N", side="left", length=10.16)
    s.connect_pin_glabel(u6, "29", "ETH_RMII_TX_EN", side="left", length=10.16)
    s.connect_pin_glabel(u6, "33", "ETH_RMII_TXD0", side="left", length=10.16)
    s.connect_pin_glabel(u6, "32", "ETH_RMII_TXD1", side="left", length=10.16)
    s.connect_pin_nc(u6, "31")
    s.connect_pin_nc(u6, "30")
    s.connect_pin_nc(u6, "28")
    s.connect_pin_glabel(u6, "15", "PHY_CRS_DV", side="left", length=10.16)
    s.connect_pin_glabel(u6, "26", "PHY_RXD0", side="left", length=10.16)
    s.connect_pin_glabel(u6, "25", "PHY_RXD1", side="left", length=10.16)
    s.connect_pin_nc(u6, "24")
    s.connect_pin_glabel(u6, "23", "PHY_50M_CLK", side="left", length=10.16)
    s.connect_pin_nc(u6, "27")
    s.connect_pin_nc(u6, "14")

    s.connect_pin_glabel(u6, "12", "PHY_TRD_P", side="right", length=10.16)
    s.connect_pin_glabel(u6, "13", "PHY_TRD_M", side="right", length=10.16)
    s.connect_pin_glabel(u6, "5",  "PHY_XI", side="right", length=10.16)
    s.connect_pin_glabel(u6, "4",  "PHY_XO", side="right", length=10.16)
    s.connect_pin_nc(u6, "16")
    s.connect_pin_glabel(u6, "35", "PHY_LED0", side="right", length=10.16)
    s.connect_pin_nc(u6, "6")
    s.connect_pin_nc(u6, "8")
    s.connect_pin_nc(u6, "10")
    s.connect_pin_glabel(u6, "9",  "PHY_PIN9_21", side="right", length=10.16)
    s.connect_pin_glabel(u6, "21", "PHY_PIN9_21", side="right", length=10.16)
    s.connect_pin_nc(u6, "19")
    s.connect_pin_nc(u6, "20")

    s.connect_pin_glabel(u6, "11", "VDDA_PHY", side="up", length=7.62)
    s.connect_pin_glabel(u6, "34", "VDDMAC_PHY", side="up", length=7.62)
    s.connect_pin_glabel(u6, "22", "VDDMAC_PHY", side="up", length=7.62)
    s.connect_pin_pwr(u6, "7", "+3V3", side="up", length=7.62)

    s.connect_pin_pwr(u6, "17", "GND", side="down", length=7.62)
    s.connect_pin_pwr(u6, "18", "GND", side="down", length=7.62)
    s.connect_pin_pwr(u6, "37", "GND", side="down", length=7.62)

    fb2 = s.add_sym("Device:FerriteBead", "FB2", "600R@100MHz", 55.88, 53.34, rot=90,
                    footprint="Inductor_SMD:L_0603_1608Metric", mpn="BLM18KG601SH1D", lcsc="C710379", jlc_class="Extended")
    s.connect_pin_pwr(fb2, "1", "+3V3", side="left", length=5.08)
    s.connect_pin_glabel(fb2, "2", "VDDA_PHY", side="right", length=5.08)
    s.glabel("VDDA_PHY", 76.2, 43.18, rot=0)
    s.add_pwr("PWR_FLAG", 76.2, 43.18)

    fb3 = s.add_sym("Device:FerriteBead", "FB3", "600R@100MHz", 111.76, 53.34, rot=90,
                    footprint="Inductor_SMD:L_0603_1608Metric", mpn="BLM18KG601SH1D", lcsc="C710379", jlc_class="Extended")
    s.connect_pin_pwr(fb3, "1", "+3V3", side="left", length=5.08)
    s.connect_pin_glabel(fb3, "2", "VDDMAC_PHY", side="right", length=5.08)
    s.glabel("VDDMAC_PHY", 132.08, 43.18, rot=0)
    s.add_pwr("PWR_FLAG", 132.08, 43.18)

    s.add_decoupling_cap("C34", "470nF", "VDDA_PHY",   43.18, 76.2, mpn="CC0603KRX7R9BB474", lcsc="C513577", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C35", "10nF",  "VDDA_PHY",   58.42, 76.2, mpn="0603B103K500NT",   lcsc="C57112",  jlc_class="Basic",    pwr_sym=False)
    s.add_decoupling_cap("C36", "470nF", "VDDMAC_PHY", 73.66, 76.2, mpn="CC0603KRX7R9BB474", lcsc="C513577", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C37", "10nF",  "VDDMAC_PHY", 88.9,  76.2, mpn="0603B103K500NT",   lcsc="C57112",  jlc_class="Basic",    pwr_sym=False)
    s.add_decoupling_cap("C38", "100nF", "+3V3",      104.14, 76.2)
    s.add_decoupling_cap("C48", "2.2uF", "VDDA_PHY",   27.94, 76.2, mpn="CL10A225KP8NNNC", lcsc="C1607", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C49", "2.2uF", "VDDMAC_PHY",119.38, 76.2, mpn="CL10A225KP8NNNC", lcsc="C1607", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C39", "2.2uF", "PHY_PIN9_21", 254.0, 177.8, mpn="CL10A225KP8NNNC", lcsc="C1607", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C40", "100nF", "PHY_PIN9_21", 269.24, 177.8, pwr_sym=False)

    s.add_res_to_net("R17", "22R", "PHY_50M_CLK", "ETH_RMII_REF_CLK", 63.5, 114.3, rot=90, mpn="0603WAF220JT5E", lcsc="C23345", jlc_class="Basic")
    s.add_res_to_net("R18", "22R", "PHY_CRS_DV",  "ETH_RMII_CRS_DV",  63.5, 127.0, rot=90, mpn="0603WAF220JT5E", lcsc="C23345", jlc_class="Basic")
    s.add_res_to_net("R19", "22R", "PHY_RXD0",    "ETH_RMII_RXD0",    63.5, 139.7, rot=90, mpn="0603WAF220JT5E", lcsc="C23345", jlc_class="Basic")
    s.add_res_to_net("R20", "22R", "PHY_RXD1",    "ETH_RMII_RXD1",    63.5, 152.4, rot=90, mpn="0603WAF220JT5E", lcsc="C23345", jlc_class="Basic")

    s.add_res_to_net("R21", "2.2k", "VDDMAC_PHY", "ETH_MDIO",      30.48, 203.2, rot=0, mpn="0603WAF2201T5E", lcsc="C4190",  jlc_class="Basic")
    s.add_res_to_net("R22", "10k",  "VDDMAC_PHY", "ETH_PHY_RST_N", 66.04, 203.2, rot=0)
    s.add_res_to_net("R23", "10k",  "VDDMAC_PHY", "ETH_PHY_INT_N", 101.6, 203.2, rot=0)

    s.add_res_to_net("R24", "2.49k", "VDDMAC_PHY", "PHY_RXD0", 30.48,  238.76, rot=0, mpn="0603WAF2491T5E", lcsc="C22908", jlc_class="Extended")
    s.add_res_to_net("R25", "2.49k", "VDDMAC_PHY", "PHY_RXD1", 66.04,  238.76, rot=0, mpn="0603WAF2491T5E", lcsc="C22908", jlc_class="Extended")
    s.add_res_to_net("R26", "2.49k (DNP)", "VDDMAC_PHY", "PHY_LED0", 101.6,  238.76, rot=0, mpn="0603WAF2491T5E", lcsc="C22908", jlc_class="Extended", dnp=True)

    y2 = s.add_sym("Device:Crystal_GND24", "Y2", "25MHz", 248.92, 223.52,
                   footprint="Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
                   mpn="X322525MOB4SI", lcsc="C9006", jlc_class="Basic", alt="X322525MSB4SI (C13740)")
    s.connect_pin_glabel(y2, "1", "PHY_XI_XTAL", side="left", length=7.62)
    s.connect_pin_glabel(y2, "3", "PHY_XO", side="right", length=7.62)
    s.connect_pin_pwr(y2, "2", "GND", side="up", length=5.08)
    s.connect_pin_pwr(y2, "4", "GND", side="down", length=5.08)
    s.add_res_to_net("R52", "100R", "PHY_XI_XTAL", "PHY_XI", 215.9, 223.52, rot=90, mpn="0603WAF1000T5E", lcsc="C22775", jlc_class="Basic")
    s.add_decoupling_cap("C41", "18pF", "PHY_XI_XTAL", 228.6, 254.0, mpn="CC0603JRNPO9BN180", lcsc="C107040", jlc_class="Extended", pwr_sym=False)
    s.add_decoupling_cap("C42", "18pF", "PHY_XO", 269.24, 254.0, mpn="CC0603JRNPO9BN180", lcsc="C107040", jlc_class="Extended", pwr_sym=False)

    s.text("100BASE-T1 MDI FRONT END (100nF 100V DC-Block -> 200uH CMC -> 1k CM Term -> PESD2ETH1GT -> 0R Selector)", 233.68, 43.18, 1.397)
    c43 = s.add_sym("Device:C", "C43", "100nF 100V", 254.0, 68.58, rot=90,
                    footprint="Capacitor_SMD:C_0603_1608Metric", mpn="CL10B104KC8NNNC", lcsc="C15725", jlc_class="Extended")
    s.connect_pin_glabel(c43, "1", "PHY_TRD_P", side="left", length=5.08)
    s.connect_pin_glabel(c43, "2", "MDI_P_PRE", side="right", length=5.08)

    c44 = s.add_sym("Device:C", "C44", "100nF 100V", 254.0, 88.9, rot=90,
                    footprint="Capacitor_SMD:C_0603_1608Metric", mpn="CL10B104KC8NNNC", lcsc="C15725", jlc_class="Extended")
    s.connect_pin_glabel(c44, "1", "PHY_TRD_M", side="left", length=5.08)
    s.connect_pin_glabel(c44, "2", "MDI_M_PRE", side="right", length=5.08)

    l4 = s.add_sym("kdi1_local:CMC_2Line", "L4", "DLW32MH201XK2L", 297.18, 78.74,
                   footprint="kdi1_local:L_CommonMode_Murata_DLW32MH_3225",
                   mpn="DLW32MH201XK2L", lcsc="C883600", jlc_class="Extended", alt="ACT1210L-201-2P-TL00 (C131444)")
    s.connect_pin_glabel(l4, "1", "MDI_P_PRE", side="left", length=5.08)
    s.connect_pin_glabel(l4, "4", "MDI_M_PRE", side="left", length=5.08)
    s.connect_pin_glabel(l4, "2", "MDI_BUS_P", side="right", length=5.08)
    s.connect_pin_glabel(l4, "3", "MDI_BUS_M", side="right", length=5.08)

    s.add_res_to_net("R27", "1k", "MDI_BUS_P", "MDI_CM_NODE", 332.74, 111.76, rot=0, mpn="0603WAF1001T5E", lcsc="C21190", jlc_class="Basic")
    s.add_res_to_net("R28", "1k", "MDI_BUS_M", "MDI_CM_NODE", 353.06, 111.76, rot=0, mpn="0603WAF1001T5E", lcsc="C21190", jlc_class="Basic")
    c45 = s.add_sym("Device:C", "C45", "4.7nF 100V", 332.74, 142.24, rot=0,
                    footprint="Capacitor_SMD:C_0603_1608Metric", mpn="AC0603KRX7R0BB472", lcsc="C327158", jlc_class="Extended", alt="CC0805KRX7R0BB472 (C282077)")
    s.connect_pin_glabel(c45, "1", "MDI_CM_NODE", side="up", length=2.54)
    s.connect_pin_glabel(c45, "2", "CHASSIS_GND", side="down", length=2.54)
    s.add_res_to_net("R29", "100k", "MDI_CM_NODE", "CHASSIS_GND", 353.06, 142.24, rot=0, mpn="0603WAF1003T5E", lcsc="C25803", jlc_class="Basic")

    d4 = s.add_sym("kdi1_local:ESD_Dual_SOT23", "D4", "PESD2ETH1GT-QR", 386.08, 127.0,
                   footprint="Package_TO_SOT_SMD:SOT-23",
                   mpn="PESD2ETH1GT-QR", lcsc="C20235764", jlc_class="Extended", alt="PESD2ETH-XR(TP) (C54194964)")
    s.connect_pin_glabel(d4, "1", "MDI_BUS_P", side="left", length=5.08)
    s.connect_pin_glabel(d4, "2", "MDI_BUS_M", side="left", length=5.08)
    s.connect_pin_glabel(d4, "3", "CHASSIS_GND", side="right", length=5.08)

    s.add_res_to_net("R30", "0R", "MDI_BUS_P", "INV_ETH_P", 355.6, 63.5, rot=90, mpn="0603WAF0000T5E", lcsc="C21189", jlc_class="Basic")
    s.add_res_to_net("R31", "0R", "MDI_BUS_M", "INV_ETH_N", 355.6, 76.2, rot=90, mpn="0603WAF0000T5E", lcsc="C21189", jlc_class="Basic")
    s.add_res_to_net("R32", "0R (DNP)", "MDI_BUS_P", "AUX_ETH_P", 355.6, 215.9, rot=90, mpn="0603WAF0000T5E", lcsc="C21189", jlc_class="Basic", dnp=True)
    s.add_res_to_net("R33", "0R (DNP)", "MDI_BUS_M", "AUX_ETH_N", 355.6, 228.6, rot=90, mpn="0603WAF0000T5E", lcsc="C21189", jlc_class="Basic", dnp=True)

    j6 = s.add_sym("Connector_Generic:Conn_01x02", "J6", "AUX_100BASET1_DNP", 391.16, 223.52,
                   footprint="Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
                   mpn="2.54mm 1x2P", lcsc="C36717", jlc_class="Extended", dnp=True)
    s.connect_pin_glabel(j6, "1", "AUX_ETH_P", side="left", length=5.08)
    s.connect_pin_glabel(j6, "2", "AUX_ETH_N", side="left", length=5.08)

    s.write()

def build_sheet6():
    s = SheetBuilder(*SHEETS[5], ROOT_UUID)
    s.text("SHEET 6: the motor inverter (11-52 V LV supply) LV CONNECTOR (1:1 PINOUT TO HIROSE LF13WBRB-20SD, DOCS REL 1.5 SEC 2.3.4)", 25.4, 20.32, 2.286)
    s.text("Note: HVIL is daisy-chained internally across the 5 Amphenol PL00X-301 HV connectors and does NOT appear on the 20-pin LV connector.", 25.4, 27.94, 1.524)

    j2 = s.add_sym("Connector_Generic:Conn_02x10_Odd_Even", "J2", "INV_LV_20P", 127.0, 114.3,
                   footprint="Connector_Molex:Molex_Micro-Fit_3.0_43045-2000_2x10_P3.00mm_Horizontal",
                   mpn="430452000", lcsc="C485576", jlc_class="Extended", alt="43045-2012 (vertical)")

    lv_pins = {
        "1":  ("GL",  "+LV_IN_INV"),
        "2":  ("GL",  "INV_CAN_L"),
        "3":  ("GL",  "INV_CAN_H"),
        "4":  ("GL",  "EXT_GPIO_0_PIN"),
        "5":  ("GL",  "EXT_GPIO_1_PIN"),
        "6":  ("PWR", "GND"),
        "7":  ("PWR", "GND"),
        "8":  ("GL",  "INV_ETH_N"),
        "9":  ("GL",  "RES_COS_P_ENC_A_P"),
        "10": ("GL",  "EXT_RTD_P"),
        "11": ("GL",  "EXT_GPIO_2_PIN"),
        "12": ("GL",  "RES_SIN_N_ENC_B_N"),
        "13": ("GL",  "INV_ETH_P"),
        "14": ("GL",  "RES_SIN_P_ENC_B_P"),
        "15": ("GL",  "RES_EXC_P_ENC_Z_P"),
        "16": ("GL",  "EXT_RTD_N"),
        "17": ("GL",  "RES_COS_N_ENC_A_N"),
        "18": ("GL",  "+LV_IN_INV"),
        "19": ("GL",  "ENCODER_PWR_5V"),
        "20": ("GL",  "RES_EXC_N_ENC_Z_N"),
    }

    for pnum, (kind, net) in lv_pins.items():
        side = "left" if int(pnum) % 2 == 1 else "right"
        if kind == "PWR":
            s.connect_pin_pwr(j2, pnum, net, side=side, length=7.62)
        else:
            s.connect_pin_glabel(j2, pnum, net, side=side, length=12.7)

    s.text("EXT_GPIO_0/1/2 PROTECTION (3.3V TVS + 1k Series + BAT54S Clamp to +3V3/GND; 0mA STM32 FT Injection)", 223.52, 58.42, 1.524)
    for idx, (gy, pin_net, mcu_net, tvs_ref, cl_ref) in enumerate([
        (83.82,  "EXT_GPIO_0_PIN", "MCU_EXT_GPIO_0", "D5",  "D19"),
        (114.30, "EXT_GPIO_1_PIN", "MCU_EXT_GPIO_1", "D6",  "D20"),
        (144.78, "EXT_GPIO_2_PIN", "MCU_EXT_GPIO_2", "D18", "D21"),
    ], start=34):
        tvs = s.add_sym("Device:D_TVS", tvs_ref, "PESD3V3S1BA", 233.68, gy, rot=270,
                        footprint="Diode_SMD:D_SOD-323", mpn="PESD3V3S1BA", lcsc="C7472904", jlc_class="Extended", alt="SMF3.3A (C283866)")
        s.connect_pin_glabel(tvs, "1", pin_net, side="up", length=2.54)
        s.connect_pin_pwr(tvs, "2", "GND", side="down", length=2.54)
        s.add_res_to_net(f"R{idx}", "1k", pin_net, mcu_net, 279.4, gy, rot=90,
                         mpn="0603WAF1001T5E", lcsc="C21190", jlc_class="Basic")
        cl = s.add_sym("kdi1_local:BAT54S_Clamp", cl_ref, "BAT54S", 335.28, gy, rot=0,
                       footprint="Package_TO_SOT_SMD:SOT-23", mpn="BAT54S", lcsc="C7420333", jlc_class="Extended", alt="BAT54S (C408389)")
        s.connect_pin_glabel(cl, "3", mcu_net, side="left", length=5.08)
        s.connect_pin_pwr(cl, "2", "+3V3", side="right", length=5.08)
        s.connect_pin_pwr(cl, "1", "GND", side="right", length=5.08)

    d22 = s.add_sym("Device:D_TVS", "D22", "SMF5.0A", 233.68, 177.8, rot=270,
                    footprint="Diode_SMD:D_SOD-123F", mpn="SMF5.0A", lcsc="C193402", jlc_class="Extended", alt="SMF5.0CA (C145764)")
    s.connect_pin_glabel(d22, "1", "ENCODER_PWR_5V", side="up", length=2.54)
    s.connect_pin_pwr(d22, "2", "GND", side="down", length=2.54)

    s.write()

def build_sheet7():
    s = SheetBuilder(*SHEETS[6], ROOT_UUID)
    s.text("SHEET 7: MOTOR-SENSOR PASS-THROUGH (RESOLVER / ENCODER + 5V ENCODER PWR + PT100/PT1000 RTD)", 25.4, 20.32, 2.286)
    s.text("Direct low-impedance pass-through from the motor inverter (11-52 V LV supply) LV connector (J2) to motor harness connector (J3) with ESD protection.", 25.4, 27.94, 1.524)

    j3 = s.add_sym("Connector_Generic:Conn_02x06_Odd_Even", "J3", "MOTOR_SENSOR_12P", 127.0, 101.6,
                   footprint="Connector_Molex:Molex_Micro-Fit_3.0_43045-1200_2x06_P3.00mm_Horizontal",
                   mpn="430451200", lcsc="C277636", jlc_class="Extended", alt="43045-1212 (vertical)")
    m_pins = {
        "1":  ("GL",  "RES_EXC_P_ENC_Z_P"),
        "2":  ("GL",  "RES_EXC_N_ENC_Z_N"),
        "3":  ("GL",  "RES_COS_P_ENC_A_P"),
        "4":  ("GL",  "RES_COS_N_ENC_A_N"),
        "5":  ("GL",  "RES_SIN_P_ENC_B_P"),
        "6":  ("GL",  "RES_SIN_N_ENC_B_N"),
        "7":  ("GL",  "EXT_RTD_P"),
        "8":  ("GL",  "EXT_RTD_N"),
        "9":  ("GL",  "ENCODER_PWR_5V_OUT"),
        "10": ("PWR", "GND"),
        "11": ("GL",  "CHASSIS_GND"),
        "12": ("NC",  ""),
    }
    for pnum, (kind, net) in m_pins.items():
        side = "left" if int(pnum) % 2 == 1 else "right"
        if kind == "PWR":
            s.connect_pin_pwr(j3, pnum, net, side=side, length=7.62)
        elif kind == "NC":
            s.connect_pin_nc(j3, pnum)
        else:
            s.connect_pin_glabel(j3, pnum, net, side=side, length=12.7)

    f3 = s.add_sym("Device:Polyfuse", "F3", "500mA 33V PTC", 55.88, 165.1, rot=90,
                   footprint="Fuse:Fuse_1206_3216Metric",
                   mpn="1206L050/33NR", lcsc="C19193043", jlc_class="Extended", alt="SMD1206P050TF (C70059)")
    s.connect_pin_glabel(f3, "1", "ENCODER_PWR_5V", side="left", length=5.08)
    s.connect_pin_glabel(f3, "2", "ENCODER_PWR_5V_OUT", side="right", length=5.08)
    s.add_decoupling_cap("C46", "100nF", "ENCODER_PWR_5V_OUT", 101.6, 165.1, pwr_sym=False)

    esd_pairs = [
        ("D7",  241.3,  76.2, "RES_EXC_P_ENC_Z_P", "RES_EXC_N_ENC_Z_N"),
        ("D8",  241.3, 106.68, "RES_COS_P_ENC_A_P", "RES_COS_N_ENC_A_N"),
        ("D9",  241.3, 137.16, "RES_SIN_P_ENC_B_P", "RES_SIN_N_ENC_B_N"),
        ("D10", 241.3, 167.64, "EXT_RTD_P",         "EXT_RTD_N"),
    ]
    for ref, ex, ey, n1, n2 in esd_pairs:
        d = s.add_sym("kdi1_local:ESD_Dual_SOT23", ref, "PESD2CANFD36LT-QR", ex, ey,
                      footprint="Package_TO_SOT_SMD:SOT-23", mpn="PESD2CANFD36LT-QR", lcsc="C7327370", jlc_class="Extended")
        s.connect_pin_glabel(d, "1", n1, side="left", length=7.62)
        s.connect_pin_glabel(d, "2", n2, side="left", length=7.62)
        s.connect_pin_pwr(d, "3", "GND", side="right", length=7.62)

    s.write()

def build_sheet8():
    s = SheetBuilder(*SHEETS[7], ROOT_UUID)
    s.text("SHEET 8: SWD DEBUG HEADER, USB-C SERVICE PORT, UART3 CONSOLE & STATUS LEDS", 25.4, 20.32, 2.286)

    s.text("ARM CORTEX 10-PIN SWD DEBUG", 35.56, 48.26, 1.524)
    j4 = s.add_sym("Connector_Generic:Conn_02x05_Odd_Even", "J4", "SWD_10P_1.27mm", 76.2, 81.28,
                   footprint="Connector_PinHeader_1.27mm:PinHeader_2x05_P1.27mm_Vertical_SMD",
                   mpn="PZ127VS-12-10-H10-A38", lcsc="C2935458", jlc_class="Extended")
    swd_map = {
        "1": ("PWR", "+3V3"),
        "2": ("GL",  "SWDIO"),
        "3": ("PWR", "GND"),
        "4": ("GL",  "SWCLK"),
        "5": ("PWR", "GND"),
        "6": ("GL",  "SWO"),
        "7": ("NC",  ""),
        "8": ("NC",  ""),
        "9": ("PWR", "GND"),
        "10":("GL",  "MCU_NRST"),
    }
    for pnum, (kind, net) in swd_map.items():
        side = "left" if int(pnum) % 2 == 1 else "right"
        if kind == "PWR":
            s.connect_pin_pwr(j4, pnum, net, side=side, length=7.62)
        elif kind == "GL":
            s.connect_pin_glabel(j4, pnum, net, side=side, length=10.16)
        else:
            s.connect_pin_nc(j4, pnum)

    s.text("UART3 SERVICE CONSOLE", 35.56, 142.24, 1.524)
    j8 = s.add_sym("Connector_Generic:Conn_01x04", "J8", "UART3_CONSOLE", 76.2, 165.1,
                   footprint="Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical",
                   mpn="PZ254V-11-04P", lcsc="C2691448", jlc_class="Extended", alt="PZ254V-11-04P (C492403)")
    s.connect_pin_pwr(j8, "1", "+3V3", side="left", length=7.62)
    s.connect_pin_glabel(j8, "2", "UART3_TX", side="left", length=7.62)
    s.connect_pin_glabel(j8, "3", "UART3_RX", side="left", length=7.62)
    s.connect_pin_pwr(j8, "4", "GND", side="left", length=7.62)

    s.text("USB-C SERVICE PORT (USB 2.0 FS, DEVICE-ONLY)", 165.1, 48.26, 1.524)
    j7 = s.add_sym("Connector:USB_C_Receptacle_USB2.0_16P", "J7", "TYPE-C-31-M-12", 215.9, 96.52,
                   footprint="Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
                   mpn="TYPE-C-31-M-12", lcsc="C165948", jlc_class="Extended")
    usb_pins = s.pin_maps["Connector:USB_C_Receptacle_USB2.0_16P"]
    for pnum, (_, _, pang, pname, _) in usb_pins.items():
        side = "left" if pang == 0 else ("right" if pang == 180 else ("up" if pang == 270 else "down"))
        if pname == "GND":
            s.connect_pin_pwr(j7, pnum, "GND", side=side, length=5.08)
        elif pname == "SHIELD":
            s.connect_pin_glabel(j7, pnum, "CHASSIS_GND", side=side, length=5.08)
        elif pname == "VBUS":
            s.connect_pin_glabel(j7, pnum, "USB_VBUS", side=side, length=7.62)
        elif pname == "CC1":
            s.connect_pin_glabel(j7, pnum, "USB_CC1", side=side, length=7.62)
        elif pname == "CC2":
            s.connect_pin_glabel(j7, pnum, "USB_CC2", side=side, length=7.62)
        elif pname == "D+":
            s.connect_pin_glabel(j7, pnum, "USB_DP_CON", side=side, length=7.62)
        elif pname == "D-":
            s.connect_pin_glabel(j7, pnum, "USB_DM_CON", side=side, length=7.62)
        else:
            s.connect_pin_nc(j7, pnum)

    s.glabel("USB_VBUS", 254.0, 55.88, rot=0)
    s.add_pwr("PWR_FLAG", 254.0, 55.88)

    s.add_res_to_net("R37", "5.1k", "USB_CC1", "GND", 177.8, 152.4, rot=0, mpn="0603WAF5101T5E", lcsc="C23186", jlc_class="Basic")
    s.add_res_to_net("R38", "5.1k", "USB_CC2", "GND", 198.12, 152.4, rot=0, mpn="0603WAF5101T5E", lcsc="C23186", jlc_class="Basic")

    u7 = s.add_sym("kdi1_local:USBLC6-2SC6", "U7", "USBLC6-2SC6", 292.1, 88.9,
                   footprint="Package_TO_SOT_SMD:SOT-23-6",
                   mpn="USBLC6-2SC6", lcsc="C2827654", jlc_class="Extended", alt="USBLC6-2SC6 (C2687116)")
    s.connect_pin_glabel(u7, "1", "USB_DP_CON", side="left", length=7.62)
    s.connect_pin_glabel(u7, "3", "USB_DM_CON", side="left", length=7.62)
    s.connect_pin_pwr(u7, "2", "GND", side="left", length=7.62)
    s.connect_pin_glabel(u7, "6", "USB_DP_ESD", side="right", length=7.62)
    s.connect_pin_glabel(u7, "4", "USB_DM_ESD", side="right", length=7.62)
    s.connect_pin_glabel(u7, "5", "USB_VBUS", side="right", length=7.62)

    s.add_res_to_net("R39", "22R", "USB_DP_ESD", "USB_DP", 355.6, 83.82, rot=90, mpn="0603WAF220JT5E", lcsc="C23345", jlc_class="Basic")
    s.add_res_to_net("R40", "22R", "USB_DM_ESD", "USB_DM", 355.6, 96.52, rot=90, mpn="0603WAF220JT5E", lcsc="C23345", jlc_class="Basic")

    s.text("STATUS LEDS", 233.68, 152.4, 1.524)
    leds = [
        ("D11", "R41", "PWR_3V3_GRN", "+3V3",          "XL-1608UGC-04",    "C965804", 243.84),
        ("D12", "R42", "HEARTBEAT_B", "LED_HEARTBEAT", "XL-1608UBC-04",    "C965807", 279.40),
        ("D13", "R43", "CAN_ACT_AMB", "LED_CAN_ACT",   "BL-HJC36G-AV-TRB", "C165983", 314.96),
    ]
    for dref, rref, label_txt, drv_net, mpn, lcsc, lx in leds:
        mid = f"{dref}_A"
        s.add_res_to_net(rref, "330R", drv_net, mid, lx, 175.26, rot=0,
                         mpn="0603WAF3300T5E", lcsc="C23138", jlc_class="Basic")
        led = s.add_sym("Device:LED", dref, label_txt, lx, 198.12, rot=90,
                        footprint="LED_SMD:LED_0603_1608Metric", mpn=mpn, lcsc=lcsc, jlc_class="Extended")
        s.connect_pin_glabel(led, "2", mid, side="up", length=2.54)
        s.connect_pin_pwr(led, "1", "GND", side="down", length=5.08)

    # M7: High-Z 2N7002 buffer Q4 on PHY_LED0 so D14/R44 never loads R26 Leader/Follower strap
    s.add_res_to_net("R44", "330R", "+3V3", "D14_A", 355.6, 175.26, rot=0,
                     mpn="0603WAF3300T5E", lcsc="C23138", jlc_class="Basic")
    d14 = s.add_sym("Device:LED", "D14", "ETH_LNK_GRN", 355.6, 198.12, rot=90,
                    footprint="LED_SMD:LED_0603_1608Metric", mpn="XL-1608UGC-04", lcsc="C965804", jlc_class="Extended")
    s.connect_pin_glabel(d14, "2", "D14_A", side="up", length=2.54)
    s.connect_pin_glabel(d14, "1", "D14_K", side="down", length=2.54)
    q4 = s.add_sym("kdi1_local:Q_NMOS_GSD", "Q4", "2N7002", 386.08, 198.12, rot=0,
                   footprint="Package_TO_SOT_SMD:SOT-23", mpn="2N7002", lcsc="C8545", jlc_class="Basic")
    s.connect_pin_glabel(q4, "1", "PHY_LED0", side="left", length=5.08)
    s.connect_pin_pwr(q4, "2", "GND", side="left", length=5.08)
    s.connect_pin_glabel(q4, "3", "D14_K", side="right", length=5.08)

    s.write()

def build_root_sheet():
    out = [
        '(kicad_sch (version 20250114) (generator "eeschema") (generator_version "9.0")',
        f'  (uuid {q(ROOT_UUID)})',
        '  (paper "A3")',
        '  (title_block',
        '    (title "the motor inverter (11-52 V LV supply) Vehicle-Side Interface Board - Top Level")',
        '    (date "2026-12-28")',
        '    (rev "2.1")',
        '    (company "Osama Khalid - PCB Design Assistant")',
        '    (comment 1 "Vehicle-side LV host/interface board for the motor inverter (11-52 V LV supply) 1000V/500kW Inverter")',
        '    (comment 2 "12V/24V Wide-Input | STM32H723VGT6 | CAN FD + 100BASE-T1 | JLCPCB BOM")',
        '  )',
        '  (lib_symbols)',
        f'  (text "KDI-1 MOTOR INVERTER VEHICLE-SIDE INTERFACE BOARD (TOP-LEVEL HIERARCHY)" (exclude_from_sim no) (at 25.4 20.32 0) (effects (font (size 2.54 2.54) (bold yes)) (justify left)) (uuid {q(uid("root.t1"))}))',
        f'  (text "Wide-input 12V/24V (9-36V nom, 60V max) | Feeds +LV_IN (11-52V) to the motor inverter (11-52 V LV supply) | Dual Comms: CAN FD + 100BASE-T1 | Full Resolver/Encoder & RTD Pass-Through" (exclude_from_sim no) (at 25.4 27.94 0) (effects (font (size 1.524 1.524)) (justify left)) (uuid {q(uid("root.t2"))}))',
    ]

    cols = [35.56, 127.0, 218.44, 309.88]
    rows = [50.8, 152.4]
    sw, sh = 76.2, 76.2

    for idx, (fname, suuid, title, pnum) in enumerate(SHEETS):
        cx = cols[idx % 4]
        cy = rows[idx // 4]
        out.append(f'''  (sheet (at {cx:.2f} {cy:.2f}) (size {sw:.2f} {sh:.2f}) (fields_autoplaced yes)
    (stroke (width 0.1524) (type solid))
    (fill (color 245 248 255 1.0000))
    (uuid {q(suuid)})
    (property "Sheetname" {q(title)} (at {cx:.2f} {cy - 1.5:.2f} 0) (effects (font (size 1.524 1.524) (bold yes)) (justify left bottom)))
    (property "Sheetfile" {q(fname)} (at {cx:.2f} {cy + sh + 1.5:.2f} 0) (effects (font (size 1.27 1.27)) (justify left top)))
    (instances
      (project {q(PROJ_NAME)}
        (path "/{ROOT_UUID}" (page "{pnum}"))
      )
    )
  )''')

    out.append('  (sheet_instances (path "/" (page "1")))')
    out.append(')')
    with open(os.path.join(PROJ_DIR, f"{PROJ_NAME}.kicad_sch"), "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {PROJ_NAME}.kicad_sch (root)")

def write_project_file():
    pro = {
        "board": {"3dviewports": [], "design_settings": {"defaults": {}, "rules": {}}},
        "meta": {"filename": f"{PROJ_NAME}.kicad_pro", "version": 1},
        "net_settings": {"classes": [{"name": "Default", "clearance": 0.2, "track_width": 0.25}]},
        "schematic": {
            "erc": {
                "pin_map": [],
                "rule_severities": {
                    "pin_not_connected": "error",
                    "power_pin_not_driven": "error",
                    "pin_to_pin": "error",
                    "unannotated": "error",
                    "duplicate_reference": "error"
                }
            }
        }
    }
    with open(os.path.join(PROJ_DIR, f"{PROJ_NAME}.kicad_pro"), "w", encoding="utf-8") as f:
        json.dump(pro, f, indent=2)
    print(f"Wrote {PROJ_NAME}.kicad_pro")

if __name__ == "__main__":
    os.makedirs(PROJ_DIR, exist_ok=True)
    write_local_sym_lib()
    write_project_file()
    build_sheet1()
    build_sheet2()
    build_sheet3()
    build_sheet4()
    build_sheet5()
    build_sheet6()
    build_sheet7()
    build_sheet8()
    build_root_sheet()
    print("DONE!")
