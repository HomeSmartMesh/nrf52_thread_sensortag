/*
 * Measurement cycle: MS8607 + VEML6030 + supply voltage.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/drivers/adc.h>
#include <zephyr/logging/log.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"

LOG_MODULE_REGISTER(sensors, CONFIG_SENSORTAG_LOG_LEVEL);

static const struct adc_dt_spec vdd = ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0);
static bool vdd_ready;

int sensors_init(void)
{
	int err = ms8607_init();

	if (err) {
		LOG_WRN("MS8607 init failed (%d), will retry on each measurement", err);
	}

	if (adc_is_ready_dt(&vdd) && adc_channel_setup_dt(&vdd) == 0) {
		vdd_ready = true;
	} else {
		LOG_ERR("VDD ADC channel not ready");
	}
	return 0;
}

void sensors_measure(struct measurement *m)
{
	int64_t t0 = k_uptime_get();
	bool light_started;

	memset(m, 0, sizeof(*m));

	/* The 100 ms light integration overlaps with the MS8607 conversions. */
	light_started = veml6030_start() == 0;

	(void)ms8607_read(&m->temperature_c100, &m->pressure_pa, &m->humidity_c100,
			  &m->t_valid, &m->p_valid, &m->rh_valid);

	if (light_started) {
		m->lux_valid = veml6030_finish(&m->lux_c100) == 0;
	}

	LOG_INF("T %s%d.%02d C  RH %u.%02u %%  p %u Pa  L %u.%02u lx  (%lld ms)",
		m->temperature_c100 < 0 ? "-" : "", abs(m->temperature_c100) / 100,
		abs(m->temperature_c100) % 100, m->humidity_c100 / 100, m->humidity_c100 % 100,
		m->pressure_pa, m->lux_c100 / 100, m->lux_c100 % 100, k_uptime_get() - t0);
}

bool sensors_vbat(uint16_t *mv)
{
	int16_t sample = 0;
	struct adc_sequence seq = {
		.buffer = &sample,
		.buffer_size = sizeof(sample),
	};

	if (!vdd_ready || adc_sequence_init_dt(&vdd, &seq) != 0 || adc_read_dt(&vdd, &seq) != 0) {
		return false;
	}

	int32_t val = sample;

	if (adc_raw_to_millivolts_dt(&vdd, &val) != 0 || val <= 0) {
		return false;
	}
	*mv = (uint16_t)val;
	return true;
}
