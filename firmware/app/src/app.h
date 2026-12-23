/*
 * Thread Sensor Tag firmware: shared declarations.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef SENSORTAG_APP_H_
#define SENSORTAG_APP_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/kernel.h>
#include <openthread/ip6.h>

/* ---------------------------------------------------------------- events */

/* Events delivered to the main loop (app_events). */
#define EVT_BUTTON_SHORT  BIT(0) /* short press released */
#define EVT_BUTTON_LONG   BIT(1) /* held for factory reset */
#define EVT_OT_ROLE       BIT(2) /* Thread role changed */
#define EVT_JOIN_DONE     BIT(3) /* joiner finished (see conn_join_result()) */
#define EVT_RESOLVE_DONE  BIT(4) /* collector resolution finished */

extern struct k_event app_events;

/* ---------------------------------------------------------------- power */

enum reset_reason {
	RR_POWER_ON = 0,
	RR_PIN = 1,
	RR_WATCHDOG = 2,
	RR_SOFT = 3,
	RR_LOCKUP = 4,
	RR_WAKEUP = 5,
	RR_DEBUG = 6,
	RR_UNKNOWN = 255,
};

/* Reads and clears RESETREAS; updates the crash counter in no-init RAM. */
void power_init(void);
enum reset_reason power_reset_reason(void);
/* Number of consecutive watchdog/lockup resets (survives those resets). */
uint32_t power_crash_count(void);
/* Called once the device has been working normally for a while. */
void power_mark_healthy(void);
int power_wdt_start(void);
void power_wdt_feed(void);
/* Enters System OFF; only the button wakes the device (through a reset). */
FUNC_NORETURN void power_off(void);

/* ---------------------------------------------------------------- sensors */

struct measurement {
	bool t_valid, rh_valid, p_valid, lux_valid, vbat_valid;
	int16_t temperature_c100; /* 0.01 °C */
	uint16_t humidity_c100;   /* 0.01 %rH */
	uint32_t pressure_pa;     /* Pa */
	uint32_t lux_c100;        /* 0.01 lx */
	uint16_t vbat_mv;         /* mV */
};

int sensors_init(void);
/* Environment + light; never blocks for long, fields are flagged invalid. */
void sensors_measure(struct measurement *m);
/* Supply voltage, ideally right after a radio transmission. */
bool sensors_vbat(uint16_t *mv);

/* Low-level sensor parts (sensors.c uses them). */
int ms8607_init(void);
int ms8607_read(int16_t *t_c100, uint32_t *p_pa, uint16_t *rh_c100,
		bool *t_ok, bool *p_ok, bool *rh_ok);
int veml6030_start(void);
int veml6030_finish(uint32_t *lux_c100);

/* ---------------------------------------------------------------- ui */

int ui_init(void);
enum led_color { LED_RED, LED_GREEN, LED_BLUE };
void ui_blink(enum led_color color, uint8_t count);
/* Configure the button as System OFF wake-up source. */
void ui_prepare_wakeup(void);

/* ---------------------------------------------------------------- thread */

int conn_init(void);
bool conn_is_commissioned(void);
bool conn_is_attached(void);
/* Starts a joiner attempt; EVT_JOIN_DONE is posted when it finishes. */
int conn_join_start(void);
int conn_join_result(void);
/* Enables/disables the Thread interface (radio). */
void conn_thread_enable(bool enable);
void conn_factory_reset(void);
/* Temporarily polls the parent fast, e.g. while waiting for a response. */
void conn_fast_poll(bool enable);
int8_t conn_parent_rssi(void);
/* Count of MAC transmissions that failed since the last call. */
uint32_t conn_take_tx_failures(void);

/* ---------------------------------------------------------------- collector */

int collector_init(void);
bool collector_has_destination(void);
const otSockAddr *collector_destination(void);
/* Starts DNS-SD resolution; posts EVT_RESOLVE_DONE when finished. */
int collector_resolve_start(void);
/* Result of the last resolution (0 = destination updated). */
int collector_resolve_result(void);
/* Forget the cached destination so it is resolved again. */
void collector_invalidate(void);
bool collector_uses_dnssd(void);

/* ---------------------------------------------------------------- report */

struct report_ctx {
	uint16_t seq;
	uint8_t tx_errors;
	enum reset_reason reset_reason;
	bool first;
};

int report_init(void);
int report_send(const struct measurement *m, struct report_ctx *ctx, bool button);

#endif /* SENSORTAG_APP_H_ */
