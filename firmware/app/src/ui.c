/*
 * Button (P1.09, SENSE-based interrupt) and RGB LED feedback.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>

#include "app.h"

LOG_MODULE_REGISTER(ui, CONFIG_SENSORTAG_LOG_LEVEL);

#define LONG_PRESS_MS 5000
#define DEBOUNCE_MS   30

static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static const struct gpio_dt_spec leds[] = {
	[LED_RED] = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios),
	[LED_GREEN] = GPIO_DT_SPEC_GET(DT_ALIAS(led1), gpios),
	[LED_BLUE] = GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios),
};

static struct gpio_callback button_cb;
static int64_t pressed_at;
static bool pressed;
static bool long_fired;

static void long_press_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	if (pressed) {
		long_fired = true;
		k_event_post(&app_events, EVT_BUTTON_LONG);
	}
}

static K_WORK_DELAYABLE_DEFINE(long_press_work, long_press_handler);

static void button_handler(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);

	int64_t now = k_uptime_get();
	bool down = gpio_pin_get_dt(&button) == 1;

	if (down && !pressed) {
		pressed = true;
		long_fired = false;
		pressed_at = now;
		k_work_schedule(&long_press_work, K_MSEC(LONG_PRESS_MS));
	} else if (!down && pressed) {
		pressed = false;
		k_work_cancel_delayable(&long_press_work);
		if (!long_fired && now - pressed_at >= DEBOUNCE_MS) {
			k_event_post(&app_events, EVT_BUTTON_SHORT);
		}
	}
}

int ui_init(void)
{
	int err;

	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		if (!gpio_is_ready_dt(&leds[i])) {
			return -ENODEV;
		}
		err = gpio_pin_configure_dt(&leds[i], GPIO_OUTPUT_INACTIVE);
		if (err) {
			return err;
		}
	}

	if (!gpio_is_ready_dt(&button)) {
		return -ENODEV;
	}
	err = gpio_pin_configure_dt(&button, GPIO_INPUT);
	if (err) {
		return err;
	}
	gpio_init_callback(&button_cb, button_handler, BIT(button.pin));
	err = gpio_add_callback_dt(&button, &button_cb);
	if (err) {
		return err;
	}
	return gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_BOTH);
}

void ui_blink(enum led_color color, uint8_t count)
{
	if (!IS_ENABLED(CONFIG_SENSORTAG_LED_FEEDBACK)) {
		return;
	}
	for (uint8_t i = 0; i < count; i++) {
		gpio_pin_set_dt(&leds[color], 1);
		k_msleep(40);
		gpio_pin_set_dt(&leds[color], 0);
		if (i + 1 < count) {
			k_msleep(160);
		}
	}
}

void ui_prepare_wakeup(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		gpio_pin_set_dt(&leds[i], 0);
	}
	/* Level sense on the button pin wakes the SoC from System OFF. */
	(void)gpio_pin_interrupt_configure_dt(&button, GPIO_INT_LEVEL_ACTIVE);
}
