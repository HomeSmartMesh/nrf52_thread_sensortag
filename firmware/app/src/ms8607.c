/*
 * MS8607 pressure / temperature / humidity sensor (TE Connectivity).
 *
 * Two I2C devices in one package: PT part at 0x76, RH part at 0x40.
 * Integer-only port of the compensation from the TE reference driver.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#include <string.h>

#include "app.h"

LOG_MODULE_REGISTER(ms8607, CONFIG_SENSORTAG_LOG_LEVEL);

#define PT_ADDR 0x76
#define RH_ADDR 0x40

#define PT_CMD_RESET     0x1E
#define PT_CMD_CONV_D1   0x40 /* pressure */
#define PT_CMD_CONV_D2   0x50 /* temperature */
#define PT_CMD_ADC_READ  0x00
#define PT_CMD_PROM_READ 0xA0

#define RH_CMD_RESET       0xFE
#define RH_CMD_MEASURE_NOH 0xF5 /* no hold master */

/* OSR 4096: 8.22 ms max. conversion time (datasheet). */
#define PT_OSR_BITS 0x08
#define PT_CONV_MS  9
/* 12-bit RH: 16 ms max. conversion time. */
#define RH_CONV_MS  16

static const struct device *const i2c = DEVICE_DT_GET(DT_NODELABEL(i2c0));
static uint16_t prom[8];
static bool prom_valid;

static int write_cmd(uint8_t addr, uint8_t cmd)
{
	int err = i2c_write(i2c, &cmd, 1, addr);

	if (err) {
		err = i2c_write(i2c, &cmd, 1, addr); /* one retry */
	}
	return err;
}

static int read_bytes(uint8_t addr, uint8_t *buf, size_t len)
{
	int err = i2c_read(i2c, buf, len, addr);

	if (err) {
		err = i2c_read(i2c, buf, len, addr);
	}
	return err;
}

static bool prom_crc_ok(const uint16_t *n_prom_in)
{
	uint16_t n_prom[8];
	uint16_t n_rem = 0;
	uint8_t crc = (n_prom_in[0] >> 12) & 0x0F;

	memcpy(n_prom, n_prom_in, sizeof(n_prom));
	n_prom[0] &= 0x0FFF;
	n_prom[7] = 0;

	for (int cnt = 0; cnt < 16; cnt++) {
		if (cnt % 2 == 1) {
			n_rem ^= n_prom[cnt >> 1] & 0x00FF;
		} else {
			n_rem ^= n_prom[cnt >> 1] >> 8;
		}
		for (int bit = 8; bit > 0; bit--) {
			n_rem = (n_rem & 0x8000) ? (n_rem << 1) ^ 0x3000 : (n_rem << 1);
		}
	}
	n_rem = (n_rem >> 12) & 0x0F;
	return n_rem == crc;
}

static bool rh_crc_ok(uint16_t value, uint8_t crc)
{
	uint32_t polynom = 0x988000; /* x^8 + x^5 + x^4 + 1 */
	uint32_t msb = 0x800000;
	uint32_t mask = 0xFF8000;
	uint32_t result = (uint32_t)value << 8;

	while (msb != 0x80) {
		if (result & msb) {
			result = ((result ^ polynom) & mask) | (result & ~mask);
		}
		msb >>= 1;
		mask >>= 1;
		polynom >>= 1;
	}
	return result == crc;
}

int ms8607_init(void)
{
	int err;

	prom_valid = false;
	if (!device_is_ready(i2c)) {
		return -ENODEV;
	}

	err = write_cmd(PT_ADDR, PT_CMD_RESET);
	if (err) {
		LOG_WRN("PT reset failed: %d", err);
		return err;
	}
	k_msleep(3);

	for (int i = 0; i < 7; i++) {
		uint8_t buf[2];
		uint8_t cmd = PT_CMD_PROM_READ + 2 * i;

		err = i2c_write_read(i2c, PT_ADDR, &cmd, 1, buf, 2);
		if (err) {
			LOG_WRN("PROM read failed: %d", err);
			return err;
		}
		prom[i] = sys_get_be16(buf);
	}
	if (!prom_crc_ok(prom)) {
		LOG_WRN("PROM CRC mismatch");
		return -EIO;
	}
	prom_valid = true;

	err = write_cmd(RH_ADDR, RH_CMD_RESET);
	if (err) {
		LOG_WRN("RH reset failed: %d", err);
		/* PT part is fine, RH may recover later. */
	}
	k_msleep(15);
	return 0;
}

static int pt_convert(uint8_t cmd, uint32_t *adc)
{
	uint8_t buf[3];
	int err = write_cmd(PT_ADDR, cmd | PT_OSR_BITS);

	if (err) {
		return err;
	}
	k_msleep(PT_CONV_MS);
	err = write_cmd(PT_ADDR, PT_CMD_ADC_READ);
	if (err) {
		return err;
	}
	err = read_bytes(PT_ADDR, buf, 3);
	if (err) {
		return err;
	}
	*adc = sys_get_be24(buf);
	return *adc ? 0 : -EIO; /* 0 = conversion was not finished/aborted */
}

static void pt_compensate(uint32_t d1, uint32_t d2, int16_t *t_c100, uint32_t *p_pa)
{
	int32_t dT = (int32_t)d2 - ((int32_t)prom[5] << 8);
	int32_t temp = 2000 + (int32_t)(((int64_t)dT * prom[6]) >> 23);
	int64_t t2, off2, sens2;

	if (temp < 2000) {
		int64_t d = (int64_t)temp - 2000;

		t2 = (3 * ((int64_t)dT * dT)) >> 33;
		off2 = 61 * d * d / 16;
		sens2 = 29 * d * d / 16;
		if (temp < -1500) {
			int64_t e = (int64_t)temp + 1500;

			off2 += 17 * e * e;
			sens2 += 9 * e * e;
		}
	} else {
		t2 = (5 * ((int64_t)dT * dT)) >> 38;
		off2 = 0;
		sens2 = 0;
	}

	int64_t off = ((int64_t)prom[2] << 17) + (((int64_t)prom[4] * dT) >> 6) - off2;
	int64_t sens = ((int64_t)prom[1] << 16) + (((int64_t)prom[3] * dT) >> 7) - sens2;
	int64_t p = ((((int64_t)d1 * sens) >> 21) - off) >> 15; /* 0.01 mbar = Pa */

	*t_c100 = (int16_t)(temp - t2);
	*p_pa = p > 0 ? (uint32_t)p : 0;
}

int ms8607_read(int16_t *t_c100, uint32_t *p_pa, uint16_t *rh_c100,
		bool *t_ok, bool *p_ok, bool *rh_ok)
{
	uint32_t d1 = 0, d2 = 0;
	bool rh_started;

	*t_ok = *p_ok = *rh_ok = false;

	if (!prom_valid) {
		/* A failure here still lets the RH part try on its own. */
		(void)ms8607_init();
	}

	/* Start the humidity conversion first; it runs while PT converts. */
	int64_t rh_start = k_uptime_get();

	rh_started = write_cmd(RH_ADDR, RH_CMD_MEASURE_NOH) == 0;

	if (prom_valid && pt_convert(PT_CMD_CONV_D2, &d2) == 0 &&
	    pt_convert(PT_CMD_CONV_D1, &d1) == 0) {
		pt_compensate(d1, d2, t_c100, p_pa);
		*t_ok = true;
		*p_ok = true;
	} else if (prom_valid) {
		LOG_WRN("PT conversion failed");
		prom_valid = false; /* re-init next time */
	}

	if (rh_started) {
		int64_t elapsed = k_uptime_get() - rh_start;
		uint8_t buf[3];

		if (elapsed < RH_CONV_MS + 1) {
			k_msleep(RH_CONV_MS + 1 - elapsed);
		}
		if (read_bytes(RH_ADDR, buf, 3) == 0) {
			uint16_t adc = sys_get_be16(buf);

			if (rh_crc_ok(adc, buf[2])) {
				int32_t rh = (int32_t)(((uint32_t)adc * 12500U) >> 16) - 600;

				/* Temperature compensation: RH + (T - 25 °C) * 0.15 */
				if (*t_ok) {
					rh += ((int32_t)*t_c100 - 2500) * 15 / 100;
				}
				*rh_c100 = (uint16_t)CLAMP(rh, 0, 10000);
				*rh_ok = true;
			} else {
				LOG_WRN("RH CRC mismatch");
			}
		} else {
			LOG_WRN("RH read failed");
		}
	}

	return (*t_ok || *rh_ok) ? 0 : -EIO;
}
