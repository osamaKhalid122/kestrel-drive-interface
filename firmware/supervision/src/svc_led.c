#include "supervision_app.h"

#include <stddef.h>

#define SVC_LED_COUNT             (2u)
#define SVC_LED_SLOW_ON_TICKS     (5u)  /* 5 * 100 ms = 500 ms ON  (1 Hz, 50% duty) */
#define SVC_LED_SLOW_PERIOD_TICKS (10u) /* 10 * 100 ms = 1000 ms period */
#define SVC_LED_FAST_PERIOD_TICKS (2u)  /* 2 * 100 ms = 200 ms period (5 Hz, 50% duty) */

/* WP7-11: pattern & pulse_pending are volatile (written by can_inv prio 5, read by monitor prio 4) */
typedef struct {
    volatile supervision_led_pattern_t pattern;
    uint32_t                           phase;
    volatile bool                      pulse_pending;
} svc_led_state_t;

static supervision_led_ops_t s_led_ops;
static svc_led_state_t       s_leds[SVC_LED_COUNT];

_Static_assert((sizeof(s_leds) / sizeof(s_leds[0u])) == SVC_LED_COUNT,
               "s_leds size mismatch");

void svc_led_init(const supervision_led_ops_t *ops)
{
    uint32_t i = 0u;

    if (ops != NULL) {
        s_led_ops = *ops;
    } else {
        s_led_ops.set_led = NULL;
    }

    for (i = 0u; i < (sizeof(s_leds) / sizeof(s_leds[0u])); i++) {
        s_leds[i].pattern = SUPERVISION_LED_OFF;
        s_leds[i].phase = 0u;
        s_leds[i].pulse_pending = false;
    }
}

supervision_status_t supervision_led_set_pattern(supervision_led_id_t led,
                                                 supervision_led_pattern_t pattern)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;

    if (((led == SUPERVISION_LED_HEARTBEAT) || (led == SUPERVISION_LED_CAN_ACT)) &&
        ((pattern == SUPERVISION_LED_OFF) ||
         (pattern == SUPERVISION_LED_ON) ||
         (pattern == SUPERVISION_LED_SLOW_BLINK) ||
         (pattern == SUPERVISION_LED_FAST_BLINK) ||
         (pattern == SUPERVISION_LED_PULSE))) {
        const uint32_t idx = (led == SUPERVISION_LED_HEARTBEAT) ? 0u : 1u;

        if (pattern == SUPERVISION_LED_PULSE) {
            s_leds[idx].pattern = SUPERVISION_LED_PULSE;
            s_leds[idx].phase = 0u;
            s_leds[idx].pulse_pending = true;
        } else if (s_leds[idx].pattern != pattern) {
            s_leds[idx].pattern = pattern;
            s_leds[idx].phase = 0u;
            s_leds[idx].pulse_pending = false;
        } else {
            /* Preserve blink phase when re-asserting active pattern every 100 ms */
        }
        st = SUPERVISION_OK;
    }
    return st;
}

static bool svc_led_eval_one(svc_led_state_t *st)
{
    const supervision_led_pattern_t pat = st->pattern;
    bool on = false;

    if (pat == SUPERVISION_LED_ON) {
        on = true;
    } else if (pat == SUPERVISION_LED_SLOW_BLINK) {
        on = (st->phase < SVC_LED_SLOW_ON_TICKS);
        st->phase = (st->phase + 1u) % SVC_LED_SLOW_PERIOD_TICKS;
    } else if (pat == SUPERVISION_LED_FAST_BLINK) {
        on = (st->phase == 0u);
        st->phase = (st->phase + 1u) % SVC_LED_FAST_PERIOD_TICKS;
    } else if (pat == SUPERVISION_LED_PULSE) {
        on = st->pulse_pending;
        st->pulse_pending = false;
        st->pattern = SUPERVISION_LED_OFF;
    } else {
        on = false;
    }
    return on;
}

void svc_led_tick_100ms(void)
{
    const bool hb_on = svc_led_eval_one(&s_leds[0u]);
    const bool can_on = svc_led_eval_one(&s_leds[1u]);

    if (s_led_ops.set_led != NULL) {
        s_led_ops.set_led(SUPERVISION_LED_HEARTBEAT, hb_on);
        s_led_ops.set_led(SUPERVISION_LED_CAN_ACT, can_on);
    }
}
