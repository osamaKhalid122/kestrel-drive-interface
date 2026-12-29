# the motor inverter (11-52 V LV supply) Vehicle-Side Interface Board — Design Note

**Project:** `kdi1` (KiCad 9.0.2)  
**Target Inverter:** the motor inverter (11-52 V LV supply) (1000 VDC / 500 kW / 500 A RMS 3-phase traction inverter)  
**Date:** 2026-12-28  
**ERC Status:** **0 Errors, 0 Warnings** (`kicad-cli 9.0.2`, `--severity-all`)

---

## 1. Scope & Interpretation

This project is a **vehicle-side host/interface controller board** that mates with the motor inverter (11-52 V LV supply) through its 20-pin low-voltage (LV) connector. It is **not** a replica of the motor inverter's internal high-voltage power stage or internal control board (those internals are not publicly documented). This board provides:

- Automotive 12 V / 24 V wide-input power conditioning and protected `+LV_IN` feed to the motor inverter (11-52 V LV supply).
- Dual vehicle-to-inverter communications: **CAN FD** (backward compatible with classic CAN) and **100BASE-T1 Automotive Ethernet**.
- Protected MCU access to `EXT_GPIO_0/1/2`.
- Low-impedance ESD-protected pass-through for the motor resolver/encoder pairs, `ENCODER_POWER` (5 V), and external PT100/PT1000 RTD (`EXT_RTD_P/N`).
- ARM Cortex SWD debug, USB-C service port, UART3 console, and status LEDs.

---

## 2. System Block Diagram

```mermaid
flowchart LR
    subgraph PWR["1. Power Input & Protection (9–36 V nom, 60 V max)"]
        J1["J1: 12V/24V Input<br/>5.08mm Terminal"] --> F1["F1: 5A 63V Fuse"]
        F1 --> D1["D1: 5.0SMDJ36CA<br/>5kW TVS"]
        F1 --> U1["U1: LM74700-Q1<br/>+ Q1 100V NMOS<br/>Ideal Diode"]
        U1 --> VBAT["VBAT_PROT"]
        VBAT --> Q2["Q2: NCE01P18K High-Side<br/>(LV_EN, Default OFF)"] --> F2["F2: 3A 63V Fuse"] --> LVOUT["+LV_IN_INV<br/>(11–52V, 0.5–1.5A)"]
        VBAT --> VS["VBAT_SENSE<br/>100k/5.1k + BAT54S -> PA0"]
    end

    subgraph REG["2. DC-DC Regulators"]
        VBAT --> U2["U2: TPS54360DDAR<br/>60V->5.0V @ 3.5A"]
        U2 --> R5V["+5V Rail"]
        R5V --> U3["U3: TPS562201DDCR<br/>5V->3.3V @ 2.0A"]
        U3 --> R3V3["+3V3 Rail"]
    end

    subgraph CTRL["3. Host Controller & Debug"]
        U4["U4: STM32H723VGT6<br/>Cortex-M7 550MHz<br/>LQFP-100"]
        SWD["J4: 10p SWD"] <--> U4
        USBC["J7: USB-C + USBLC6"] <--> U4
        UART["J8: UART3"] <--> U4
    end

    subgraph COMMS["4 & 5. Inverter Communications"]
        U4 -- "FDCAN1 (PD0/PD1)" --> U5["U5: TCAN1044V-Q1<br/>8Mbps CAN FD"]
        U5 --> L3["L3: ACT45B-510 CMC<br/>+ Split 120R (J5) + ESD"]
        U4 -- "RMII + MDIO<br/>(50MHz from PHY)" --> U6["U6: DP83TC812R-Q1<br/>100BASE-T1 PHY"]
        U6 --> L4["L4: DLW32MH201XK2L CMC<br/>+ 100nF + CM Term + ESD"]
        L4 -- "0R (default)" --> J2
        L4 -. "0R DNP (Rev 3)" .-> J6["J6: Aux 100BASE-T1 (DNP)"]
    end

    subgraph IO["6 & 7. the motor inverter (11-52 V LV supply) LV & Motor Pass-Through"]
        LVOUT --> J2["J2: 20-Pin LV Header<br/>1:1 to Hirose LF13WBRB-20SD"]
        L3 --> J2
        U4 -- "1k + ESD" --> J2
        J2 <-- "Resolver/Encoder,<br/>5V Enc Pwr, RTD" --> J3["J3: 12-Pin Motor<br/>Sensor Header + ESD"]
    end
```

---

## 3. Key Architectural Decisions

### 3.1 12 V / 24 V Provision, Centrally Suppressed Load Dump, Switchable `LV_EN` & `VBAT_SENSE`
- **Wide-input front end:** Accepts either a **12 V** (9–16 V) or **24 V** (18–32 V) vehicle system on `J1` through a 60 V-rated front end (`F1` 5 A fuse + bidirectional `5.0SMDJ36CA` 5 kW SMC TVS clamping at 58.1 V max + `LM74700QDBVRQ1` ideal diode + 150 V N-MOSFET `BSC093N15NS5` (C454270)).
- **Load-dump assumption (ISO 16750-2):** An **unsuppressed 24 V load dump (Pulse 5a, 151–202 V)** exceeds 60–100 V semiconductor ratings (`TPS54360` 60 V, `LM74700-Q1` 65 V, `BSC093N15NS5` 150 V). This design explicitly assumes a **centrally suppressed load dump (Pulse 5b, clamped <= 35–45 V at the vehicle alternator/bus)**, with `5.0SMDJ36CA` (5 kW SMC, ±36 V standoff) handling residual transients up to 58.1 V.
- **Switchable inverter LV feed (`LV_EN`, default OFF):** `VBAT_PROT` feeds `+LV_IN_INV` (pins 1 & 18) through high-side −100 V / −18 A P-MOSFET `Q2` (`NCE01P18K`, `C115990`, TO-252-2, gate clamped at 12 V via `BZT52C12` `D15`) driven by `2N7002` `Q3` from MCU `PD3` (`LV_EN`, 100 kΩ pull-down `R49` -> **OFF at boot**), followed by dedicated 3 A fuse `F2`.
- **`VBAT_SENSE` ADC monitoring:** `VBAT_PROT` is divided by `100 kΩ / 5.1 kΩ` (`R45/R46`, gain 0.0485 -> 0.58 V @ 12 V, 1.16 V @ 24 V, 2.91 V @ 60 V max), RC-filtered (`C47` 100 nF), and dual-Schottky clamped to `+3V3`/`GND` (`BAT54S` `D16`) into STM32H723 `PA0` (`ADC1_INP16`).
- **Why no separate regulated 12 V / 24 V output rails:** The the motor inverter's own LV input natively supports **11 V to 52 V** at 0.5–1.5 A (Datasheet Rev 3 p. 4; Docs Rel 1.5 §2.3.4), covering both 12 V lead-acid and 24 V/48 V vehicle architectures directly. Adding a regulated buck-boost stage to generate fixed 12 V or 24 V outputs would add cost, heat, board area, and a failure mode for zero functional gain. All on-board logic runs from `+5V` (`TPS54360DDAR`, 4.5–60 V in) and `+3V3` (`TPS562201DDCR`).

### 3.2 100BASE-T1 Routing — LV Connector Primary (Docs Rel 1.5) + Rev 3 Aux Option
- **Document discrepancy:** Datasheet Rev 3 (Feb 2026, p. 4) lists a separate TE `9-2367359-1` connector for 100BASE-T1, whereas the newer Docs Release 1.5 (Nov 13, 2026, §2.3.4) routes 100BASE-T1 directly through the 20-pin Hirose `LF13WBRB-20SD` LV connector on **Pin 8 (`ETHERNET_N`)** and **Pin 13 (`ETHERNET_P`)** (Brown/Gray twisted pair).
- **Decision:** Route `MDI_BUS_P/N` to `J2` pins 13 & 8 by default via populated 0 Ω resistors (`R30`, `R31`), and provide DNP 0 Ω resistors (`R32`, `R33`) to an optional 2-pin auxiliary header (`J6`, DNP) for older Rev 3 units. Using 0 Ω selectors avoids high-speed differential stubs on the 100 Ω pair.

### 3.3 HVIL Loop
- Per Datasheet Rev 3 (p. 5) and Docs Rel 1.5 (§2.3.1), HVIL is **daisy-chained internally across the five Amphenol `PL00X-301` HV connectors** and **does not route through the 20-pin LV connector**. No HVIL pins exist on `LF13WBRB-20SD`, so HVIL is not wired on this LV board.

### 3.4 Chassis Grounding
- Datasheet Rev 3 (p. 4) notes that the motor inverter (11-52 V LV supply) LV ground has a *"weak parallel RC connection from LV ground to the chassis."* This board mirrors that practice with a **1 MΩ (`R1`) // 4.7 nF 100 V (`C5`)** network between `CHASSIS_GND` (tied to the 4× M3 mounting holes `H1–H4`, USB-C shield, motor-sensor shield pin `J3.11`, and 100BASE-T1 CM termination) and digital `GND`, plus a DNP 0 Ω direct-tie option (`R2`).

---

## 4. Key Parts Table (JLCPCB / LCSC Stock Verified 2026-12-28)

Full populated BOM with every passive is exported in `fab/kdi1_jlcpcb_bom.csv` (77 lines, 166 populated components).

| Ref | Function | MPN | Package | LCSC | Class | Stock (2026-12-28) | Alternate |
|---|---|---|---|---|---|---:|---|
| U4 | Host MCU (Cortex-M7, FDCAN, ETH RMII, USB) | `STM32H723VGT6` | LQFP-100 | **C730142** | Extended | 1,453 | `STM32H723VET6` (C730141, 512 KB Flash, stock 722) |
| U6 | 100BASE-T1 Automotive Ethernet PHY | `DP83TC812RRHARQ1` | VQFN-36 (6×6) | **C3225810** | Extended | 374 | `TJA1101BHN/0Z` (C3225782, stock 117; requires PCB respin) |
| U5 | CAN FD Transceiver (8 Mbps, 3.3 V VIO) | `TCAN1044VDRQ1` | SOIC-8 | **C1852061** | Extended | 20,067 | `TJA1044GT/3` (C22387352, stock 21,237; pin-compatible) |
| U1 | Automotive Ideal Diode Controller (3.2–65 V) | `LM74700QDBVRQ1` | SOT-23-6 | **C2941042** | Extended | 5,535 | `LM74700DBVR` (non-Q1 pin-compatible) |
| Q1 | Reverse-Polarity N-MOSFET (150 V, 87 A, 9.3 mΩ) | `BSC093N15NS5` | PG-TDSON-8 (`TDSON-8-1`) | **C454270** | Extended | 8,740 | `BSC190N15NS3G` (C114175) |
| Q2 | High-Side LV Switch P-MOSFET (−100 V, −18 A, 100 mΩ max @ −10 V) | `NCE01P18K` | TO-252-2 | **C115990** | Extended | 5,015 | `IRFR9120N` (C5342378) |
| Q3 | LV Switch Gate Driver N-MOSFET (60 V) | `2N7002` | SOT-23 | **C8545** | **Basic** | 4,281,949 | `2N7002K` (C414015, stock 2M) |
| D15 | P-MOSFET Gate Clamp Zener (12 V, 500 mW) | `BZT52C12` | SOD-123 | **C2932744** | Extended | 395,129 | `BZT52C12S` (C19077447) |
| D16 | `VBAT_SENSE` ADC Schottky Clamp | `BAT54S` | SOT-23 | **C7420333** | Extended | 838,010 | `BAT54S` (C408389, stock 834k) |
| R15, R16 | CAN Split Termination (62 Ω, 1 W, 2512) | `FRC2512J620 TS` | 2512 | **C2960732** | Extended | In stock | Any 2512 60.4 Ω / 62 Ω 1 W resistor |
| U2 | Wide-Input Buck (4.5–60 V -> 5.0 V @ 3.5 A, 360 kHz) | `TPS54360DDAR` | SOIC-8-EP | **C44377** | Extended | 32,735 | `LMR36520FADDAR` (C1858395, stock 146; respin) |
| U3 | 5 V -> 3.3 V Sync Buck (2 A) | `TPS562201DDCR` | TSOT-23-6 | **C90061** | Extended | 612,960 | `AMS1117-3.3` (C6186, Basic, 823k; LDO respin) |
| D1 | Automotive Load-Dump TVS (bidirectional, ±36 V, 5 kW) | `5.0SMDJ36CA` | SMC | **C152050** | Extended | 8,020 (2026-12-29) | `SMDJ36CA/TR13` (C310126) |
| D2 | Buck Catch Diode (100 V, 5 A Schottky) | `SS510B` | SMB | **C7420368** | Extended | 547,940 (2026-12-29) | `SS510` (C65010) |
| L1 | 5 V Buck Inductor (15 µH, 6.25 A Irms / 10 A Isat) | `SRP1038A-150M` | SMD 10×10 mm | **C780183** | Extended | 150 (2026-12-29) | `FXL1040-150-M` (C475916) |
| L2 | 3.3 V Buck Inductor (3.3 µH, 3 A) | `FTC252012S3R3MBCA` | 1008 | **C5832373** | Extended | 224,820 | Any 3.3 µH >= 3 A Isat 1008 molded inductor |
| L3 | CAN FD Common-Mode Choke (51 µH) | `ACT45B-510-2P-TL003` | 4.5×3.2 mm | **C76584** | Extended | 51,410 | `ACT1210-510-2P-TL00` (C95572, stock 20,823) |
| L4 | 100BASE-T1 Common-Mode Choke (200 µH) | `DLW32MH201XK2L` | 3.2×2.5 mm | **C883600** | Extended | 4,930 (2026-12-29) | `ACT1210L-201-2P-TL00` (C131444) |
| D3, D7–D10 | Automotive Dual ESD (36 V, 8.6 pF) | `PESD2CANFD36LT-QR` | SOT-23 | **C7327370** | Extended | 332,692 | `PESD2CAN` (C2687131, 24 V, stock 552,626) |
| D5, D6, D18 | 3.3 V Bidirectional TVS | `PESD3V3S1BA` | SOD-323 | **C7472904** | Extended | 390,560 (2026-12-29) | `SMF3.3A` (C283866; ⚠ not a drop-in: SMF package (not SOD-323) and "A" suffix is unidirectional in SMF naming; verify footprint and polarity before use) |
| D4 | 100BASE-T1 ESD Diode | `PESD2ETH1G-TR` | SOT-23 (TO-236AB) | **C2594873** | Extended | 1,620 | `PESD2ETH-XR(TP)` (C54194964, stock 4,492); `PESD2ETH1GT-QR` (C20235764, no EasyEDA FP) |
| U7 | USB 2.0 ESD Protection | `USBLC6-2SC6` | SOT-23-6 | **C2827654** | Extended | 197,731 | `USBLC6-2SC6` (C2687116, stock 134,639) |
| Y1, Y2 | 25 MHz Crystal (12 pF, ±10 ppm) | `X322525MOB4SI` | SMD 3225 | **C9006** | **Basic** | 227,267 | `X322525MSB4SI` (C13740, stock 252,677) |
| FB1–FB3 | Ferrite Bead (600 Ω @ 100 MHz, 1.3 A) | `BLM18KG601SH1D` | 0603 | **C710379** | Extended | 26,331 | TI DP83TC812 Table 9-1 recommended part |
| F1 | Main Input Fuse (5 A, 63 V) | `12H1500C` | 1206 | **C2980745** | Extended | 4,120 | Littelfuse `0466005.NR` |
| F2 | the motor inverter (11-52 V LV supply) `+LV_IN` Fuse (3 A, 63 V) | `12H1300C` | 1206 | **C182445** | Extended | 103,180 | Littelfuse `0466003.NR` |
| J1 | 12 V / 24 V Power Input Terminal (18 A) | `WJ500V-5.08-2P` | 5.08 mm 2P | **C8465** | Extended | 253,265 | `XY2500V-D-5.08-2P` (C505788, stock 91,044) |
| J2 | the motor inverter (11-52 V LV supply) LV Harness Header (20-pin, 8.5 A) | `430452000` | Micro-Fit 3.0 2×10 | **C485576** | Extended | 516 | Molex `43045-2012` (vertical) |
| J3 | Motor-Sensor Pass-Through Header (12-pin) | `430451200` | Micro-Fit 3.0 2×6 | **C277636** | Extended | 4,745 (2026-12-29) | Molex `43045-1212` (vertical) |
| J7 | USB-C Service Receptacle (16-pin) | `TYPE-C-31-M-12` | SMD USB-C | **C165948** | Extended | 193,486 | Standard 16P USB 2.0 Type-C |
| J4 | ARM Cortex SWD Debug Header | `PZ127VS-12-10-H10-A38` | 1.27 mm 2×5 | **C2935458** | Extended | 77,175 | Any 2×5 1.27 mm Cortex debug header |

**5 V buck switching frequency:** `U2` (`TPS54360DDAR`) runs at **360 kHz**. Its `RT/CLK` pin (pin 4) is tied to `GND` through `R5` = **270 kΩ** (`0603WAF2703T5E`, `C22965`). Per TI SLVSBB4G §7.3.9, Equation 8 (p. 16), `f_sw (kHz) = 92417 / RT (kΩ)^0.991` = 92417 / 270^0.991 = **359.97 kHz**. Inverting Equation 7, `RT (kΩ) = 101756 / f_sw (kHz)^1.008`, gives 359.5 kHz.

**Q2 part verification (2026-12-29):** LCSC [C115990](https://www.lcsc.com/product-detail/C115990.html) is NCE **`NCE01P18K`**, a P-channel −100 V, −18 A TO-252-2L MOSFET (4,990 in stock on LCSC). NCE datasheet v2.0: pins are **1 = G, 2 = D/tab, 3 = S**, matching `Q2` on `Package_TO_SOT_SMD:TO-252-2`; VDS −100 V covers the 58.1 V TVS clamp; ID −18 A (−12 A at TC = 100 °C) covers the 0.5–1.5 A load and the 3 A `F2` fuse; RDS(on) ≤ 120 mΩ at VGS = −4.5 V and ≤ 100 mΩ at −10 V, VGS limit ±20 V, threshold −1 to −3 V. With `Q3` on, `R47`/`R48` (10 kΩ each) give VGS ≈ −4.5 V at 9 V input, and `D15` clamps VGS to about −12 V; with `Q3` off, `R47` holds VGS at 0 V.

*Basic passives used throughout: 100 nF 50 V (`C14663`), 47 µF 10 V (`C96123`), 10 nF 50 V (`C57112`), 6.8 nF 50 V (`C1631`), 0 Ω (`C21189`), 22 Ω (`C23345`), 330 Ω (`C23138`), 1 kΩ (`C21190`), 2.2 kΩ (`C4190`), 5.1 kΩ (`C23186`), 10 kΩ (`C25804`), 13 kΩ (`C22797`), 100 kΩ (`C25803`), 1 MΩ (`C22935`).*

---

## 5. Power Tree & Current Budget

| Rail | Source | Nominal Voltage | Rated Current | Estimated Board Load | Notes |
|---|---|---|---:|---:|---|
| `VBAT_RAW` / `VBAT_PROT` | Vehicle 12 V or 24 V via J1, F1 (5 A), D1, U1+Q1 | 9–36 V (60 V abs max) | 5.0 A (fused) | 0.7–1.8 A @ 12 V / 0.6–1.65 A @ 24 V | Reverse polarity & 5 kW load-dump protected |
| `+LV_IN_INV` | `VBAT_PROT` via F2 (3 A) | 11–36 V (inverter accepts 11–52 V) | 3.0 A (fused) | 0.5–1.5 A | Feeds the motor inverter (11-52 V LV supply) LV pins 1 & 18 directly |
| `+5V` | U2 (`TPS54360DDAR`, 360 kHz, 15 µH) | 5.004 V (`53.6k/10.2k`) | 3.5 A | ~0.35 A (U3 in + TCAN1044V 70 mA peak) | ~88–92% eff.; ~0.18 A from 12 V / ~0.09 A from 24 V |
| `+3V3` | U3 (`TPS562201DDCR`, 580 kHz, 3.3 µH) | 3.318 V (`33.2k/10.0k`) | 2.0 A | ~0.35 A (STM32H723 ~200 mA + DP83TC812 ~75 mA + LEDs/VIO ~40 mA) | >5× thermal & current headroom |
| `VDDA_MCU` | `+3V3` via FB1 (600 Ω @ 100 MHz) | 3.3 V | 1.3 A bead | <15 mA | Clean analog/VREF+ supply for STM32H723 |
| `VDDA_PHY` / `VDDMAC_PHY` | `+3V3` via FB2 / FB3 (600 Ω @ 100 MHz) | 3.3 V | 1.3 A bead | ~75 mA total (230 mW typ per TI SNLS654D) | Separate ferrite isolation per TI Table 9-1 |
| `ENCODER_PWR_5V` / `ENCODER_PWR_5V_OUT` | Pass-through from the motor inverter (11-52 V LV supply) pin 19 through `F3` (500 mA 33 V PTC) | 5.0 V (inverter-supplied) | Pass-through | External motor encoder | Decoupled by `C46` (100 nF) on J3.9; TVS `D22` on `ENCODER_PWR_5V` |

---

## 6. Net Naming Convention

- **Power rails:** `VBAT_RAW`, `VBAT_FUSED`, `VBAT_PROT`, `+LV_IN_INV`, `+5V`, `+3V3`, `VDDA_MCU`, `VDDA_PHY`, `VDDMAC_PHY`, `GND`, `CHASSIS_GND`.
- **the motor inverter (11-52 V LV supply) LV harness signals:** Prefix `INV_` for vehicle comms (`INV_CAN_H`, `INV_CAN_L`, `INV_ETH_P`, `INV_ETH_N`); `RES_*` / `EXT_RTD_*` / `EXT_GPIO_*` matching the inverter vendor Docs Rel 1.5 names verbatim.
- **MCU/PHY internal buses:** Functional prefix `ETH_RMII_*`, `ETH_MDIO`, `ETH_MDC`, `FDCAN1_*`, `UART3_*`, `USB_*`, `SWD*`.
- **Active-low signals:** Suffix `_N` (e.g., `ETH_PHY_RST_N`, `ETH_PHY_INT_N`).

---

## 7. the motor inverter (11-52 V LV supply) 20-Pin LV Pin Mapping (Docs Rel 1.5 §2.3.4)

`J2` (`43045-2000`, 2×10 Micro-Fit 3.0) maps **1-to-1** to the Hirose `LF13WBRB-20SD` receptacle on the motor inverter (11-52 V LV supply) (mating cable plug `LF13WBP-20P` or `LF13WBLP-20P`):

| Pin | the motor inverter (11-52 V LV supply) Signal (Docs §2.3.4) | Included Harness Color / Twisted Pair | Interface Board Net | Destination |
|---:|---|---|---|---|
| 1 | `+LV_IN` | Red (Red/Blue) | `+LV_IN_INV` | Protected 12 V/24 V feed via F2 (3 A) |
| 2 | `CAN_L` | Green (Yellow/Green) | `INV_CAN_L` | Sheet 4: `TCAN1044V-Q1` via CMC `L3` & ESD `D3` |
| 3 | `CAN_H` | Yellow (Yellow/Green) | `INV_CAN_H` | Sheet 4: `TCAN1044V-Q1` via CMC `L3` & ESD `D3` |
| 4 | `EXT_GPIO_0` | Purple (Black/Purple) | `EXT_GPIO_0_PIN` | Sheet 6 -> 1 kΩ + ESD -> MCU `PE2` |
| 5 | `EXT_GPIO_1` | White (White/Pink) | `EXT_GPIO_1_PIN` | Sheet 6 -> 1 kΩ + ESD -> MCU `PE3` |
| 6 | `GND` | Blue (Red/Blue) | `GND` | System LV ground |
| 7 | `GND` | Black (Black/Purple) | `GND` | System LV ground |
| 8 | `ETHERNET_N` | Brown (Brown/Gray) | `INV_ETH_N` | Sheet 5: `DP83TC812R-Q1` MDI- via 0 Ω `R31`, CMC `L4` |
| 9 | `RESOLVER_COS_P / ENCODER_A_P` | Pink-Gray (Pink-Gray/Blue-Red) | `RES_COS_P_ENC_A_P` | Sheet 7: Pass-through to `J3.3` + ESD `D8` |
| 10 | `EXT_RTD_P` | White-Green (White-Green/Green-Brown) | `EXT_RTD_P` | Sheet 7: Pass-through to `J3.7` + ESD `D10` |
| 11 | `EXT_GPIO_2` | Pink (White/Pink) | `EXT_GPIO_2_PIN` | Sheet 6 -> 1 kΩ + ESD -> MCU `PE4` |
| 12 | `RESOLVER_SIN_N / ENCODER_B_N` | Pink-White (Pink-Brown/Pink-White) | `RES_SIN_N_ENC_B_N` | Sheet 7: Pass-through to `J3.6` + ESD `D9` |
| 13 | `ETHERNET_P` | Gray (Brown/Gray) | `INV_ETH_P` | Sheet 5: `DP83TC812R-Q1` MDI+ via 0 Ω `R30`, CMC `L4` |
| 14 | `RESOLVER_SIN_P / ENCODER_B_P` | Pink-Brown (Pink-Brown/Pink-White) | `RES_SIN_P_ENC_B_P` | Sheet 7: Pass-through to `J3.5` + ESD `D9` |
| 15 | `RESOLVER_EXC_P / ENCODER_Z_P` | White-Gray (White-Gray/Gray-Brown) | `RES_EXC_P_ENC_Z_P` | Sheet 7: Pass-through to `J3.1` + ESD `D7` |
| 16 | `EXT_RTD_N` | Green-Brown (White-Green/Green-Brown) | `EXT_RTD_N` | Sheet 7: Pass-through to `J3.8` + ESD `D10` |
| 17 | `RESOLVER_COS_N / ENCODER_A_N` | Blue-Red (Pink-Gray/Blue-Red) | `RES_COS_N_ENC_A_N` | Sheet 7: Pass-through to `J3.4` + ESD `D8` |
| 18 | `+LV_IN` | White-Yellow (White-Yellow/Brown-Yellow) | `+LV_IN_INV` | Protected 12 V/24 V feed via F2 (3 A) |
| 19 | `ENCODER_POWER` (5 V) | Brown-Yellow (White-Yellow/Brown-Yellow) | `ENCODER_PWR_5V` → `F3` → `ENCODER_PWR_5V_OUT` | Sheet 7: Pass-through to `J3.9` + 100 nF `C46`; TVS `D22` before `F3` |
| 20 | `RESOLVER_EXC_N / ENCODER_Z_N` | Gray-Brown (White-Gray/Gray-Brown) | `RES_EXC_N_ENC_Z_N` | Sheet 7: Pass-through to `J3.2` + ESD `D7` |

---

## 8. CAN FD & 100BASE-T1 Engineering Notes

- **Classic CAN vs. CAN FD & J1939 Discrepancy:** the inverter vendor Docs Rel 1.5 (§1.3) and `avalanche.dbc` use **standard 11-bit classic CAN IDs** (e.g., `0x019` command packet, `0x202` DC current limit, `0x31C` external RTD). Although the inverter vendor product page mentions J1939, the published firmware documentation only implements standard 11-bit IDs and does not state a CAN bitrate or CAN FD mode. Using STM32H723 `FDCAN1` + `TCAN1044VDRQ1` (8 Mbps CAN FD, 3.3 V VIO) is **100% backward compatible** with classic CAN 2.0A (11-bit), classic 2.0B (29-bit J1939), and CAN FD if future firmware enables it.
- **CAN Bus Fault Protection & Split Termination:** `PESD2CANFD36LT-QR` (`D3`, C7327370) clamps at **47 V max**, giving **11 V margin** below `TCAN1044VDRQ1`'s **±58 V** bus-fault absolute maximum rating (TI SLLSF17D §6.1). Split termination uses **2512 1 W** `62 Ω` resistors (`R15`, `R16`, C2960732; 124 Ω total, within ISO 11898-2 118–130 Ω) + `4.7 nF 100 V` (`C33`), selectable via jumper `J5`, to withstand sustained 24 V bus-short heating (~2.4 W fault stress) far better than small 0603/1206 legs.
- **100BASE-T1 Clocking & Straps:** `DP83TC812RRHARQ1` is strapped to **RMII Leader Mode** (`MAC[2:0] = 011` via 2.49 kΩ pull-ups `R24`/`R25` on `RX_D0`/`RX_D1`, per TI SNLS654D Tables 7-19, 7-20, 7-24). Driven by a 25 MHz crystal (`Y2`), the PHY automatically outputs the **50 MHz RMII reference clock on Pin 23 (`RX_D3`)** into STM32H723 `PA1` (`ETH_RMII_REF_CLK`) through a 22 Ω series damping resistor (`R17`).
- **100BASE-T1 Leader/Follower & Layout:** `LED_0` (pin 35) defaults to **100BASE-T1 Follower** (internal pulldown, `R26` DNP) and is software-overrideable to Leader via MDIO register `0x1834[14]` (TI SNLS654D §7.4.11.1). During PCB layout, keep **no copper/plane under CMC `L4`** per TI SNLS654D §9.2.1.1 and route `MDI_BUS_P/N` as a 100 Ω differential pair.

---

## 9. Assumptions (Unverified in Public the inverter vendor Docs)

1. **`EXT_GPIO_0/1/2` electrical levels:** the inverter vendor Docs Rel 1.5 names pins 4, 5, and 11 as `EXT_GPIO_0/1/2` without publishing voltage thresholds or direction. Assumed 3.3 V logic; protected with 1 kΩ series current-limiting resistors (`R34–R36`) and bidirectional 3.3 V TVS clamps (`D5`, `D6`, `D18`) plus `BAT54S` clamps (`D19`–`D21`) to guard STM32H723 pins `PE2–PE4`.
2. **the motor inverter (11-52 V LV supply) internal CAN termination & bitrate:** Docs Rel 1.5 does not state whether the motor inverter (11-52 V LV supply) has an internal 120 Ω terminator or fixed bitrate. Jumper `J5` makes board-side termination configurable, and STM32H723 `FDCAN1` bitrate is firmware-configurable.
3. **100BASE-T1 Master/Slave role of the motor inverter (11-52 V LV supply):** Docs Rel 1.5 does not specify whether the motor inverter (11-52 V LV supply) boots as 100BASE-T1 Leader or Follower. Our PHY defaults to Follower with MDIO software override (`0x1834[14]`) and a DNP hardware Leader strap (`R26`), so either role works without a board respin.
4. **`ENCODER_POWER` (Pin 19) direction:** Assumed sourced by the motor inverter (11-52 V LV supply) (5 V) and passed through directly to motor connector `J3.9` through `F3` (500 mA 33 V PTC), with local 100 nF decoupling (`C46`) and TVS protection (`D22`) (not tied to the board's own `+5V` rail to prevent rail contention).
5. **USB-C service port power:** Configured as USB 2.0 Device-only (5.1 kΩ CC1/CC2 pull-downs) for diagnostics/flashing; board power comes from `J1` (12 V/24 V), not USB `VBUS`.

---

## 10. Authoritative Sources

- the motor inverter (11-52 V LV supply) Datasheet Rev 3 (Feb 2026): (inverter vendor Datasheet Rev 3; URL scrubbed for KDI-1 release)
- the motor inverter (11-52 V LV supply) Documentation Release 1.5 (Nov 13, 2026): (inverter vendor Documentation Release 1.5; URL scrubbed for KDI-1 release)
- STMicroelectronics `STM32H723xE/G` Datasheet (DS13313): `https://www.st.com/resource/en/datasheet/stm32h723vg.pdf`
- Texas Instruments `DP83TC812S-Q1 / DP83TC812R-Q1` Datasheet (SNLS654D, Rev July 2026): `https://www.ti.com/lit/ds/symlink/dp83tc812r-q1.pdf`
- Texas Instruments `TCAN1044-Q1` Datasheet (SLLSF17D, Rev March 2025): `https://www.ti.com/lit/ds/symlink/tcan1044-q1.pdf`
- Texas Instruments `LM74700-Q1` Datasheet (SNOSD17G, Rev Dec 2020): `https://www.ti.com/lit/ds/symlink/lm74700-q1.pdf`
- Texas Instruments `TPS54360` Datasheet (SLVSBB4G, Rev June 2018): `https://www.ti.com/lit/ds/symlink/tps54360.pdf`
- LCSC `C115990` / NCE `NCE01P18K` datasheet v2.0: https://www.lcsc.com/product-detail/C115990.html ; https://datasheet.lcsc.com/datasheet/pdf/9b478d86a7f944b6bdc94d64667ac51a.pdf?productCode=C115990
- HRO `TYPE-C-31-M-12` drawing (LCSC `C165948`): https://datasheet.lcsc.com/datasheet/pdf/9e56b777c022540fcce7c7f67825f55e.pdf?productCode=C165948
- Corrected §4 parts, LCSC listings checked 2026-12-29: https://www.lcsc.com/product-detail/C277636.html (`J3`), https://www.lcsc.com/product-detail/C780183.html (`L1`), https://www.lcsc.com/product-detail/C152050.html (`D1`), https://www.lcsc.com/product-detail/C883600.html (`L4`), https://www.lcsc.com/product-detail/C7420368.html (`D2`), https://www.lcsc.com/product-detail/C7472904.html (`D5`, `D6`, `D18`)
- Texas Instruments `TPS562201 / TPS562208` Datasheet (SLVSD91D, Rev Sept 2024): `https://www.ti.com/lit/ds/symlink/tps562201.pdf`


---

## Rev B Changes (2026-12-28 — Addressing Independent Review of Rev A)

All **5 board-killers (B1–B5)**, **10 should-fixes (M1–M10)**, and **6 nice-to-haves (R1–R6)** from `REVIEW_revA.md` have been resolved in **Rev B (v2.0)**. KiCad 9.0.2 ERC (`kicad-cli sch erc --severity-all`) passes with **0 errors, 0 warnings**, zero suppressions, and **0 zero-stock JLCPCB parts**.

### Board-Killers Fixed (B1–B5)

| ID | Sheet | Issue in Rev A | Rev B Fix & Verification |
|---|---|---|---|
| **B1** | 01 | `Q3` (`2N7002`, SOT-23) used `Q_NMOS_GDS` (1:G, 2:D, 3:S), swapping S & D so body diode kept `Q2` permanently ON. | Created `kdi1_local:Q_NMOS_GSD` (**1:G, 2:S, 3:D** matching SOT-23 `2N7002` `C8545`). `Q3.1=LV_EN_G`, `Q3.2=GND`, `Q3.3=LV_DRV_D`. |
| **B2** | 02 | `U2` (`TPS54360`) EN pin reached 8.42 V typ / 8.54 V max at 58.1 V TVS clamp vs 8.4 V abs max (TI SLVSBB4G §6.1). | Added **5.6 V Zener `D17` (`BZT52C5V6`, `C173406`, SOD-123, stock 336,845; alt `BZT52C5V6S` `C2932766`)** from `BUCK5V_EN` to `GND` per TI SLVSBB4G §7.3.7. Clamps `V_EN` to **5.32–5.88 V** (< 8.4 V abs max with >2.5 V margin). At 58.1 V, Zener current = `(58.1 - 5.6)/523k - 5.6/84.5k = 34 µA` (<0.2 mW). UVLO turn-on remains ~8.5 V (`V_EN = 1.25 V`, well below 5.6 V Zener knee). |
| **B3** | 04 | `L3` (`ACT45B-510-2P`, 4.5×3.2 mm) used 9.5 mm `WE-SL2` footprint with mismatched pad numbers. | Verified TDK `ACT45B-510-2P-TL003` official datasheet PDF (p. 3: no polarity, Winding 1 = pins 1–2, Winding 2 = pins 4–3; land pattern outer span 5.9 mm, inner gap 3.0 mm, vertical pitch 1.8 mm). Created local 4-pad footprint `kdi1_local:L_CommonMode_TDK_ACT45B_4532` in `kdi1_local.pretty`. |
| **B4** | 05 | `L4` (`ACT1210L-201-2P`) was assigned 2-pad `L_1210_3225Metric`, dropping pins 3 & 4. | Switched `L4` to **Murata `DLW32MH201XK2L` (`C883600`, stock 4,930; TI SNLS654D Table 9-2 recommended; alt `ACT1210L-201-2P-TL00` `C131444`)**. Verified Murata datasheet PDF (p. 3: 3.2×2.5 mm, no polarity, Winding 1 = 1–2, Winding 2 = 4–3). Created local 4-pad footprint `kdi1_local:L_CommonMode_Murata_DLW32MH_3225`. |
| **B5** | 07 | `J3.9` supplied `ENCODER_PWR_5V` (LV GND ref) but `J3.10` was `CHASSIS_GND` (1 MΩ ∥ 4.7 nF to GND), leaving encoder with no DC return. | Upgraded `J3` to **12-pin Molex Micro-Fit 3.0 `430451200` (`C277636`, stock 4,776; alt `43045-1212`)**: Pin 9 = `ENCODER_PWR_5V_OUT`, **Pin 10 = `GND`** (solid DC return), **Pin 11 = `CHASSIS_GND`** (separate cable shield), Pin 12 = NC. |

### Should-Fixes Resolved (M1–M10)

| ID | Sheet | Rev B Fix & Datasheet / LCSC Verification |
|---|---|---|
| **M1** | 01 | Replaced unidirectional `5.0SMDJ36A` with bidirectional **`5.0SMDJ36CA` (`C152050`, SMC, ±36 V standoff, 58.1 V clamp, 5 kW, stock 8,020; alt `SMDJ36CA/TR13` `C310126`, stock 24,571)**. Reverse battery up to −36 V is now blocked cleanly by `U1`/`Q1` without blowing `F1`. |
| **M2** | 01 | Replaced incomplete SO-8L `SQJ461EP` with **`NCE01P18K` (`C115990`, TO-252-2, −100 V, −18 A, 100 mΩ max @ −10 V / 120 mΩ max @ −4.5 V, stock 5,015; alt `IRFR9120N` `C5342378`, stock 1,783)** on complete 3-pin `Q_PMOS_GDS` (1:G, 2:D/Tab, 3:S). Zero unconnected pads. |
| **M3** | 01 | Upgraded `R48` (10 kΩ) from 0603 (0.1 W) to **1206 250 mW `1206W4F1002T5E` (`C17902`, JLCPCB Basic, stock 1,607,076)**. Peak dissipation at 58.1 V = 212 mW (< 250 mW); steady-state max at 47.0 V OV cutoff = `(47-12)^2 / 10k = 122.5 mW` (< 50% derating). |
| **M4** | 01, 02 | Upgraded `D2` to **100 V 5 A Schottky `SS510B` (`C7420368`, SMB, stock 550,212; alt `SS510` `C65010`, stock 266,395)** and `Q2` to **−100 V `NCE01P18K`** (41.9 V margin above 58.1 V clamp). Added **hardware 47.05 V overvoltage cutoff** (`U8` TI AEC-Q100 `TL431AQDBZRQ1` `C97741`, stock 14,590, alt `C105255`, pinout 1=K, 2=REF, 3=A per TI SGLS302G p. 3; `R50=100k`, `R53=5.6k` -> `V_OV = 2.495 × (1 + 100/5.6) = 47.05 V` -> `Q6` `MMBT3906` `C7420354` -> `Q5` `2N7002` `C8545` clamps `LV_EN_G` to <0.01 V via `R51=10k`), guaranteeing `+LV_IN_INV` disconnects 5.0 V below the motor inverter's 52 V LV max. *(Superseded values: current design uses `R53` = 5.9 kΩ (`C23071`); see Rev C rB-M1 and "Hardware OV Cutoff".)* |
| **M5** | 01 | Replaced `IRFR120N` (210 mΩ) with **Infineon `BSC093N15NS5` (`C454270`, PG-TDSON-8 `TDSON-8-1`, 150 V, 9.3 mΩ, 87 A, stock 8,740; alt `BSC190N15NS3G` `C114175`)** with all 5 pins connected (1–3:S, 4:G, 5:D). Dissipation at 3 A drops from 1.9–3.6 W to **84 mW**. |
| **M6** | 05 | Added **100 Ω 1% series resistor `R52` (`0603WAF1000T5E`, `C22775`, Basic)** between `Y2.1`/`C41` (`PHY_XI_XTAL`) and `U6.5` (`PHY_XI`) per TI SNLS654D Table 5-1. |
| **M7** | 08 | Buffered `D14`/`R44` (`ETH_LNK_GRN`) with a high-Z **`2N7002` (`Q4`, `C8545`, Basic, `Q_NMOS_GSD`)** gated by `PHY_LED0`. Populating `R26` (2.49 kΩ Leader strap) now sees zero LED DC loading. |
| **M8** | 06 | Replaced 36 V TVS `D5/D6` with **3.3 V TVS `PESD3V3S1BA` (`D5, D6, D18`, `C7472904`, SOD-323, stock 390,874; alt `SMF3.3A` `C283866`)** + 1 kΩ series `R34–R36` + **`BAT54S` (`D19, D20, D21`, `C7420333`)** dual-Schottky clamps to `+3V3`/`GND` on `MCU_EXT_GPIO_0/1/2` (honoring STM32H723 DS13313 Table 10 0 mA FT positive injection limit; assumes 3.3 V GPIO logic). Added **5.0 V TVS `SMF5.0A` (`D22`, `C193402`, SOD-123F, stock 341,259; alt `SMF5.0CA` `C145764`)** on `ENCODER_PWR_5V`. |
| **M9** | 01, 03, 04, 05 | Replaced all 0-stock parts: `C5, C33, C45` -> **`AC0603KRX7R0BB472` (`C327158`, stock 107,614; alt `C282077`)**; `J5` -> **`PZ254V-11-02P` (`C492401`, stock 493,304; alt `C2691446`)**; `SW1` -> **`TS-1187A-B-A-B` (`C318884`, Basic, stock 586,665)**. |
| **M10** | 08 | Replaced right-angle `C42453953` on `J8` with vertical **`PZ254V-11-04P` (`C2691448`, stock 749,477; alt `C492403`, stock 55,910)** matching `PinHeader_1x04_P2.54mm_Vertical`. |

### Nice-to-Haves Applied (R1–R6)

| ID | Sheet | Rev B Implementation |
|---|---|---|
| **R1** | 02 | Lowered `TPS54360` `f_sw` from 600 kHz to **360 kHz** via `R5` = **270 kΩ (`0603WAF2703T5E`, `C22965`, stock 251,449)**: `f_sw = (101756 / 270)^(1/1.008) = 360 kHz`, giving `t_on(58.1 V) = 239 ns` (vs 135 ns typ min). Increased `L1` to **15 µH 3 A RMS / 4 A Isat `FXL0630-150-M` (`C177243`, stock 122,007; alt `SWPA8040S150MT` `C16853`)** (`ΔI_L ≈ 0.85 A` at 36 V, 24% of 3.5 A max). Existing `R8=13k / C11=6.8nF / C12=39pF` compensation with `2 × 47 µF` caps maintains >55° phase margin at 360 kHz. *(Superseded inductor: current `L1` is Bourns `SRP1038A-150M` (`C780183`, 15 µH); see Rev C rB-R1.)* |
| **R2** | 05 | Added **2.2 µF bulk capacitors `C48` and `C49` (`CL10A225KP8NNNC`, `C1607`)** on `VDDA_PHY` and `VDDMAC_PHY`. |
| **R3** | 04 | Tied `R14` (10 kΩ) from `CAN_STB` to **`+3V3`** so `TCAN1044V` powers up in Standby until firmware drives `PD2` LOW. |
| **R4** | 08 | Kept **22 Ω** (`R39, R40`, Basic `C23345`) on USB D+/D− as standard EMI damping / series tuning pads (can be stuffed 0 Ω `C21189` on bring-up if eye margin favors it). |
| **R5** | 07 | Added **500 mA 33 V resettable PTC `F3` (`1206L050/33NR`, `C19193043`, 1206, stock 115,332; alt `SMD1206P050TF` `C70059`)** in series with `ENCODER_PWR_5V` -> `ENCODER_PWR_5V_OUT`. |
| **R6** | Doc | Documented the J2 (the motor inverter (11-52 V LV supply) LV) and J3 (Motor Sensor) adapter harness pinouts below. |

### J2 & J3 Adapter Harness Reference (R6)

**J2 (Board Molex Micro-Fit 3.0 20P `430452000`) ↔ the motor inverter (11-52 V LV supply) Hirose `LF13WBRB-20SD` (1:1 pin mapping per Docs Rel 1.5 §2.3.4):**
- Pins 1, 18: `+LV_IN_INV` (18–20 AWG, twisted with GND pins 6, 7)
- Pins 3, 2: `INV_CAN_H` / `INV_CAN_L` (120 Ω twisted pair)
- Pins 13, 8: `INV_ETH_P` / `INV_ETH_N` (100 Ω 100BASE-T1 UTP)
- Pins 4, 5, 11: `EXT_GPIO_0/1/2` (3.3 V assumed; verify with the inverter vendor before enabling)
- Pins 15/20, 9/17, 14/12, 10/16, 19: Resolver/Encoder + RTD + 5 V Encoder Supply (routed cleanly through board to J3)

**J3 (Board Molex Micro-Fit 3.0 12P `430451200`) ↔ Motor Sensor Harness:**
- Pins 1/2: `RES_EXC_P / N` (or `ENC_Z_P / N`) — twisted pair
- Pins 3/4: `RES_COS_P / N` (or `ENC_A_P / N`) — twisted pair
- Pins 5/6: `RES_SIN_P / N` (or `ENC_B_P / N`) — twisted pair
- Pins 7/8: `EXT_RTD_P / N` (PT100/PT1000) — twisted pair
- Pin 9: `ENCODER_PWR_5V_OUT` (500 mA PTC-protected 5 V from the motor inverter (11-52 V LV supply) Pin 19)
- Pin 10: `GND` (dedicated LV DC return for encoder 5 V supply)
- Pin 11: `CHASSIS_GND` (overall braided cable shield termination)
- Pin 12: `NC` (spare / keying)


---

## Rev C Changes (v2.1, 2026-12-28 — Closing Rev B Review Item `rB-M1`)

| ID | Sheet | Rev C Fix & Verification |
|---|---|---|
| **rB-M1** | 01 | Added positive-feedback hysteresis resistor **`R57 = 150 kΩ`** (`0603WAF1503T5E`, `C22807`, JLCPCB Basic, stock 934,977; alt `160 kΩ` `C22813`) from `OV_FAULT` (`Q6.3`) to `OV_REF` (`U8.2`), retrimmed **`R53 = 5.9 kΩ`** (`0603WAF5901T5E`, `C23071`, stock 107,145; alt `5.6 kΩ` Basic `C23189`), and added noise-filter capacitor **`C50 = 10 nF 50 V X7R`** (`0603B103K500NT`, `C57112`, Basic, stock 6,895,485) across `R53`. |
| **rB-R1** | 02 | Upgraded `L1` to **Bourns `SRP1038A-150M`** (`C780183`, **AEC-Q200**, 15 µH, **6.25 A Irms**, **10 A Isat**, 45 mΩ, stock 382; alt `FXL1040-150-M` `C475916`, 6.5 A Irms / 7.0 A Isat, stock 14,467) on built-in footprint `Inductor_SMD:L_Bourns_SRP1038C_10.0x10.0mm`. Supports TPS54360's full 3.5 A output with >2.5× saturation margin. |
| **rB-R2** | 04 | Added explicit pad-numbering clarification to `kdi1_local.pretty/L_CommonMode_TDK_ACT45B_4532.kicad_mod` `(descr ...)`: pads 1–4 are numbered clockwise (TL/TR/BR/BL) vs TDK's counterclockwise drawing; the choke is non-polarized and windings run TL–TR and BL–BR. |
| **rB-R3** | 08 | Kept `R39, R40 = 22 Ω` (Basic `C23345`) on USB D+/D− as bring-up tuning pads (swappable to 0 Ω `C21189` if needed). |

### `rB-M1` Hysteresis Circuit Math (`U8` = TI `TL431AQDBZRQ1`, SGLS302G)

- **Drive levels at `OV_FAULT` (`Q6` `MMBT3906` collector, pulled down by `R56 = 10 kΩ`):**
  - Untripped (`U8` OFF, `Q6` OFF): `V(OV_FAULT) = 0.0 V` (source impedance `R56 = 10 kΩ` to GND).
  - Tripped (`U8` ON, `Q6` saturated from `+5V`): `V(OV_FAULT) ≈ +5.0 V − V_EC(sat) ≈ +4.85 V` (low-Z).
- **Feedback polarity:** Connecting `R57 = 150 kΩ` from `OV_FAULT` to `OV_REF` (`2.495 V`) is **positive feedback**: when tripped, `OV_FAULT` rises to `+4.85 V` and injects `(4.85 − 2.495) / 150 kΩ = +15.7 µA` into `OV_REF`, latching `U8` ON until `VBAT_PROT` drops by `ΔV_hys`. (Note: a 1–2.2 MΩ resistor on `R50 = 100 kΩ` would give only 0.22–0.48 V hysteresis because `ΔV_hys ≈ V_high × R50 / R57`; sizing `R57 = 150 kΩ` delivers the target **3.13 V** band.)
- **Exact nodal thresholds (`R50 = 100 kΩ`, `R53 = 5.9 kΩ`, `R56 = 10 kΩ`, `R57 = 150 kΩ`, `V_REF = 2.495 V` typ):**
  - **Rising trip:** `V_trip = V_REF + R50 × (V_REF/R53 + V_REF/(R57 + R56) + I_REF)`
    - At `I_REF = 2 µA` (typ): **46.54 V**
    - At `I_REF = 4 µA` (max, SGLS302G §6.5): **46.74 V** (+0.20 V shift)
    - Worst-case across ±1% `V_REF` (2.470–2.520 V), ±1% resistors, `I_REF = 0–4 µA`: **45.02–48.11 V at 25 °C** (always ≥ 3.89 V below the motor inverter's 52 V LV max). Corrected from the earlier 45.2–48.1 V, which used the typical `I_REF` = 2 µA for the lower bound. In rev D, `R56` is effectively **9.615 kΩ** (`R56 ∥ (R58 + R59)` = 10 kΩ ∥ 250 kΩ) for the rising trip; see "Hardware OV Cutoff: Worst-Case Release".
  - **Falling release:** `V_rel = V_REF + R50 × (V_REF/R53 + I_REF − (4.85 − V_REF)/R57)`
    - At `I_REF = 2 µA` (typ): **43.41 V**
    - At `I_REF = 4 µA` (max): **43.61 V**
  - **Hysteresis band:** **`ΔV_hys = 3.13 V`** (eliminates `Q2` chatter and linear-region dwell during ISO 16750-2 5b load-dump decay or inductive load disconnection).
- **Noise filter `C50 = 10 nF`:** `R_th = R50 ∥ R53 ∥ R57 = 5.39 kΩ` → `f_c = 2.95 kHz` (`τ = 54 µs`).

---

## Rev D Changes (v2.2, 2026-12-28 — Firmware Readback Telemetry & Doc Cleanup)

1. **`OV_FAULT_MCU` hardware OV trip readback (`U4` Pin 86 / `PD5`, `EXTI5`):**
   - `OV_FAULT` (Q6 collector: 0 V idle, ~4.85 V tripped with `R56 = 10 kΩ` to GND) is divided by **`R58 = 100 kΩ 1%`** (0603, `0603WAF1003T5E`, LCSC **C25803**, Basic) over **`R59 = 150 kΩ 1%`** (0603, `0603WAF1503T5E`, LCSC **C22807**, Basic) with **`C51 = 10 nF 50 V`** (0603, `0603B103K500NT`, LCSC **C57112**, Basic) RC noise filter (`τ = 0.60 ms`).
   - **Scaling:** `150 / (100 + 150) = 0.600` -> `2.91 V` nominal at `OV_FAULT = 4.85 V` (above STM32H723 `V_IH = 2.31 V` and `≤ 3.30 V` even if `+5V` reaches `5.50 V`).
   - **Hysteresis impact check:** Adding `R58 + R59 = 250 kΩ` in parallel with `R56 = 10 kΩ` changes Q6's collector load from `10.00 kΩ` to `9.615 kΩ` (+3.8% collector current: `0.505 mA` vs `0.485 mA`). With Q6 (`MMBT3906`, `hFE ≥ 100`) driven by `~0.4 mA` base current (`R54 = 2.2 kΩ`, `R55 = 10 kΩ`), Q6 remains deep in saturation (`ΔV_CE(sat) < 2 mV`), shifting `V_high` by `< 0.04%` and the `3.13 V` hysteresis window (`46.54 V` trip / `43.41 V` release) by `< 0.001 V` (negligible).
   - **MCU pin:** `PD5` (Pin 86, `EXTI5`), avoiding EXTI collisions with `PB0` (`EXTI0`, `ETH_PHY_INT_N`) and `PE2–PE4` (`EXTI2–4`, `EXT_GPIO_0..2`).

2. **`LV_OUT_SENSE` switched `+LV_IN_INV` readback (`U4` Pin 30 / `PA6`, `ADC12_INP3`):**
   - Tapped **post-`F2`** on `+LV_IN_INV` using the identical topology as `VBAT_SENSE`: **`R60 = 100 kΩ 1%`** (`C25803`, Basic), **`R61 = 5.1 kΩ 1%`** (`0603WAF5101T5E`, LCSC **C23186**, Basic), **`C52 = 100 nF 50 V`** (`C14663`, Basic), and **`D23 = BAT54S`** (SOT-23, LCSC **C7420333**, Extended, alt `C408389`) clamping to `+3V3`/`GND`.
   - **Scaling:** `5.1 / 105.1 = 0.04853` (`0.58 V` @ 12 V, `1.16 V` @ 24 V, `2.91 V` @ 60 V max).
   - **MCU pin:** `PA6` (Pin 30, `ADC12_INP3` fast channel per STM32H723VG DS13313 Table 10), free of ETH RMII, FDCAN, USB, SWD, and HSE conflicts.
   - **Zero new BOM part types** added; all 7 new components reuse existing Rev C LCSC parts.

3. **Documentation fix:** Corrected stale `SQJ461EP` -> `NCE01P18K (C115990)` and `IRFR120N` -> `BSC093N15NS5 (C454270)` references in the block diagram, §3.1, and §4.

---

---

## PCB Layout & Fabrication Note (Rev D)

### Board Geometry & JLCPCB 4-Layer Stackup
- **Dimensions**: 110.0 mm × 75.0 mm, 2.0 mm rounded corners, 4× M3 `CHASSIS_GND` mounting holes (`H1–H4`) at `(5.5, 5.5)`, `(104.5, 5.5)`, `(5.5, 69.5)`, `(104.5, 69.5)`.
- **Stackup**: JLCPCB **`JLC04161H-7628`** (1.6 mm nominal, 1 oz outer `0.035 mm`, 0.5 oz inner `0.0152 mm`, 7628 prepreg `0.2104 mm` `Er = 4.4`, core `1.065 mm` `Er = 4.6`, ENIG finish).
  - Source: [JLCPCB PCB Capabilities](https://jlcpcb.com/capabilities/pcb-capabilities) and [JLCPCB Controlled Impedance Stackups](https://jlcpcb.com/impedance).
- **Layer Assignment**:
  - `F.Cu` (L1): All 175 footprints (top-side assembly only), deliberately scripted high-current power paths, both buck converters' tight SW/hot loops, impedance-controlled coupled differential pairs, 25 MHz crystals, and low-speed signal routing.
  - `In1.Cu` (L2): Solid, uninterrupted `GND` reference plane with NPTH cutouts around `J2/J3/J7` alignment bosses and automatic `0.60 mm` clearance to `CHASSIS_GND`.
  - `In2.Cu` (L3): Non-overlapping dedicated power pours (`+LV_IN_INV`, `VBAT_PROT`, `+5V`, `+3V3`) + `GND` fill.
  - `B.Cu` (L4): Secondary low-speed signal routing.
- **Design Rules (`kdi1.kicad_pro`)**:
  - Default: `0.15 mm` clearance, `0.18 mm` track (`0.127 mm` min), `0.60/0.30 mm` vias (JLCPCB 4L min: `0.09/0.09 mm`, `0.15 mm` drill).
  - `Power_HV`: `0.25 mm` clearance (`VBAT_*`, `LV_SW_OUT`, `+LV_IN_INV`, `BUCK5V_SW`).
  - `Power_LV`: `0.20 mm` clearance (`+5V`, `+3V3`, `BUCK3V3_SW`).
  - `Chassis`: `0.60 mm` clearance (`CHASSIS_GND`), with chassis-isolated GND stitching vias (`>= 6.0 mm` from `CHASSIS_GND` pads).

### Critical Deliberately Scripted Routing Summary
- **Input Power & Switched `+LV_IN_INV` (IPC-2152 sized for 1 oz outer)**:
  - `VBAT_RAW` (`J1.1 -> F1.1`): `2.50 mm` on `F.Cu`.
  - `VBAT_FUSED` (`F1.2 -> Q1.1/2/3`, `F1.2 -> D1.1`): `1.80 mm` on `F.Cu`.
  - `VBAT_PROT` (`Q1.5 -> Q2.3` & `U2` input): `1.00–1.50 mm` on `F.Cu` + multi-via `0.70/0.30 mm` stitch into `In2.Cu` `VBAT_PROT` plane.
  - `LV_SW_OUT` (`Q2.2 -> F2.1`): `1.80 mm` on `F.Cu`.
  - `+LV_IN_INV` (`F2.2 -> J2.1` + `J2.18`): `1.60 mm` on `F.Cu` + `In2.Cu` `+LV_IN_INV` plane.
- **Buck Converters (TI Datasheet Hot-Loop & Short SW)**:
  - `U2` (TPS54360 5 V): `BUCK5V_SW` `W = 1.50 mm`, `U2.8 -> L1.1 = 7.26 mm`, `D2` catch diode tap `6.39 mm` (`D2 = SS510B`, SMB, `C7420368`).
  - `U3` (TPS562201 3.3 V): `BUCK3V3_SW` `W = 0.80 mm`, `U3.2 -> L2.1 = 3.79 mm`, `BUCK3V3_VBST` direct `0.25 mm` trace to `C15.1`.
- **Controlled-Impedance Coupled Differential Pairs (`F.Cu` over solid `In1.Cu` GND)**:
  - **90 Ω USB 2.0** (`W = 0.233 mm`, `S = 0.155 mm`): `USB_CON` (`3.52 / 2.43 mm`, `dL = 1.09 mm`), `USB_ESD` (`2.55 / 2.55 mm`, `dL = 0.00 mm`), `USB_MCU` (`12.30 / 12.05 mm`, `dL = 0.25 mm`).
  - **100 Ω 100BASE-T1** (`W = 0.172 mm`, `S = 0.155 mm`): `PHY_TRD` (`2.09 / 3.66 mm`, `dL = 1.57 mm`), `T1_AC_CMC` (`3.64 / 3.69 mm`, `dL = 0.05 mm`), `T1_MDI_BUS` (`3.63 / 3.63 mm`, `dL = 0.00 mm`).
  - **120 Ω CAN FD** (`W = 0.150 mm`, `S = 0.300 mm`): `CAN_TVS_J2` (`6.22 / 6.91 mm`, `dL = 0.69 mm`).
- **25 MHz Crystals**: `Y1` (`HSE_IN`/`HSE_OUT`) directly North of `U4.12/13` with load caps `C28/C29` and adjacent GND vias; `Y2` directly East of `U6.4/5`.

### Rev D BOM & Verified JLCPCB CPL
- **BOM (`fab/kdi1_jlcpcb_bom.csv`)**: 175 components total — 166 populated with verified LCSC part numbers (including Rev D additions `C51=C57112`, `C52=C14663`, `D23=C7420333`, `R58/R60=C25803`, `R59=C22807`, `R61=C23186`, all JLCPCB Basic except `D23`), excluding 5 DNP (`R2, R26, R32, R33, J6`, marked DNP in the schematic and PCB) and 4 mounting holes (`H1–H4`).
- **CPL (`fab/kdi1_jlcpcb_cpl.csv`)**: 161 top-side SMD placements (excludes 5 DNP, 5 TH `J1/J2/J3/J5/J8`, and 4 mounting holes `H1–H4`). Generated using the EasyEDA pad-fit verified table `/home/box/agent-data/pcb/assistant-2/kdi1-cpl/rotation_table.csv` (Mid Y = Y-up):
  - **Applied origin offsets**: `Q2` (TO-252, `C115990`, `dx = -1.843 mm`), `J7` (USB-C, `C165948`, `dy = -1.571 mm` KiCad / `+1.571 mm` CPL Mid Y).
  - **Flagged for JLCPCB DFM placement preview before ordering**:
    - `D4` (`PESD2ETH1G-TR`, `C2594873`, SOT-23): **VERIFIED at `180°`** (`0.0 mm` offset) via EasyEDA pad-fit (`TO-236AB_L2.9-W1.3-P0.95-LS2.3-BR`; matches verified `D23`).
    - `D23` (`BAT54S`, `C7420333`, SOT-23) and Rev D 0603 passives `C51, C52, R58–R61`: **VERIFIED via EasyEDA pad-fit** (`180°` for `D23` and `0°` for 0603; see `fab/cpl_flags.txt`).
    - `J7` (`TYPE-C-31-M-12`, `C165948`): **VERIFIED at `0°`**, correction 0°; see "J7 USB-C CPL Rotation" below.
    - Also inspect `Q2`, `U3` (`180°` `-BR`) vs `U1/U7` (`270°` `-BL`), `Q1`, and `J4` in JLCPCB preview.

### Current DRC Status & Handoff for Cleanup / Review
- **Schematic ERC (`kicad-cli sch erc --severity-all`)**: **0 errors, 0 warnings**.
- **PCB DRC (`kicad-cli pcb drc --schematic-parity --severity-all`)**:
  - **0 schematic parity issues**, **0 courtyard overlaps**, **0 solder mask bridges**, **0 hole clearance errors**, **0 via diameter errors**.
  - **0 errors on all deliberately scripted critical nets** (input power, `+LV_IN_INV`, both bucks, USB, 100BASE-T1, CAN FD, HSE crystal).
  - **Remaining items for Design's final DRC cleanup pass** (all confined to the low-speed autorouted RMII/PHY cluster around `U6` + `CAN_STB`): **53 errors** (35 clearance, 15 shorting items, 3 track crossings) and **2 unconnected items** (`+3V3` stub via, `PHY_CRS_DV` `R18.1 -> U6.15`), plus 15 benign warnings (7 dangling vias, 4 silkscreen edge clearance, 2 silkscreen over copper, 1 silkscreen overlap, 1 hole-to-hole). **Do not send to fab until Design closes these 53 errors + 2 unconnected items to 0/0/0 and Review issues PASS.**


---

## Layout Closure (KDI-1 Rev D)

### Baseline vs Final DRC Summary
Command: `kicad-cli pcb drc --schematic-parity --severity-all --format json`

| Metric | Baseline (`drc_baseline.json`) | Final (`drc_final.json`) | Delta |
|---|---:|---:|---:|
| **Errors (total)** | **54** | **0** | **-54** |
| — `clearance` | 35 | 0 | -35 |
| — `shorting_items` | 16 | 0 | -16 |
| — `tracks_crossing` | 3 | 0 | -3 |
| **Unconnected items** | **2** | **0** | **-2** |
| **Schematic parity** | **0** | **0** | 0 |
| **Warnings (total)** | **15** | **9** (3 after finishing pass) | **-6** (-12) |
| — `via_dangling` | 7 | 6 (0 after finishing pass) | -1 (-7) |
| — `silk_edge_clearance` | 4 | 3 | -1 |
| — `silk_over_copper` | 2 | 0 | -2 |
| — `silk_overlap` | 1 | 0 | -1 |
| — `hole_to_hole` | 1 | 0 | -1 |

Baseline source snapshot copied read-only from Hardware Lead's rev D working project in `/home/box/agent-data/pcb/assistant-1/` (pre-rename) at stable mtimes (`.kicad_pcb` `2026-12-28 11:18:05 +0500`, `DESIGN_NOTE.md` / BOM `2026-12-28 11:18:42 +0500`).

### Approach & Reproducibility
- All edits are scripted in `fix_rmii.py` (using KiCad 9 `pcbnew` Python API) so they replay deterministically on top of `gen_pcb.py` output (baseline preserved outside the deliverable in `/home/box/agent-data/pcb/assistant-2/kdi1-archive/`). `gen_pcb.py` itself was not modified.
- **Locked constraints verified intact:** 4-layer `JLC04161H-7628` stackup (1.6 mm, 1 oz outer / 0.5 oz inner), solid `In1.Cu` GND reference plane (zero signal tracks routed on `In1.Cu` or `In2.Cu`), 110×75 mm outline and 4× M3 mounting holes, all components on `F.Cu`, impedance-controlled trace widths (USB 90 Ω `0.233 mm`, T1 100 Ω `0.172 mm`, CAN 120 Ω `0.150 mm`), power trace widths, buck hot loops/SW nodes (`U2/L1/D2`, `U3/L2`), crystals (`Y1`, `Y2`), `CHASSIS_GND/GND` separation (`R1//C5`), CMC keepouts (`L3`, `L4`), and all `.kicad_pro` netclasses/design rules (no rules loosened).

### Summary of Layout Changes (`fix_rmii.py`)
1. **Targeted clearance fixes (locked trace widths preserved):**
   - `VBAT_PROT` at `U2.2`: stepped `1.00 mm` trace south to `y=47.865 mm` to clear `U2.1 (BUCK5V_BOOT)`.
   - `MDI_P_PRE` (100BASE-T1): rerouted `0.172 mm` trace around both `MDI_M_PRE` vias to restore clearance.
   - `J7` USB-C fanout (`USB_DP_CON`, `USB_DM_CON` at `0.233 mm`, `USB_VBUS`, `USB_CC2`): staggered escape vias clear of `J7` pads, `U7` pads, and adjacent `GND` via.
   - `USB_DP` / `USB_DM` (`0.233 mm`): shifted `USB_DM` vias to `(65.50, 58.25)` and `(71.00, 56.85)` and jogged `USB_DP` clear of `R40.2` and `U4.69`.
   - `HSE_IN`: nudged horizontal segment `y=38.65 -> 38.53 mm` clear of `GND` via `@(69.00, 39.125)` without moving crystal `Y1`.
2. **Silkscreen cleanup (eliminated 4 warnings):**
   - Nudged reference labels `J1`, `Y1`, and `Y2` clear of board edge, solder mask, and `C28/C29/C41/C42` silkscreen.
3. **2-layer A* reroute (`F.Cu` / `B.Cu` only, 0.10 mm grid, 0.165 mm clearance target, 0.60/0.30 mm vias):**
   - Ripped up 944 autorouted tracks/vias across 17 nets and rerouted cleanly:
     - RMII/PHY signals: `PHY_CRS_DV` (20.82 mm), `PHY_50M_CLK` (15.11 mm), `ETH_RMII_CRS_DV` (8.48 mm), `PHY_RXD0` (21.03 mm), `ETH_RMII_RXD0` (10.27 mm), `PHY_RXD1` (38.23 mm), `ETH_RMII_TX_EN` (21.81 mm), `ETH_RMII_TXD0` (23.41 mm), `ETH_RMII_TXD1` (23.49 mm — TX bus matched within 1.7 mm), `ETH_MDC` (8.40 mm), `ETH_MDIO` (59.01 mm), `PHY_PIN9_21` (29.86 mm), `PHY_LED0` (64.54 mm), `VDDMAC_PHY` (78.37 mm).
     - Other affected nets: `VBAT_SENSE` (75.40 mm), `VDDA_MCU` (47.12 mm), `USB_CC1` (14.58 mm), `CAN_STB` (75.28 mm).
   - Removed the unconnected `+3V3` stub via at `D23.2 @(28.63, 26.88)` (outside the `In2.Cu +3V3` pour) and routed `D23.2 (+3V3)` cleanly to the `+3V3` network (26.19 mm).
4. **Zone refill:** executed `pcbnew.ZONE_FILLER` across all copper zones and re-verified DRC clean (0 errors, 0 unconnected, 0 parity).

### Remaining Warnings — Individual Justifications
After DRC closure 9 warnings remained, all pre-existing (none introduced by `fix_rmii.py`). In the pre-review finishing pass the 6 dangling vias were deleted (none connected to an inner-layer zone), leaving 3 waived warnings:

1. **6× `via_dangling` — DELETED in finishing pass** (pre-existing scripted power fanout vias outside their `In2.Cu` pour boundary; history below):
   - `Via [+3V3] @(39.50, 67.00)`, `Via [+3V3] @(34.13, 69.50)`, `Via [+3V3] @(36.13, 65.00)`: connected on `F.Cu` only; all `+3V3` pads are fully connected (0 unconnected items). Harmless stub vias from the baseline power fanout; left untouched to avoid altering locked power layout.
   - `Via [+5V] @(48.00, 48.58)`, `Via [+5V] @(45.00, 48.58)`: connected on `F.Cu` only inside the `U2`/`+5V` buck area; left untouched per locked buck constraint.
   - `Via [VBAT_PROT] @(25.25, 26.30)`: connected on `F.Cu` only in the locked input protection stage; net is fully connected.
2. **3× `silk_edge_clearance` on `J7` — WAIVED (Hardware Lead) (USB-C receptacle at bottom board edge `y = 75.00 mm`):**
   - `J7` `F.Silkscreen` outline segments at `(57.80, 73.00)`, `(57.80, 74.90)`, and `(67.20, 73.00)` sit `0.04 mm` from `Edge.Cuts` (vs `0.15 mm` rule). Standard for edge-mounted USB-C connectors whose front lip overhangs the board edge; JLCPCB automatically clips silkscreen outside the board outline during CAM processing.

### JLCPCB Manufacturing Capabilities Check
Verified against JLCPCB's published capabilities (`https://jlcpcb.com/capabilities/pcb-capabilities`, 4-layer FR-4 standard PCB):

| Parameter | KDI-1 Rev D Design | JLCPCB 4L Capability | Status |
|---|---|---|---|
| Layer count / stackup | 4L `JLC04161H-7628`, 1.6 mm, 1 oz / 0.5 oz | Supported standard controlled-impedance 4L stackup | PASS |
| Min trace width / spacing | `0.14 mm` (5.5 mil) min routed / `0.15 mm` (5.9 mil) clearance | `0.09 mm` (3.5 mil) min 4L trace/space (`0.127 mm` / 5 mil no-surcharge) | PASS |
| Min via drill / diameter | `0.30 mm` drill / `0.60 mm` pad (`0.15 mm` annular ring) | `0.15 mm` min drill / `0.25 mm` pad (`0.30 mm` drill / `0.45 mm` pad standard) | PASS |
| Min hole-to-hole / copper-to-edge | `0.25 mm` hole-to-hole / `0.30 mm` copper-to-edge | `0.25 mm` / `0.30 mm` | PASS |
| Board dimensions | 110 × 75 mm | Within standard FR-4 limits (max 400 × 500 mm) | PASS |

### Fab Outputs (`fab/`, generated by `gen_kdi1_fab.py`)
- `fab/kdi1_gerbers.zip` — 16 files: all 4 copper layers (`F.Cu, In1.Cu, In2.Cu, B.Cu`), solder masks, solder pastes, silkscreens, `Edge.Cuts`, separate `kdi1-PTH.drl` and `kdi1-NPTH.drl` Excellon drills, `kdi1-PTH-drl_map.pdf`, `kdi1-NPTH-drl_map.pdf`, and `kdi1-job.gbrjob` (unpacked copies also in `fab/gerbers/`).
- `fab/kdi1_jlcpcb_bom.csv` — 166 populated components across 77 unique BOM lines (`Comment, Designator, Footprint, LCSC Part #`), excluding 5 DNP parts (`J6, R2, R26, R32, R33`), mechanical mounting holes (`H1–H4`), and any blank-LCSC rows (R2).
- `fab/kdi1_jlcpcb_cpl.csv` — 161 top-side SMD placements with verified EasyEDA rotation & offset corrections from `kdi1_rotation_table.csv` (this folder).
- `fab/cpl_flags.txt` — placement preview flags: `D4` (`PESD2ETH1G-TR`, `C2594873`) **verified 180°** via EasyEDA pad-fit (M2), `D23` verified 180°, `C51, C52, R58–R61` verified 0°; `J7` **verified 0°** (pad-fit, `+1.571 mm` Mid Y). No placed SMD part lacks a rotation row.
- `fab/kdi1_layers.pdf` — 6-page multipage PDF (`F.Cu, In1.Cu, In2.Cu, B.Cu, F.Silkscreen, Edge.Cuts`).
- `fab/kdi1_3d_top.png`, `fab/kdi1_3d_bottom.png` — 1600×1100 headless 3D renders.

### Vendor-Name Scrub
Source-level rename completed in the pre-review finishing pass: project, sheet, library, net, `J2` value, silkscreen text and Gerber `%TF.ProjectId` (`kdi1`). A case-insensitive search for the old vendor/product strings over the project, `fab/` and the unzipped Gerbers returns no matches.

### RMII Timing & Routed Length Audit

Measured directly on `kdi1.kicad_pcb` (4-layer 1.6 mm board; via spans budgeted at `1.60 mm/via`):

| RMII Signal | PHY-side Net (planar / vias) | MCU-side Net (planar / vias) | Total Planar | Total incl. Vias | Skew vs `REF_CLK` (planar) |
|---|---|---|---:|---:|---:|
| **`REF_CLK`** | `PHY_50M_CLK` (15.11 mm / 2) | `ETH_RMII_REF_CLK` (15.50 mm / 0) | **30.61 mm** | **33.81 mm** | **0.00 mm (ref)** |
| **`CRS_DV`** | `PHY_CRS_DV` (20.95 mm / 2) | `ETH_RMII_CRS_DV` (8.48 mm / 0) | **29.43 mm** | **32.63 mm** | −1.18 mm |
| **`RXD0`** | `PHY_RXD0` (21.03 mm / 6) | `ETH_RMII_RXD0` (10.27 mm / 2) | **31.30 mm** | **44.10 mm** | +0.69 mm |
| **`RXD1`** | `PHY_RXD1` (38.23 mm / 5) | `ETH_RMII_RXD1` (13.12 mm / 2) | **51.35 mm** | **62.55 mm** | +20.74 mm |
| **`TXD0`** | — | `ETH_RMII_TXD0` (23.41 mm / 2) | **23.41 mm** | **26.61 mm** | −7.20 mm |
| **`TXD1`** | — | `ETH_RMII_TXD1` (23.49 mm / 2) | **23.49 mm** | **26.69 mm** | −7.12 mm |
| **`TX_EN`** | — | `ETH_RMII_TX_EN` (21.81 mm / 2) | **21.81 mm** | **25.01 mm** | −8.80 mm |

- **Timing assessment (50 MHz RMII, `T = 20.0 ns`, `t_su = 4 ns`, `t_h = 2 ns`):** Max planar skew relative to `REF_CLK` is `+20.74 mm` (`RXD1`), corresponding to `~125 ps` flight-time skew (`< 0.7%` of the 20 ns clock period; even including via spans `+28.74 mm` is `~175 ps`). Every individual net segment is `< 39 mm` and `RXD1` combined planar length is `51.35 mm` (`~310 ps` total flight time) — left untouched as margin exceeds 10×.
- **Waiver (Hardware Lead, 2026-12-28):** `RXD1` total planar length 51.35 mm exceeds the 50 mm review threshold by 1.35 mm. Waived, not rerouted: the +20.74 mm (~125 ps) skew vs `REF_CLK` is negligible against the RMII 4 ns setup / 2 ns hold window at 50 MHz. fab/ was subsequently regenerated after the Hardware Review respin (M1–M3, R1–R4; see below).

### Hardware Review Respin (M1–M3, R1–R4)

Scripted deterministically in `fix_review_revD.py` on top of the archived pre-review board (`/home/box/agent-data/pcb/assistant-2/kdi1-archive/kdi1_pre_review_fixes.kicad_pcb`). All locked constraints (4L `JLC04161H-7628` stackup, 110×75 mm outline & M3 holes, power widths, buck loops `U2/L1/D2` & `U3/L2`, crystals `Y1/Y2`, `R1//C5` chassis split, and `U6/L4/J2` positions) were preserved intact.

- **M1 — 100BASE-T1 differential pair (`MDI_P_PRE/M_PRE`, `MDI_BUS_P/M`, `INV_ETH_P/N`):**
  - Ripped up and re-routed continuously on `F.Cu` over solid `In1.Cu` GND at the locked **0.172 mm width / 0.155 mm gap** (0.327 mm pitch, 100 Ω target), **0 vias**, zero `In2.Cu` split crossings.
  - Added a 4-layer copper void (`RULE_AREA` keepout on `F.Cu/In1.Cu/In2.Cu/B.Cu`, `x = 57.90..60.50`, `y = 20.85..22.15`) directly under CMC `L4` per TI SNLS654D §9.2.1.1.
  - Repositioned small passives (`C43/C44`, `R30/R31`, `D4`, `R32/R33`, and common-mode termination `R28/R29/C45/R27`) for planar zero-via symmetric routing through PHY → AC caps → CMC → ESD → `J2`.
- **M2 — `D4` swapped to verified AEC-Q101 100BASE-T1 ESD diode (`PESD2ETH1G-TR`, LCSC `C2594873`):**
  - `PESD2ETH1GT-QR` (`C20235764`) returns 404 on the EasyEDA API, leaving its rotation unverifiable by pad-fit. Swapped to **Nexperia `PESD2ETH1G-TR`** (LCSC **`C2594873`**, live LCSC stock 1,620 on 2026-12-28).
  - **Datasheet evidence** (`https://datasheet.lcsc.com/datasheet/pdf/abba82a9c4beea0ecf2ec42c8f852924.pdf?productCode=C2594873`): AEC-Q101 qualified, OPEN Alliance 100BASE-T1 & 1000BASE-T1 compliant, `Vt1 = 100 V min`, `Cd < 2 pF`, identical `TO-236AB` (SOT-23) dual common-cathode pinout (pins 1 & 2 = line cathodes, pin 3 = common cathode to `CHASSIS_GND`).
  - **EasyEDA pad-fit evidence** (`https://easyeda.com/api/products/C2594873/components?version=6.4.19.5`, footprint `TO-236AB_L2.9-W1.3-P0.95-LS2.3-BR`): EasyEDA local pads `1=(+1.050,+0.950)`, `2=(+1.050,-0.950)`, `3=(-1.050,0.000)` vs KiCad `SOT-23` pads `1=(-0.938,-0.950)`, `2=(-0.938,+0.950)`, `3=(+0.938,0.000)` → **exact `180°` rotation, `0.0 mm` offset** (consistent with verified `D23`). Updated in `05_eth_100baset1.kicad_sch`, `kdi1.kicad_pcb`, `kdi1_rotation_table.csv`, and `fab/cpl_flags.txt`.
- **M3 — Silkscreen sizing:** Every visible `F.Silkscreen` reference designator (24 labels) and board text (`KDI-1 REV D | JLC04161H-7628 4L`) resized to **`≥ 1.00 mm` height and `≥ 0.15 mm` stroke** (verified minimum across board: `1.000 mm / 0.150 mm`), with `J2`, `J3`, and `U3` refdes nudged cleanly for 0 silk-over-pad and 0 silk-overlap DRC warnings.
- **R1 — USB 90 Ω & CAN FD:**
  - `USB_DP` / `USB_DM` re-routed on `F.Cu` as a continuously coupled 90 Ω pair (**0.233 mm width / 0.155 mm gap**), **0 vias** on both lines.
  - `INV_CAN_L` `B.Cu` segment shifted west to `x = 37.80 mm` so it stays strictly west of the `In2.Cu +3V3/GND` split at `x = 38.80 mm` (no split crossing); CAN pair remains coupled at `0.150 / 0.300 mm`.
- **R2 — JLCPCB BOM filtering:** Updated `gen_kdi1_fab.py` to exclude `H1–H4` and any blank-LCSC rows from `fab/kdi1_jlcpcb_bom.csv` (now **166 populated components across 77 unique BOM lines**, 0 blank LCSC rows, 0 mechanical holes).
- **R3 — `Q2` thermal vias & `CHASSIS_GND`:**
  - Confirmed `Q2` tab (pad 2, `LV_SW_OUT`) has no `In2.Cu LV_SW_OUT` plane; added **4 thermal vias** (`0.30/0.60 mm`, `LV_SW_OUT`) directly under/adjacent to the tab connecting to two `B.Cu LV_SW_OUT` thermal pours (`y = 6.60..9.00` and `10.50..12.10`, preserving `B.Cu CHASSIS_GND` clearance).
  - Widened 6 open `CHASSIS_GND` perimeter/return trunk segments to **`1.50 mm`** without touching the `R1//C5` `GND/CHASSIS_GND` separation.
- **R4 — Stock Watch List:** Added below.

#### High-Speed Differential Pair Length, Skew & Via Audit (Post-Respin)

| Interface / Segment | P / H / DP Net | N / L / DM Net | Width / Gap (mm) | Layers | P Length (mm) | N Length (mm) | Skew (mm) | Vias (P / N) |
|---|---|---|---:|---|---:|---:|---:|---:|
| **100BASE-T1 PHY → AC caps** | `PHY_TRD_P` | `PHY_TRD_M` | 0.172 / 0.155 | `F.Cu` | 6.00 | 5.66 | **0.34** | **0 / 0** |
| **100BASE-T1 AC caps → CMC** | `MDI_P_PRE` | `MDI_M_PRE` | 0.172 / 0.155 | `F.Cu` | 2.46 | 2.46 | **0.00** | **0 / 0** |
| **100BASE-T1 CMC → R30/R31 (main trunk)** | `MDI_BUS_P` | `MDI_BUS_M` | 0.172 / 0.155 | `F.Cu` | 3.46 | 3.46 | **0.00** | **0 / 0** |
| **100BASE-T1 `MDI_BUS` ESD stub (trunk → `D4`)** | `MDI_BUS_P` | `MDI_BUS_M` | 0.172 | `F.Cu` | 8.20 | 8.20 | **0.00** | **0 / 0** |
| **100BASE-T1 `MDI_BUS` DNP `J6` stub (`D4` → `R32/R33`)** | `MDI_BUS_P` | `MDI_BUS_M` | 0.172 | `F.Cu` | 3.98 | 4.02 | **0.04** | **0 / 0** |
| **100BASE-T1 `MDI_BUS` CM stub (`R32/R33` → `R27/R28`)** | `MDI_BUS_P` | `MDI_BUS_M` | 0.172 | `F.Cu` | 4.37 | 4.37 | **0.00** | **0 / 0** |
| **100BASE-T1 `MDI_BUS` total net copper** | `MDI_BUS_P` | `MDI_BUS_M` | 0.172 | `F.Cu` | 20.01 | 20.05 | **0.04** | **0 / 0** |
| **100BASE-T1 R30/R31 → J2** | `INV_ETH_P` | `INV_ETH_N` | 0.172 / 0.155 | `F.Cu` | 21.89 | 21.89 | **0.00** | **0 / 0** |
| **USB 2.0 FS (90 Ω)** | `USB_DP` | `USB_DM` | 0.233 / 0.155 | `F.Cu` | 13.02 | 8.61 | 4.41‡ | **0 / 0** |
| **CAN FD (120 Ω)** | `INV_CAN_H` | `INV_CAN_L` | 0.150 / 0.300 | `F.Cu/B.Cu` | 37.24 | 25.53 | 11.71 | 3 / 2 |

Every 100BASE-T1 segment pair and stub pair is matched to **`≤ 0.34 mm`** (well inside the `≤ 1.00 mm` requirement) with **0 vias** on `F.Cu` over solid `In1.Cu` GND.  
‡ USB 2.0 Full-Speed (12 Mbps) allows up to ~150 mm skew; 4.41 mm (~27 ps) is negligible.

#### Stock Watch List (R4 — Checked 2026-12-28 on LCSC)

| Ref | MPN | LCSC | Stock Note (2026-12-28) | Alternate (from §4 / Verified) |
|---|---|---|---|---|
| **Q2** | `NCE01P18K` (P-CH −100 V, −18 A, TO-252-2) | **C115990** | EasyEDA API earlier reported **356**; live LCSC page reported **4,992** on 2026-12-28 and **4,990** on 2026-12-29 — re-check before ordering | `IRFR9120N` (**C5342378**), as listed in §4 and the schematic |
| **U6** | `DP83TC812RRHARQ1` (100BASE-T1 PHY) | **C3225810** | Live LCSC stock **374** — low-volume single-source automotive PHY; reserve early | `DP83TC812S-Q1` / authorized distributor (TI, Mouser, DigiKey) if LCSC depletes |
| **L1** | `SRP1038A-150M` (15 µH power inductor) | **C780183** | Live LCSC stock **157** — low stock | **`FXL1040-150-M` (`C475916`)**, live LCSC stock **13,815** (already named in §4) |

#### Post-Respin Verification Results
- **ERC (`erc_final.json`):** **0 errors, 0 warnings**.
- **DRC (`drc_final.json`):** **0 errors, 0 unconnected, 0 schematic parity issues, 3 warnings** (only the 3 waived `J7` `silk_edge_clearance` warnings).

### J7 USB-C CPL Rotation

**`J7` (`TYPE-C-31-M-12`, `C165948`): CPL rotation = 0°, correction = 0°.** The existing `fab/kdi1_jlcpcb_cpl.csv` row `J7,62.5000mm,-69.4290mm,Top,0` is correct and unchanged.

- **KiCad:** `Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12` is on top at (62.50, 71.00) mm, rotation 0°. The signal pads are on the −Y side (y = 66.955 mm); the mating opening faces the bottom board edge (y = 75.00 mm).
- **Datasheet:** HRO TYPE-C-31-M-12 drawing, [LCSC copy](https://datasheet.lcsc.com/datasheet/pdf/9e56b777c022540fcce7c7f67825f55e.pdf?productCode=C165948), "RECOMMEND P.C.B LAYOUT (COMPONENT SIDE)": signal pads at the top and PCB edge at the bottom. Left to right the pads are A1/B12, A4/B9, B8, A5, B7, A6, A7, B6, A8, B5, B4/A9, B1/A12. `A1` is therefore the leftmost signal pad, as in KiCad and EasyEDA.
- **LCSC/EasyEDA:** The saved EasyEDA footprint for C165948, `USB-C_SMD-TYPE-C-31-M-12_1` (https://easyeda.com/api/products/C165948/components?version=6.4.19.5; JLCEDA/EasyEDA Official Library), retrieved 2026-12-28, has the same pad order. The eight individual signal pads A5–A8 and B5–B8 match the current PCB exactly at 0° (RMS 0.000 mm), and the combined A1/B12, A4/B9, B4/A9 and B1/A12 pads are on the same sides. EasyEDA's origin is 1.571 mm toward the signal pads, giving CPL Y = −(71.000 − 1.571) = −69.429 mm. Rotating 180° at the same CPL position gives an RMS error of 5.453 mm and would turn the opening inward.
- **Conflicting source:** The generic footprint-pattern rule in the [community JLCKicadTools rotation table](https://github.com/matthewlai/JLCKicadTools/blob/master/jlc_kicad_tools/cpl_rotations_db.csv) gives 180° for this footprint (rechecked 2026-12-29). It is overridden by the part-specific pad comparison, which agrees with the Hardware Review Rev D2 check.
- JLCPCB's online placement preview was not used for this check; the orientation is resolved from the data above.

### Open Items Before Ordering
1. **Partially closed — JLCPCB placement preview.** **J7 rotation is CLOSED:** CPL 0°, no correction (see "J7 USB-C CPL Rotation"); still glance at `J7` (0°) and `D4` (180°) in the JLCPCB preview at order time and recheck live stock (L1 SRP1038A-150M had 150 pcs on 2026-12-29). Still inspect `D4`, `D23`, `C51/C52/R58–R61`, `Q2`, `U3`, `U4`, and `U6` in JLCPCB's interactive placement preview as the standard order-time check (see `fab/cpl_flags.txt`).
2. **Closed — Vendor-name scrub:** complete at source level (see Pre-Review Finishing Pass Summary); `rg` over the project, `fab/` and unzipped Gerbers returns no matches.
3. **Closed — Hardware Review sign-off:** **PASS on 2026-12-28 (PKT)** for the KDI-1 Rev D respin (JLCPCB 4-layer, `JLC04161H-7628`): 0 blockers, 0 must-fix, 1 recommended (confirm live JLCPCB stock and glance at the placement preview at order time).
4. **Pending re-review of this change — Hardware Review:** documentation changes of 2026-12-29 (Q2 stock watch list, §4 parts table and other design-note corrections, J7 rotation documentation). The 2026-12-28 PASS applies to the design before these changes.


---

## Pre-Review Finishing Pass Summary

- **Source-level rename to KDI-1:** Renamed project files (`kdi1.kicad_pro/sch/pcb/prl`), sheet `06_inverter_lv_io.kicad_sch`, local libraries (`kdi1_local.kicad_sym`, `kdi1_local.pretty`), nets (`+LV_IN_INV`, `INV_CAN_H/L`, `INV_ETH_P/N`), `J2` value (`INV_LV_20P`), and `F.Silkscreen` text (`"KDI-1 REV D | JLC04161H-7628 4L"`). Gerber `%TF.ProjectId` now exports cleanly as `kdi1`.
- **Verified LCSC fields populated on schematic symbols:** `R58, R60 = C25803`, `R59 = C22807`, `R61 = C23186`, `C51 = C57112`, `C52 = C14663`, `D23 = C7420333` (all 7 verified via EasyEDA API).
- **Dangling vias cleaned:** Deleted all 6 pre-existing single-layer dangling power vias (`+3V3` at `(39.50, 67.00)`, `(34.125, 69.50)`, `(36.125, 65.00)`; `+5V` at `(48.00, 48.575)`, `(45.00, 48.575)`; `VBAT_PROT` at `(25.25, 26.30)`) plus their dead-end stub tracks after confirming none connected to any inner plane pour.
- **Final checks after zone refill:**
  - **ERC (`erc_final.json`):** **0 errors, 0 warnings**
  - **DRC (`drc_final.json`):** **0 errors, 0 unconnected, 0 schematic parity, 3 waived warnings** (edge-mount `J7` `silk_edge_clearance` at `0.04 mm` from `Edge.Cuts`).

---

## Hardware OV Cutoff: Worst-Case Release

KDI-1 Rev D. Circuit: `U8` TI `TL431AQDBZRQ1` shunt reference used as the overvoltage comparator on `VBAT_PROT`, which drives `Q6` (`MMBT3906`) and `Q5` (`2N7002`). `Q5` clamps `LV_EN_G` and turns off the high-side switch that feeds `+LV_IN_INV`. The motor inverter accepts an LV supply of 11–52 V.

Calculated by Hardware Lead's `ov_worstcase.py`; its output is saved in `ov_worstcase_output.txt`. Both are kept in Hardware Lead's working notes folder and are not part of this deliverable.

### 1. Circuit as built (rev D netlist)

The netlist was exported with `kicad-cli sch export netlist` from the rev D schematic, sheet 01.

| Element | Connection | Value |
|---|---|---|
| `R50` | `VBAT_PROT` → `OV_REF` | 100 kΩ |
| `R53` | `OV_REF` → `GND` | 5.9 kΩ |
| `C50` | `OV_REF` → `GND` | 10 nF (AC only, ignored at DC) |
| `U8` | REF = `OV_REF`, A = `GND`, K = `OV_TRIG_N` | TL431AQDBZRQ1 |
| `R54` | `+5V` → `OV_TRIG_N` | 2.2 kΩ |
| `R55` | `OV_TRIG_N` → `Q6` base | 10 kΩ |
| `Q6` | emitter `+5V`, collector `OV_FAULT` | MMBT3906 |
| `R56` | `OV_FAULT` → `GND` | 10 kΩ |
| `R57` | `OV_FAULT` → `OV_REF` (positive feedback) | 150 kΩ |
| `R58` / `R59` (rev D) | `OV_FAULT` → `OV_FAULT_MCU` → `GND`, `C51` 10 nF on `OV_FAULT_MCU`, `OV_FAULT_MCU` → `U4` PD5 | 100 kΩ / 150 kΩ |

Rev D adds the `R58`/`R59` readback divider. PD5 is configured as an input (EXTI5), so it is high-Z. The divider therefore loads `OV_FAULT` with `R58 + R59 = 250 kΩ` to GND while the circuit is untripped.

### 2. Formula check (nodal analysis)

At the switching threshold, `V(OV_REF) = V_REF`, and `I_REF` flows into the `U8` REF pin. KCL at `OV_REF`:

```
(V_IN − V_REF)/R50 + (V_F − V_REF)/R57 = V_REF/R53 + I_REF
V_IN = V_REF + R50 · [ V_REF/R53 + (V_REF − V_F)/R57 + I_REF ]
```

`V_F` is the voltage on `OV_FAULT`, and `V_IN` is `VBAT_PROT`.

**Rising trip (untripped).** `Q6` is off, so `OV_FAULT` is a passive node. `R57` feeds it from `OV_REF`, and `R_PD` pulls it to GND:
`V_F = V_REF · R_PD / (R57 + R_PD)`, so `(V_REF − V_F)/R57 = V_REF/(R57 + R_PD)`.

```
V_trip = V_REF + R50 · [ V_REF/R53 + V_REF/(R57 + R_PD) + I_REF ]
```

- Rev C: `R_PD = R56`. This matches the documented formula exactly.
- **Rev D: `R_PD = R56 ∥ (R58 + R59)` = 10 kΩ ∥ 250 kΩ = 9.615 kΩ.** The documented formula still uses `R56`, so for rev D it needs this correction. The numerical effect is tiny: +3.7 mV on the nominal trip.

**Falling release (tripped).** `Q6` is saturated, so `OV_FAULT` is held at `V_OH` by a low-impedance source. `R56`, `R58` and `R59` do not set `V_F` in this state.

```
V_rel = V_REF + R50 · [ V_REF/R53 + I_REF − (V_OH − V_REF)/R57 ]
```

This matches the documented formula, with `V_OH` = 4.85 V. **The release formula is correct and needs no change.**

**Hysteresis (same board, same components at trip and release):**

```
ΔV_hys = V_trip − V_rel = R50 · [ V_REF/(R57 + R_PD) + (V_OH − V_REF)/R57 ]
```

`I_REF` and `R53` cancel out of the hysteresis.

The script checks the closed form against a direct nodal solve, and the two agree.

### 3. Parameter limits and basis

| Parameter | Min | Typ | Max | Basis |
|---|---:|---:|---:|---|
| `V_REF` | 2.470 V | 2.495 V | 2.520 V | **Verified** in TI SGLS302G (rev May 2020), §6.6 "Electrical Characteristics: TL43xA-Q1": VREF 2470 / 2495 / 2520 mV at 25 °C, VKA = VREF, IKA = 10 mA. The local copy is `datasheets/tl431-q1.pdf`. |
| `I_REF` | 0 µA | 2 µA | 4 µA | SGLS302G §6.6: typ 2 µA, max 4 µA. No minimum is specified, so 0 is used as the lower bound. |
| Resistors | −1 % | nom | +1 % | 1 % parts (`0603WAF…`) |
| `V_OH` | 4.70 V | 4.85 V | 4.95 V | See below |

**`V_OH` basis.** The design note gives `V_OH ≈ +5V − V_EC(sat) ≈ 4.85 V`. The `+5V` rail is set by `U2` TPS54360 with `R6` = 53.6 kΩ and `R7` = 10.2 kΩ. With VFB = 0.8 V, that gives 5.004 V nominal. TPS54360 specifies VFB = 0.792–0.808 V (±1 %, SLVSBB4G). With ±1 % feedback resistors, the rail spans about 4.91–5.10 V. `Q6` carries about 0.5 mA of collector current when tripped. The 4.70–4.95 V window therefore assumes `V_EC(sat)` of roughly 0.05–0.4 V. I did not check the `Q6` saturation voltage against the MMBT3906 datasheet, so treat this window as an assumption. Because `dV_rel/dV_OH = −R50/R57 = −0.667`, every 0.1 V that `V_OH` goes above 4.95 V lowers the release point by 0.067 V.

**Temperature.** The 2.470–2.520 V limits apply at 25 °C. SGLS302G §6.6 also gives `VI(DEV)`, the VREF deviation over −40 to 125 °C, as 14 mV typ and 34 mV max (peak-to-peak). It gives `II(DEV)` as 0.8 µA typ and 2.5 µA max. Section 5 gives a conservative sensitivity run that includes these.

### 4. Results (rev D, 25 °C corner sweep)

| Quantity | Min | Typ | Max |
|---|---:|---:|---:|
| Rising trip `V_trip` | **45.02 V** | 46.55 V | **48.11 V** |
| Falling release `V_rel` | **41.85 V** | 43.41 V | **45.05 V** |
| Hysteresis `ΔV_hys` (same board) | **2.97 V** | 3.13 V | 3.27 V |

For comparison, rev C (`R_PD = R56`) gives a trip of 45.02–48.11 V and a hysteresis of at least 2.97 V. The rev D readback divider changes nothing at the 10 mV level.

Extreme corners:
- Trip min: `V_REF` 2.470, `I_REF` 0, `R50` −1 %, `R53` +1 %, `R_PD` +1 %, `R57` +1 %.
- Trip max: `V_REF` 2.520, `I_REF` 4 µA, `R50` +1 %, `R53` −1 %, `R_PD` −1 %, `R57` −1 %.
- Release min: `V_REF` 2.470, `I_REF` 0, `R50` −1 %, `R53` +1 %, `R57` −1 %, `V_OH` 4.95 V.
- Release max: `V_REF` 2.520, `I_REF` 4 µA, `R50` +1 %, `R53` −1 %, `R57` +1 %, `V_OH` 4.70 V.

With `V_OH` fixed at 4.85 V, the release range is 41.92–44.95 V.

#### Margins

| Check | Value |
|---|---|
| Max trip below the motor inverter's 52 V LV maximum | 52.00 − 48.11 = **3.89 V** |
| Min release above the 24 V system's highest normal operating voltage | 41.85 − 32.00 = **9.85 V** |
| Min hysteresis on any single board | **2.97 V** |

The 32 V figure is an assumption. It is the top of the 24 V system range (18–32 V) given in design note §3.1. Because the lowest release is well above 32 V, the cutoff always releases once the bus returns to its normal 24 V range. It cannot stay latched off during normal 24 V operation.

The minimum trip (45.02 V) is 0.02 V below the maximum release (45.05 V). These two extremes belong to **different boards**, so this is not negative hysteresis. Every individual board keeps at least 2.97 V of hysteresis. It does mean that one board's release point can sit slightly above another board's trip point. That is acceptable, because both stay inside 41.9–48.1 V, between the 32 V normal maximum and the 52 V inverter limit.

### 5. Temperature-inclusive sensitivity (conservative)

This run widens `V_REF` to 2.436–2.554 V (the 25 °C limits ± the 34 mV `VI(DEV)` max) and `I_REF` to 0–6.5 µA (4 µA + the 2.5 µA `II(DEV)` max). It is conservative, because `VI(DEV)` is a peak-to-peak span.

| Quantity | Min | Max |
|---|---:|---:|
| Trip | 44.40 V | 49.01 V |
| Release | 41.23 V | 45.94 V |
| Hysteresis (same board) | 2.97 V | — |

The margins are still positive: the max trip is 2.99 V below 52 V, and the min release is 9.23 V above 32 V.

### 6. Documented trip worst case: 45.2–48.1 V

- **Max 48.1 V: confirmed** (48.11 V for rev C, 48.11 V for rev D).
- **Min 45.2 V: corrected to 45.02 V.** Re-running the documented formula with `I_REF` = 2 µA gives 45.217 V. With `I_REF` = 0 it gives 45.019 V. The documented lower bound therefore used the typical `I_REF` of 2 µA instead of the 0–4 µA range it cites. The correction does not change any conclusion. The minimum trip stays far above 32 V, and the maximum trip stays 3.89 V below 52 V.

The documented typical values are confirmed: trip 46.54 V (rev C) and release 43.41 V. The rev D trip is 46.55 V.

### 7. Firmware note

PD5 (`OV_FAULT_MCU`) must stay an input. If firmware drove PD5 high as a push-pull output at 3.3 V while the cutoff is untripped, `OV_FAULT` would be pulled up through `R58`. The nominal trip would then drop to about 46.36 V (−0.18 V). That is still inside the worst-case window, but it is not an intended operating mode.

---

## Decisions & Assumptions (KDI-1 Rev D)

KDI-1 (Kestrel Drive Interface) rev D is the vehicle-side interface board for the motor inverter (LV supply range 11–52 V). The inverter-side nets are `+LV_IN_INV`, `INV_CAN_H/L` and `INV_ETH_P/N`, and the inverter LV I/O is on sheet `06_inverter_lv_io`.

| # | Item | Decision / assumption | Rationale | How to verify |
|---:|---|---|---|---|
| 1 | Functional-safety level | Rev D is QM, with no ASIL claim. It keeps the documented safety features: the hardware OV cutoff with hysteresis, `LV_EN` default OFF, `OV_FAULT_MCU` readback on PD5, and `LV_OUT_SENSE` readback on PA6. | `Q2` is a single point of failure: a D-S short leaves the LV feed to the motor inverter stuck on. There is also no independent watchdog. ASIL D, or the firmware team's ASIL B(D) + B(D) decomposition, cannot be claimed on this hardware without a redesign and a formal FMEDA. The owner has not confirmed a safety target in his own words. | Review the safety case against this table. Firmware records its claim as "ASIL D architecture, not achieved". A stuck `LV_EN` can be detected through `LV_OUT_SENSE` (PA6). |
| 2 | Rev E safety candidates | Candidates for rev E: a second series LV switch with readback, and an independent external window watchdog with its own oscillator that forces `LV_EN` off. `TPS3850-Q1` and `TPS3431-Q1` are the watchdog candidates named by firmware. | These are the two hardware items firmware needs for its decomposed ASIL claim. Neither is fitted in rev D, because either one means reworking the power path and placement. **LCSC numbers and stock for these parts are not verified.** | Before rev E, check the candidate datasheets (pinout, WDI and fault-output behaviour, supply range) and LCSC stock. Then run an FMEDA. |
| 3 | `EXT_GPIO_0/1/2` (J2 pins 4, 5, 11) | Logic levels are **assumed to be 3.3 V**. The pins are kept as MCU inputs (PE2–PE4) with no pulls. Each has a 1 kΩ series resistor (`R34–R36`), a 3.3 V TVS (`D5`, `D6`, `D18`) and a `BAT54S` clamp to `+3V3`/GND (`D19–D21`). | The inverter documentation names these pins but gives no voltage thresholds or direction. If a pin were driven at 12 V, about 8 mA would flow through the 1 kΩ resistor into the clamps. Firmware must not drive these pins as outputs until the levels are confirmed. | Get the inverter's GPIO electrical specification from its vendor, or measure the pins on the inverter. Check that PE2–PE4 stay inputs. |
| 4 | CAN termination and bitrate | The motor inverter's internal CAN termination and bitrate are **unverified**. The `J5` split termination (`R15`/`R16` 62 Ω 2512 plus `C33` 4.7 nF) is fitted **only when the board is at a bus end**. `FDCAN1` bitrate is set in firmware. | The inverter documentation does not say whether the inverter has an internal 120 Ω terminator, or what bitrate or CAN FD mode it uses. The published IDs are standard 11-bit classic CAN. `J5` makes the termination selectable. | Check the inverter documentation or measure the resistance between `INV_CAN_H` and `INV_CAN_L` with the board unpowered. Confirm the bitrate on the bus with a CAN analyser. |
| 5 | 100BASE-T1 PHY mode | `U6` `DP83TC812RRHARQ1` is strapped to **RMII leader (clock) mode**. It outputs the 50 MHz RMII reference clock on pin 23 to MCU PA1. | RMII leader mode is set by `MAC[2:0] = 011` through the 2.49 kΩ pull-ups `R24`/`R25`, with the 25 MHz crystal `Y2`. This follows TI SNLS654D. | Read the strap and mode registers over MDIO at bring-up, and probe the 50 MHz clock on PA1. |
| 6 | 100BASE-T1 leader/follower role | The motor inverter's 100BASE-T1 leader/follower role is **unverified**. Our PHY defaults to **follower** (`LED_0` internal pull-down, `R26` DNP), with a software override through MDIO `0x1834[14]`. `R26` is a DNP hardware leader strap. | The inverter documentation does not state the role. Either role can be selected without a board respin. | Link up on the bench. If there is no link, set leader through MDIO `0x1834[14]`, or fit `R26`. |
| 7 | 100BASE-T1 routing | The default path goes to the LV connector J2 pins 13/8 (`INV_ETH_P/N`) through 0 Ω `R30`/`R31`. The auxiliary header `J6` (`R32`/`R33`) is DNP. | The newer inverter documentation routes 100BASE-T1 through the 20-pin LV connector. The older datasheet revision shows a separate Ethernet connector, which `J6` covers. | Check which connector the target inverter uses. |
| 8 | USB VBUS | `J7` USB-C is **device-only**: `R37`/`R38` are 5.1 kΩ CC pull-downs. `USB_VBUS` goes only to the `U7` ESD device. The board is powered from J1 (12/24 V), not from VBUS. | The port is for diagnostics and flashing only. | Check the netlist: `USB_VBUS` connects only J7 and U7.5. Confirm that a host enumerates the board. |
| 9 | `ENCODER_POWER` (J2 pin 19) | **Assumed** to be sourced by the motor inverter (5 V) and passed through to J3.9. It is not tied to the board's `+5V`. Its current limit is **unverified**. `F3` (500 mA, 33 V PTC) is our own protection. | The inverter documentation does not state the direction or the current rating. Not tying it to the board rail avoids contention. | Get the inverter's `ENCODER_POWER` source rating, or measure it. Check the encoder load against the `F3` hold current. |
| 10 | Load dump | The design assumes a **centrally suppressed** load dump (ISO 16750-2 pulse 5b, clamped to ≤ 35–45 V). | An unsuppressed 24 V load dump (pulse 5a, 151–202 V) exceeds the 60–100 V ratings of `TPS54360`, `LM74700-Q1` and `BSC093N15NS5`. `D1` `5.0SMDJ36CA` clamps residual transients at 58.1 V max. | Confirm that the target vehicle suppresses load dump centrally. |
| 11 | LV output regulation | `+LV_IN_INV` is the protected, switched battery voltage. There is no regulated 12 V or 24 V output. | The motor inverter accepts 11–52 V LV directly, so a buck-boost stage would add cost and a failure mode for no gain. | Check the inverter LV input range (11–52 V) against the 12 V and 24 V systems. |
| 12 | HVIL | HVIL is not wired on this board. | HVIL is daisy-chained through the inverter's HV connectors and does not appear on the 20-pin LV connector. | Check the inverter LV pinout. |
| 13 | Chassis ground | `CHASSIS_GND` connects to `GND` through `R1` 1 MΩ ∥ `C5` 4.7 nF, with `R2` 0 Ω DNP as a direct-tie option. | This mirrors the inverter's weak parallel RC from LV ground to chassis. | Check the isolation on the assembled board, and the layout clearance (≥ 0.60 mm). |
| 14 | Hardware OV cutoff | `U8` TL431A with `R57` hysteresis. Worst case at 25 °C: trip 45.02–48.11 V, release 41.85–45.05 V, minimum hysteresis 2.97 V. | See the "Hardware OV Cutoff: Worst-Case Release" section above. The documented trip minimum of 45.2 V assumed `I_REF` = 2 µA. With `I_REF` = 0 it is 45.02 V. The trip stays ≥ 3.89 V below 52 V, and the release stays ≥ 9.85 V above the 32 V top of the 24 V normal range (assumed). | Sweep the J1 input up and down on the bench and record the trip and release points on `+LV_IN_INV`. |
| 15 | `L1` 5 V buck inductor | Bourns `SRP1038A-150M` (`C780183`, AEC-Q200) has **low stock** (382 on 2026-12-28). The alternate is `FXL1040-150-M` (`C475916`), which is **not AEC-Q200**. | `SRP1038A-150M` is rated 6.25 A Irms / 10 A Isat. The alternate is rated 6.5 A Irms / 7.0 A Isat. | Check stock at order time. If the alternate is used, confirm its footprint fit and that AEC-Q200 is not required. |
| 16 | `U6` PHY stock | `DP83TC812RRHARQ1` (`C3225810`) had stock of about **374** on 2026-12-28. | This is low stock for a single-source PHY. The listed alternate, `TJA1101B`, needs a PCB respin. | Check stock at order time. |
| 17 | CPL rotations | `D23` is **verified at 180°** (EasyEDA pad-fit for C7420333). `D4` (swapped to `PESD2ETH1G-TR`, `C2594873`) is **verified at 180°** (EasyEDA pad-fit for `TO-236AB_L2.9-W1.3-P0.95-LS2.3-BR`). `J7` is **verified at 0°** (pad-fit, `+1.571 mm` Mid Y). Spot-check `D4`, `D23`, `Q2`, `U3`, `U4`, `U6`, `Q1` and `J4` in JLCPCB's placement preview. | `D4` swapped to C2594873 so EasyEDA pad-fit resolves cleanly. `J7` orientation matches the HRO drawing and the C165948 EasyEDA footprint; see "J7 USB-C CPL Rotation". | Open JLCPCB's placement preview before ordering as the standard final check. |
| 18 | `J7` silkscreen DRC warnings | The 3 `silk_edge_clearance` warnings on `J7` (0.04 mm from Edge.Cuts) are **waived**. | `J7` is an edge-mounted USB-C connector, and JLCPCB clips silkscreen at the board outline. | Confirm in the Gerber view that no functional marking is lost. |
| 19 | Stackup and impedance | Stackup `JLC04161H-7628`, 4 layers, 1.6 mm. Impedance widths (width/gap): USB 90 Ω 0.233/0.155 mm, 100BASE-T1 100 Ω 0.172/0.155 mm, CAN 120 Ω 0.150/0.300 mm. | These are the locked layout constraints, referenced to the solid In1 GND plane. Sources: JLCPCB PCB capabilities and JLCPCB controlled-impedance stackups. | Order with JLCPCB impedance control for this stackup, and compare the widths against JLCPCB's impedance calculator for JLC04161H-7628. |
| 20 | RMII trace lengths | The rerouted RMII signals are not length-matched. The maximum skew against `REF_CLK` is +20.74 mm on `RXD1` (about 125 ps). | At 50 MHz the clock period is 20 ns, so the skew is under 0.7 % of the period. The timing margin is more than 10×. | Check RMII timing at bring-up, and run an Ethernet throughput and error test. |

## Rev E Candidates (KDI-1)

| # | Item | Change | Driver | Class |
|---|---|---|---|---|
| E1 | Second series LV switch | Add an independent second series switch with readback in the +LV_IN_INV feed (Q2 D-S short is a single-point fault). | Firmware architecture ASIL decomposition request | Safety (needed for any ASIL claim) |
| E2 | Independent window watchdog | External window watchdog with its own oscillator forcing LV_EN off (candidates TPS3850-Q1 / TPS3431-Q1, LCSC not verified), WDI from MCU, fault readback. | Same | Safety |
| E3 | ETH_PHY_RST_N default | Replace R22 pull-up behaviour so DP83TC812 RESET_N stays asserted until firmware releases it: pull-down on RESET_N (PB0 then drives high to release), or gate RESET_N with a supervisor. Rev D: R22 10k pull-up to VDDMAC_PHY, PB0 open-drain, firmware re-resets the PHY at boot. | Firmware Design request (ask-ls6qw2) | QM |
