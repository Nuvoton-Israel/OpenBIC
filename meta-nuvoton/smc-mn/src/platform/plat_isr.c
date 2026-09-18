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



#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <libutil.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/espi.h>
#include "hal_gpio.h"
#include "plat_gpio.h"
#include "hal_vw_gpio.h"
#include "plat_isr.h"
#include "util_worker.h"
#include "sensor.h"
//#include "plat_hook.h"
#include "mctp.h"
#include "util_sys.h"

#ifdef ENABLE_PLDM
#include "pldm_oem.h"
#include "plat_mctp.h"
#include "pldm.h"
#endif

LOG_MODULE_REGISTER(plat_isr);

#ifdef ENABLE_PLDM
#define vw_gpio_isr_STACK_SIZE 1024
#define VW_GPIO_MSGQ_SIZE 32

struct vw_gpio_msg {
	uint8_t gpio_value;
	uint8_t gpio_index;
};

K_THREAD_STACK_DEFINE(vw_gpio_isr_thread, vw_gpio_isr_STACK_SIZE);
K_MSGQ_DEFINE(vw_gpio_msgq, sizeof(struct vw_gpio_msg), VW_GPIO_MSGQ_SIZE, 4);
static struct k_thread vw_gpio_isr_thread_handler;


bool pldm_send_vwgpio_to_bmc(uint8_t gpio_value, uint8_t gpio_index)
{
	pldm_msg msg = { 0 };
	uint8_t bmc_bus = 0;
	uint8_t bmc_interface = pal_get_bmc_interface();

	if (bmc_interface == BMC_INTERFACE_I3C) {
		bmc_bus = I3C_BUS_TARGET_TO_BMC;
		msg.ext_params.type = MCTP_MEDIUM_TYPE_TARGET_I3C;
		msg.ext_params.i3c_ext_params.addr = I3C_STATIC_ADDR_BMC;
		msg.ext_params.ep = MCTP_EID_BMC_I3C;
	} else if (bmc_interface == BMC_INTERFACE_USB) {
		bmc_bus = 0;
		msg.ext_params.type = MCTP_MEDIUM_TYPE_USB;
	}

	msg.hdr.pldm_type = PLDM_TYPE_OEM;
	msg.hdr.cmd = PLDM_OEM_WRITE_FILE_IO;
	msg.hdr.rq = 1;

	struct pldm_oem_write_file_io_req *ptr = (struct pldm_oem_write_file_io_req *)malloc(
		sizeof(struct pldm_oem_write_file_io_req) + (2 * sizeof(uint8_t)));

	if (ptr == NULL) {
		LOG_ERR("Memory allocation failed.");
		return false;
	}

	ptr->cmd_code = VW_GPIO;
	ptr->data_length = 2;
	ptr->messages[0] = gpio_value;
	ptr->messages[1] = gpio_index;
	msg.buf = (uint8_t *)ptr;
	msg.len = sizeof(struct pldm_oem_write_file_io_req) + 2;

	uint8_t resp_len = sizeof(struct pldm_oem_write_file_io_resp);
	uint8_t rbuf[resp_len];

	if (!mctp_pldm_read(find_mctp_by_medium_type(msg.ext_params.type), &msg, rbuf, resp_len)) {
		SAFE_FREE(ptr);
		LOG_ERR("mctp_pldm_read fail");
		return false;
	}

	struct pldm_oem_write_file_io_resp *resp = (struct pldm_oem_write_file_io_resp *)rbuf;
	if (resp->completion_code != PLDM_SUCCESS) {
		LOG_ERR("Check reponse completion code fail %x", resp->completion_code);
	}

	SAFE_FREE(ptr);
	return true;
}


static void vw_gpio_isr(void *arvg0, void *arvg1, void *arvg2)
{
	struct vw_gpio_msg msg;
	while (1) {
		if (k_msgq_get(&vw_gpio_msgq, &msg, K_FOREVER) == 0) {
			switch (msg.gpio_index) {
			case ESPI_VWIRE_SIGNAL_PLTRST:
				LOG_INF("PLT_RST changed %d", msg.gpio_value);
				break;
			case ESPI_VWIRE_SIGNAL_SLP_S3:
			case ESPI_VWIRE_SIGNAL_SLP_S4:
			case ESPI_VWIRE_SIGNAL_SLP_S5:
				LOG_INF("SLP signal changed %d", msg.gpio_value);
				break;
			case ESPI_VWIRE_SIGNAL_SUS_WARN:
				LOG_INF("SUS_WARN signal changed %d", msg.gpio_value);
				break;
			case ESPI_VWIRE_SIGNAL_HOST_RST_WARN:
				LOG_INF("HOST_RST_WARN signal changed %d", msg.gpio_value);
				break;
			case 0x80:
			case 0x81:
			case 0x82:
			case 0x83:
			case 0x84:
			case 0x85:
			case 0x86:
			case 0x87:
			case 0x88:
			case 0x89:
			case 0x8A:
			case 0x8B:
			case 0x8C:
			case 0x8D:
			case 0x8E:
				LOG_INF("VWGPIO signal changed 0x%x 0x%x", (msg.gpio_index | 0x10), msg.gpio_value);
				break;
			case 0x8F:
				LOG_INF("VWGPIO signal changed 0x%x 0x%x", (msg.gpio_index | 0x10), msg.gpio_value);
				pldm_send_vwgpio_to_bmc(msg.gpio_value, msg.gpio_index);
				break;
			default:
				LOG_INF("VW GPIO event received, index: %d, value: %d", msg.gpio_index, msg.gpio_value);
				break;
			}
		}
		k_yield();
	}
}

void plat_isr_init()
{

	LOG_INF("plat_isr_init");

	k_thread_create(&vw_gpio_isr_thread_handler, vw_gpio_isr_thread,
			K_THREAD_STACK_SIZEOF(vw_gpio_isr_thread), vw_gpio_isr, NULL,
			NULL, NULL, CONFIG_MAIN_THREAD_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&vw_gpio_isr_thread_handler, "vw_gpio_isr_thread");

	return;
}
#endif

void ISR_POST_COMPLETE(uint8_t gpio_value, uint8_t gpio_index)
{
	struct vw_gpio_msg msg = {
		.gpio_value = gpio_value,
		.gpio_index = gpio_index
	};

	if (k_msgq_put(&vw_gpio_msgq, &msg, K_NO_WAIT) != 0) {
		LOG_WRN("VW GPIO message queue full, dropping event (value=%d, index=%d)",
			gpio_value, gpio_index);
	}
}

void ISR_VW_GPIO(uint8_t gpio_value, uint8_t gpio_index)
{
#ifdef ENABLE_PLDM
	struct vw_gpio_msg msg = {
		.gpio_value = gpio_value,
		.gpio_index = gpio_index
	};

	if (k_msgq_put(&vw_gpio_msgq, &msg, K_NO_WAIT) != 0) {
		LOG_WRN("VW GPIO message queue full, dropping event (value=%d, index=%d)",
			gpio_value, gpio_index);
	}
#endif
}


void ISR_TEST()
{
#ifdef CONFIG_USB_DEVICE_OBMF
	/* GPIO22 is exposed via the OBMF SMC GPIO channel; no PLDM sensor event to send. */
	LOG_DBG("ISR_TEST entry");
#else
	struct pldm_sensor_event_state_sensor_state event;

	bool is_alert = !gpio_get(ALERT_TEST);

	event.sensor_offset = 0;
	event.event_state = is_alert ? PLDM_STATE_SET_PRESENT :
				       PLDM_STATE_SET_NOT_PRESENT;
	event.previous_event_state = is_alert ? PLDM_STATE_SET_NOT_PRESENT :
						PLDM_STATE_SET_PRESENT;

	LOG_DBG("GPIO26 is %s", is_alert ? "alert" : "non-alert");

	if (pldm_send_platform_event(PLDM_SENSOR_EVENT, 0x30,
				     PLDM_STATE_SENSOR_STATE, (uint8_t *)&event,
				     sizeof(struct pldm_sensor_event_state_sensor_state))) {
		LOG_ERR("Send GPIO26 alert event log failed");
	}
#endif
}