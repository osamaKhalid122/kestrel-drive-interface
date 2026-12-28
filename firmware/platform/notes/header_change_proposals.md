# WP1 Header Change Proposals (Pending Contracts v1.1 Landing)

## WP1-01 / AC-W1-01 — `include/bsp_verdict_q.h` (Pending Contracts v1.1 `supervision_if.h`)

**Lead Ruling (`ask-jfvwka`):**
- There is **ONE** canonical verdict type: `supervision_verdict_t` in Contracts v1.1 `supervision_if.h`:
  `{ uint32_t sequence; uint32_t timestamp_ms; uint32_t pass_enc; uint32_t failed_safety_mask; uint32_t degraded_qm_mask; }`
  where `pass_enc` uses `BSP_VERDICT_PASS_TRUE` (`0xA5A55A5Au`) and `BSP_VERDICT_PASS_FALSE` (`0x3C3CC3C3u`).
- `bsp_verdict_q` queues `supervision_verdict_t`, and `bsp_verdict_item_t` is deleted.
- Header dependency runs strictly `WP1 -> contracts` (never `contracts -> WP1`).
- **WP2 Consumer Semantics (Drain-All / Latch-Fail):**
  1. WP2 (`safety_ctrl`) drains **ALL** queued items every 1 ms cycle.
  2. Any `FAIL` (`0x3C3CC3C3u`) or non-canonical `pass_enc` item among the drained items counts as a **fail**.
  3. The newest canonical `PASS` (`0xA5A55A5Au`) must be strictly newer than **150 ms** (`age < 150 ms`).
  4. Any fail **latches** as WP2 already enforces.
- **Current Status:** `include/bsp_verdict_q.h` is kept at its current `pass_enc` sha256 (`29577c4534c5b1def1f2901bedbafcd3119f92ab2b51ade4f51e93fdc57d2b7d`) until Contracts v1.1 lands.

### Ready Patch for `include/bsp_verdict_q.h` (Apply Immediately When Contracts v1.1 Lands)

```diff
--- a/include/bsp_verdict_q.h
+++ b/include/bsp_verdict_q.h
@@ -4,6 +4,7 @@
 #include <stdbool.h>
 #include <stddef.h>
 #include <stdint.h>
+#include "supervision_if.h" /* Contracts v1.1 canonical supervision_verdict_t (WP1 -> contracts) */
 
 #define BSP_VERDICT_Q_DEPTH        (4u)
 #define BSP_SNAPSHOT_MAX_BYTES     (128u)
-#define BSP_VERDICT_PASS_TRUE      (0xA5A55A5Au)
-#define BSP_VERDICT_PASS_FALSE     (0x3C3CC3C3u)
-
-typedef struct {
-    uint32_t sequence;
-    uint32_t timestamp_ms;
-    uint32_t pass_enc;
-} bsp_verdict_item_t;
 
+/* @context Privileged pre-scheduler init only. */
 void bsp_verdict_q_init(void);
-bool bsp_verdict_q_push(const bsp_verdict_item_t *item);
-bool bsp_verdict_q_pop(bsp_verdict_item_t *out);
+/* @context Unprivileged monitor task (producer). Rejects non-canonical pass_enc. */
+bool bsp_verdict_q_push(const supervision_verdict_t *item);
+/* @context Unprivileged safety_ctrl task (consumer). Drain ALL items per cycle; rejects corrupt/non-canonical pass_enc. */
+bool bsp_verdict_q_pop(supervision_verdict_t *out);
```

## Already Applied Approved Header Changes (`ask-jfvwka`)
The following frozen headers were updated per Lead ruling `ask-jfvwka`:
- `include/bsp_svc.h` (WP1-02, WP1-08)
- `include/bsp_pd2.h` (WP1-02, WP1-08)
- `include/bsp_mpu.h` (WP1-05, WP1-08, WP1-15)
- `include/bsp_clock.h` (WP1-06, WP1-08, WP1-15)
- `include/bsp_pins.h` (WP1-08, WP1-10, WP1-14)
- `include/bsp_config_block.h` (WP1-07, WP1-08)
