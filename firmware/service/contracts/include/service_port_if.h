#ifndef KDI1_SERVICE_PORT_IF_H
#define KDI1_SERVICE_PORT_IF_H

/**
 * @file service_port_if.h
 * @brief Frozen USB CDC + UART3 ASCII service-port contract v1.1 (WP6).
 *
 * Ownership:
 *   - Implemented by: WP6 Service Port (service task, prio 2, QM).
 *   - Consumed by: WP1/app integration (command table registration), WP7 Supervision
 *     (QM degradation via supervision_if.h), telemetry aggregator.
 *   - Freeze rule: changes require Firmware Lead approval.
 *
 * Architecture citations:
 *   - Architecture v1.5 section 15: USB CDC ACM on OTG_HS embedded FS PHY (PA11/PA12,
 *     VBUS sensing disabled, B-session valid forced per pinmap.md sec 3.7) and
 *     UART3 (PD8/PD9) share one ASCII command table.
 *   - Architecture v1.5 D7: v1 LV enable is service-port only, with mandatory unlock:
 *     "unlock <token>" then "lv on" within 5 s; token hash stored in WP1's
 *     CRC-protected flash config block (bsp_config_block.h). Any source can
 *     request "lv off".
 *   - Architecture v1.5 D6: On service-port session timeout (default 30 s, UNVERIFIED)
 *     while LV is enabled, service port requests Disable / LV off through safety_ctrl.
 *   - Architecture v1.5 section 12 & 22.0 A1: EXT_GPIO PE2-PE4 are inputs only,
 *     no pulls, reported as raw bitmask only.
 */

#include <stdbool.h>
#include <stdint.h>

/** @brief Maximum registered ASCII commands in the static command table (CD-08). */
#define SERVICE_PORT_MAX_CMDS           (24u)

/** @brief Maximum single ASCII input line length including terminator (bytes, CD-08). */
#define SERVICE_PORT_MAX_LINE_BYTES     (128u)

/** @brief Maximum tokenized arguments per command line (including command name, CD-08). */
#define SERVICE_PORT_MAX_ARGS           (8u)

/** @brief Maximum unlock token length in bytes (matches 32-byte unlock_token_hash input; KC-09). */
#define SVC_TOKEN_MAX_LEN               (32u)

/** @brief Unlock validity window before "lv on" (architecture v1.5 D7: 5 s). */
#define SERVICE_PORT_UNLOCK_WINDOW_MS   (5000u)

/**
 * @brief Default service-port session timeout when LV feed is enabled (D6, CD-07).
 *
 * UNVERIFIED against system needs (architecture v1.5 D6); configurable at build/init
 * time. A value of 0 ms is INVALID and rejected by service_port_init() (KC-09).
 */
#define SERVICE_PORT_SESSION_TIMEOUT_MS (30000u)

/** @brief Status / error codes for service port operations. */
typedef enum {
    SERVICE_PORT_OK = 0u,
    SERVICE_PORT_ERR_PARAM = 1u,
    SERVICE_PORT_ERR_TABLE_FULL = 2u,
    SERVICE_PORT_ERR_DUPLICATE = 3u,
    SERVICE_PORT_ERR_UNKNOWN_CMD = 4u,
    SERVICE_PORT_ERR_LOCKED = 5u,
    SERVICE_PORT_ERR_AUTH_FAIL = 6u,
    SERVICE_PORT_ERR_LINE_TOO_LONG = 7u,
    SERVICE_PORT_ERR_IO = 8u
} service_port_status_t;

/** @brief Transport channel identifier (USB CDC or UART3). */
typedef enum {
    SERVICE_CH_USB_CDC = 0u,
    SERVICE_CH_UART3 = 1u
} service_channel_t;

/** @brief Write callback passed to command handlers for bounded ASCII replies. */
typedef void (*service_write_fn_t)(service_channel_t ch,
                                   const char *text,
                                   uint32_t len);

/**
 * @brief Command handler signature.
 * @param ch     Channel on which the command arrived.
 * @param argc   Number of whitespace-separated tokens (>= 1).
 * @param argv   Array of NUL-terminated token pointers.
 * @param write  Output sink for formatted response text.
 * @return SERVICE_PORT_OK on success or error code.
 */
typedef service_port_status_t (*service_cmd_handler_t)(service_channel_t ch,
                                                       uint32_t argc,
                                                       const char * const *argv,
                                                       service_write_fn_t write);

/** @brief Static command table entry. */
typedef struct {
    const char            *name;     /**< Primary command keyword (e.g. "lv", "status"). */
    const char            *help;     /**< Short one-line usage description. */
    service_cmd_handler_t  handler;  /**< Non-null command handler callback. */
} service_cmd_desc_t;

/** @brief Read-only snapshot of service-port unlock and session state (D6, D7). */
typedef struct {
    uint32_t          last_rx_ms;           /**< OS tick (ms) of last valid line received. */
    uint32_t          unlock_expires_ms;    /**< OS tick (ms) when D7 5 s unlock expires. */
    uint32_t          session_timeout_ms;   /**< Active D6 session timeout (ms, always > 0). */
    uint32_t          rx_lines_count;       /**< Total complete command lines parsed. */
    uint32_t          auth_fail_count;      /**< Failed unlock attempts since boot. */
    service_channel_t active_channel;       /**< Channel that holds current unlock/session. */
    bool              unlocked;             /**< True while within D7 5 s unlock window. */
    bool              session_timed_out;    /**< True if D6 timeout triggered disable. */
    bool              usb_connected;        /**< True when USB CDC host DTR/session active. */
} service_session_status_t;

/**
 * @brief Initialize service-port state and clear command table.
 * @param session_timeout_ms D6 session timeout in milliseconds. MUST be > 0;
 *                           0 is invalid and returns SERVICE_PORT_ERR_PARAM (KC-09).
 * @context Pre-scheduler init or service task init. Never from ISR.
 */
service_port_status_t service_port_init(uint32_t session_timeout_ms);

/**
 * @brief Register one command descriptor in the static command table.
 * @param desc Pointer to caller-owned static descriptor (lifetime >= program).
 * @context Pre-scheduler init or service task init before polling. Never from ISR.
 */
service_port_status_t service_port_register_cmd(const service_cmd_desc_t *desc);

/**
 * @brief Poll USB CDC and UART3 RX buffers, dispatch lines, and enforce D6/D7 timers.
 *
 * Checks the D7 5 s unlock expiry and the D6 session timeout (requesting LV
 * disable via safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT)
 * on session timeout while LV is enabled).
 *
 * @param now_ms Current monotonic OS tick in milliseconds.
 * @context service task (prio 2) only. Never from ISR.
 */
service_port_status_t service_port_poll(uint32_t now_ms);

/**
 * @brief Attempt to unlock LV enable on the specified channel (architecture v1.5 D7).
 *
 * Verifies token against the CRC-protected unlock_token_hash in WP1's config block.
 * On match, arms the 5000 ms unlock window and notifies safety_ctrl.
 *
 * @param ch         Channel requesting unlock.
 * @param token      NUL-terminated ASCII token string (never logged or echoed).
 * @param token_len  Length of token in bytes (excluding NUL); MUST satisfy
 *                   1 <= token_len <= SVC_TOKEN_MAX_LEN (KC-09).
 * @param now_ms     Current monotonic OS tick in milliseconds.
 * @context service task (prio 2) only. Never from ISR.
 */
service_port_status_t service_port_unlock(service_channel_t ch,
                                          const char *token,
                                          uint32_t token_len,
                                          uint32_t now_ms);

/**
 * @brief Read current unlock and session status snapshot without blocking.
 * @param out_status Destination pointer (non-null).
 * @context Any unprivileged task context. Non-blocking, O(1).
 */
service_port_status_t service_port_get_session_status(service_session_status_t *out_status);

#endif /* KDI1_SERVICE_PORT_IF_H */
