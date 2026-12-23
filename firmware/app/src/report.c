/*
 * Report packet (PROTOCOL.md, v1) and UDP transmission via OpenThread.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>
#include <hal/nrf_ficr.h>
#include <string.h>

#include <openthread.h>
#include <openthread/message.h>
#include <openthread/udp.h>

#include "app.h"

LOG_MODULE_REGISTER(report, CONFIG_SENSORTAG_LOG_LEVEL);

#define PKT_VERSION 1
#define PKT_SIZE    33

#define FLAG_T      BIT(0)
#define FLAG_RH     BIT(1)
#define FLAG_P      BIT(2)
#define FLAG_LUX    BIT(3)
#define FLAG_VBAT   BIT(4)
#define FLAG_BUTTON BIT(5)
#define FLAG_FIRST  BIT(6)

static otUdpSocket socket;
static bool socket_open;

BUILD_ASSERT(CONFIG_SENSORTAG_INTERVAL_S <= UINT16_MAX);

static size_t build_packet(uint8_t *buf, const struct measurement *m,
			   const struct report_ctx *ctx, bool button)
{
	uint8_t flags = 0;

	flags |= m->t_valid ? FLAG_T : 0;
	flags |= m->rh_valid ? FLAG_RH : 0;
	flags |= m->p_valid ? FLAG_P : 0;
	flags |= m->lux_valid ? FLAG_LUX : 0;
	flags |= m->vbat_valid ? FLAG_VBAT : 0;
	flags |= button ? FLAG_BUTTON : 0;
	flags |= ctx->first ? FLAG_FIRST : 0;

	buf[0] = 'S';
	buf[1] = 'T';
	buf[2] = PKT_VERSION;
	buf[3] = flags;
	sys_put_le16(ctx->seq, &buf[4]);
	sys_put_le32(NRF_FICR->DEVICEID[0], &buf[6]);
	sys_put_le32(NRF_FICR->DEVICEID[1], &buf[10]);
	sys_put_le16(m->t_valid ? (uint16_t)m->temperature_c100 : 0, &buf[14]);
	sys_put_le16(m->rh_valid ? m->humidity_c100 : 0, &buf[16]);
	sys_put_le32(m->p_valid ? m->pressure_pa : 0, &buf[18]);
	sys_put_le32(m->lux_valid ? m->lux_c100 : 0, &buf[22]);
	sys_put_le16(m->vbat_valid ? m->vbat_mv : 0, &buf[26]);
	buf[28] = (uint8_t)conn_parent_rssi();
	buf[29] = ctx->tx_errors;
	buf[30] = (uint8_t)ctx->reset_reason;
	sys_put_le16(CONFIG_SENSORTAG_INTERVAL_S, &buf[31]);
	return PKT_SIZE;
}

int report_init(void)
{
	otInstance *ot = openthread_get_default_instance();
	otError err;

	openthread_mutex_lock();
	err = otUdpOpen(ot, &socket, NULL, NULL);
	openthread_mutex_unlock();

	socket_open = err == OT_ERROR_NONE;
	return socket_open ? 0 : -EIO;
}

int report_send(const struct measurement *m, struct report_ctx *ctx, bool button)
{
	otInstance *ot = openthread_get_default_instance();
	const otSockAddr *dst = collector_destination();
	uint8_t buf[PKT_SIZE];
	otMessageInfo info;
	otMessage *msg;
	otError err;

	if (!socket_open || !dst) {
		return -ENOTCONN;
	}

	size_t len = build_packet(buf, m, ctx, button);

	memset(&info, 0, sizeof(info));
	info.mPeerAddr = dst->mAddress;
	info.mPeerPort = dst->mPort;

	openthread_mutex_lock();
	msg = otUdpNewMessage(ot, NULL);
	if (!msg) {
		err = OT_ERROR_NO_BUFS;
	} else {
		err = otMessageAppend(msg, buf, len);
		if (err == OT_ERROR_NONE) {
			err = otUdpSend(ot, &socket, msg, &info);
		}
		if (err != OT_ERROR_NONE) {
			otMessageFree(msg); /* otUdpSend frees it only on success */
		}
	}
	openthread_mutex_unlock();

	if (err != OT_ERROR_NONE) {
		LOG_WRN("UDP send failed: %d", err);
		return -EIO;
	}

	LOG_DBG("report #%u sent", ctx->seq);
	ctx->seq++;
	ctx->first = false;
	return 0;
}
