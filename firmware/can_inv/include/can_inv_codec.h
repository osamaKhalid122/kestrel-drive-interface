/*
 * KDI-1 WP4 CAN: protocol codec for the 48 V motor inverter.
 *
 * Citations (inverter-interface-facts.md section 1):
 *   - Standard 11-bit IDs; all words little-endian ([INV-DOC-1] section 1.3, p.12).
 *   - 0x016 State ID: byte 0 STATE, bytes 1-2 fault bits, bytes 6-7 milliseconds since
 *     last command (saturates at 65535) ([INV-DOC-1] section 1.3.1.3, p.15-16; [INV-DOC-3] BO_ 22).
 *   - States ([INV-DOC-1] Table 3, p.7): 0 Init, 1 ReadyToSwitch, 2 ActivelySwitching,
 *     3 Faulted, 5 Disabling, 6 Faulting; 4, 7-8, 17-18 reserved.
 *   - 0x019 Command Packet: DLC 5, byte 0 COMMAND, bytes 1-4 DATA int32 little-endian
 *     ([INV-DOC-1] section 1.3.2.2, p.38). Disable 0x00, Clear Faults 0xFF ([INV-DOC-1] Table 35, p.39).
 *   - 0x01B EEPROM Get: DLC 8, byte 0 FIELD ([INV-DOC-1] p.42).
 *   - 0x01A EEPROM Set is never encoded in v1 (CD-04).
 *   - D5: torque (0x01) and velocity (0x02, 0x04) commands are never encoded.
 *
 * UNVERIFIED: the DLC of 0x016, 0x01C and 0x01D is not stated in inverter-interface-facts.md.
 * The decoder requires DLC >= 8 for 0x016 because it reads bytes 6-7.
 * UNVERIFIED: payload layout of 0x01C / 0x01D is not stated; only the 0x01C return codes
 * are listed ([INV-DOC-1] p.17). Those frames are classified, not decoded, in Phase A.
 */
#ifndef KDI1_CAN_INV_CODEC_H
#define KDI1_CAN_INV_CODEC_H

#include <stdbool.h>
#include <stdint.h>

#include "can_inv_if.h"

/* 0x01C EEPROM Set Response, transmitted by the inverter ([INV-DOC-1] section 1.3.1.1,
 * p.13). Local: contracts v1.1/v1.2 dropped the EEPROM_SET ID macros. */
#define CAN_INV_ID_EEPROM_SET_RSP_LOCAL (0x01Cu)

#define CAN_INV_FRAME_MAX_DLC       (8u)
#define CAN_INV_STD_ID_MAX          (0x7FFu)

#define CAN_INV_DLC_STATE           (8u)  /* minimum accepted; see UNVERIFIED note */
#define CAN_INV_DLC_CMD             (5u)
#define CAN_INV_DLC_EEPROM_GET      (8u)

/* Motion command bytes that D5 forbids ([INV-DOC-1] Table 35, p.39). Listed only so
 * tests can prove they are never produced. */
#define CAN_INV_CMD_TORQUE          (0x01u)
#define CAN_INV_CMD_VEL_EDEG_S      (0x02u)
#define CAN_INV_CMD_VEL_MRPM        (0x04u)

/* Classic CAN frame as exchanged with drv_fdcan (standard ID, data frame). */
typedef struct {
    uint32_t id;
    uint8_t  dlc;
    uint8_t  data[CAN_INV_FRAME_MAX_DLC];
    bool     extended;
    bool     remote;
    bool     fd;
} can_inv_frame_t;

typedef struct {
    can_inv_state_t state;       /* CAN_INV_STATE_UNKNOWN for reserved/undefined values */
    uint8_t         raw_state;   /* byte 0 as received */
    uint16_t        fault_bits;  /* bytes 1..2, little-endian */
    uint16_t        millis_since_last_cmd; /* bytes 6..7, little-endian */
} can_inv_state_msg_t;

typedef enum {
    CAN_INV_RX_STATE = 0u,          /* 0x016 decoded */
    CAN_INV_RX_EEPROM_SET_RSP,      /* 0x01C, classified only */
    CAN_INV_RX_EEPROM_GET_RSP,      /* 0x01D, classified only */
    CAN_INV_RX_IGNORED,             /* other ID, extended, remote or FD frame */
    CAN_INV_RX_MALFORMED            /* known ID with bad DLC or NULL argument */
} can_inv_rx_kind_t;

/* Map a raw 0x016 state byte to the contract enum. */
can_inv_state_t can_inv_codec_map_state(uint8_t raw_state);

/* Classify and, for 0x016, decode a received frame. out_state may be NULL if the
 * caller only needs the kind; it is written only for CAN_INV_RX_STATE. */
can_inv_rx_kind_t can_inv_codec_decode_rx(const can_inv_frame_t *frame,
                                         can_inv_state_msg_t *out_state);

/* Encode 0x019 Disable (0x00), DLC 5, DATA = 0. Returns false for NULL out. */
bool can_inv_codec_encode_disable(can_inv_frame_t *out);

/* Encode 0x019 Clear Faults (0xFF), DLC 5, DATA = 0, ONLY if inv_state is FAULTED
 * ([INV-DOC-1] p.6-7, p.16). Returns false otherwise and leaves *out untouched. */
bool can_inv_codec_encode_clear_faults(can_inv_state_t inv_state, can_inv_frame_t *out);

/* Encode 0x01B EEPROM Get, DLC 8, byte 0 = field_id, ONLY if inv_state is
 * READY_TO_SWITCH ([INV-DOC-1] p.55). Returns false otherwise. */
bool can_inv_codec_encode_eeprom_get(uint8_t field_id, can_inv_state_t inv_state,
                                     can_inv_frame_t *out);

/* Final TX guard: true only for frames WP4 is allowed to transmit in v1:
 * 0x019 DLC 5 with command Disable, or Clear Faults (DATA zero), or 0x01B DLC 8.
 * Everything else, including 0x01A and any 0x019 motion command, returns false. */
bool can_inv_codec_tx_allowed(const can_inv_frame_t *frame);

#endif /* KDI1_CAN_INV_CODEC_H */
