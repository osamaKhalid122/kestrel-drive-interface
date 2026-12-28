# Kestrel Drive Interface (KDI-1) — Vehicle-Side Interface Board Design Note

**Project:** `kdi1_interface` (KiCad 9.0.2)  
**Target Inverter:** the motor inverter (11–52 V LV supply)  
**Date:** 2026-12-28  
**ERC Status:** **0 Errors, 0 Warnings** (`kicad-cli 9.0.2`, `--severity-all`)

---

## 1. Scope & Interpretation

This project is a **vehicle-side host/interface controller board** that mates with the motor inverter (11–52 V LV supply) through its 20-pin low-voltage (LV) connector. It is **not** a replica of the motor inverter's internal high-voltage power stage or internal control board (those internals are not publicly documented). This board provides:

- Automotive 12 V / 24 V wide-input power conditioning and protected `+LV_IN` feed to the motor inverter.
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
        F1 --> D1["D1: 5.0SMDJ36A<br/>5kW TVS"]
        F1 --> U1["U1: LM74700-Q1<br/>+ Q1 100V NMOS<br/>Ideal Diode"]
        U1 --> VBAT["VBAT_PROT"]
        VBAT --> Q2["Q2: SQJ461EP High-Side<br/>(LV_EN, Default OFF)"] --> F2["F2: 3A 63V Fuse"] --> LVOUT["+LV_IN_INV<br/>(11–52V, 0.5–1.5A)"]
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
        U6 --> L4["L4: ACT1210L-201 CMC<br/>+ 100nF + CM Term + ESD"]
        L4 -- "0R (default)" --> J2
        L4 -. "0R DNP (Rev 3)" .-> J6["J6: Aux 100BASE-T1 (DNP)"]
    end

    subgraph IO["6 & 7. Inverter LV & Motor Pass-Through"]
        LVOUT --> J2["J2: 20-Pin LV Header<br/>1:1 to Hirose LF13WBRB-20SD"]
        L3 --> J2
        U4 -- "1k + ESD" --> J2
        J2 <-- "Resolver/Encoder,<br/>5V Enc Pwr, RTD" --> J3["J3: 10-Pin Motor<br/>Sensor Header + ESD"]
    end
```

---

## 3. Key Architectural Decisions

### 3.1 12 V / 24 V Provision, Centrally Suppressed Load Dump, Switchable `LV_EN` & `VBAT_SENSE`
- **Wide-input front end:** Accepts either a **12 V** (9–16 V) or **24 V** (18–32 V) vehicle system on `J1` through a 60 V-rated front end (`F1` 5 A fuse + `5.0SMDJ36A` 5 kW SMC TVS clamping at 58.1 V max + `LM74700QDBVRQ1` ideal diode + 100 V N-MOSFET `IRFR120NTRPBF`).
- **Load-dump assumption (ISO 16750-2):** An **unsuppressed 24 V load dump (Pulse 5a, 151–202 V)** exceeds 60–100 V semiconductor ratings (`TPS54360` 60 V, `LM74700-Q1` 65 V, `IRFR120N` 100 V). This design explicitly assumes a **centrally suppressed load dump (Pulse 5b, clamped <= 35–45 V at the vehicle alternator/bus)**, with `5.0SMDJ36A` (5 kW SMC, 36 V standoff) handling residual transients up to 58.1 V.
- **Switchable inverter LV feed (`LV_EN`, default OFF):** `VBAT_PROT` feeds `+LV_IN_INV` (pins 1 & 18) through high-side 60 V / 30 A P-MOSFET `Q2` (`SQJ461EP-T1_GE3`, gate clamped at 12 V via `BZT52C12` `D15`) driven by `2N7002` `Q3` from MCU `PD3` (`LV_EN`, 100 kΩ pull-down `R49` -> **OFF at boot**), followed by dedicated 3 A fuse `F2`.
- **`VBAT_SENSE` ADC monitoring:** `VBAT_PROT` is divided by `100 kΩ / 5.1 kΩ` (`R45/R46`, gain 0.0485 -> 0.58 V @ 12 V, 1.16 V @ 24 V, 2.91 V @ 60 V max), RC-filtered (`C47` 100 nF), and dual-Schottky clamped to `+3V3`/`GND` (`BAT54S` `D16`) into STM32H723 `PA0` (`ADC1_INP16`).
- **Why no separate regulated 12 V / 24 V output rails:** The motor inverter's own LV input natively supports **11 V to 52 V** at 0.5–1.5 A (inverter vendor datasheet, not included), covering both 12 V lead-acid and 24 V/48 V vehicle architectures directly. Adding a regulated buck-boost stage to generate fixed 12 V or 24 V outputs would add cost, heat, board area, and a failure mode for zero functional gain. All on-board logic runs from `+5V` (`TPS54360DDAR`, 4.5–60 V in) and `+3V3` (`TPS562201DDCR`).

### 3.2 100BASE-T1 Routing — LV Connector Primary (inverter vendor docs) + Earlier-Revision Aux Option
- **Document discrepancy:** The inverter vendor datasheet (not included) lists a separate TE `9-2367359-1` connector for 100BASE-T1, whereas the newer inverter vendor documentation (not included) routes 100BASE-T1 directly through the 20-pin Hirose `LF13WBRB-20SD` LV connector on **Pin 8 (`ETHERNET_N`)** and **Pin 13 (`ETHERNET_P`)** (Brown/Gray twisted pair).
- **Decision:** Route `MDI_BUS_P/N` to `J2` pins 13 & 8 by default via populated 0 Ω resistors (`R30`, `R31`), and provide DNP 0 Ω resistors (`R32`, `R33`) to an optional 2-pin auxiliary header (`J6`, DNP) for units built to the earlier inverter revision. Using 0 Ω selectors avoids high-speed differential stubs on the 100 Ω pair.

### 3.3 HVIL Loop
- Per the inverter vendor datasheet and documentation (not included), HVIL is **daisy-chained internally across the five Amphenol `PL00X-301` HV connectors** and **does not route through the 20-pin LV connector**. No HVIL pins exist on `LF13WBRB-20SD`, so HVIL is not wired on this LV board.

### 3.4 Chassis Grounding
- The inverter vendor datasheet (not included) notes that the motor inverter LV ground has a *"weak parallel RC connection from LV ground to the chassis."* This board mirrors that practice with a **1 MΩ (`R1`) // 4.7 nF 100 V (`C5`)** network between `CHASSIS_GND` (tied to the 4× M3 mounting holes `H1–H4`, USB-C shield, motor-sensor shield pin `J3.10`, and 100BASE-T1 CM termination) and digital `GND`, plus a DNP 0 Ω direct-tie option (`R2`).

---

## 4. Key Parts Table (JLCPCB / LCSC Stock Verified 2026-12-28)

Full 68-line BOM with every passive is exported in `kdi1_interface_bom.csv`.

| Ref | Function | MPN | Package | LCSC | Class | Stock (2026-12-28) | Alternate |
|---|---|---|---|---|---|---:|---|
| U4 | Host MCU (Cortex-M7, FDCAN, ETH RMII, USB) | `STM32H723VGT6` | LQFP-100 | **C730142** | Extended | 1,453 | `STM32H723VET6` (C730141, 512 KB Flash, stock 722) |
| U6 | 100BASE-T1 Automotive Ethernet PHY | `DP83TC812RRHARQ1` | VQFN-36 (6×6) | **C3225810** | Extended | 374 | `TJA1101BHN/0Z` (C3225782, stock 117; requires PCB respin) |
| U5 | CAN FD Transceiver (8 Mbps, 3.3 V VIO) | `TCAN1044VDRQ1` | SOIC-8 | **C1852061** | Extended | 20,067 | `TJA1044GT/3` (C22387352, stock 21,237; pin-compatible) |
| U1 | Automotive Ideal Diode Controller (3.2–65 V) | `LM74700QDBVRQ1` | SOT-23-6 | **C2941042** | Extended | 5,535 | `LM74700DBVR` (non-Q1 pin-compatible) |
| Q1 | Reverse-Polarity N-MOSFET (100 V, 9.4 A) | `IRFR120NTRPBF` | TO-252 | **C3008** | Extended | 96,863 | `NCE6050KA` (C96013, 60 V 50 A, stock 36,949) |
| Q2 | High-Side LV Switch P-MOSFET (60 V, 30 A) | `SQJ461EP-T1_GE3` | PowerPAK SO-8L | **C3279500** | Extended | 3,040 | `AOD4185` (TO-252 respin) |
| Q3 | LV Switch Gate Driver N-MOSFET (60 V) | `2N7002` | SOT-23 | **C8545** | **Basic** | 4,281,949 | `2N7002K` (C414015, stock 2M) |
| D15 | P-MOSFET Gate Clamp Zener (12 V, 500 mW) | `BZT52C12` | SOD-123 | **C2932744** | Extended | 395,129 | `BZT52C12S` (C19077447) |
| D16 | `VBAT_SENSE` ADC Schottky Clamp | `BAT54S` | SOT-23 | **C7420333** | Extended | 838,010 | `BAT54S` (C408389, stock 834k) |
| R15, R16 | CAN Split Termination (62 Ω, 1 W, 2512) | `FRC2512J620 TS` | 2512 | **C2960732** | Extended | In stock | Any 2512 60.4 Ω / 62 Ω 1 W resistor |
| U2 | Wide-Input Buck (4.5–60 V -> 5.0 V @ 3.5 A) | `TPS54360DDAR` | SOIC-8-EP | **C44377** | Extended | 32,735 | `LMR36520FADDAR` (C1858395, stock 146; respin) |
| U3 | 5 V -> 3.3 V Sync Buck (2 A) | `TPS562201DDCR` | TSOT-23-6 | **C90061** | Extended | 612,960 | `AMS1117-3.3` (C6186, Basic, 823k; LDO respin) |
| D1 | Automotive Load-Dump TVS (36 V, 5 kW) | `5.0SMDJ36A` | SMC | **C284074** | Extended | 11,486 | `SMDJ36A` (C438164, 3 kW, stock 8,784) |
| D2 | Buck Catch Diode (60 V, 5 A Schottky) | `B560C-13-F` | SMC | **C85100** | Extended | 104,181 | `B560CQ-13-F` (C460781, AEC-Q101, stock 15,335) |
| L1 | 5 V Buck Inductor (8.2 µH, 3.45 A) | `SWPA8040S8R2MT` | SMD 8×8 mm | **C84610** | Extended | 1,331 | `SRP7028A-8R2M` (C2041815, 4 A, stock 153) |
| L2 | 3.3 V Buck Inductor (3.3 µH, 3 A) | `FTC252012S3R3MBCA` | 1008 | **C5832373** | Extended | 224,820 | Any 3.3 µH >= 3 A Isat 1008 molded inductor |
| L3 | CAN FD Common-Mode Choke (51 µH) | `ACT45B-510-2P-TL003` | 4.5×3.2 mm | **C76584** | Extended | 51,410 | `ACT1210-510-2P-TL00` (C95572, stock 20,823) |
| L4 | 100BASE-T1 Common-Mode Choke (200 µH) | `ACT1210L-201-2P-TL00` | 3.2×2.5 mm | **C131444** | Extended | 12,535 | `DLW32MH201XK2L` (C883600, stock 4,930; TI Table 9-2) |
| D3, D5–D10 | Automotive Dual ESD (36 V, 8.6 pF) | `PESD2CANFD36LT-QR` | SOT-23 | **C7327370** | Extended | 332,692 | `PESD2CAN` (C2687131, 24 V, stock 552,626) |
| D4 | 100BASE-T1 ESD Diode | `PESD2ETH1GT-QR` | SOT-23 | **C20235764** | Extended | 11,870 | `PESD2ETH-XR(TP)` (C54194964, stock 4,492) |
| U7 | USB 2.0 ESD Protection | `USBLC6-2SC6` | SOT-23-6 | **C2827654** | Extended | 197,731 | `USBLC6-2SC6` (C2687116, stock 134,639) |
| Y1, Y2 | 25 MHz Crystal (12 pF, ±10 ppm) | `X322525MOB4SI` | SMD 3225 | **C9006** | **Basic** | 227,267 | `X322525MSB4SI` (C13740, stock 252,677) |
| FB1–FB3 | Ferrite Bead (600 Ω @ 100 MHz, 1.3 A) | `BLM18KG601SH1D` | 0603 | **C710379** | Extended | 26,331 | TI DP83TC812 Table 9-1 recommended part |
| F1 | Main Input Fuse (5 A, 63 V) | `12H1500C` | 1206 | **C2980745** | Extended | 4,120 | Littelfuse `0466005.NR` |
| F2 | Inverter `+LV_IN` Fuse (3 A, 63 V) | `12H1300C` | 1206 | **C182445** | Extended | 103,180 | Littelfuse `0466003.NR` |
| J1 | 12 V / 24 V Power Input Terminal (18 A) | `WJ500V-5.08-2P` | 5.08 mm 2P | **C8465** | Extended | 253,265 | `XY2500V-D-5.08-2P` (C505788, stock 91,044) |
| J2 | Inverter LV Harness Header (20-pin, 8.5 A) | `430452000` | Micro-Fit 3.0 2×10 | **C485576** | Extended | 516 | Molex `43045-2012` (vertical) |
| J3 | Motor-Sensor Pass-Through Header (10-pin) | `430451000` | Micro-Fit 3.0 2×5 | **C122421** | Extended | 4,114 | Molex `43045-1012` (vertical) |
| J7 | USB-C Service Receptacle (16-pin) | `TYPE-C-31-M-12` | SMD USB-C | **C165948** | Extended | 193,486 | Standard 16P USB 2.0 Type-C |
| J4 | ARM Cortex SWD Debug Header | `PZ127VS-12-10-H10-A38` | 1.27 mm 2×5 | **C2935458** | Extended | 77,175 | Any 2×5 1.27 mm Cortex debug header |

*Basic passives used throughout: 100 nF 50 V (`C14663`), 47 µF 10 V (`C96123`), 10 nF 50 V (`C57112`), 6.8 nF 50 V (`C1631`), 0 Ω (`C21189`), 22 Ω (`C23345`), 330 Ω (`C23138`), 1 kΩ (`C21190`), 2.2 kΩ (`C4190`), 5.1 kΩ (`C23186`), 10 kΩ (`C25804`), 13 kΩ (`C22797`), 100 kΩ (`C25803`), 1 MΩ (`C22935`).*

---

## 5. Power Tree & Current Budget

| Rail | Source | Nominal Voltage | Rated Current | Estimated Board Load | Notes |
|---|---|---|---:|---:|---|
| `VBAT_RAW` / `VBAT_PROT` | Vehicle 12 V or 24 V via J1, F1 (5 A), D1, U1+Q1 | 9–36 V (60 V abs max) | 5.0 A (fused) | 0.7–1.8 A @ 12 V / 0.6–1.65 A @ 24 V | Reverse polarity & 5 kW load-dump protected |
| `+LV_IN_INV` | `VBAT_PROT` via F2 (3 A) | 11–36 V (inverter accepts 11–52 V) | 3.0 A (fused) | 0.5–1.5 A | Feeds the motor inverter LV pins 1 & 18 directly |
| `+5V` | U2 (`TPS54360DDAR`, 600 kHz, 8.2 µH) | 5.004 V (`53.6k/10.2k`) | 3.5 A | ~0.35 A (U3 in + TCAN1044V 70 mA peak) | ~88–92% eff.; ~0.18 A from 12 V / ~0.09 A from 24 V |
| `+3V3` | U3 (`TPS562201DDCR`, 580 kHz, 3.3 µH) | 3.318 V (`33.2k/10.0k`) | 2.0 A | ~0.35 A (STM32H723 ~200 mA + DP83TC812 ~75 mA + LEDs/VIO ~40 mA) | >5× thermal & current headroom |
| `VDDA_MCU` | `+3V3` via FB1 (600 Ω @ 100 MHz) | 3.3 V | 1.3 A bead | <15 mA | Clean analog/VREF+ supply for STM32H723 |
| `VDDA_PHY` / `VDDMAC_PHY` | `+3V3` via FB2 / FB3 (600 Ω @ 100 MHz) | 3.3 V | 1.3 A bead | ~75 mA total (230 mW typ per TI SNLS654D) | Separate ferrite isolation per TI Table 9-1 |
| `ENCODER_PWR_5V` | Pass-through from motor inverter pin 19 | 5.0 V (inverter-supplied) | Pass-through | External motor encoder | Decoupled (100 nF) + ESD protected on J3.9 |

---

## 6. Net Naming Convention

- **Power rails:** `VBAT_RAW`, `VBAT_FUSED`, `VBAT_PROT`, `+LV_IN_INV`, `+5V`, `+3V3`, `VDDA_MCU`, `VDDA_PHY`, `VDDMAC_PHY`, `GND`, `CHASSIS_GND`.
- **Inverter LV harness signals:** Prefix `INV_` for vehicle comms (`INV_CAN_H`, `INV_CAN_L`, `INV_ETH_P`, `INV_ETH_N`); `RES_*` / `EXT_RTD_*` / `EXT_GPIO_*` matching the inverter vendor documentation (not included) signal names verbatim.
- **MCU/PHY internal buses:** Functional prefix `ETH_RMII_*`, `ETH_MDIO`, `ETH_MDC`, `FDCAN1_*`, `UART3_*`, `USB_*`, `SWD*`.
- **Active-low signals:** Suffix `_N` (e.g., `ETH_PHY_RST_N`, `ETH_PHY_INT_N`).

---

## 7. Motor Inverter 20-Pin LV Pin Mapping (inverter vendor documentation, not included)

`J2` (`43045-2000`, 2×10 Micro-Fit 3.0) maps **1-to-1** to the Hirose `LF13WBRB-20SD` receptacle on the motor inverter (mating cable plug `LF13WBP-20P` or `LF13WBLP-20P`):

| Pin | Motor Inverter Signal | Included Harness Color / Twisted Pair | Interface Board Net | Destination |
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
| 19 | `ENCODER_POWER` (5 V) | Brown-Yellow (White-Yellow/Brown-Yellow) | `ENCODER_PWR_5V` | Sheet 7: Pass-through to `J3.9` + 100 nF + ESD `D6` |
| 20 | `RESOLVER_EXC_N / ENCODER_Z_N` | Gray-Brown (White-Gray/Gray-Brown) | `RES_EXC_N_ENC_Z_N` | Sheet 7: Pass-through to `J3.2` + ESD `D7` |

---

## 8. CAN FD & 100BASE-T1 Engineering Notes

- **Classic CAN vs. CAN FD & J1939 Discrepancy:** The inverter vendor documentation (not included) and its DBC file use **standard 11-bit classic CAN IDs** (e.g., `0x019` command packet, `0x202` DC current limit, `0x31C` external RTD). Although the inverter vendor product page mentions J1939, the published firmware documentation only implements standard 11-bit IDs and does not state a CAN bitrate or CAN FD mode. Using STM32H723 `FDCAN1` + `TCAN1044VDRQ1` (8 Mbps CAN FD, 3.3 V VIO) is **100% backward compatible** with classic CAN 2.0A (11-bit), classic 2.0B (29-bit J1939), and CAN FD if future firmware enables it.
- **CAN Bus Fault Protection & Split Termination:** `PESD2CANFD36LT-QR` (`D3`, C7327370) clamps at **47 V max**, giving **11 V margin** below `TCAN1044VDRQ1`'s **±58 V** bus-fault absolute maximum rating (TI SLLSF17D §6.1). Split termination uses **2512 1 W** `62 Ω` resistors (`R15`, `R16`, C2960732; 124 Ω total, within ISO 11898-2 118–130 Ω) + `4.7 nF 100 V` (`C33`), selectable via jumper `J5`, to withstand sustained 24 V bus-short heating (~2.4 W fault stress) far better than small 0603/1206 legs.
- **100BASE-T1 Clocking & Straps:** `DP83TC812RRHARQ1` is strapped to **RMII Leader Mode** (`MAC[2:0] = 011` via 2.49 kΩ pull-ups `R24`/`R25` on `RX_D0`/`RX_D1`, per TI SNLS654D Tables 7-19, 7-20, 7-24). Driven by a 25 MHz crystal (`Y2`), the PHY automatically outputs the **50 MHz RMII reference clock on Pin 23 (`RX_D3`)** into STM32H723 `PA1` (`ETH_RMII_REF_CLK`) through a 22 Ω series damping resistor (`R17`).
- **100BASE-T1 Leader/Follower & Layout:** `LED_0` (pin 35) defaults to **100BASE-T1 Follower** (internal pulldown, `R26` DNP) and is software-overrideable to Leader via MDIO register `0x1834[14]` (TI SNLS654D §7.4.11.1). During PCB layout, keep **no copper/plane under CMC `L4`** per TI SNLS654D §9.2.1.1 and route `MDI_BUS_P/N` as a 100 Ω differential pair.

---

## 9. Assumptions (Unverified in the Inverter Vendor Documentation)

1. **`EXT_GPIO_0/1/2` electrical levels:** The inverter vendor documentation (not included) names pins 4, 5, and 11 as `EXT_GPIO_0/1/2` without publishing voltage thresholds or direction. Assumed 3.3 V logic; protected with 1 kΩ series current-limiting resistors (`R34–R36`) and bidirectional ESD clamps (`D5`, `D6`) to guard STM32H723 pins `PE2–PE4`.
2. **Motor inverter internal CAN termination & bitrate:** The inverter vendor documentation (not included) does not state whether the motor inverter has an internal 120 Ω terminator or fixed bitrate. Jumper `J5` makes board-side termination configurable, and STM32H723 `FDCAN1` bitrate is firmware-configurable.
3. **100BASE-T1 Master/Slave role of the motor inverter:** The inverter vendor documentation (not included) does not specify whether the motor inverter boots as 100BASE-T1 Leader or Follower. Our PHY defaults to Follower with MDIO software override (`0x1834[14]`) and a DNP hardware Leader strap (`R26`), so either role works without a board respin.
4. **`ENCODER_POWER` (Pin 19) direction:** Assumed sourced by the motor inverter (5 V) and passed through directly to motor connector `J3.9` with local 100 nF decoupling and ESD protection (not tied to the board's own `+5V` rail to prevent rail contention).
5. **USB-C service port power:** Configured as USB 2.0 Device-only (5.1 kΩ CC1/CC2 pull-downs) for diagnostics/flashing; board power comes from `J1` (12 V/24 V), not USB `VBUS`.

---

## 10. Authoritative Sources

- Inverter vendor datasheet (not included)
- Inverter vendor documentation (not included)
- STMicroelectronics `STM32H723xE/G` Datasheet (DS13313): `https://www.st.com/resource/en/datasheet/stm32h723vg.pdf`
- Texas Instruments `DP83TC812S-Q1 / DP83TC812R-Q1` Datasheet (SNLS654D, Rev July 2026): `https://www.ti.com/lit/ds/symlink/dp83tc812r-q1.pdf`
- Texas Instruments `TCAN1044-Q1` Datasheet (SLLSF17D, Rev March 2025): `https://www.ti.com/lit/ds/symlink/tcan1044-q1.pdf`
- Texas Instruments `LM74700-Q1` Datasheet (SNOSD17G, Rev Dec 2020): `https://www.ti.com/lit/ds/symlink/lm74700-q1.pdf`
- Texas Instruments `TPS54360` Datasheet (SLVSBB4G, Rev June 2018): `https://www.ti.com/lit/ds/symlink/tps54360.pdf`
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
| **M2** | 01 | Replaced incomplete SO-8L `SQJ461EP` with **`NCE01P18K` (`C115990`, TO-252-2, −100 V, −18 A, 120 mΩ @ −10 V, stock 5,015; alt `IRFR9120N` `C5342378`, stock 1,783)** on complete 3-pin `Q_PMOS_GDS` (1:G, 2:D/Tab, 3:S). Zero unconnected pads. |
| **M3** | 01 | Upgraded `R48` (10 kΩ) from 0603 (0.1 W) to **1206 250 mW `1206W4F1002T5E` (`C17902`, JLCPCB Basic, stock 1,607,076)**. Peak dissipation at 58.1 V = 212 mW (< 250 mW); steady-state max at 47.0 V OV cutoff = `(47-12)^2 / 10k = 122.5 mW` (< 50% derating). |
| **M4** | 01, 02 | Upgraded `D2` to **100 V 5 A Schottky `SS510B` (`C7420368`, SMB, stock 550,212; alt `SS510` `C65010`, stock 266,395)** and `Q2` to **−100 V `NCE01P18K`** (42 V margin above 58.1 V clamp). Added **hardware 47.05 V overvoltage cutoff** (`U8` TI AEC-Q100 `TL431AQDBZRQ1` `C97741`, stock 14,590, alt `C105255`, pinout 1=K, 2=REF, 3=A per TI SGLS302G p. 3; `R50=100k`, `R53=5.6k` -> `V_OV = 2.495 × (1 + 100/5.6) = 47.05 V` -> `Q6` `MMBT3906` `C7420354` -> `Q5` `2N7002` `C8545` clamps `LV_EN_G` to <0.01 V via `R51=10k`), guaranteeing `+LV_IN_INV` disconnects 5.0 V below the motor inverter's 52 V LV max. |
| **M5** | 01 | Replaced `IRFR120N` (210 mΩ) with **Infineon `BSC093N15NS5` (`C454270`, PG-TDSON-8 `TDSON-8-1`, 150 V, 9.3 mΩ, 87 A, stock 8,740; alt `BSC190N15NS3G` `C114175`)** with all 5 pins connected (1–3:S, 4:G, 5:D). Dissipation at 3 A drops from 1.9–3.6 W to **84 mW**. |
| **M6** | 05 | Added **100 Ω 1% series resistor `R52` (`0603WAF1000T5E`, `C22775`, Basic)** between `Y2.1`/`C41` (`PHY_XI_XTAL`) and `U6.5` (`PHY_XI`) per TI SNLS654D Table 5-1. |
| **M7** | 08 | Buffered `D14`/`R44` (`ETH_LNK_GRN`) with a high-Z **`2N7002` (`Q4`, `C8545`, Basic, `Q_NMOS_GSD`)** gated by `PHY_LED0`. Populating `R26` (2.49 kΩ Leader strap) now sees zero LED DC loading. |
| **M8** | 06 | Replaced 36 V TVS `D5/D6` with **3.3 V TVS `PESD3V3S1BA` (`D5, D6, D18`, `C7472904`, SOD-323, stock 390,874; alt `SMF3.3A` `C283866`)** + 1 kΩ series `R34–R36` + **`BAT54S` (`D19, D20, D21`, `C7420333`)** dual-Schottky clamps to `+3V3`/`GND` on `MCU_EXT_GPIO_0/1/2` (honoring STM32H723 DS13313 Table 10 0 mA FT positive injection limit; assumes 3.3 V GPIO logic). Added **5.0 V TVS `SMF5.0A` (`D22`, `C193402`, SOD-123F, stock 341,259; alt `SMF5.0CA` `C145764`)** on `ENCODER_PWR_5V`. |
| **M9** | 01, 03, 04, 05 | Replaced all 0-stock parts: `C5, C33, C45` -> **`AC0603KRX7R0BB472` (`C327158`, stock 107,614; alt `C282077`)**; `J5` -> **`PZ254V-11-02P` (`C492401`, stock 493,304; alt `C2691446`)**; `SW1` -> **`TS-1187A-B-A-B` (`C318884`, Basic, stock 586,665)**. |
| **M10** | 08 | Replaced right-angle `C42453953` on `J8` with vertical **`PZ254V-11-04P` (`C2691448`, stock 749,477; alt `C492403`, stock 55,910)** matching `PinHeader_1x04_P2.54mm_Vertical`. |

### Nice-to-Haves Applied (R1–R6)

| ID | Sheet | Rev B Implementation |
|---|---|---|
| **R1** | 02 | Lowered `TPS54360` `f_sw` from 600 kHz to **360 kHz** via `R5` = **270 kΩ (`0603WAF2703T5E`, `C22965`, stock 251,449)**: `f_sw = (101756 / 270)^(1/1.008) = 360 kHz`, giving `t_on(58.1 V) = 239 ns` (vs 135 ns typ min). Increased `L1` to **15 µH 3 A RMS / 4 A Isat `FXL0630-150-M` (`C177243`, stock 122,007; alt `SWPA8040S150MT` `C16853`)** (`ΔI_L ≈ 0.85 A` at 36 V, 24% of 3.5 A max). Existing `R8=13k / C11=6.8nF / C12=39pF` compensation with `2 × 47 µF` caps maintains >55° phase margin at 360 kHz. |
| **R2** | 05 | Added **2.2 µF bulk capacitors `C48` and `C49` (`CL10A225KP8NNNC`, `C1607`)** on `VDDA_PHY` and `VDDMAC_PHY`. |
| **R3** | 04 | Tied `R14` (10 kΩ) from `CAN_STB` to **`+3V3`** so `TCAN1044V` powers up in Standby until firmware drives `PD2` LOW. |
| **R4** | 08 | Kept **22 Ω** (`R39, R40`, Basic `C23345`) on USB D+/D− as standard EMI damping / series tuning pads (can be stuffed 0 Ω `C21189` on bring-up if eye margin favors it). |
| **R5** | 07 | Added **500 mA 33 V resettable PTC `F3` (`1206L050/33NR`, `C19193043`, 1206, stock 115,332; alt `SMD1206P050TF` `C70059`)** in series with `ENCODER_PWR_5V` -> `ENCODER_PWR_5V_OUT`. |
| **R6** | Doc | Documented the J2 (inverter LV) and J3 (Motor Sensor) adapter harness pinouts below. |

### J2 & J3 Adapter Harness Reference (R6)

**J2 (Board Molex Micro-Fit 3.0 20P `430452000`) ↔ motor inverter Hirose `LF13WBRB-20SD` (1:1 pin mapping per the inverter vendor documentation, not included):**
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
- Pin 9: `ENCODER_PWR_5V_OUT` (500 mA PTC-protected 5 V from motor inverter Pin 19)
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
    - Worst-case across ±1% `V_REF` (2.470–2.520 V), ±1% resistors, `I_REF = 0–4 µA`: **45.2–48.1 V** (always ≥ 3.9 V below the motor inverter's 52 V LV max).
  - **Falling release:** `V_rel = V_REF + R50 × (V_REF/R53 + I_REF − (4.85 − V_REF)/R57)`
    - At `I_REF = 2 µA` (typ): **43.41 V**
    - At `I_REF = 4 µA` (max): **43.61 V**
  - **Hysteresis band:** **`ΔV_hys = 3.13 V`** (eliminates `Q2` chatter and linear-region dwell during ISO 16750-2 5b load-dump decay or inductive load disconnection).
- **Noise filter `C50 = 10 nF`:** `R_th = R50 ∥ R53 ∥ R57 = 5.39 kΩ` → `f_c = 2.95 kHz` (`τ = 54 µs`).
