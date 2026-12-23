/*
 * Reset reason, crash counter, watchdog and System OFF.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/poweroff.h>

#include "app.h"

LOG_MODULE_REGISTER(power, CONFIG_SENSORTAG_LOG_LEVEL);

/*
 * Survives watchdog, lockup and soft resets, but not power-on or brownout
 * resets (on the nRF52 those clear RAM), hence the magic marker.
 */
#define CRASH_MAGIC 0x5354c0deU
static __noinit uint32_t crash_magic;
static __noinit uint32_t crash_count;

static enum reset_reason reason = RR_UNKNOWN;

static const struct device *const wdt = DEVICE_DT_GET(DT_ALIAS(watchdog0));
static int wdt_channel = -1;

void power_init(void)
{
	uint32_t cause = 0;

	if (hwinfo_get_reset_cause(&cause) != 0) {
		reason = RR_UNKNOWN;
	} else if (cause & RESET_WATCHDOG) {
		reason = RR_WATCHDOG;
	} else if (cause & RESET_CPU_LOCKUP) {
		reason = RR_LOCKUP;
	} else if (cause & RESET_LOW_POWER_WAKE) {
		reason = RR_WAKEUP;
	} else if (cause & RESET_PIN) {
		reason = RR_PIN;
	} else if (cause & RESET_SOFTWARE) {
		reason = RR_SOFT;
	} else if (cause & RESET_DEBUG) {
		reason = RR_DEBUG;
	} else {
		reason = RR_POWER_ON; /* no flag: power-on or brownout */
	}
	(void)hwinfo_clear_reset_cause();

	if (crash_magic != CRASH_MAGIC) {
		crash_magic = CRASH_MAGIC;
		crash_count = 0;
	}
	if (reason == RR_WATCHDOG || reason == RR_LOCKUP) {
		crash_count++;
	} else {
		crash_count = 0;
	}

	LOG_INF("reset reason %d (cause 0x%08x), crash count %u", reason, cause, crash_count);
}

enum reset_reason power_reset_reason(void)
{
	return reason;
}

uint32_t power_crash_count(void)
{
	return crash_count;
}

void power_mark_healthy(void)
{
	crash_count = 0;
}

int power_wdt_start(void)
{
	if (!device_is_ready(wdt)) {
		LOG_ERR("watchdog not ready");
		return -ENODEV;
	}

	struct wdt_timeout_cfg cfg = {
		.window.min = 0,
		.window.max = CONFIG_SENSORTAG_WDT_TIMEOUT_S * MSEC_PER_SEC,
		.callback = NULL,
		.flags = WDT_FLAG_RESET_SOC,
	};

	wdt_channel = wdt_install_timeout(wdt, &cfg);
	if (wdt_channel < 0) {
		LOG_ERR("wdt_install_timeout: %d", wdt_channel);
		return wdt_channel;
	}

	/* Keeps running while the CPU sleeps, pauses only under a debugger. */
	int err = wdt_setup(wdt, WDT_OPT_PAUSE_HALTED_BY_DBG);

	if (err) {
		LOG_ERR("wdt_setup: %d", err);
	}
	return err;
}

void power_wdt_feed(void)
{
	if (wdt_channel >= 0) {
		(void)wdt_feed(wdt, wdt_channel);
	}
}

FUNC_NORETURN void power_off(void)
{
	LOG_WRN("entering System OFF, press the button to wake up");
	ui_prepare_wakeup();
	/* The watchdog does not run in System OFF. */
	sys_poweroff();
}
