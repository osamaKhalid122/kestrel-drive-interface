#include "telemetry_if.h"
#include "contract_stubs.h"

#include <string.h>

static telemetry_snapshot_t s_snap;

void telemetry_stub_reset(void)
{
    (void)memset(&s_snap, 0, sizeof(s_snap));
    s_snap.verdict.pass_enc = SUPERVISION_PASS_ENC_FALSE;
}

void telemetry_stub_set_snapshot(const telemetry_snapshot_t *snap)
{
    if (snap != NULL) {
        s_snap = *snap;
    }
}

telemetry_status_t telemetry_if_get_snapshot(telemetry_snapshot_t *out_snap)
{
    if (out_snap == NULL) {
        return TELEMETRY_ERR_PARAM;
    }
    *out_snap = s_snap;
    return TELEMETRY_OK;
}
