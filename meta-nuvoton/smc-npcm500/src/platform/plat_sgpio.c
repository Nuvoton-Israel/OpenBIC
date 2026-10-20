/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "plat_sgpio.h"
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <stdio.h>

LOG_MODULE_REGISTER(plat_sgpio);

#ifdef CONFIG_SGPIO_NPCM

/*
 * Board node names (from npcm500_evb.dts): sgpio0_0~sgpio0_f, sgpio1_0~sgpio1_f.
 * Logical port index = group * SGPIO_PORTS_PER_GROUP + bank, matching
 * hal_sgpio's sgpio_parse_logical_port().
 */
static const char *sgpio_dev_names[SGPIO_MAX_PORTS] = {
	"sgpio0_0", "sgpio0_1", "sgpio0_2", "sgpio0_3", "sgpio0_4", "sgpio0_5",
	"sgpio0_6", "sgpio0_7", "sgpio0_8", "sgpio0_9", "sgpio0_a", "sgpio0_b",
	"sgpio0_c", "sgpio0_d", "sgpio0_e", "sgpio0_f",
	"sgpio1_0", "sgpio1_1", "sgpio1_2", "sgpio1_3", "sgpio1_4", "sgpio1_5",
	"sgpio1_6", "sgpio1_7", "sgpio1_8", "sgpio1_9", "sgpio1_a", "sgpio1_b",
	"sgpio1_c", "sgpio1_d", "sgpio1_e", "sgpio1_f",
};

/*
 * No board-specific SGPIO pins are pre-configured; all pins default to
 * input with interrupts disabled until a platform needs them.
 */

#ifdef CONFIG_USB_DEVICE_OBMF
#include "obmf.h"

static uint8_t obmf_sgpio_get_cb(uint16_t index, void *ctx, uint8_t channel)
{
	ARG_UNUSED(ctx);
	uint8_t group = (channel == OBMF_ICP_SGPIO0_CHANNEL) ? SGPIO_GROUP0 : SGPIO_GROUP1;
	int val = sgpio_get_by_group(group, index);

	if (val < 0) {
		return OBMF_GPIO_VALUE_HIGH;
	}

	return val ? OBMF_GPIO_VALUE_HIGH : OBMF_GPIO_VALUE_LOW;
}

static uint8_t obmf_sgpio0_get_cb(uint16_t index, void *ctx)
{
	return obmf_sgpio_get_cb(index, ctx, OBMF_ICP_SGPIO0_CHANNEL);
}

static uint8_t obmf_sgpio1_get_cb(uint16_t index, void *ctx)
{
	return obmf_sgpio_get_cb(index, ctx, OBMF_ICP_SGPIO1_CHANNEL);
}

static void obmf_sgpio0_set_cb(uint16_t index, uint8_t value, void *ctx)
{
	ARG_UNUSED(ctx);
	sgpio_set_by_group(SGPIO_GROUP0, index, (value == OBMF_GPIO_VALUE_HIGH) ? 1 : 0);
}

static void obmf_sgpio1_set_cb(uint16_t index, uint8_t value, void *ctx)
{
	ARG_UNUSED(ctx);
	sgpio_set_by_group(SGPIO_GROUP1, index, (value == OBMF_GPIO_VALUE_HIGH) ? 1 : 0);
}

static void plat_sgpio_obmf_notify_cb(uint8_t sgpio_group, uint8_t gpio_value, uint8_t gpio_index)
{
	uint16_t index = gpio_index;
	uint8_t value = gpio_value ? OBMF_GPIO_VALUE_HIGH : OBMF_GPIO_VALUE_LOW;
	uint8_t channel = (sgpio_group == SGPIO_GROUP0) ? OBMF_ICP_SGPIO0_CHANNEL :
							   OBMF_ICP_SGPIO1_CHANNEL;

	int ret = obmf_gpio_set_values(&index, &value, 1, channel);

	if (ret != 0 && ret != -ENETDOWN) {
		LOG_ERR("obmf_gpio_set_values failed: %d", ret);
	}
}

static void pal_load_obmf_sgpio_config(void)
{
	obmf_gpio_config_entry_t *entries0 = obmf_sgpio0_get_config_entries();
	obmf_gpio_config_entry_t *entries1 = obmf_sgpio1_get_config_entries();

	for (uint16_t i = 0; i < SGPIO_PINS_PER_GROUP; i++) {
		entries0[i].gpio_index = i;
		snprintf(entries0[i].gpio_name, sizeof(entries0[i].gpio_name), "SGPIO0_%u", i);
		entries0[i].gpio_direction = (i < 64) ? OBMF_GPIO_DIR_OUTPUT :
							      OBMF_GPIO_DIR_INPUT;

		entries1[i].gpio_index = i;
		snprintf(entries1[i].gpio_name, sizeof(entries1[i].gpio_name), "SGPIO1_%u", i);
		entries1[i].gpio_direction = (i < 64) ? OBMF_GPIO_DIR_OUTPUT :
							      OBMF_GPIO_DIR_INPUT;
	}

	obmf_sgpio0_set_config_count(SGPIO_PINS_PER_GROUP);
	obmf_sgpio1_set_config_count(SGPIO_PINS_PER_GROUP);

	obmf_register_gpio_channel_get_cb(OBMF_ICP_SGPIO0_CHANNEL, obmf_sgpio0_get_cb, NULL);
	obmf_register_gpio_channel_set_cb(OBMF_ICP_SGPIO0_CHANNEL, obmf_sgpio0_set_cb, NULL);
	obmf_register_gpio_channel_get_cb(OBMF_ICP_SGPIO1_CHANNEL, obmf_sgpio1_get_cb, NULL);
	obmf_register_gpio_channel_set_cb(OBMF_ICP_SGPIO1_CHANNEL, obmf_sgpio1_set_cb, NULL);
}
#endif /* CONFIG_USB_DEVICE_OBMF */

bool pal_load_sgpio_config(void)
{
	sgpio_irq_cb_t handler =
#ifdef CONFIG_USB_DEVICE_OBMF
		plat_sgpio_obmf_notify_cb;
#else
		NULL;
#endif

	if (!sgpio_init(sgpio_dev_names, SGPIO_MAX_PORTS, NULL, 0, handler)) {
		return false;
	}

#ifdef CONFIG_USB_DEVICE_OBMF
	pal_load_obmf_sgpio_config();
#endif

	return true;
}

#endif /* CONFIG_SGPIO_NPCM */
