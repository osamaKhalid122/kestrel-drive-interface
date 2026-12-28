#ifndef KDI1_SERVICE_INTERNAL_H
#define KDI1_SERVICE_INTERNAL_H

/**
 * @file service_internal.h
 * @brief WP6 internal interface between the service_port core and the command set.
 *
 * Not a public API. Shared only inside WP6.
 */

#include "service_hooks_cfg.h"
#include <stdbool.h>
#include <stdint.h>

#include "bsp_config_block.h"
#include "can_inv_if.h"
#include "service_port_if.h"

/** @brief Lead ruling 2: unlock is per channel; only one channel holds it at a time. */
#define SERVICE_UNLOCK_PER_CHANNEL            (1u)

/** @brief Lead ruling 4: only accepted commands refresh the D6 session timer. */
#define SERVICE_SESSION_REFRESH_ACCEPTED_ONLY (1u)

/** @brief Lead ruling 3: CR, LF and CRLF each count as one line terminator. */
#define SERVICE_LINE_END_CRLF_ONCE            (1u)

/** @brief Consecutive failed unlocks before lockout. UNVERIFIED: Lead choice. */
#define SERVICE_UNLOCK_FAIL_LIMIT             (5u)

/** @brief Lockout duration after SERVICE_UNLOCK_FAIL_LIMIT failures (ms). UNVERIFIED: Lead choice. */
#define SERVICE_UNLOCK_LOCKOUT_MS             (60000u)

/** @brief Bounded EEPROM read timeout (contracts KC-04 / CD-14: max 100 ms). */
#define SERVICE_EEPROM_TIMEOUT_MS             CAN_INV_EEPROM_MAX_TIMEOUT_MS

/** @brief Bytes fetched from one driver per poll (bounded work per cycle). */
#define SERVICE_POLL_RX_BUDGET_BYTES          (64u)

/** @brief Maximum command name length (WP6-05). */
#define SERVICE_CMD_NAME_MAX_LEN              (31u)

/** @brief Number of service channels. */
#define SERVICE_CHANNEL_COUNT                 (2u)

/** @brief Reboot hook (integration supplies the software reset). */
typedef void (*service_reboot_fn_t)(void);

void service_port_set_reboot_hook(service_reboot_fn_t fn);

/**
 * @brief Provide the flash config block (copied by privileged init; sector 7 is
 *        privileged-RO after WP1-05). Stored only if magic, version and CRC-32 are valid.
 * @return true if the block was accepted.
 */
bool service_port_set_config(const bsp_flash_cfg_block_t *blk);

/** @brief Current processing time (now_ms of the active poll or unlock call). */
uint32_t service_port_now_ms(void);

/** @brief True if ch holds an unexpired unlock at the current processing time. */
bool service_port_channel_unlocked(service_channel_t ch);

/** @brief Consume (clear) any unlock, and notify safety_ctrl. */
void service_port_consume_unlock(void);

/** @brief Mark the line being dispatched as an accepted command (D6 refresh). */
void service_port_mark_accepted(void);

/** @brief Record that ch enabled LV: ch becomes the D6 session channel. */
void service_port_session_start(service_channel_t ch);

/** @brief True when the LV feed is off (SAFE_OFF, STANDBY_LV_OFF, FAULT_OFF). */
bool service_port_lv_is_off(void);

/** @brief Write a NUL-terminated reply followed by CRLF to ch. */
void service_reply(service_channel_t ch, service_write_fn_t write, const char *text);

/** @brief Request the reboot hook if installed. Returns true if a hook ran. */
bool service_port_request_reboot(void);

/** @brief Command table access for "help". */
uint32_t service_port_cmd_count(void);
const service_cmd_desc_t *service_port_cmd_at(uint32_t index);

#if defined(KDI1_TEST_HOOKS)
/* Host-test only hooks (see service_port.c). */
bool service_port_test_name_equal(const char *a, const char *b);
void service_port_test_set_auth_fail_count(uint32_t v);
void service_port_test_set_seq_odd(void);
void service_port_test_set_initialized(bool v);
void service_port_test_tear_seq(bool v);
void service_port_test_tear_seq_times(uint32_t n);
uint32_t service_port_test_seq_attempts(void);
void service_port_test_zero(char *buf, uint32_t len);
bool service_port_test_hash_erased(const uint8_t hash[32]);
bool service_port_test_hash_blank(const uint8_t hash[32]);
#endif

/* Lead macro standard: test hooks must never be compiled into a RELEASE build. */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_HOST_BOUNDED_LOOP) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_HOST_BOUNDED_LOOP must not be defined in a BUILD_PROFILE_RELEASE build"
#endif

/** @brief Bounded seqlock read attempts in get_session_status (WP6-03). */
#define SERVICE_SEQLOCK_MAX_RETRIES (8u)

#endif /* KDI1_SERVICE_INTERNAL_H */

