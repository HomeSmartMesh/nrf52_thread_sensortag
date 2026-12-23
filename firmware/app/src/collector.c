/*
 * Collector (Home Assistant) destination: DNS-SD via the Border Router's
 * discovery proxy, a fixed unicast address, or realm-local multicast.
 *
 * The resolved address is cached in RAM and in settings (written only when
 * it changes), so a reboot does not cost another resolution.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <string.h>

#include <openthread.h>
#include <openthread/dns_client.h>
#include <openthread/srp_client.h>

#include "app.h"

LOG_MODULE_REGISTER(collector, CONFIG_SENSORTAG_LOG_LEVEL);

#define SERVICE_NAME "_sensortag._udp.default.service.arpa."
#define SETTINGS_KEY "st/dest"

static otSockAddr dest;
static bool have_dest;
static volatile int resolve_result = -EINPROGRESS;
static char instance_label[OT_DNS_MAX_LABEL_SIZE];
static char host_name[OT_DNS_MAX_NAME_SIZE];

/* -------------------------------------------------------------- settings */

static int settings_set(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	if (strcmp(key, "dest") == 0 && len == sizeof(dest)) {
		if (read_cb(cb_arg, &dest, sizeof(dest)) == sizeof(dest)) {
			have_dest = dest.mPort != 0;
		}
	}
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(sensortag, "st", NULL, settings_set, NULL, NULL);

static void store_destination(const otIp6Address *addr, uint16_t port)
{
	otSockAddr updated = {.mAddress = *addr, .mPort = port};
	bool changed = !have_dest || memcmp(&updated, &dest, sizeof(dest)) != 0;

	dest = updated;
	have_dest = true;

	char str[OT_IP6_ADDRESS_STRING_SIZE];

	otIp6AddressToString(addr, str, sizeof(str));
	LOG_INF("collector [%s]:%u%s", str, port, changed ? " (new)" : "");

	if (changed && IS_ENABLED(CONFIG_SENSORTAG_DEST_DNSSD)) {
		(void)settings_save_one(SETTINGS_KEY, &dest, sizeof(dest));
	}
}

/* -------------------------------------------------------------- helpers */

static int address_score(const otIp6Address *a)
{
	uint8_t b0 = a->mFields.m8[0];

	if (otIp6IsAddressUnspecified(a) || b0 == 0xff) {
		return 0; /* unspecified or multicast */
	}
	if (b0 == 0xfe && (a->mFields.m8[1] & 0xc0) == 0x80) {
		return 0; /* link-local: not reachable from the Thread network */
	}
	if ((b0 & 0xfe) == 0xfc) {
		return 3; /* ULA: stable even if the ISP prefix changes */
	}
	if ((b0 & 0xe0) == 0x20) {
		return 2; /* global unicast */
	}
	return 1;
}

static void finish(int result)
{
	conn_fast_poll(false);
	resolve_result = result;
	k_event_post(&app_events, EVT_RESOLVE_DONE);
}

static const otDnsQueryConfig *query_config(void)
{
	static otDnsQueryConfig cfg;

	/* Zero fields mean "use the default", including the server address
	 * that OpenThread takes from the SRP/DNS service in network data.
	 */
	memset(&cfg, 0, sizeof(cfg));
	cfg.mResponseTimeout = 3000;
	cfg.mMaxTxAttempts = 2;
	return &cfg;
}

/* -------------------------------------------------------------- DNS-SD */

static void on_service_resolved(otError error, const otDnsServiceResponse *rsp, void *ctx)
{
	ARG_UNUSED(ctx);
	otDnsServiceInfo info = {
		.mHostNameBuffer = host_name,
		.mHostNameBufferSize = sizeof(host_name),
	};
	otIp6Address best = {0}, addr;
	int best_score = 0;

	if (error != OT_ERROR_NONE ||
	    otDnsServiceResponseGetServiceInfo(rsp, &info) != OT_ERROR_NONE) {
		LOG_WRN("service resolution failed: %d", error);
		finish(-EIO);
		return;
	}

	for (uint16_t i = 0;
	     otDnsServiceResponseGetHostAddress(rsp, host_name, i, &addr, NULL) == OT_ERROR_NONE;
	     i++) {
		int score = address_score(&addr);

		if (score > best_score) {
			best = addr;
			best_score = score;
		}
	}
	if (best_score == 0 && address_score(&info.mHostAddress) > 0) {
		best = info.mHostAddress;
		best_score = 1;
	}

	if (best_score == 0 || info.mPort == 0) {
		LOG_WRN("no usable address for %s", host_name);
		finish(-EADDRNOTAVAIL);
		return;
	}

	store_destination(&best, info.mPort);
	finish(0);
}

static void on_browse(otError error, const otDnsBrowseResponse *rsp, void *ctx)
{
	ARG_UNUSED(ctx);
	otInstance *ot = openthread_get_default_instance();

	if (error != OT_ERROR_NONE ||
	    otDnsBrowseResponseGetServiceInstance(rsp, 0, instance_label,
						  sizeof(instance_label)) != OT_ERROR_NONE) {
		LOG_WRN("browse failed or no collector found: %d", error);
		finish(-ENOENT);
		return;
	}
	LOG_INF("found collector instance \"%s\"", instance_label);

	/* Resolve SRV + AAAA for the instance (the browse answer usually
	 * carries them already, but not every proxy adds them).
	 */
	error = otDnsClientResolveServiceAndHostAddress(ot, instance_label, SERVICE_NAME,
							on_service_resolved, NULL, query_config());
	if (error != OT_ERROR_NONE) {
		LOG_WRN("resolve service: %d", error);
		finish(-EIO);
	}
}

/* -------------------------------------------------------------- API */

int collector_init(void)
{
	otInstance *ot = openthread_get_default_instance();
	otError err = OT_ERROR_NONE;

#if defined(CONFIG_SENSORTAG_DEST_UNICAST)
	static const char fixed_addr[] = CONFIG_SENSORTAG_DEST_ADDR;
#elif defined(CONFIG_SENSORTAG_DEST_MULTICAST)
	static const char fixed_addr[] = "ff03::1";
#else
	static const char fixed_addr[] = "";
#endif

	if (!IS_ENABLED(CONFIG_SENSORTAG_DEST_DNSSD)) {
		err = otIp6AddressFromString(fixed_addr, &dest.mAddress);
	}

	if (!IS_ENABLED(CONFIG_SENSORTAG_DEST_DNSSD)) {
		dest.mPort = CONFIG_SENSORTAG_UDP_PORT;
		have_dest = err == OT_ERROR_NONE;
		if (!have_dest) {
			LOG_ERR("invalid destination address \"%s\"", fixed_addr);
		}
		return have_dest ? 0 : -EINVAL;
	}

	(void)settings_load_subtree("st");
	if (have_dest) {
		char str[OT_IP6_ADDRESS_STRING_SIZE];

		otIp6AddressToString(&dest.mAddress, str, sizeof(str));
		LOG_INF("cached collector [%s]:%u", str, dest.mPort);
	}

	/*
	 * The SRP client in auto-start mode watches network data for the
	 * Border Router's SRP/DNS service and sets it as default DNS server.
	 * No host or service is registered, so it never sends updates.
	 */
	openthread_mutex_lock();
	otSrpClientEnableAutoStartMode(ot, NULL, NULL);
	openthread_mutex_unlock();
	return 0;
}

bool collector_uses_dnssd(void)
{
	return IS_ENABLED(CONFIG_SENSORTAG_DEST_DNSSD);
}

bool collector_has_destination(void)
{
	return have_dest;
}

const otSockAddr *collector_destination(void)
{
	return have_dest ? &dest : NULL;
}

void collector_invalidate(void)
{
	if (IS_ENABLED(CONFIG_SENSORTAG_DEST_DNSSD)) {
		have_dest = false;
	}
}

int collector_resolve_start(void)
{
	otInstance *ot = openthread_get_default_instance();
	otError err;

	if (!IS_ENABLED(CONFIG_SENSORTAG_DEST_DNSSD)) {
		return -ENOTSUP;
	}

	resolve_result = -EINPROGRESS;
	conn_fast_poll(true); /* the answer waits at the parent until we poll */

	openthread_mutex_lock();
	err = otDnsClientBrowse(ot, SERVICE_NAME, on_browse, NULL, query_config());
	openthread_mutex_unlock();

	if (err != OT_ERROR_NONE) {
		LOG_WRN("browse: %d (no DNS server in network data yet?)", err);
		conn_fast_poll(false);
		resolve_result = -EAGAIN;
		return -EAGAIN;
	}
	return 0;
}

int collector_resolve_result(void)
{
	return resolve_result;
}
