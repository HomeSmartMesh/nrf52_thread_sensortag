/*
 * Thread (OpenThread) control: SED configuration, joiner, role tracking.
 *
 * OpenThread runs without the Zephyr IP stack; the application talks to the
 * OpenThread API directly. Nothing in here retries or reboots on its own:
 * every attempt is started by the state machine in main.c.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <hal/nrf_ficr.h>
#include <string.h>
#include <app_version.h>

#include <openthread.h>
#include <openthread/dataset.h>
#include <openthread/instance.h>
#include <openthread/joiner.h>
#include <openthread/link.h>
#include <openthread/thread.h>

#include "app.h"

LOG_MODULE_REGISTER(conn, CONFIG_SENSORTAG_LOG_LEVEL);

#define FAST_POLL_MS 250

static otInstance *ot;
static struct openthread_state_changed_callback state_cb;
static volatile int join_result = -EINPROGRESS;
static uint32_t last_tx_failures;
static char pskd[33];

/* PSKd alphabet: 0-9, A-Z without I, O, Q, Z (Thread specification). */
static const char pskd_alphabet[] = "0123456789ABCDEFGHJKLMNPRSTUVWXY";

static void derive_pskd(void)
{
	if (strlen(CONFIG_SENSORTAG_JOINER_PSKD) > 0) {
		strncpy(pskd, CONFIG_SENSORTAG_JOINER_PSKD, sizeof(pskd) - 1);
		return;
	}

	/*
	 * Per-device PSKd from the factory-random encryption root (FICR.ER),
	 * which is never transmitted. tools/provision.py computes the same
	 * value from the chip over SWD.
	 */
	uint64_t bits = ((uint64_t)NRF_FICR->ER[1] << 32) | NRF_FICR->ER[0];

	for (int i = 0; i < CONFIG_SENSORTAG_PSKD_LENGTH; i++) {
		pskd[i] = pskd_alphabet[bits & 0x1F];
		bits >>= 5;
	}
	pskd[CONFIG_SENSORTAG_PSKD_LENGTH] = '\0';
}

static void on_state_changed(otChangedFlags flags, void *user_data)
{
	ARG_UNUSED(user_data);

	if (flags & OT_CHANGED_THREAD_ROLE) {
		k_event_post(&app_events, EVT_OT_ROLE);
	}
}

static void on_joiner_done(otError error, void *context)
{
	ARG_UNUSED(context);
	join_result = error == OT_ERROR_NONE ? 0 : -EIO;
	LOG_INF("joiner finished: %d", error);
	k_event_post(&app_events, EVT_JOIN_DONE);
}

int conn_init(void)
{
	otError err;

	ot = openthread_get_default_instance();
	if (!ot) {
		return -ENODEV;
	}

	derive_pskd();
	LOG_INF("joiner PSKd: %s", pskd);

	state_cb.otCallback = on_state_changed;
	state_cb.user_data = NULL;
	openthread_state_changed_callback_register(&state_cb);

	openthread_mutex_lock();

	otLinkModeConfig mode = {
		.mRxOnWhenIdle = false, /* sleepy end device */
		.mDeviceType = false,   /* MTD */
		.mNetworkData = false,  /* stable network data subset is enough */
	};

	err = otThreadSetLinkMode(ot, mode);
	if (err == OT_ERROR_NONE) {
		err = otLinkSetPollPeriod(ot, CONFIG_OPENTHREAD_POLL_PERIOD);
	}
	if (err == OT_ERROR_NONE) {
		err = otIp6SetEnabled(ot, true);
	}
	last_tx_failures = otLinkGetCounters(ot)->mTxDirectMaxRetryExpiry;

	openthread_mutex_unlock();

	if (err != OT_ERROR_NONE) {
		LOG_ERR("OpenThread setup failed: %d", err);
		return -EIO;
	}
	return 0;
}

bool conn_is_commissioned(void)
{
	bool ret;

	openthread_mutex_lock();
	ret = otDatasetIsCommissioned(ot);
	openthread_mutex_unlock();
	return ret;
}

bool conn_is_attached(void)
{
	otDeviceRole role;

	openthread_mutex_lock();
	role = otThreadGetDeviceRole(ot);
	openthread_mutex_unlock();
	return role >= OT_DEVICE_ROLE_CHILD;
}

int conn_join_start(void)
{
	otError err;

	join_result = -EINPROGRESS;
	openthread_mutex_lock();
	(void)otThreadSetEnabled(ot, false);
	err = otJoinerStart(ot, pskd, NULL, "HomeSmartMesh", "ThreadSensorTag",
			    APP_VERSION_STRING, NULL, on_joiner_done, NULL);
	openthread_mutex_unlock();

	if (err != OT_ERROR_NONE) {
		LOG_ERR("otJoinerStart: %d", err);
		return -EIO;
	}
	LOG_INF("joiner started");
	return 0;
}

int conn_join_result(void)
{
	return join_result;
}

void conn_thread_enable(bool enable)
{
	openthread_mutex_lock();
	if (!enable && otJoinerGetState(ot) != OT_JOINER_STATE_IDLE) {
		otJoinerStop(ot);
	}
	otError err = otThreadSetEnabled(ot, enable);
	openthread_mutex_unlock();

	LOG_INF("thread %s (%d)", enable ? "enabled" : "disabled", err);
}

void conn_factory_reset(void)
{
	LOG_WRN("factory reset");
	(void)settings_delete("st/dest");
	openthread_mutex_lock();
	otInstanceFactoryReset(ot); /* wipes OT settings and resets the SoC */
	openthread_mutex_unlock();
}

void conn_fast_poll(bool enable)
{
	openthread_mutex_lock();
	(void)otLinkSetPollPeriod(ot, enable ? FAST_POLL_MS : CONFIG_OPENTHREAD_POLL_PERIOD);
	openthread_mutex_unlock();
}

int8_t conn_parent_rssi(void)
{
	int8_t rssi = 127;

	openthread_mutex_lock();
	if (otThreadGetParentAverageRssi(ot, &rssi) != OT_ERROR_NONE) {
		rssi = 127;
	}
	openthread_mutex_unlock();
	return rssi;
}

uint32_t conn_take_tx_failures(void)
{
	uint32_t now;

	openthread_mutex_lock();
	now = otLinkGetCounters(ot)->mTxDirectMaxRetryExpiry;
	openthread_mutex_unlock();

	uint32_t delta = now - last_tx_failures;

	last_tx_failures = now;
	return delta;
}
