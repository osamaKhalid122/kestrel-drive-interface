/*
 * KDI-1 WP4 CAN: protocol codec for the 48 V motor inverter.
 * See can_inv_codec.h for citations.
 */
#include "can_inv_codec.h"

#include <stddef.h>
#include <string.h>

static uint16_t codec_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8u));
}

static void codec_frame_clear(can_inv_frame_t *f, uint32_t id, uint8_t dlc)
{
    (void)memset(f, 0, sizeof(*f));
    f->id = id;
    f->dlc = dlc;
    f->extended = false;
    f->remote = false;
    f->fd = false;
}

can_inv_state_t can_inv_codec_map_state(uint8_t raw_state)
{
    can_inv_state_t s;

    switch (raw_state) {
    case 0u:
        s = CAN_INV_STATE_INIT;
        break;
    case 1u:
        s = CAN_INV_STATE_READY_TO_SWITCH;
        break;
    case 2u:
        s = CAN_INV_STATE_ACTIVELY_SWITCHING;
        break;
    case 3u:
        s = CAN_INV_STATE_FAULTED;
        break;
    case 5u:
        s = CAN_INV_STATE_DISABLING;
        break;
    case 6u:
        s = CAN_INV_STATE_FAULTING;
        break;
    default:
        s = CAN_INV_STATE_UNKNOWN;
        break;
    }
    return s;
}

can_inv_rx_kind_t can_inv_codec_decode_rx(const can_inv_frame_t *frame,
                                         can_inv_state_msg_t *out_state)
{
    can_inv_rx_kind_t kind = CAN_INV_RX_MALFORMED;

    if (frame != NULL) {
        if (frame->extended || frame->remote || frame->fd || (frame->id > CAN_INV_STD_ID_MAX)) {
            kind = CAN_INV_RX_IGNORED;
        } else if (frame->id == CAN_INV_ID_STATE_RX) {
            if ((frame->dlc >= CAN_INV_DLC_STATE) && (frame->dlc <= CAN_INV_FRAME_MAX_DLC)) {
                kind = CAN_INV_RX_STATE;
                if (out_state != NULL) {
                    out_state->raw_state = frame->data[0];
                    out_state->state = can_inv_codec_map_state(frame->data[0]);
                    out_state->fault_bits = codec_le16(&frame->data[1]);
                    out_state->millis_since_last_cmd = codec_le16(&frame->data[6]);
                }
            } else {
                kind = CAN_INV_RX_MALFORMED;
            }
        } else if (frame->id == CAN_INV_ID_EEPROM_SET_RSP_LOCAL) {
            kind = CAN_INV_RX_EEPROM_SET_RSP;
        } else if (frame->id == CAN_INV_ID_EEPROM_GET_RSP_RX) {
            /* 0x01D DLC is not stated in inverter-interface-facts.md (UNVERIFIED).
             * Accept only DLC 8, the length of the matching 0x01B request
             * (CAN_INV_DLC_EEPROM_GET). Short or longer DLCs are malformed. */
            if (frame->dlc == (uint8_t)CAN_INV_DLC_EEPROM_GET) {
                kind = CAN_INV_RX_EEPROM_GET_RSP;
            } else {
                kind = CAN_INV_RX_MALFORMED;
            }
        } else {
            /* Any other standard data frame (telemetry the board does not decode). */
            kind = CAN_INV_RX_IGNORED;
            if (out_state != NULL) {
                out_state->raw_state = 0u; /* not decoded; field unused for this kind */
            }
        }
    }
    return kind;
}

bool can_inv_codec_encode_disable(can_inv_frame_t *out)
{
    bool ok = false;

    if (out != NULL) {
        codec_frame_clear(out, CAN_INV_ID_CMD_TX, (uint8_t)CAN_INV_DLC_CMD);
        out->data[0] = (uint8_t)CAN_INV_CMD_DISABLE;
        ok = true;
    }
    return ok;
}

bool can_inv_codec_encode_clear_faults(can_inv_state_t inv_state, can_inv_frame_t *out)
{
    bool ok = false;

    if ((out != NULL) && (inv_state == CAN_INV_STATE_FAULTED)) {
        codec_frame_clear(out, CAN_INV_ID_CMD_TX, (uint8_t)CAN_INV_DLC_CMD);
        out->data[0] = (uint8_t)CAN_INV_CMD_CLEAR_FAULTS;
        ok = true;
    }
    return ok;
}

bool can_inv_codec_encode_eeprom_get(uint8_t field_id, can_inv_state_t inv_state,
                                     can_inv_frame_t *out)
{
    bool ok = false;

    if ((out != NULL) && (inv_state == CAN_INV_STATE_READY_TO_SWITCH)) {
        codec_frame_clear(out, CAN_INV_ID_EEPROM_GET_TX, (uint8_t)CAN_INV_DLC_EEPROM_GET);
        out->data[0] = field_id;
        ok = true;
    }
    return ok;
}

static bool codec_data_zero_from(const can_inv_frame_t *f, uint8_t first)
{
    bool zero = true;
    uint8_t i;

    for (i = first; i < (uint8_t)CAN_INV_DLC_CMD; i++) {
        if (f->data[i] != 0u) {
            zero = false;
        }
    }
    return zero;
}

bool can_inv_codec_tx_allowed(const can_inv_frame_t *frame)
{
    bool allowed = false;

    if ((frame != NULL) && (!frame->extended) && (!frame->remote) && (!frame->fd)) {
        if (frame->id == CAN_INV_ID_CMD_TX) {
            if ((frame->dlc == CAN_INV_DLC_CMD) && codec_data_zero_from(frame, 1u)) {
                allowed = (frame->data[0] == CAN_INV_CMD_DISABLE) ||
                          (frame->data[0] == CAN_INV_CMD_CLEAR_FAULTS);
            }
        } else if (frame->id == CAN_INV_ID_EEPROM_GET_TX) {
            allowed = (frame->dlc == CAN_INV_DLC_EEPROM_GET);
        } else {
            allowed = false; /* includes 0x01A (CD-04) and 0x202 */
        }
    }
    return allowed;
}

/* D5: the motion command bytes are documented here and must differ from the two
 * supervisory commands, so the TX guard can never admit them. */
_Static_assert((CAN_INV_CMD_TORQUE != CAN_INV_CMD_DISABLE) &&
               (CAN_INV_CMD_VEL_EDEG_S != CAN_INV_CMD_DISABLE) &&
               (CAN_INV_CMD_VEL_MRPM != CAN_INV_CMD_DISABLE) &&
               (CAN_INV_CMD_TORQUE != CAN_INV_CMD_CLEAR_FAULTS) &&
               (CAN_INV_CMD_VEL_EDEG_S != CAN_INV_CMD_CLEAR_FAULTS) &&
               (CAN_INV_CMD_VEL_MRPM != CAN_INV_CMD_CLEAR_FAULTS),
               "motion commands distinct from Disable/Clear Faults");
