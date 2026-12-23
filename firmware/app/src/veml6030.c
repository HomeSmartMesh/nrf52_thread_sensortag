/*
 * VEML6030 ambient light sensor (Vishay), I2C address 0x48.
 *
 * Single-shot use: power on, integrate, read, shut down (0.5 µA).
 * At most two integrations per measurement, so a missing or misbehaving
 * sensor can never block the main loop (unlike the old auto-range loop).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

#include "app.h"

LOG_MODULE_REGISTER(veml6030, CONFIG_SENSORTAG_LOG_LEVEL);

#define VEML_ADDR     0x48
#define REG_ALS_CONF  0x00
#define REG_ALS       0x04

#define CONF_SD       BIT(0)
#define CONF_GAIN_X2  (0x1 << 11)
#define CONF_GAIN_X1_8 (0x2 << 11)
#define CONF_IT_25MS  (0xC << 6)
#define CONF_IT_100MS (0x0 << 6)

struct veml_mode {
	uint16_t conf;
	uint16_t it_ms;
	uint16_t res_e4; /* resolution in 1e-4 lx per count */
	bool correct;    /* apply non-linearity correction (low gains) */
};

/* Resolution: 0.0036 lx at gain x2 / 800 ms, scaled with gain and IT. */
static const struct veml_mode mode_default = {CONF_GAIN_X1_8 | CONF_IT_100MS, 100, 4608, true};
static const struct veml_mode mode_dark = {CONF_GAIN_X2 | CONF_IT_100MS, 100, 288, false};
static const struct veml_mode mode_bright = {CONF_GAIN_X1_8 | CONF_IT_25MS, 25, 18432, true};

#define RAW_LOW  100   /* below: < ~46 lx, re-measure with gain x2 */
#define RAW_HIGH 60000 /* above: > ~27 klx, re-measure with 25 ms */

static const struct device *const i2c = DEVICE_DT_GET(DT_NODELABEL(i2c0));
static const struct veml_mode *active;
static int64_t started_at;

static int write_conf(uint16_t conf)
{
	uint8_t buf[3] = {REG_ALS_CONF};

	sys_put_le16(conf, &buf[1]);
	int err = i2c_write(i2c, buf, sizeof(buf), VEML_ADDR);

	if (err) {
		err = i2c_write(i2c, buf, sizeof(buf), VEML_ADDR);
	}
	return err;
}

static int read_als(uint16_t *raw)
{
	uint8_t reg = REG_ALS;
	uint8_t buf[2];
	int err = i2c_write_read(i2c, VEML_ADDR, &reg, 1, buf, 2);

	if (err) {
		err = i2c_write_read(i2c, VEML_ADDR, &reg, 1, buf, 2);
	}
	if (!err) {
		*raw = sys_get_le16(buf);
	}
	return err;
}

static int start_mode(const struct veml_mode *mode)
{
	int err = write_conf(mode->conf); /* SD = 0: power on */

	if (err) {
		active = NULL;
		return err;
	}
	active = mode;
	started_at = k_uptime_get();
	return 0;
}

static void wait_integration(void)
{
	/* Integration time + 10 % oscillator tolerance + start-up margin. */
	int64_t ready = started_at + active->it_ms + active->it_ms / 10 + 3;
	int64_t now = k_uptime_get();

	if (ready > now) {
		k_msleep(ready - now);
	}
}

static uint32_t to_lux_c100(uint16_t raw, const struct veml_mode *mode)
{
	float lux = (float)raw * mode->res_e4 / 10000.0f;

	if (mode->correct && lux > 1000.0f) {
		/* Vishay application note polynomial for gains 1/4 and 1/8. */
		lux = (((6.0135e-13f * lux - 9.3924e-9f) * lux + 8.1488e-5f) * lux + 1.0023f) * lux;
	}
	return (uint32_t)(lux * 100.0f + 0.5f);
}

int veml6030_start(void)
{
	if (!device_is_ready(i2c)) {
		return -ENODEV;
	}
	return start_mode(&mode_default);
}

int veml6030_finish(uint32_t *lux_c100)
{
	uint16_t raw = 0;
	int err;

	if (!active) {
		return -EIO;
	}

	wait_integration();
	err = read_als(&raw);

	if (!err && active == &mode_default && (raw < RAW_LOW || raw > RAW_HIGH)) {
		/* One, and only one, second integration with a better range. */
		err = start_mode(raw < RAW_LOW ? &mode_dark : &mode_bright);
		if (!err) {
			wait_integration();
			err = read_als(&raw);
		}
	}

	if (!err) {
		*lux_c100 = to_lux_c100(raw, active);
	} else {
		LOG_WRN("read failed: %d", err);
	}

	(void)write_conf(CONF_GAIN_X1_8 | CONF_SD); /* shut down */
	active = NULL;
	return err;
}
