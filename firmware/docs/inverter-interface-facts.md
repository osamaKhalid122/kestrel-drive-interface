# 48 V motor inverter: facts the KDI-1 interface-board firmware needs

Sources. Vendor documents are cited by generic IDs; the mapping to the real documents is kept privately outside the repo.
- **[INV-DOC-1]**: inverter documentation, Release 1.5, November 13, 2026, 69 PDF pages. Page numbers below are the printed page numbers. Printed page = PDF page - 3.
- **[INV-DOC-2]**: inverter datasheet, Revision 3, February 2026, 5 pages.
- **[INV-DOC-3]**: the CAN DBC that ships with the vendor configuration tool, Release 1.25 (2026-10-22).
- **[INV-DOC-4]**: the vendor configuration tool manual, Release 1.25. Its text matches [INV-DOC-1] Release 1.5 apart from layout, so [INV-DOC-1] is cited.
- Vendor web text exports (datasheet page, product page, connector page, blog posts) were used only to cross-check.

Text was extracted with `pdftotext -layout` (poppler-utils).

## 1. CAN protocol

| Fact | Source |
|---|---|
| The motor controller uses **Standard CAN IDs** (11-bit). "In future versions, the ability to customize the communication protocol will be possible." | [INV-DOC-1] §1.3, p.12 |
| All words are packed **little-endian** by default. | [INV-DOC-1] §1.3 note, p.12; EEPROM values little-endian, §1.4.1, p.43 |
| **Bitrate: not stated** in [INV-DOC-1], [INV-DOC-2], [INV-DOC-3] or the web exports. UNVERIFIED. | searched all sources |
| **Classic CAN vs CAN FD: not stated.** Every message in [INV-DOC-3] has DLC ≤ 8, and nothing mentions FD. Treat as classic CAN 2.0A until the inverter vendor confirms. | [INV-DOC-3] BO_ records; [INV-DOC-1] §1.3 |
| The product page says "CAN/J1939", but the published protocol uses standard 11-bit IDs and never mentions J1939 framing. Treat J1939 as unsupported unless the inverter vendor confirms it. | the vendor product page vs [INV-DOC-1] p.12 |
| After LV power is applied, "After a short (<=5 second) delay, the unit will start emitting telemetry packets over the CAN bus." | [INV-DOC-1] §1.1.1, p.2 |
| Telemetry **periods are not published**. [INV-DOC-3] has no GenMsgCycleTime attributes. UNVERIFIED. | [INV-DOC-3] |

### 1.1 Messages transmitted by the inverter ([INV-DOC-1] §1.3.1.1, p.13)
0x012 Resolver; 0x016 State ID; 0x01C EEPROM Set Response; 0x01D EEPROM Get Response; 0x020 DQ Currents; 0x021 PWM Duty Cycles; 0x022 DQ PID Integral + DC Current estimate; 0x023 Torque/Velocity Feedback; 0x025 Electrical Angle; 0x029 Switching Misc Data; 0x02A DQ Refs; 0x031 Power Data; 0x306 GPIO State; 0x310–0x31B Temperature Data; 0x31C External RTD; 0x31D/0x31E/0x31F fault-trigger snapshots (sent only while the relevant fault is latched); 0x320–0x324 current and voltage sense readings.
[INV-DOC-3] adds further TX IDs that [INV-DOC-1] does not describe: 0x030, 0x031 (DC_Power_Telemetry), 0x0FC–0x0FF (hard-fault dumps), 0x325–0x32D, 0x330–0x335, 0x340–0x342, and 0x401–0x405 (oscilloscope dump). Treat these as undocumented.

### 1.2 Messages received by the inverter ([INV-DOC-1] §1.3.2.1, p.37)
| ID | Name | Format |
|---|---|---|
| 0x019 | Command Packet | DLC 5. Byte 0 = COMMAND (u8). Bytes 1–4 = DATA (i32, little-endian). [INV-DOC-1] §1.3.2.2, p.38; [INV-DOC-3] BO_ 25 |
| 0x202 | Set DC Current Limit | DLC 4. Discharge limit i16 (scale 10) in bytes 0–1, charge limit i16 (scale 10) in bytes 2–3. The limit stays until another packet arrives or the unit is power-cycled. [INV-DOC-1] §1.3.2.3, p.39–40 |
| 0x01A | EEPROM Set Parameter | DLC 8. Byte 0 = FIELD, bytes 1–4 = DATA, rest reserved 0. [INV-DOC-1] p.41 |
| 0x01B | EEPROM Get Parameter | DLC 8. Byte 0 = FIELD. [INV-DOC-1] p.42 |

### 1.3 Commands in 0x019 ([INV-DOC-1] Table 6, p.10; Table 35, p.39)
| Command | ID | DATA |
|---|---|---|
| Disable | 0x00 | unused, 0 |
| Enable, torque control | 0x01 | torque in Nm, scale 10 |
| Enable, velocity control, edeg/s | 0x02 | electrical degrees per second |
| Enable, velocity control, MRPM | 0x04 | mechanical RPM |
| Clear Faults | 0xFF | unused, 0 |

[INV-DOC-3] also lists 0xFD "DqSelfTest" and 0xFE "GateDriverSelfTest" ([INV-DOC-3] VAL_ 25). [INV-DOC-1] does not document them.

### 1.4 State ID 0x016: heartbeat and faults ([INV-DOC-1] §1.3.1.3, p.15–16)
- Byte 0 = STATE. Bytes 1–2 = fault bits. Bytes 6–7 = "MESSAGE HEARTBEAT TIMESTAMP: milliseconds since last heartbeat, saturates at 65535 ms" (p.16).
- [INV-DOC-3] names that field **MILLIS_SINCE_LAST_CMD** ([INV-DOC-3] BO_ 22). So the "heartbeat" is the time since the last command packet the inverter received.
- States ([INV-DOC-1] Table 3, p.7): 0 Init; 1 ReadyToSwitch (disabled, no latched faults); 2 ActivelySwitching; 3 Faulted; 5 Disabling (winding down, for example out of flux weakening); 6 Faulting (winding down after a fault; faults cannot be cleared until it reaches Faulted); 4, 7–8 and 17–18 reserved.
- Fault bits latch and stay set until a Clear Faults command (0x019, 0xFF) is sent (p.16).
- Fault bits: OVC, ISNS_LOC, OVT, TSNS_LOC, HVN_NP_OV, NP_HVP_OV, RDC_FLT, HVIL_FLT, DC_PH_FLT, HV_UV_FLT, HW_WDG_FLT, NAN_FLT (p.15).

### 1.5 CAN timeout ([INV-DOC-1] §1.2.5, p.12; §1.4.1, p.45)
- Slow fault **loss_of_comms**: evaluated every 50 ms. Trigger: now_ms − last_command_timestamp_ms > eeprom.can_timeout_ms (p.12).
- EEPROM field 41 **CanTimeoutMs**: "If more than this many milliseconds elapses between command packets on the CANBus, the motor controller will fault." (p.45).
- A dump in the docs shows **CanTimeoutMs: 1000** ([INV-DOC-1] p.52–54). This looks like a unit default, but it is not labelled as the factory default.
- A CAN timeout or a slow or fast fault moves the unit toward Faulted (state diagram, p.6).
- **Firmware implication:** the interface board must send 0x019 command packets periodically, at an interval well below CanTimeoutMs, whenever it is the controlling host. Otherwise the inverter faults. The command rate itself is not specified.

### 1.6 EEPROM over CAN
- Writes are allowed only when the controller "is powered on and in the ReadyToSwitch state" ([INV-DOC-1] §1.4.2.2.1, p.55).
- Set Response 0x01C return codes: 0x00 success; 0xFF not in a safe state to alter configs (must be ReadyToSwitch or Faulted); 0xFE unrecognized key; 0xFD needs special unlock; 0xFC invalid or out of bounds ([INV-DOC-1] p.17).

## 2. Ethernet and other protocols
- "Communication to the device occurs through CAN and Automotive Ethernet (100BASE-T1). Configuration and operation can occur through either of these interfaces." [INV-DOC-2] p.4.
- [INV-DOC-1] Release 1.5 routes 100BASE-T1 through the 20-pin LV connector: pin 8 ETHERNET_N, pin 13 ETHERNET_P (§2.3.4, p.64). [INV-DOC-2] Rev 3 lists a separate TE 9-2367359-1 connector for Automotive Ethernet (p.3–4). The board handles both with 0 Ω selectors (DESIGN_NOTE §3.2).
- **No Ethernet protocol is published**: no IP addressing, transport, message format or leader/follower role. UNVERIFIED.
- LIN is mentioned only generically on the home page ("Compatible with LIN, CAN and Ethernet"). Nothing on the inverter LV pinout carries LIN.

## 3. Power-up and LV sequencing
- LV input **+LV_IN: 11 V to 52 V**. Nominal LV current draw 0.5–1.5 A. [INV-DOC-2] p.3; [INV-DOC-1] §2.3.4, p.64.
- Minimum harness: LV ground, +LV_IN (11–52 V), CAN, and resolver. [INV-DOC-1] §2.1.2, p.60.
- After LV power is applied, telemetry starts within ≤ 5 s. The unit starts in Init and moves to ReadyToSwitch if its sensors are healthy. [INV-DOC-1] §1.1.1–1.1.2, p.2.
- No other LV sequencing rule is published: no ramp requirement, no minimum off time, no inrush figure. UNVERIFIED.
- The LV ground has "a weak parallel RC connection from LV ground to the chassis". [INV-DOC-2] p.4.

## 4. Fault and safe-state behaviour
- Enable requires a valid Enable command (0x01, 0x02 or 0x04) over CAN. Disable is 0x00, and the diagram also shows 0xFF as a disable path. [INV-DOC-1] p.6.
- Fast faults are evaluated every 32 µs by the low-level state machine: OVC, HVN_NP_OV, NP_HVP_OV, RDC_FLT, DC_PH_FLT, HV_UV_FLT, ISNS_LOC, HW_WDG_FLT. [INV-DOC-1] §1.2.4, p.11.
- Slow faults are evaluated every 50 ms: loss_of_comms (CAN timeout), OVT, TSNS_LOC, HVIL_FLT. [INV-DOC-1] §1.2.5, p.12.
- On a fault or disable while flux weakening, the unit keeps switching while it winds down (Disabling or Faulting) before it stops. [INV-DOC-1] p.7.
- Faults are cleared only by Clear Faults (0xFF) once the unit is in Faulted. [INV-DOC-1] p.6–7, p.16.
- **Firmware implication:** cutting the LV feed is not a documented way to stop the inverter, and its effect on an energized HV bus is not documented. The orderly stop is a CAN Disable (0x00). The LV feed switch is for power sequencing and for removing LV power, not for torque control.

## 5. EXT_GPIO and encoder interfaces
- LV connector pins: 4 EXT_GPIO_0, 5 EXT_GPIO_1, 11 EXT_GPIO_2, all described only as "External GPIO". [INV-DOC-1] §2.3.4, p.64.
- **EXT_GPIO voltage levels, direction and function are not published.** UNVERIFIED.
- 0x306 "GPIO State / External GPIO Data" is marked "To be implemented". [INV-DOC-1] §1.3.1.14, p.27.
- Resolver/encoder pins: 15/20 EXC±/Z±, 9/17 COS±/A±, 14/12 SIN±/B±. Pin 19 is ENCODER_POWER, "Encoder supply (5V)". [INV-DOC-1] p.64.
- **ENCODER_POWER current limit and direction are not published.** The board passes it through from the inverter to J3 through a 500 mA PTC, F3 (DESIGN_NOTE rev B, R5). UNVERIFIED.
- Supported feedback: resolver (recommended), digital encoder, sensorless. [INV-DOC-2] p.4.
- The resolver, encoder, ENCODER_POWER and RTD signals are passive pass-throughs on this board and do not reach the MCU (pinmap.md §2). Firmware has no direct control over them.
- **Internal CAN termination: not stated** in any inverter vendor document. UNVERIFIED. The board has jumper J5 for its own split termination.

## 6. Summary of gaps
| Item | Status |
|---|---|
| CAN bitrate | Not published |
| Classic CAN vs FD | Not published; DLC ≤ 8 suggests classic |
| Telemetry periods | Not published |
| Command rate expected by the inverter | Not published; timeout default appears to be 1000 ms |
| Ethernet protocol | Not published |
| 100BASE-T1 leader/follower role of the inverter | Not published |
| EXT_GPIO levels, direction, function | Not published |
| ENCODER_POWER current limit | Not published |
| Internal CAN termination | Not published |
| LV inrush, ramp, off-time requirements | Not published |
