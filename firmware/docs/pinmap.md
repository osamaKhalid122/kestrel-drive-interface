# Kestrel Drive Interface (KDI-1) board (rev C): MCU pin map

Source: KiCad rev C project of the KDI-1 board in hardware/. The netlist was exported with `kicad-cli sch export netlist --format kicadxml` (KiCad 9.0.2) from the rev C schematic. The ERC report shows 0 errors and 0 warnings.
MCU: U4, STM32H723VGT6, LQFP-100, on sheet 3 "MCU - STM32H723VGT6 (LQFP-100)".
Alternate functions are from DS13313 Rev 5, Table 7 (pin descriptions) and Table 8 (alternate functions).
Netlist cross-check: the PDF export of the rev C schematic is byte-identical to the PDF inside the project backup (cmp). The zip holds the same project files.

## 1. Connected MCU pins

| Pkg pin | MCU pin | Net | Peripheral / AF required | Sheet, refs | Notes |
|---:|---|---|---|---|---|
| 1 | PE2 | MCU_EXT_GPIO_0 | GPIO (direction unknown) | Sh 6: J2.4 EXT_GPIO_0_PIN, D5 PESD3V3S1BA, R34 1k, D19 BAT54S | 1 kΩ series, 3.3 V TVS on the connector side, BAT54S clamp to +3V3/GND on the MCU side. No pull resistor. Keep as input until the EXT_GPIO levels and direction are confirmed (see §4). |
| 2 | PE3 | MCU_EXT_GPIO_1 | GPIO | Sh 6: J2.5, D6, R35 1k, D20 BAT54S | Same as PE2. |
| 3 | PE4 | MCU_EXT_GPIO_2 | GPIO | Sh 6: J2.11, D18, R36 1k, D21 BAT54S | Same as PE2. |
| 4 | PE5 | LED_HEARTBEAT | GPIO output | Sh 8: R42 330R, D12 | Active high (LED anode driven). |
| 5 | PE6 | LED_CAN_ACT | GPIO output | Sh 8: R43 330R, D13 | Active high. |
| 6 | VBAT | +3V3 | Power | Sh 3 | No backup battery. Backup SRAM and RTC are not retained when VDD is off. |
| 12 | PH0 | HSE_IN | RCC OSC_IN | Sh 3: Y1 25 MHz, C28 18 pF | 25 MHz crystal (X322525MOB4SI, 12 pF CL, ±10 ppm per DESIGN_NOTE §4). HSE crystal range is 4–50 MHz (DS13313 Table 33, p.113). |
| 13 | PH1 | HSE_OUT | RCC OSC_OUT | Sh 3: Y1, C29 18 pF | |
| 14 | NRST | MCU_NRST | Reset | Sh 3: R12 10k pull-up to +3V3, C30 100 nF, SW1, J4.10 | |
| 16 | PC1 | ETH_MDC | ETH_MDC, AF11 | Sh 5: U6.1 | DS13313 Table 7 p.59 lists ETH_MDC. Table 8 p.76 shows AF11. |
| 20 | VREF+ | VDDA_MCU | Analog supply | Sh 3: FB1, C18 2.2 µF, C19 100 nF | VREF+ = VDDA = +3V3 through FB1. |
| 21 | VDDA | VDDA_MCU | Analog supply | Sh 3 | |
| 22 | PA0 | VBAT_SENSE | ADC1_INP16 (analog) | Sh 1: R45 100k, R46 5.1k, C47 100 nF, D16 BAT54S | Divider and scaling in §3.3. DS13313 Table 7 p.60 lists ADC1_INP16. |
| 23 | PA1 | ETH_RMII_REF_CLK | ETH_RMII_REF_CLK, AF11 | Sh 5: R17 22R from U6.23 (RX_D3/RMII_CLK) | The 50 MHz clock comes from the PHY (RMII Leader strap). DS13313 Table 8 p.72. |
| 24 | PA2 | ETH_MDIO | ETH_MDIO, AF11 | Sh 5: R21 2.2k pull-up to VDDMAC_PHY, U6.36 | DS13313 Table 8 p.72. |
| 31 | PA7 | ETH_RMII_CRS_DV | ETH_RMII_CRS_DV, AF11 | Sh 5: R18 22R from U6.15 | DS13313 Table 8 p.72. |
| 32 | PC4 | ETH_RMII_RXD0 | ETH_RMII_RXD0, AF11 | Sh 5: R19 22R from U6.26; R24 2.49k pull-up (strap) | DS13313 Table 8 p.76. |
| 33 | PC5 | ETH_RMII_RXD1 | ETH_RMII_RXD1, AF11 | Sh 5: R20 22R from U6.25; R25 2.49k pull-up (strap) | DS13313 Table 8 p.76. |
| 34 | PB0 | ETH_PHY_RST_N | GPIO output, open-drain preferred | Sh 5: R22 10k pull-up to VDDMAC_PHY, U6.3 RESET_N | The PHY has an internal pull-up (SNLS654D p.7, "PU, I"), so the PHY is **out of reset at power-up**. See §3.5. |
| 35 | PB1 | ETH_PHY_INT_N | GPIO input / EXTI, falling edge | Sh 5: R23 10k pull-up to VDDMAC_PHY, U6.2 INT_N | INT is active-low and open-drain with a weak internal pull-up (SNLS654D p.7). Interrupt sources must be enabled by register. |
| 47 | PB11 | ETH_RMII_TX_EN | ETH_RMII_TX_EN, AF11 | Sh 5: U6.29 | DS13313 Table 8 p.75. |
| 48 | VCAP | MCU_VCAP1 | Core supply | Sh 3: C20 2.2 µF | See §3.6. |
| 51 | PB12 | ETH_RMII_TXD0 | ETH_RMII_TXD0, AF11 | Sh 5: U6.33 | DS13313 Table 8 p.75. |
| 52 | PB13 | ETH_RMII_TXD1 | ETH_RMII_TXD1, AF11 | Sh 5: U6.32 | DS13313 Table 8 p.75. |
| 55 | PD8 | UART3_TX | USART3_TX, AF7 | Sh 8: J8.2 | DS13313 Table 7 p.64 lists USART3_TX(boot). |
| 56 | PD9 | UART3_RX | USART3_RX, AF7 | Sh 8: J8.3 | DS13313 Table 7 p.64 lists USART3_RX(boot). J8 also brings out +3V3 and GND. |
| 70 | PA11 | USB_DM | OTG_HS DM (embedded FS PHY) | Sh 8: R40 22R, U7 USBLC6-2SC6, J7 | DS13313 Table 7 p.66 lists OTG_HS_DM. |
| 71 | PA12 | USB_DP | OTG_HS DP (embedded FS PHY) | Sh 8: R39 22R, U7, J7 | DS13313 Table 7 p.66 lists OTG_HS_DP. |
| 72 | PA13 | SWDIO | SWD | Sh 8: J4.2 | |
| 73 | VCAP | MCU_VCAP2 | Core supply | Sh 3: C21 2.2 µF | |
| 76 | PA14 | SWCLK | SWD | Sh 8: J4.4 | |
| 81 | PD0 | FDCAN1_RX | FDCAN1_RX, AF9 | Sh 4: U5.4 RXD | DS13313 Table 7 p.67 lists FDCAN1_RX(boot). Table 8 p.78 shows AF9. |
| 82 | PD1 | FDCAN1_TX | FDCAN1_TX, AF9 | Sh 4: U5.1 TXD | DS13313 Table 7 p.67 lists FDCAN1_TX(boot). |
| 83 | PD2 | CAN_STB | GPIO output | Sh 4: U5.8 STB, R14 10k pull-up to +3V3 | STB high means standby. The transceiver **powers up in standby**, where the driver and main receiver are off (TCAN1044-Q1 SLLSF17D §8.4.3). Firmware must drive PD2 low before CAN works. |
| 84 | PD3 | LV_EN | GPIO output, push-pull | Sh 1: R49 100k pull-down, R51 10k to Q3 gate | **Active high = LV feed on.** Default OFF through R49. See §3.4. |
| 89 | PB3 | SWO | SWO (trace) | Sh 8: J4.6 | |
| 94 | BOOT0 | MCU_BOOT0 | Boot select | Sh 3: R13 10k pull-down | BOOT0 = 0 means boot from the BOOT_ADD0 address, which ST programs to flash at 0x0800 0000 (RM0468 Table 9, p.142). There is no BOOT0 button or header, so the ROM bootloader cannot be selected from outside. |
| 10, 26, 49, 74, 99 | VSS | GND | Power | Sh 3 | |
| 11, 27, 50, 75, 100 | VDD | +3V3 | Power | Sh 3: C22–C27 | |
| 19 | VSSA | GND | Power | Sh 3 | |

All other GPIO pins are unconnected (NC in the netlist): PA3–PA6, PA8–PA10, PA15, PB2, PB4–PB10, PB14, PB15, PC0, PC2_C, PC3_C, PC6–PC15, PD4–PD7, PD10–PD15, PE0, PE1, PE7–PE15. Configure them as analog inputs to cut leakage and noise.

**Rev D additions (hardware lead, not yet checked against the rev D schematic):** PD5 = OV_FAULT_MCU, input, EXTI5 rising edge, active-high, about 2.9 V when tripped via R58 100k / R59 150k with C51 10 nF. PA6 = LV_OUT_SENSE, analog, ADC12_INP3, divider R60 100k / R61 5.1k (gain 51/1051), C52 100 nF, BAT54S clamps, same sample time as PA0. On rev C both pins stay NC and are configured as analog inputs.

**RMII mapping check: PASS.** All seven RMII signals plus MDC/MDIO land on pins that carry the ETH alternate function at AF11 (DS13313 Table 8, cited per row). RMII is selected with SYSCFG_PMCR EPIS[2:0] = 100 (RM0468 §12.4.1, p.528). No RMII pin conflict was found.

## 2. Signals the MCU cannot see

| Signal | Where | Consequence for firmware |
|---|---|---|
| OV_FAULT (hardware OV cutoff, U8 TL431 + Q6 + Q5) | Sh 1 | Not routed to any MCU pin. When VBAT_PROT rises above about 46.5 V, Q5 pulls LV_EN_G low and forces the LV feed off even if PD3 is high. It releases below about 43.4 V (DESIGN_NOTE, rev C rB-M1). Firmware can only infer this state by comparing VBAT_SENSE against those thresholds. |
| +LV_IN_INV (switched output) | Sh 1, J2.1/18 | There is no feedback or sense of the switched LV output. Firmware cannot confirm that the feed is actually on or off. |
| USB_VBUS | Sh 8: J7 VBUS to U7.5 only | VBUS is not wired to PA9 (OTG_HS_VBUS, DS13313 p.66). PA9 is NC. |
| PHY_LED0 (link LED) | Sh 5/8: U6.35 to Q4 to D14 | The link LED is driven by the PHY, not the MCU. |
| ENCODER_PWR_5V, resolver/encoder, EXT_RTD | Sh 6/7 | Passive pass-through from J2 to J3, with no MCU connection. |

## 3. Specific checks requested

### 3.1 Clock
Y1 is a 25 MHz crystal on PH0/PH1 with C28/C29 = 18 pF (Sh 3). 25 MHz is inside the 4–50 MHz HSE crystal range (DS13313 Table 33, p.113). The PHY has its own 25 MHz crystal, Y2 (Sh 5).

### 3.2 BOOT0
R13 10 kΩ pulls BOOT0 to GND (Sh 3), so the part boots from flash. There is no way to pull BOOT0 high externally.

### 3.3 PA0 battery divider
- R45 = 100 kΩ from VBAT_PROT to VBAT_SENSE. R46 = 5.1 kΩ from VBAT_SENSE to GND. C47 = 100 nF to GND. D16 BAT54S clamps to +3V3/GND (Sh 1).
- Ratio V_PA0 / V_VBAT = 5.1 / 105.1 = 0.048525. Inverse = 20.6078.
- Nominal PA0 voltage: 0.534 V at 11 V, 0.582 V at 12 V, 1.165 V at 24 V, 2.523 V at 52 V, 2.912 V at 60 V.
- Source resistance R45 ∥ R46 = 4.85 kΩ. The RC time constant with C47 is about 485 µs.
- Resistor tolerance is not stated in the BOM (0603WAF series), so it is UNVERIFIED. Scaling accuracy depends on it.
- DS13313 Table 80 (p.164) gives the maximum external input impedance RAIN for the 16-bit ADC as 170 Ω at 16 bits, 1,150 Ω at 12 bits and 5,650 Ω at 10 bits (TJ = 125 °C). 4.85 kΩ is above the 16-bit and 12-bit limits. The 100 nF C47 acts as a charge reservoir, which mitigates this, but the sampling time still has to be chosen and checked on hardware. See architecture.md §9.

### 3.4 LV switch control (PD3, LV_EN)
- PD3 goes through R51 10 kΩ to the gate of Q3 (2N7002). Q3 pulls down the gate of the high-side P-MOSFET Q2 through R48. R47 10 kΩ pulls the Q2 gate up to VBAT_PROT, so Q2 is off when Q3 is off (Sh 1).
- R49 100 kΩ pulls PD3 (LV_EN) to GND, so the feed is **OFF by default**.
- During and just after reset, most I/O ports are in analog mode (RM0468 p.511). PD3 is therefore high-Z through reset and until firmware configures it, and R49 holds it low.
- The hardware OV cutoff (Q5) overrides PD3, as described in §2.
- Firmware rule: configure PD3 as a push-pull output **with the output latch preset low before switching MODER to output**, so enabling the pin cannot glitch the feed on.

### 3.5 PHY reset, interrupt and straps (DP83TC812RRHARQ1, Sh 5)
- RESET_N (U6.3) has R22 10 kΩ to VDDMAC_PHY plus an internal pull-up. It is released at power-up.
- INT_N (U6.2) has R23 10 kΩ pull-up.
- RMII mode straps: R24 and R25 are 2.49 kΩ pull-ups on RX_D0 (MAC[0]) and RX_D1 (MAC[1]). RX_D2 (MAC[2]) has no strap. That gives MAC[2:0] = 011, which is RMII Leader (SNLS654D Table 7-24, p.59). In RMII Leader mode the PHY outputs 50 MHz on RX_D3 (SNLS654D §7, "When bootstrapping to RMII Leader Mode, a 50MHz output clock automatically is enabled on RX_D3").
- 100BASE-T1 role: LED_0 (U6.35) has R26 2.49 kΩ DNP. The internal pull-down makes it a 100BASE-T1 Follower by default. It can be overridden in register 0x1834 bit 14 (SNLS654D §7.4.11, Table 8-99).
- PHY address: RX_DV (pin 15) and RX_ER (pin 14) have no strap resistors, so the default address is 0x0 (SNLS654D Table 7-25). Firmware should still scan addresses 0–31 at bring-up.
- PHY ID registers: PHYIDR1 = 0x2000, PHYIDR2 = 0xA271 (SNLS654D §8.2.3–8.2.4).
- Reset timing: minimum reset pulse T6.1 = 720 ns. Reset to SMI ready T6.2 = 1 ms (SNLS654D timing table). If the supply ramp is longer than 8 ms, a reset pulse is required after the supplies are stable (SNLS654D note under the timing table). Firmware should therefore always pulse RESET_N low during init.
- MDIO pull-up R21 = 2.2 kΩ, within the 2.2–9 kΩ recommended range (SNLS654D pin table).

### 3.6 VCAP, supply configuration
- C20 and C21 are 2.2 µF on the two VCAP pins (Sh 3). DS13313 Table 14 (p.92) specifies CEXT = 2.2 µF typical, ±20 %.
- DS13313 Table 1 lists "SMPS step-down converter" as "-" and "LDO" as "yes" for the STM32H723. The part is LDO-only, so there is no SMPS-versus-LDO choice, and the 2.2 µF VCAP capacitors are the correct LDO configuration.

### 3.7 USB-C service port (Sh 8)
- J7 is a USB-C receptacle wired as a device (UFP): R37 and R38 are 5.1 kΩ pull-downs on CC1 and CC2.
- U7 USBLC6-2SC6 provides ESD protection. R39 and R40 are 22 Ω series resistors on DP/DM.
- VBUS goes only to U7 pin 5 and is not sensed by the MCU. RM0468 p.2646 says the VBUS sensing pin does not need to be connected when HNP and SRP are both disabled. The device still needs a valid B-session indication to enter the powered state (RM0468 p.2642). Firmware must therefore force B-session valid with the override bits BVALOEN/BVALO in OTG_GOTGCTL (RM0468 p.2666), or use the equivalent HAL setting. Whether the STM32CubeH7 HAL exposes this directly is UNVERIFIED and must be checked in the pinned HAL version.
- The shield is tied to CHASSIS_GND.

### 3.8 CAN (Sh 4)
- FDCAN1 on PD0 (RX) and PD1 (TX), transceiver U5 TCAN1044VDRQ1 with VIO = +3V3 and VCC = +5V.
- PD2 drives STB, which R14 10 kΩ pulls up to +3V3, so the transceiver is in standby at boot.
- Split termination R15/R16 = 62 Ω with C33 4.7 nF, enabled by jumper J5.

## 4. Schematic concerns to raise with the hardware lead
1. **OV_FAULT is not observable.** The MCU cannot tell that the hardware OV cutoff has opened Q2. It can only infer this from VBAT_SENSE. Acceptable if firmware treats VBAT above the trip point as "feed forced off", but a status input would be better.
2. **No readback of +LV_IN_INV.** Firmware cannot verify that the LV feed turned on or off, for example if Q2 fails short. Consider this for a later revision.
3. **USB VBUS is not sensed.** This is workable in firmware with the B-session override. Flag it so nobody expects VBUS detection.
4. **PA0 source impedance is about 4.85 kΩ**, above the DS13313 RAIN limits for 16-bit and 12-bit modes. C47 = 100 nF mitigates it. Confirm the resistor tolerance for the scaling budget.
5. **No BOOT0 control.** ROM DFU or UART bootloader entry needs BOOT_ADD option-byte changes or a software jump. This matters only if the ROM bootloader is part of the update plan.
6. **EXT_GPIO protection assumes 3.3 V logic** (3.3 V TVS plus BAT54S clamps, DESIGN_NOTE §9 item 1). If the inverter drives 5 V, the clamps conduct continuously through the 1 kΩ series resistors. If it drives 12 V, check the TVS and clamp dissipation. Levels are unverified.
7. Doc inconsistency only: DESIGN_NOTE §3.1 still names Q2 as SQJ461EP, but the rev B table (M2) changed Q2 to NCE01P18K. The netlist shows NCE01P18K. This has no firmware impact.
