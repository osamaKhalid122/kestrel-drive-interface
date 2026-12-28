#include "supervision_app.h"

#include <stddef.h>

/*
 * Static ring-buffer logger protected by a static OSAL mutex with bounded timeout
 * SUPERVISION_LOG_MUTEX_TIMEOUT_MS (5 ms; OSAL_WAIT_FOREVER forbidden per KC-04).
 *
 * Note (KC-10 / CERT DCL39-C): supervision_log_entry_t has natural trailing padding
 * after char msg[97]; entries are copied field-by-field and never raw-serialized.
 */
static osal_mutex_storage_t    s_log_mutex_storage;
static osal_mutex_handle_t     s_log_mutex;
static supervision_log_entry_t s_log_ring[SUPERVISION_LOG_CAPACITY];
static uint32_t                s_log_head;
static uint32_t                s_log_tail;
static uint32_t                s_log_count;
static supervision_log_level_t s_log_level;
static uint32_t                s_log_drop_count;

_Static_assert(SUPERVISION_LOG_MAX_MSG_BYTES >= 48u,
               "SUPERVISION_LOG_MAX_MSG_BYTES must hold max formatted reset reason (34 B)");

static uint32_t svc_log_append_str(char *dst, uint32_t dst_cap, uint32_t pos, const char *src)
{
    uint32_t p = pos;

    if ((dst != NULL) && (src != NULL) && (dst_cap > 0u) && (p < dst_cap)) {
        uint32_t i = 0u;

        while (((p + 1u) < dst_cap) && (src[i] != '\0')) {
            dst[p] = src[i];
            p++;
            i++;
        }
        dst[p] = '\0';
    }
    return p;
}

static bool svc_log_level_valid(supervision_log_level_t level)
{
    return (level == SUPERVISION_LOG_ERROR) ||
           (level == SUPERVISION_LOG_WARN) ||
           (level == SUPERVISION_LOG_INFO) ||
           (level == SUPERVISION_LOG_DEBUG);
}

void svc_log_init(uint32_t reset_reason_mask, uint32_t now_ms)
{
    char msg[SUPERVISION_LOG_MAX_MSG_BYTES + 1u];
    uint32_t pos = 0u;
    supervision_log_level_t sev = SUPERVISION_LOG_INFO;

    s_log_head = 0u;
    s_log_tail = 0u;
    s_log_count = 0u;
    s_log_level = SUPERVISION_LOG_INFO;
    s_log_drop_count = 0u;

    s_log_mutex.impl = NULL;
    (void)osal_mutex_create_static(&s_log_mutex_storage, &s_log_mutex);

    pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, "kdi1 rst:");
    if (reset_reason_mask == TELEMETRY_RST_NONE) {
        pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, " NONE");
    } else {
        if ((reset_reason_mask & TELEMETRY_RST_POR) != 0u) {
            pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, " POR");
        }
        if ((reset_reason_mask & TELEMETRY_RST_PIN) != 0u) {
            pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, " PIN");
        }
        if ((reset_reason_mask & TELEMETRY_RST_SW) != 0u) {
            pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, " SW");
        }
        if ((reset_reason_mask & TELEMETRY_RST_IWDG) != 0u) {
            pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, " IWDG");
            sev = SUPERVISION_LOG_WARN;
        }
        if ((reset_reason_mask & TELEMETRY_RST_WWDG) != 0u) {
            pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, " WWDG");
            sev = SUPERVISION_LOG_WARN;
        }
        if ((reset_reason_mask & TELEMETRY_RST_BOR) != 0u) {
            pos = svc_log_append_str(msg, (uint32_t)sizeof(msg), pos, " BOR");
            sev = SUPERVISION_LOG_WARN;
        }
    }
    (void)pos;
    (void)supervision_log_write(sev, now_ms, msg);
}

supervision_status_t supervision_log_set_level(supervision_log_level_t level)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;

    if (svc_log_level_valid(level)) {
        if (osal_mutex_lock(s_log_mutex, SUPERVISION_LOG_MUTEX_TIMEOUT_MS) == OSAL_OK) {
            s_log_level = level;
            (void)osal_mutex_unlock(s_log_mutex);
            st = SUPERVISION_OK;
        } else {
            st = SUPERVISION_ERR_QUEUE_FULL;
        }
    }
    return st;
}

supervision_log_level_t supervision_log_get_level(void)
{
    supervision_log_level_t lvl = s_log_level;

    if (osal_mutex_lock(s_log_mutex, SUPERVISION_LOG_MUTEX_TIMEOUT_MS) == OSAL_OK) {
        lvl = s_log_level;
        (void)osal_mutex_unlock(s_log_mutex);
    }
    return lvl;
}

supervision_status_t supervision_log_write(supervision_log_level_t level,
                                           uint32_t now_ms,
                                           const char *msg)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;

    if ((msg != NULL) && svc_log_level_valid(level)) {
        if (osal_mutex_lock(s_log_mutex, SUPERVISION_LOG_MUTEX_TIMEOUT_MS) == OSAL_OK) {
            st = SUPERVISION_OK;
            if ((uint32_t)level <= (uint32_t)s_log_level) {
                supervision_log_entry_t *dst = &s_log_ring[s_log_head];
                uint32_t len = 0u;

                dst->timestamp_ms = now_ms;
                dst->level = level;
                while ((len < SUPERVISION_LOG_MAX_MSG_BYTES) && (msg[len] != '\0')) {
                    dst->msg[len] = msg[len];
                    len++;
                }
                dst->msg[len] = '\0';
                dst->msg_len = len;

                s_log_head = (s_log_head + 1u) % SUPERVISION_LOG_CAPACITY;
                if (s_log_count < SUPERVISION_LOG_CAPACITY) {
                    s_log_count++;
                } else {
                    s_log_tail = (s_log_tail + 1u) % SUPERVISION_LOG_CAPACITY;
                }
            }
            (void)osal_mutex_unlock(s_log_mutex);
        } else {
            s_log_drop_count++;
            st = SUPERVISION_ERR_QUEUE_FULL;
        }
    }
    return st;
}

supervision_status_t supervision_log_read(supervision_log_entry_t *out_entry)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;

    if (out_entry != NULL) {
        if (osal_mutex_lock(s_log_mutex, SUPERVISION_LOG_MUTEX_TIMEOUT_MS) == OSAL_OK) {
            if (s_log_count == 0u) {
                st = SUPERVISION_ERR_EMPTY;
            } else {
                const supervision_log_entry_t *src = &s_log_ring[s_log_tail];
                uint32_t i = 0u;

                out_entry->timestamp_ms = src->timestamp_ms;
                out_entry->level = src->level;
                out_entry->msg_len = src->msg_len;
                for (i = 0u; i <= src->msg_len; i++) {
                    out_entry->msg[i] = src->msg[i];
                }

                s_log_tail = (s_log_tail + 1u) % SUPERVISION_LOG_CAPACITY;
                s_log_count--;
                st = SUPERVISION_OK;
            }
            (void)osal_mutex_unlock(s_log_mutex);
        } else {
            st = SUPERVISION_ERR_EMPTY;
        }
    }
    return st;
}

uint32_t supervision_get_log_drop_count(void)
{
    return s_log_drop_count;
}

#if defined(KDI1_SUPERVISION_TEST_HOOKS)
void svc_log_test_set_mutex_locked(bool locked)
{
    if (locked) {
        (void)osal_mutex_lock(s_log_mutex, OSAL_WAIT_NONE);
    } else {
        (void)osal_mutex_unlock(s_log_mutex);
    }
}

uint32_t svc_log_test_append_str(char *dst, uint32_t dst_cap, uint32_t pos, const char *src)
{
    return svc_log_append_str(dst, dst_cap, pos, src);
}
#endif
