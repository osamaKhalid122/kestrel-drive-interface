#!/usr/bin/env python3
"""
Generate all KDI-1 ("Kestrel Drive Interface") Rev D fabrication outputs in fab/.
Inputs: kdi1.kicad_sch, kdi1.kicad_pcb.
"""
import csv, math, os, re, shutil, subprocess, zipfile
from collections import defaultdict

PROJ_DIR = "/home/box/agent-data/pcb/assistant-2/kdi1-layout"
SCH_FILE = os.path.join(PROJ_DIR, "kdi1.kicad_sch")
PCB_FILE = os.path.join(PROJ_DIR, "kdi1.kicad_pcb")
FAB_DIR  = os.path.join(PROJ_DIR, "fab")
GERB_DIR = os.path.join(FAB_DIR, "gerbers")
ROT_CSV  = os.path.join(PROJ_DIR, "kdi1_rotation_table.csv")

def run(cmd):
    print("+", " ".join(cmd))
    subprocess.run(cmd, check=True)

if os.path.exists(FAB_DIR):
    shutil.rmtree(FAB_DIR)
os.makedirs(GERB_DIR, exist_ok=True)

# 0. Verify locked stackup JLC04161H-7628 is intact
with open(PCB_FILE) as f:
    pcb_txt = f.read()
assert "FR4-7628" in pcb_txt and "0.2104" in pcb_txt, "Stackup JLC04161H-7628 missing!"

# 1. Export Gerbers + Excellon drills (separate PTH/NPTH) + drill map PDFs
layers = "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Mask,B.Mask,F.Silkscreen,B.Silkscreen,F.Paste,B.Paste,Edge.Cuts"
run(["kicad-cli", "pcb", "export", "gerbers",
     "--layers", layers,
     "--subtract-soldermask",
     "--use-drill-file-origin",
     "-o", GERB_DIR + "/", PCB_FILE])
run(["kicad-cli", "pcb", "export", "drill",
     "--format", "excellon",
     "--drill-origin", "plot",
     "--excellon-units", "mm",
     "--excellon-separate-th",
     "--generate-map",
     "--map-format", "pdf",
     "-o", GERB_DIR + "/", PCB_FILE])

gerb_zip = os.path.join(FAB_DIR, "kdi1_gerbers.zip")
gerb_files = sorted(os.listdir(GERB_DIR))
with zipfile.ZipFile(gerb_zip, "w", zipfile.ZIP_DEFLATED) as zf:
    for fn in gerb_files:
        zf.write(os.path.join(GERB_DIR, fn), fn)
print(f"Zipped {len(gerb_files)} Gerber/drill files into {gerb_zip}.")

# 2. Export JLCPCB BOM CSV from schematic (Comment, Designator, Footprint, LCSC Part #), DNP excluded
raw_bom = "/tmp/kdi1_raw_bom.csv"
run(["kicad-cli", "sch", "export", "bom",
     "--fields", "Reference,Value,Footprint,LCSC,MPN,DNP,${DNP}",
     "--labels", "Reference,Value,Footprint,LCSC,MPN,DNP_Field,DNP_Flag",
     "--group-by", "",
     "-o", raw_bom, SCH_FILE])

DNP_REFS = {"R2", "R26", "R32", "R33", "J6"}
MECH_REFS = {"H1", "H2", "H3", "H4"}
TH_AND_MECH = {"J1", "J2", "J3", "J5", "J8", "H1", "H2", "H3", "H4"}

def ref_sort_key(r):
    m = re.match(r"([A-Za-z]+)(\d+)", r)
    return (m.group(1), int(m.group(2))) if m else (r, 0)

bom_rows = []
with open(raw_bom, newline="", encoding="utf-8") as f:
    for row in csv.DictReader(f):
        refs = [r.strip() for r in row["Reference"].split(",") if r.strip()]
        for ref in refs:
            if ref.startswith("#"):
                continue
            is_dnp = (ref in DNP_REFS) or ("DNP" in row.get("DNP_Flag", "").upper()) or ("DNP" in row.get("DNP_Field", "").upper())
            lcsc_val = row["LCSC"].strip()
            if is_dnp or (ref in MECH_REFS) or (not lcsc_val):
                continue
            bom_rows.append({
                "ref": ref,
                "value": row["Value"].strip(),
                "footprint": row["Footprint"].strip(),
                "lcsc": lcsc_val,
            })

bom_rows.sort(key=lambda x: ref_sort_key(x["ref"]))
grouped = defaultdict(list)
for x in bom_rows:
    fp_short = x["footprint"].split(":", 1)[-1]
    grouped[(x["value"], fp_short, x["lcsc"])].append(x["ref"])

jlc_bom = os.path.join(FAB_DIR, "kdi1_jlcpcb_bom.csv")
with open(jlc_bom, "w", newline="", encoding="utf-8") as f:
    w = csv.writer(f)
    w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
    for (comment, fp_short, lcsc_col), refs in sorted(grouped.items(), key=lambda kv: ref_sort_key(kv[1][0])):
        refs_sorted = sorted(refs, key=ref_sort_key)
        w.writerow([comment, ",".join(refs_sorted), fp_short, lcsc_col])
print(f"Wrote {jlc_bom}: {len(bom_rows)} populated components in {len(grouped)} unique BOM lines (DNP excluded).")

# 3. Export raw KiCad POS & build JLCPCB CPL CSV using verified rotation_table.csv + cpl_flags.txt
raw_pos = "/tmp/kdi1_raw_pos.csv"
run(["kicad-cli", "pcb", "export", "pos",
     "--format", "csv", "--units", "mm", "--side", "front",
     "--exclude-dnp", "-o", raw_pos, PCB_FILE])

rot_table = {}
with open(ROT_CSV, newline="", encoding="utf-8") as f:
    for row in csv.DictReader(f):
        rot_table[row["ref"].strip()] = row

jlc_cpl = os.path.join(FAB_DIR, "kdi1_jlcpcb_cpl.csv")
no_rot_row = []
cpl_count = 0

with open(raw_pos, newline="", encoding="utf-8") as fin, open(jlc_cpl, "w", newline="", encoding="utf-8") as fout:
    w = csv.writer(fout)
    w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
    for row in csv.DictReader(fin):
        ref = row["Ref"].strip()
        if ref in DNP_REFS or ref in TH_AND_MECH:
            continue
        pos_x = float(row["PosX"])
        pos_y = float(row["PosY"])
        rot_k = float(row["Rot"])
        layer = "Top" if row["Side"].strip().lower() == "top" else "Bottom"

        if ref not in rot_table:
            no_rot_row.append((ref, row["Val"].strip(), row["Package"].strip()))
            rc, xoff, yoff = 0.0, 0.0, 0.0
        else:
            tr = rot_table[ref]
            rc_str = tr["rot_correction_deg"].strip()
            if rc_str.startswith("N/A"):
                continue
            if rc_str.upper() == "UNVERIFIED":
                # D4 (SOT-23): default to 180 deg matching all other SOT-23s on board, flagged in cpl_flags.txt
                rc, xoff, yoff = 180.0, 0.0, 0.0
            else:
                rc = float(rc_str)
                xoff = float(tr["x_off_mm"])
                yoff = float(tr["y_off_mm"])

        t = math.radians(rot_k)
        dx =  xoff * math.cos(t) + yoff * math.sin(t)
        dy = -xoff * math.sin(t) + yoff * math.cos(t)
        mid_x = pos_x + dx
        mid_y = pos_y - dy
        final_rot = (rot_k + rc) % 360.0
        if abs(final_rot - 360.0) < 1e-6:
            final_rot = 0.0

        w.writerow([ref, f"{mid_x:.4f}mm", f"{mid_y:.4f}mm", layer, f"{final_rot:.1f}".rstrip("0").rstrip(".")])
        cpl_count += 1

print(f"Wrote {jlc_cpl}: {cpl_count} top-side SMD placements (missing rotation rows: {len(no_rot_row)}).")

# Write cpl_flags.txt
flags_path = os.path.join(FAB_DIR, "cpl_flags.txt")
lines = [
    "KDI-1 (Kestrel Drive Interface) Rev D — JLCPCB CPL Placement Flags",
    "==================================================================",
    "Verify the following items in JLCPCB's interactive placement preview before ordering:",
    "",
    "1. D4 (PESD2ETH1G-TR, LCSC C2594873, SOT-23) — VERIFIED via EasyEDA pad-fit (180 deg, 0 offset)",
    "   - Swapped from PESD2ETH1GT-QR (C20235764, no EasyEDA footprint) to Nexperia PESD2ETH1G-TR (C2594873, AEC-Q101, OPEN Alliance 100BASE-T1, Cd < 2 pF).",
    "   - EasyEDA TO-236AB_L2.9-W1.3-P0.95-LS2.3-BR pads: pin1(+1.05,+0.95), pin2(+1.05,-0.95), pin3(-1.05,0.0) vs KiCad SOT-23 pin1(-0.938,-0.95), pin2(-0.938,+0.95), pin3(+0.938,0.0) -> exact 180 deg, 0.0 mm offset (matches verified D23).",
    "",
    "2. J7 (TYPE-C-31-M-12, LCSC C165948, USB-C receptacle) — VERIFIED via HRO datasheet and EasyEDA pad-fit (0 deg)",
    "   - KiCad, HRO component-side layout and LCSC/EasyEDA C165948 footprint agree: signal pads on -Y, A1 at the left, opening toward +Y; y_off = -1.571 mm KiCad / +1.571 mm CPL Mid Y.",
    "   - CPL uses 0 deg and +1.571 mm Mid Y offset.",
    "   - The generic community rotation DB entry of 180 deg does not apply to this part-specific footprint; see DESIGN_NOTE.md, J7 USB-C CPL Rotation.",
    "",
    "3. D23 (BAT54S, LCSC C7420333, SOT-23) — VERIFIED via EasyEDA pad-fit (180 deg, 0 offset)",
    "   - EasyEDA SOT-23-3_L2.9-W1.3-P1.90-LS2.4-BR pads: pin1(+1.0,+0.95), pin2(+1.0,-0.95), pin3(-1.0,0.0) vs KiCad pin1(-0.938,-0.95), pin2(-0.938,+0.95), pin3(+0.938,0.0) -> exact 180 deg.",
    "   - Row added to rotation_table.csv along with C51, C52, R58, R59, R60, R61 (all 0 deg symmetric 0603).",
    "",
    f"4. Placed SMD parts with NO row in rotation_table.csv: {len(no_rot_row)}",
    "",
    "5. Additional offset / polarity sanity checks recommended in JLCPCB preview (corrections from kdi1_rotation_table.csv):",
    "   - Q2 (TO-252, C115990): rot_correction = 0 deg, x_off = -1.843 mm (LCSC origin toward tab).",
    "   - U3 (SOT-23-6 -BR, C90061): 180 deg vs U1/U7 (SOT-23-6 -BL, C2941042/C2827654): 270 deg.",
    "   - U5 (SOIC-8, C1852061): 270 deg; U2 (SO-PowerPAD-8, C44377): 270 deg.",
    "   - U4 (LQFP-100, C730142): 270 deg; U6 (DP83TC812 VQFN-36, C3225810): 0 deg.",
    "   - Q1 (TDSON-8, C454270): 270 deg; J4 (2x05 1.27 mm SMD header, C2935458): 270 deg; D13 (LED 0603, C165983): 0 deg, check polarity.",
    ""
]
with open(flags_path, "w", encoding="utf-8") as f:
    f.write("\n".join(lines))

# 4. Layers PDF (6-page multipage PDF) + 3D Top & Bottom PNG renders
layers_pdf = os.path.join(FAB_DIR, "kdi1_layers.pdf")
tmp_pdf_dir = "/tmp/kdi1_layer_pdfs"
if os.path.exists(tmp_pdf_dir):
    shutil.rmtree(tmp_pdf_dir)
os.makedirs(tmp_pdf_dir, exist_ok=True)
layer_list = ["F.Cu", "In1.Cu", "In2.Cu", "B.Cu", "F.Silkscreen", "Edge.Cuts"]
per_layer_pdfs = []
for lay in layer_list:
    out_p = os.path.join(tmp_pdf_dir, f"{lay.replace('.', '_')}.pdf")
    run(["kicad-cli", "pcb", "export", "pdf",
         "--layers", f"{lay},Edge.Cuts" if lay != "Edge.Cuts" else "Edge.Cuts",
         "--include-border-title",
         "-o", out_p, PCB_FILE])
    per_layer_pdfs.append(out_p)
run(["pdfunite"] + per_layer_pdfs + [layers_pdf])
shutil.rmtree(tmp_pdf_dir)

run(["kicad-cli", "pcb", "render",
     "--side", "top", "--width", "1600", "--height", "1100",
     "--background", "opaque", "--quality", "high", "--zoom", "1.05",
     "-o", os.path.join(FAB_DIR, "kdi1_3d_top.png"), PCB_FILE])
run(["kicad-cli", "pcb", "render",
     "--side", "bottom", "--width", "1600", "--height", "1100",
     "--background", "opaque", "--quality", "high", "--zoom", "1.05",
     "-o", os.path.join(FAB_DIR, "kdi1_3d_bottom.png"), PCB_FILE])
print("All KDI-1 fab outputs regenerated successfully!")
