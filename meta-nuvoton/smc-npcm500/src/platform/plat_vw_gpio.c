#include "plat_vw_gpio.h"
#include "plat_isr.h"
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <stdio.h>
#include <string.h>

LOG_MODULE_REGISTER(plat_vw_gpio);

/*
 * VWGPSM/VWGPMS bank device names, indexed by bank number (0~15).
 * NULL entries are skipped by vw_gpio_init() and leave the corresponding
 * global pins (bank*4 .. bank*4+3) permanently unavailable.
 */
static const char *const vwgpsm_dev_names[VW_GPIO_NUM_BANKS] = {
	"VWGPSM0", "VWGPSM1", "VWGPSM2",  "VWGPSM3",  "VWGPSM4",  "VWGPSM5",
	"VWGPSM6", "VWGPSM7", "VWGPSM8",  "VWGPSM9",  "VWGPSM10", "VWGPSM11",
	"VWGPSM12", "VWGPSM13", "VWGPSM14", "VWGPSM15",
};

static const char *const vwgpms_dev_names[VW_GPIO_NUM_BANKS] = {
	"VWGPMS0", "VWGPMS1", "VWGPMS2",  "VWGPMS3",  "VWGPMS4",  "VWGPMS5",
	"VWGPMS6", "VWGPMS7", "VWGPMS8",  "VWGPMS9",  "VWGPMS10", "VWGPMS11",
	"VWGPMS12", "VWGPMS13", "VWGPMS14", "VWGPMS15",
};

/* Pin 127 (VWGPMS15 wire 3) carries the host POST_COMPLETE virtual wire. */
#ifndef CONFIG_USB_DEVICE_OBMF
static void plat_vw_gpio_irq_cb(uint8_t gpio_value, uint8_t gpio_index)
{
	if (gpio_index == 127) {
		ISR_POST_COMPLETE(gpio_value, gpio_index);
	}
}
#endif

#ifdef CONFIG_USB_DEVICE_OBMF
#include "obmf.h"

static uint8_t obmf_vw_gpio_get_cb(uint16_t index, void *ctx)
{
	ARG_UNUSED(ctx);
	int val = vw_gpio_get((uint8_t)index);

	if (val < 0) {
		return OBMF_GPIO_VALUE_HIGH;
	}

	return val ? OBMF_GPIO_VALUE_HIGH : OBMF_GPIO_VALUE_LOW;
}

static void obmf_vw_gpio_set_cb(uint16_t index, uint8_t value, void *ctx)
{
	ARG_UNUSED(ctx);
	vw_gpio_set((uint8_t)index, (value == OBMF_GPIO_VALUE_HIGH) ? 1 : 0);
}

/* Notify the host whenever a VWGPMS input pin changes (Producer -> Consumer). */
static void plat_vw_gpio_obmf_notify_cb(uint8_t gpio_value, uint8_t gpio_index)
{
	uint16_t index = gpio_index;
	uint8_t value = gpio_value ? OBMF_GPIO_VALUE_HIGH : OBMF_GPIO_VALUE_LOW;

	if (gpio_index == 127) {
		ISR_POST_COMPLETE(gpio_value, gpio_index);
	}

	int ret = obmf_gpio_set_values(&index, &value, 1, OBMF_ICP_VW_GPIO_CHANNEL);

	if (ret != 0 && ret != -ENETDOWN) {
		LOG_ERR("obmf_gpio_set_values failed: %d", ret);
	}
}

static bool pal_load_obmf_vw_gpio_config(void)
{
	obmf_gpio_config_entry_t *entries = obmf_gpio_get_config_entries();
	uint16_t count = 0;

	for (uint16_t pin = VW_GPIO_OUTPUT_START; pin <= VW_GPIO_OUTPUT_END; pin++) {
		obmf_gpio_config_entry_t *e = &entries[count++];

		e->gpio_index = pin;
		snprintf(e->gpio_name, sizeof(e->gpio_name), "VWGPSM%u", pin);
		e->gpio_direction = OBMF_GPIO_DIR_OUTPUT;
	}
	for (uint16_t pin = VW_GPIO_INPUT_START; pin <= VW_GPIO_INPUT_END; pin++) {
		obmf_gpio_config_entry_t *e = &entries[count++];

		e->gpio_index = pin;
		snprintf(e->gpio_name, sizeof(e->gpio_name), "VWGPMS%u", pin - VW_GPIO_INPUT_START);
		e->gpio_direction = OBMF_GPIO_DIR_INPUT;
	}

	obmf_register_gpio_channel_get_cb(OBMF_ICP_VW_GPIO_CHANNEL, obmf_vw_gpio_get_cb, NULL);
	obmf_register_gpio_channel_set_cb(OBMF_ICP_VW_GPIO_CHANNEL, obmf_vw_gpio_set_cb, NULL);

	return true;
}
#endif /* CONFIG_USB_DEVICE_OBMF */

bool pal_load_vw_gpio_config(void)
{
	vw_gpio_irq_cb_t handler =
#ifdef CONFIG_USB_DEVICE_OBMF
		plat_vw_gpio_obmf_notify_cb;
#else
		plat_vw_gpio_irq_cb;
#endif

	if (!vw_gpio_init(vwgpsm_dev_names, vwgpms_dev_names, VW_GPIO_NUM_BANKS, handler)) {
		return false;
	}

#ifdef CONFIG_USB_DEVICE_OBMF
	return pal_load_obmf_vw_gpio_config();
#else
	return true;
#endif
};
