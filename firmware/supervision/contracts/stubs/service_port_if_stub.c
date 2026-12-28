#include "service_port_if.h"
#include "contract_stubs.h"

#include <string.h>

static service_session_status_t s_session;
static service_cmd_desc_t       s_cmds[SERVICE_PORT_MAX_CMDS];
static uint32_t                 s_cmd_count = 0u;

void service_port_stub_reset(void)
{
    (void)memset(&s_session, 0, sizeof(s_session));
    (void)memset(s_cmds, 0, sizeof(s_cmds));
    s_session.session_timeout_ms = SERVICE_PORT_SESSION_TIMEOUT_MS;
    s_cmd_count = 0u;
}

void service_port_stub_set_session(const service_session_status_t *st)
{
    if (st != NULL) {
        s_session = *st;
    }
}

uint32_t service_port_stub_registered_cmd_count(void)
{
    return s_cmd_count;
}

service_port_status_t service_port_init(uint32_t session_timeout_ms)
{
    if (session_timeout_ms == 0u) {
        return SERVICE_PORT_ERR_PARAM;
    }
    service_port_stub_reset();
    s_session.session_timeout_ms = session_timeout_ms;
    return SERVICE_PORT_OK;
}

service_port_status_t service_port_register_cmd(const service_cmd_desc_t *desc)
{
    uint32_t i;

    if ((desc == NULL) || (desc->name == NULL) || (desc->handler == NULL)) {
        return SERVICE_PORT_ERR_PARAM;
    }
    if (s_cmd_count >= SERVICE_PORT_MAX_CMDS) {
        return SERVICE_PORT_ERR_TABLE_FULL;
    }
    for (i = 0u; i < s_cmd_count; i++) {
        if (strcmp(s_cmds[i].name, desc->name) == 0) {
            return SERVICE_PORT_ERR_DUPLICATE;
        }
    }
    s_cmds[s_cmd_count] = *desc;
    s_cmd_count += 1u;
    return SERVICE_PORT_OK;
}

service_port_status_t service_port_poll(uint32_t now_ms)
{
    if (s_session.unlocked && ((now_ms - s_session.unlock_expires_ms) < 0x80000000u)) {
        s_session.unlocked = false;
    }
    return SERVICE_PORT_OK;
}

service_port_status_t service_port_unlock(service_channel_t ch,
                                          const char *token,
                                          uint32_t token_len,
                                          uint32_t now_ms)
{
    if ((token == NULL) || (token_len == 0u) || (token_len > SVC_TOKEN_MAX_LEN)) {
        s_session.auth_fail_count += 1u;
        return SERVICE_PORT_ERR_AUTH_FAIL;
    }
    s_session.active_channel = ch;
    s_session.unlocked = true;
    s_session.unlock_expires_ms = now_ms + SERVICE_PORT_UNLOCK_WINDOW_MS;
    s_session.last_rx_ms = now_ms;
    return SERVICE_PORT_OK;
}

service_port_status_t service_port_get_session_status(service_session_status_t *out_status)
{
    if (out_status == NULL) {
        return SERVICE_PORT_ERR_PARAM;
    }
    *out_status = s_session;
    return SERVICE_PORT_OK;
}
