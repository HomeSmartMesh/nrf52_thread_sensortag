/*
 * Thread Sensor Tag firmware: main loop and connection state machine.
 *
 * Every radio activity is bounded:
 *  - joining only in a join window (boot or button), limited attempts,
 *    then System OFF until the button is pressed;
 *  - if the parent is lost, OpenThread re-attaches with its own backoff
 *    (max. 20 min); after CONFIG_SENSORTAG_DETACH_GIVEUP_MIN the radio is
 *    switched off and retried with an exponential backoff (15 min .. 2 h);
 *  - repeated watchdog/lockup resets delay the next radio start;
 *  - nothing ever reboots in a loop, and nothing is written to flash in
 *    normal operation.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include "app.h"

LOG_MODULE_REGISTER(main, CONFIG_SENSORTAG_LOG_LEVEL);

K_EVENT_DEFINE(app_events);

#ifndef CONFIG_SENSORTAG_RESOLVE_REFRESH_H
#define CONFIG_SENSORTAG_RESOLVE_REFRESH_H 24 /* unused without DNS-SD */
#endif

#define SECONDS(s) ((int64_t)(s) * MSEC_PER_SEC)
#define MINUTES(m) SECONDS((int64_t)(m) * 60)
#define WDT_FEED_PERIOD_MS (SECONDS(CONFIG_SENSORTAG_WDT_TIMEOUT_S) / 2)
#define NEVER   INT64_MAX

enum state {
	ST_JOINING,   /* no dataset, join window open */
	ST_ATTACHING, /* Thread enabled, not (yet) attached */
	ST_ATTACHED,  /* child of a parent, reporting */
	ST_BACKOFF,   /* radio off after a long detach, waiting to retry */
};

static enum state state;
static struct report_ctx rctx;
static uint16_t last_vbat_mv;
static bool last_vbat_valid;

/* ATTACHING / BACKOFF */
static int64_t detached_since;
static int64_t backoff_until;
static int64_t backoff_ms;

/* JOINING */
static uint8_t join_attempts;
static int64_t next_join_at;
static bool join_running;

/* ATTACHED */
static int64_t next_report_at;
static int64_t next_resolve_at;
static int64_t resolve_backoff_ms;
static bool resolving;
static bool healthy_marked;

static const char *const state_names[] = {"joining", "attaching", "attached", "backoff"};

static void set_state(enum state s)
{
	if (s != state) {
		LOG_INF("state %s -> %s", state_names[state], state_names[s]);
		state = s;
	}
}

static void sleep_fed(int64_t ms)
{
	/* Long waits before the radio starts; the watchdog may be running. */
	while (ms > 0) {
		int64_t step = MIN(ms, WDT_FEED_PERIOD_MS);

		k_msleep(step);
		power_wdt_feed();
		ms -= step;
	}
}

/* ----------------------------------------------------------- transitions */

static void open_join_window(void)
{
	join_attempts = 0;
	join_running = false;
	next_join_at = k_uptime_get();
	set_state(ST_JOINING);
}

static void start_attaching(void)
{
	detached_since = k_uptime_get();
	conn_thread_enable(true);
	set_state(ST_ATTACHING);
}

static void on_attached(void)
{
	int64_t now = k_uptime_get();

	set_state(ST_ATTACHED);
	backoff_ms = 0;
	next_report_at = now; /* report right away */
	resolving = false;
	resolve_backoff_ms = 0;
	if (collector_uses_dnssd()) {
		/* Re-check the destination after every (re-)attach. */
		next_resolve_at = now;
	} else {
		next_resolve_at = NEVER;
	}
	ui_blink(LED_GREEN, 1);
}

static void on_detached(void)
{
	detached_since = k_uptime_get();
	set_state(ST_ATTACHING);
}

/* ----------------------------------------------------------- work */

static void do_report(bool button)
{
	struct measurement m;

	if (!collector_has_destination()) {
		LOG_DBG("no destination yet, skipping measurement");
		return;
	}

	sensors_measure(&m);

	if (!last_vbat_valid) {
		/* First packet after boot: no post-TX value yet. */
		last_vbat_valid = sensors_vbat(&last_vbat_mv);
	}
	m.vbat_valid = last_vbat_valid;
	m.vbat_mv = last_vbat_mv;

	uint32_t fails = conn_take_tx_failures();

	rctx.tx_errors = (uint8_t)MIN((uint32_t)rctx.tx_errors + fails, UINT8_MAX);

	if (report_send(&m, &rctx, button) == 0) {
		/* Sample the cell while it recovers from the TX pulse; this
		 * value goes into the next report (see PROTOCOL.md).
		 */
		k_msleep(15);
		last_vbat_valid = sensors_vbat(&last_vbat_mv);

		if (!healthy_marked) {
			power_mark_healthy();
			healthy_marked = true;
		}
	}
}

static void handle_resolve_done(void)
{
	int64_t now = k_uptime_get();
	int res = collector_resolve_result();

	resolving = false;
	if (res == 0) {
		resolve_backoff_ms = 0;
		next_resolve_at = now + (int64_t)CONFIG_SENSORTAG_RESOLVE_REFRESH_H * 3600 * 1000;
		if (rctx.first) {
			next_report_at = now; /* nothing sent yet: report right away */
		}
	} else {
		resolve_backoff_ms = resolve_backoff_ms ? MIN(resolve_backoff_ms * 2, MINUTES(60))
							: SECONDS(60);
		next_resolve_at = now + resolve_backoff_ms;
		LOG_WRN("collector not resolved (%d), retry in %lld s", res,
			resolve_backoff_ms / 1000);
	}
}

static void handle_join_done(void)
{
	join_running = false;
	if (conn_join_result() == 0) {
		ui_blink(LED_GREEN, 2);
		start_attaching();
		return;
	}

	join_attempts++;
	ui_blink(LED_RED, 1);
	if (join_attempts >= CONFIG_SENSORTAG_JOIN_ATTEMPTS) {
		LOG_WRN("join window closed after %u attempts", join_attempts);
		ui_blink(LED_RED, 3);
		power_off();
	}

	/* 0 s, 60 s, 300 s, ... */
	int64_t delay = SECONDS(CONFIG_SENSORTAG_JOIN_RETRY_S);

	for (uint8_t i = 1; i < join_attempts; i++) {
		delay *= 5;
	}
	next_join_at = k_uptime_get() + delay;
	LOG_INF("next join attempt in %lld s", delay / 1000);
}

static void handle_button(bool long_press)
{
	if (long_press) {
		ui_blink(LED_RED, 3);
		conn_factory_reset(); /* does not return */
		return;
	}

	switch (state) {
	case ST_ATTACHED:
		ui_blink(LED_GREEN, 1);
		do_report(true);
		break;
	case ST_ATTACHING:
		ui_blink(LED_BLUE, 1);
		break;
	case ST_BACKOFF:
		ui_blink(LED_BLUE, 1);
		start_attaching(); /* user asked: try now */
		break;
	case ST_JOINING:
		ui_blink(LED_BLUE, 2);
		if (!join_running) {
			next_join_at = k_uptime_get();
		}
		break;
	}
}

/* Runs pending deadline work and returns the time of the next deadline. */
static int64_t run_deadlines(void)
{
	int64_t now = k_uptime_get();

	switch (state) {
	case ST_JOINING:
		if (!join_running && now >= next_join_at) {
			ui_blink(LED_BLUE, 1);
			if (conn_join_start() == 0) {
				join_running = true;
			} else {
				/* Treat as a failed attempt (counts towards the limit). */
				join_running = true;
				k_event_post(&app_events, EVT_JOIN_DONE);
			}
		}
		return join_running ? NEVER : next_join_at;

	case ST_ATTACHING:
		if (now - detached_since >= MINUTES(CONFIG_SENSORTAG_DETACH_GIVEUP_MIN)) {
			backoff_ms = backoff_ms ? MIN(backoff_ms * 2, MINUTES(CONFIG_SENSORTAG_BACKOFF_MAX_MIN))
						: MINUTES(CONFIG_SENSORTAG_BACKOFF_MIN_MIN);
			backoff_until = now + backoff_ms;
			LOG_WRN("no parent for %d min, radio off for %lld min",
				CONFIG_SENSORTAG_DETACH_GIVEUP_MIN, backoff_ms / 60000);
			conn_thread_enable(false);
			set_state(ST_BACKOFF);
			return backoff_until;
		}
		return detached_since + MINUTES(CONFIG_SENSORTAG_DETACH_GIVEUP_MIN);

	case ST_BACKOFF:
		if (now >= backoff_until) {
			start_attaching();
			return detached_since + MINUTES(CONFIG_SENSORTAG_DETACH_GIVEUP_MIN);
		}
		return backoff_until;

	case ST_ATTACHED:
		if (!resolving && now >= next_resolve_at) {
			if (collector_resolve_start() == 0) {
				resolving = true;
			} else {
				k_event_post(&app_events, EVT_RESOLVE_DONE);
				resolving = true;
			}
		}
		if (now >= next_report_at) {
			do_report(false);
			next_report_at += SECONDS(CONFIG_SENSORTAG_INTERVAL_S);
			if (next_report_at <= now) {
				next_report_at = now + SECONDS(CONFIG_SENSORTAG_INTERVAL_S);
			}
		}
		return resolving ? next_report_at : MIN(next_report_at, next_resolve_at);
	}
	return NEVER;
}

/* ----------------------------------------------------------- boot */

static void boot_delay(void)
{
	enum reset_reason reason = power_reset_reason();
	uint32_t crashes = power_crash_count();

	if (crashes >= 3) {
		/* Repeated watchdog/lockup resets: wait before using the radio. */
		int64_t delay = MINUTES(CONFIG_SENSORTAG_BACKOFF_MIN_MIN) << MIN(crashes - 3, 3);

		delay = MIN(delay, MINUTES(CONFIG_SENSORTAG_BACKOFF_MAX_MIN));
		LOG_WRN("%u crashes in a row, waiting %lld min", crashes, delay / 60000);
		sleep_fed(delay);
	} else if (reason == RR_POWER_ON) {
		/*
		 * Power-on or brownout (indistinguishable, RAM is lost): let a
		 * weak cell recover before the first radio pulse, so a cell that
		 * collapses under TX load can reset at most every few seconds.
		 */
		k_sleep(K_SECONDS(CONFIG_SENSORTAG_POWERON_SETTLE_S));
	}
}

int main(void)
{
	int err;

	power_init();
	rctx.reset_reason = power_reset_reason();
	rctx.first = true;

	err = ui_init();
	if (err) {
		LOG_ERR("ui_init: %d", err);
	}
	ui_blink(LED_GREEN, 1);

	(void)sensors_init();

	err = settings_subsys_init();
	if (err) {
		LOG_ERR("settings: %d", err);
	}

	/*
	 * Before conn_init(): enabling the OpenThread interface keeps the radio
	 * in receive mode (about 6 mA) until Thread is started.
	 */
	boot_delay();

	err = conn_init();
	if (err) {
		LOG_ERR("conn_init: %d", err);
	}
	(void)collector_init();
	err = report_init();
	if (err) {
		LOG_ERR("report_init: %d", err);
	}

	(void)power_wdt_start();

	state = ST_ATTACHING;
	if (conn_is_commissioned()) {
		start_attaching();
	} else {
		LOG_INF("not commissioned, opening join window");
		open_join_window();
	}

	while (true) {
		int64_t deadline = run_deadlines();
		int64_t now = k_uptime_get();
		int64_t wait = MIN(deadline - now, WDT_FEED_PERIOD_MS);
		uint32_t ev;

		ev = k_event_wait(&app_events,
				  EVT_BUTTON_SHORT | EVT_BUTTON_LONG | EVT_OT_ROLE | EVT_JOIN_DONE |
					  EVT_RESOLVE_DONE,
				  false, wait > 0 ? K_MSEC(wait) : K_NO_WAIT);
		k_event_clear(&app_events, ev);
		power_wdt_feed();

		if (ev & EVT_BUTTON_LONG) {
			handle_button(true);
		}
		if (ev & EVT_JOIN_DONE) {
			handle_join_done();
		}
		if (ev & EVT_OT_ROLE) {
			bool attached = conn_is_attached();

			if (attached && state != ST_ATTACHED) {
				on_attached();
			} else if (!attached && state == ST_ATTACHED) {
				on_detached();
			}
		}
		if (ev & EVT_RESOLVE_DONE) {
			handle_resolve_done();
		}
		if (ev & EVT_BUTTON_SHORT) {
			handle_button(false);
		}
	}
	return 0;
}
