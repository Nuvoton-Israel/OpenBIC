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
#include "hal_vw_gpio.h"
#include <zephyr/logging/log.h>
#include <stdlib.h>
#include <string.h>
#include "libutil.h"

LOG_MODULE_REGISTER(hal_vw_gpio);

static const struct device *espi_dev;
static struct espi_callback vw_cb;
static vw_gpio *vw_gpio_cfg;
static uint8_t vw_gpio_size = 0;

extern void ISR_VW_GPIO(uint8_t gpio_value, uint8_t gpio_index);

static void nuvoton_vw_gpio_scan(uint8_t data, uint8_t index) {
	uint8_t is_gpms = (index & 0x80) ? 1 : 0;
	uint8_t wire_valid = (data >> 4) & 0x0F;
	uint8_t group = index & 0x0F;

	/* Process each valid wire in this index group */
	for (int wire = 0; wire < 4; wire++) {
		if (!(wire_valid & (1 << wire)))
			continue;

		/* Calculate vGPIO number for this wire */
		uint8_t offset = group * 4 + wire;
		uint8_t vgpio_number = is_gpms ? (64 + offset) : offset;
		uint8_t gpio_value = data;

		/* Search for matching vGPIO in configuration table */
		for (int i = 0; i < vw_gpio_size; i++) {
			if (vw_gpio_cfg[i].number != vgpio_number)
				continue;

			if (gpio_value != vw_gpio_cfg[i].value) {
				vw_gpio_cfg[i].value = gpio_value;
				if (vw_gpio_cfg[i].int_cb) {
					vw_gpio_cfg[i].int_cb(gpio_value, index);
				}
			}
			break; /* Found the vGPIO, no need to continue */
		}
	}
}

bool vw_gpio_get(int number, uint8_t *value)
{
	CHECK_NULL_ARG_WITH_RETURN(value, false);

#ifdef CONFIG_ESPI_ASPEED
	uint32_t reg_value = sys_read32(AST_ESPI_BASE + AST_ESPI_GPIO_DIR);
	value[0] = GETBIT(reg_value, number) ? VW_GPIO_OUTPUT : VW_GPIO_INPUT;
	reg_value = sys_read32(AST_ESPI_BASE + AST_ESPI_GPIO_VAL);
	value[1] = GETBIT(reg_value, number) ? VW_GPIO_HIGH : VW_GPIO_LOW;
	return true;
#else
	/* Nuvoton platform implementation
	 * number: table index in vw_gpio_cfg
	 * value[0]: direction (VW_GPIO_INPUT / VW_GPIO_OUTPUT)
	 * value[1]: current value (VW_GPIO_HIGH / VW_GPIO_LOW)
	 */

	/* Validate table index */
	if (number >= vw_gpio_size) {
		LOG_ERR("vgpio table index %d out of range (size=%d)", number, vw_gpio_size);
		return false;
	}

	if (!vw_gpio_cfg[number].is_enabled) {
		LOG_ERR("vgpio table[%d] is not enabled", number);
		return false;
	}

	value[0] = vw_gpio_cfg[number].direction;

	/* Return cached value for both directions:
	 * - INPUT  (VWGPMS, Host to BIC): cache is updated by nuvoton_vw_gpio_scan on eSPI event.
	 * - OUTPUT (VWGPSM, BIC to Host): cache is updated by vw_gpio_set on each write.
	 */
	value[1] = vw_gpio_cfg[number].value;

	LOG_DBG("Get vgpio: table[%d]->vgpio=%d, dir=%d, cached val=%d",
		number, vw_gpio_cfg[number].number, value[0], value[1]);

	return true;
#endif
}

bool vw_gpio_set(int number, uint8_t value)
{
#ifdef CONFIG_ESPI_ASPEED
	// Check if the vw gpio is master input and bic output pin
	uint32_t reg_value = sys_read32(AST_ESPI_BASE + AST_ESPI_GPIO_DIR);
	if (GETBIT(reg_value, number))
		return false;

	uint8_t i;
	for (i = 0; i < vw_gpio_size; i++) {
		if ((vw_gpio_cfg[i].number == number) && (vw_gpio_cfg[i].is_enabled) &&
		    (vw_gpio_cfg[i].direction == VW_GPIO_OUTPUT)) {
			reg_value = sys_read32(AST_ESPI_BASE + AST_ESPI_GPIO_VAL);
			if (value == VW_GPIO_HIGH)
				reg_value = SETBIT(reg_value, number);
			else
				reg_value = CLEARBIT(reg_value, number);
			sys_write32(reg_value, AST_ESPI_BASE + AST_ESPI_GPIO_VAL);
			return true;
		}
	}
#else
	/* Nuvoton platform implementation
	 * number: table index in vw_gpio_cfg (e.g., 0 for VW_0_STATE_OFFSET)
	 */
	LOG_DBG("vgpio set: table_index %d, value 0x%x", number, value);

	/* Validate table index */
	if (number >= vw_gpio_size) {
		LOG_ERR("vgpio table index %d out of range (size=%d)", number, vw_gpio_size);
		return false;
	}

	/* Get actual vGPIO number from configuration table */
	uint8_t vgpio_num = vw_gpio_cfg[number].number;

	/* Verify this is an enabled output pin */
	if (!vw_gpio_cfg[number].is_enabled ||
	    vw_gpio_cfg[number].direction != VW_GPIO_OUTPUT) {
		LOG_ERR("vgpio table[%d] (num=%d) not configured as output", number, vgpio_num);
		return false;
	}

	/* Calculate VWGPSM group and wire bit position
	 * For vGPIO 0~63: VWGPSM group = vgpio_num / 4, bit = vgpio_num % 4
	 * For vGPIO 64~127: VWGPMS group = (vgpio_num - 64) / 4, bit = (vgpio_num - 64) % 4
	 */
	uint8_t group, bit_pos;
	bool is_gpsm = (vgpio_num < 64);

	if (is_gpsm) {
		/* VWGPSM: BIC to Host (OUTPUT) */
		group = vgpio_num / 4;
		bit_pos = vgpio_num % 4;
		/* VWGPSM register address: NUVOTON_ESPI_BASE + NUVOTON_ESPI_VWGPSM0 + group * 4 */
		uint32_t vwgpsm_reg = NUVOTON_ESPI_BASE + NUVOTON_ESPI_VWGPSM0 + group * 4;
		uint32_t reg_val = sys_read32(vwgpsm_reg);

		/* Bit [7:4]: Valid bits (set bit for the wire being updated) */
		/* Bit [3:0]: Wire data (actual value for each wire) */
		reg_val &= ~((1 << (4 + bit_pos)) | (1 << bit_pos)); /* clear wire valid/data bit */
		reg_val |= (1 << (4 + bit_pos));  /* set valid bit */
		if (value == VW_GPIO_HIGH) {
			reg_val |= (1 << bit_pos); /* set data bit */
		}

		sys_write32(reg_val, vwgpsm_reg);

		LOG_DBG("Set VWGPSM: table[%d]->vgpio=%d, group=%d, bit=%d, reg=0x%08x, data=0x%08x",
				number, vgpio_num, group, bit_pos, vwgpsm_reg, reg_val);

		/* Update local cache */
		vw_gpio_cfg[number].value = value;

		return true;
	} else {
		/* VWGPMS: Host to BIC (INPUT) - should not set */
		LOG_ERR("vgpio table[%d] (num=%d) is VWGPMS (input), cannot set", number, vgpio_num);
		return false;
	}
#endif
	return false;
}

#ifdef CONFIG_ESPI_ASPEED
static void ast_vw_gpio_scan(void)
{
	uint8_t i;
	uint32_t reg_dir = sys_read32(AST_ESPI_BASE + AST_ESPI_GPIO_DIR);
	uint32_t reg_val = sys_read32(AST_ESPI_BASE + AST_ESPI_GPIO_VAL);
	for (i = 0; i < vw_gpio_size; i++) {
		if (!vw_gpio_cfg[i].is_enabled)
			continue;

		if (vw_gpio_cfg[i].direction == VW_GPIO_INPUT) {
			/* Check if controller direction setting
			 * ESPI9C: GPIO direction of virtual wire channel
			 */
			uint8_t gpio_value;
			if (GETBIT(reg_dir, vw_gpio_cfg[i].number) != VW_GPIO_INPUT) {
				gpio_value = VW_GPIO_UNKNOWN;
				LOG_ERR("the vgpio setting at controller side is incorrect.");
				return;
			} else {
				gpio_value = GETBIT(reg_val, vw_gpio_cfg[i].number) ? VW_GPIO_HIGH :
										      VW_GPIO_LOW;
			}

			/* Get virtual gpio value
			 * ESPI09C: GPIO through virtual wire channel
			 */
			if (gpio_value != vw_gpio_cfg[i].value) {
				vw_gpio_cfg[i].value = gpio_value;
				if (vw_gpio_cfg[i].int_cb) {
					vw_gpio_cfg[i].int_cb(gpio_value, i);
				}
			}
		}
	}
}
#endif

/* Handler for virtual GPIO from eSPI virtual wire channel */
static void vw_handler(const struct device *dev, struct espi_callback *cb, struct espi_event event)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cb);

#ifdef CONFIG_ESPI_ASPEED
	if (event.evt_type == ESPI_BUS_EVENT_VWIRE_RECEIVED) {
		/* Check if the virtual wire GPIO interrupt is happened
		 * ESPI008: Interrupt Status
		 *   bit[9] - Virtual Wire GPIO Event
		 */
		if (!GETBIT(event.evt_data, 9))
			return;

		ast_vw_gpio_scan();
	}
#else
	if (event.evt_type == ESPI_BUS_EVENT_VWIRE_RECEIVED) {
		uint8_t gpio_index = event.evt_details;
		uint8_t gpio_value = event.evt_data;
//		ISR_VW_GPIO(gpio_value, gpio_index);
		nuvoton_vw_gpio_scan(gpio_value, gpio_index);
#if 0
		for (int i = 0; i < vw_gpio_size; i++) {
			if ((!vw_gpio_cfg[i].is_enabled) || (vw_gpio_cfg[i].number != gpio_index))
				continue;
			if (gpio_value != vw_gpio_cfg[i].value) {
				vw_gpio_cfg[i].value = gpio_value;
				if (vw_gpio_cfg[i].int_cb) {
					vw_gpio_cfg[i].int_cb(gpio_value, i);
				}
			}
		}
#endif
	}

#endif
}

void vw_gpio_reset()
{
	uint8_t i;
	for (i = 0; i < vw_gpio_size; i++) {
		if (vw_gpio_cfg[i].value != VW_GPIO_LOW) {
			vw_gpio_cfg[i].value = VW_GPIO_LOW;
			if (vw_gpio_cfg[i].int_cb) {
				vw_gpio_cfg[i].int_cb(VW_GPIO_LOW, i);
			}
		}
	}
}

bool vw_gpio_init(vw_gpio *config, uint8_t size)
{
	CHECK_NULL_ARG_WITH_RETURN(config, false);

#ifdef CONFIG_ESPI_ASPEED
	espi_dev = device_get_binding("ESPI");
#else
	#if DT_NODE_HAS_STATUS(DT_NODELABEL(espi0), okay)
	espi_dev = DEVICE_DT_GET(DT_NODELABEL(espi0));
	#else
	espi_dev = NULL;
	#endif
#endif
	if (!espi_dev || !device_is_ready(espi_dev)) {
		LOG_ERR("failed to get espi device");
		return false;
	}

	CHECK_ARG_WITH_RETURN(vw_gpio_cfg != NULL, false);
	vw_gpio_cfg = (vw_gpio *)malloc(size * sizeof(vw_gpio));
	if (!vw_gpio_cfg) {
		LOG_ERR("failed to allocate memory");
		return false;
	}
	memcpy(vw_gpio_cfg, config, size * sizeof(vw_gpio));
	vw_gpio_size = size;

	espi_init_callback(&vw_cb, vw_handler, ESPI_BUS_EVENT_VWIRE_RECEIVED);
	if (espi_add_callback(espi_dev, &vw_cb) < 0) {
		LOG_ERR("failed to add espi callback function");
		SAFE_FREE(vw_gpio_cfg);
		vw_gpio_size = 0;
		return false;
	}

	// Initialize vGPIO status during BIC bootup
#ifdef CONFIG_ESPI_ASPEED
	ast_vw_gpio_scan();
#endif
	return true;


	SAFE_FREE(vw_gpio_cfg);
	vw_gpio_size = 0;
	return false;
}
