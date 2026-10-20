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

#include <zephyr/drivers/i3c.h>
#include <zephyr/logging/log.h>
#include "libutil.h"
#include "hal_i3c.h"
#include "plat_mctp.h"
#include "plat_i3c.h"

#ifdef TEST_I3C_CONTROLLER_BIC

LOG_MODULE_REGISTER(plat_i3c);

extern const struct device *dev_i3c[I3C_MAX_NUM];
#if 0
extern struct i3c_device_desc i3c_desc_table[I3C_MAX_NUM];
extern int i3c_desc_count;
#endif
extern i3c_ibi_dev i3c_ibi_dev_table[I3C_MAX_NUM];
extern struct i3c_target_config i3c_target_config_table[I3C_MAX_NUM];
extern struct k_mutex mutex_dev[I3C_MAX_NUM];

npcm_i3c_ibi_dev npcm_i3c_ibi_dev_table[I3C_MAX_NUM];

bool npcm_i3c_bus_rstdaa[NPCM_I3C_BUS_MAX] = {false};

static struct i3c_device_desc *npcm_find_matching_desc(const struct device *dev, uint8_t desc_addr,
						  int *pos)
{
	CHECK_NULL_ARG_WITH_RETURN(dev, NULL);
	if (desc_addr == 0) {
		return NULL;
	}

	struct i3c_driver_config *config;
	uint8_t i;

	config = (struct i3c_driver_config *)dev->config;
	for (i = 0; i < config->dev_list.num_i3c; i++) {
		/* look for a device with the same address */
		if (config->dev_list.i3c[i].static_addr == desc_addr) {
			if (pos != NULL) {
				*pos = i;
			}
			return &config->dev_list.i3c[i];
		} else if (config->dev_list.i3c[i].dynamic_addr == desc_addr) {
			if (pos != NULL) {
				*pos = i;
			}
			return &config->dev_list.i3c[i];
		}
	}

	return NULL;
}

#if 0
static int npcm_find_dev_i3c_idx(struct i3c_device_desc *desc)
{
	int bus_id = i3c_get_bus(desc);
	if (bus_id <= 0) {
		return -1;
	}

	int i = 0;
	struct i3c_device_desc *desc_ptr = NULL;
	for (i = 0; i < i3c_desc_count; i++) {
		desc_ptr = &i3c_desc_table[i];

		int table_bus_id = i3c_get_bus(desc_ptr);
		if (table_bus_id < 0) {
			return -1;
		}

		if ((table_bus_id == bus_id) &&
			(desc->info.dynamic_addr == desc_ptr->info.dynamic_addr)) {
			return i;
		}
	}

	LOG_ERR("Not found id in i3c table");

	return -1;
}
#endif

int i3c_attach(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	int ret = 0;
	struct i3c_target_config *cfg;

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to attach address 0x%x due to undefined bus%u", msg->target_addr,
			msg->bus);
		return -ENODEV;
	}

	ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	cfg = &i3c_target_config_table[msg->bus];
	cfg->address = msg->target_addr;

	ret = i3c_target_register(dev_i3c[msg->bus], cfg);
	if (ret != 0) {
		LOG_ERR("Failed to attach address 0x%x, ret: %d", msg->target_addr, ret);
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return -ret;
}

int i3c_detach(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	int ret = 0;
	struct i3c_target_config *cfg;

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to detach address 0x%x due to undefined bus%u", msg->target_addr,
			msg->bus);
		return -ENODEV;
	}

	ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	cfg = &i3c_target_config_table[msg->bus];
	cfg->address = msg->target_addr;

	ret = i3c_target_unregister(dev_i3c[msg->bus], cfg);
	if (ret != 0) {
		LOG_ERR("Failed to detach address 0x%x, ret: %d", msg->target_addr, ret);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ret;
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return -ret;
}

static int npcm_i3c_ibi_cb(struct i3c_device_desc *target, struct i3c_ibi_payload *payload)
{
	CHECK_NULL_ARG_WITH_RETURN(payload, -EINVAL);

	int idx = i3c_get_bus(target);
	if (idx < 0) {
		LOG_ERR("%s: find dev i3c idx failed. idx = %d", __func__, idx);
		return -ENODEV;
	}

	i3c_ibi_dev_table[idx].i3c_payload.payload_len = I3C_MAX_DATA_SIZE;
	memcpy(i3c_ibi_dev_table[idx].i3c_payload.payload, payload->payload, payload->payload_len);

	k_sem_give(&i3c_ibi_dev_table[idx].ibi_complete);

	return 0;
}

#if 0
static struct i3c_ibi_payload *npcm_ibi_write_requested(struct i3c_device_desc *desc)
{
	int idx = npcm_find_dev_i3c_idx(desc);
	if (idx < 0) {
		LOG_ERR("%s: find dev i3c idx failed. idx = %d", __func__, idx);
	}
	npcm_i3c_ibi_dev_table[idx].i3c_payload.max_payload_size = IBI_MDB_SIZE;
	npcm_i3c_ibi_dev_table[idx].i3c_payload.size = 0;
	npcm_i3c_ibi_dev_table[idx].i3c_payload.buf = npcm_i3c_ibi_dev_table[idx].data_mdb;

	return &npcm_i3c_ibi_dev_table[idx].i3c_payload;
}

static void npcm_ibi_write_done(struct i3c_device_desc *desc)
{
	int idx = npcm_find_dev_i3c_idx(desc);
	if (idx < 0) {
		LOG_ERR("%s: find dev i3c idx failed. idx = %d", __func__, idx);
	}
	k_sem_give(&npcm_i3c_ibi_dev_table[idx].ibi_complete);
}

static struct i3c_ibi_callbacks npcm_i3c_ibi_def_callbacks = {
	.write_requested = npcm_ibi_write_requested,
	.write_done = npcm_ibi_write_done,
};
#endif

#if 1
int i3c_controller_ibi_init(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to receive messages to address 0x%x due to undefined bus%u",
			msg->target_addr, msg->bus);
		return -ENODEV;
	}

	int ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	struct i3c_device_desc *target;
	target = npcm_find_matching_desc(dev_i3c[msg->bus], msg->target_addr, NULL);
	if (target == NULL) {
		LOG_ERR("Failed to reveive messages to address 0x%x due to unknown address",
			msg->target_addr);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ENODEV;
	}

	/* Register ibi callback */
	target->ibi_cb = npcm_i3c_ibi_cb;

	int idx = i3c_get_bus(target);
	if (idx < 0) {
		LOG_ERR("%s: find dev i3c idx failed. idx = %d", __func__, idx);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ENODEV;
	}

	k_sem_init(&i3c_ibi_dev_table[idx].ibi_complete, 0, 1);

	// ret = i3c_ccc_do_rstdaa_all(dev_i3c[msg->bus]);
	// if (ret) {
	// 	LOG_ERR("Failed to send rstdaa");
	// }

	// ret = i3c_ccc_do_rstdaa_all(dev_i3c[msg->bus]);
	// if (ret) {
	// 	LOG_ERR("Failed to 2nd send rstdaa");
	// }

	// I3C_MSG i3c_msg = { 0 };
	// i3c_msg.bus = msg->bus;
	// i3c_msg.data =NULL;
	// ret = i3c_brocast_ccc(&i3c_msg, I3C_CCC_SETAASA, I3C_BROADCAST_ADDR);
	// if (ret) {
	// 	LOG_ERR("Failed to send aasa");
	// }

	// struct i3c_ccc_getpid pid;
	// ret = i3c_ccc_do_getpid(target, &pid);
	// ret = i3c_master_send_getpid(dev_i3c[msg->bus], target->info.dynamic_addr,
	// 			     &target->info.pid);
	// if (ret) {
	// 	LOG_ERR("Failed to get pid");
	// }

	// ret = i3c_master_send_getbcr(dev_i3c[msg->bus], target->info.dynamic_addr,
	// 			     &target->info.bcr);
	// if (ret) {
	// 	LOG_ERR("Failed to get bcr");
	// }

	// ret = i3c_master_request_ibi(target, &i3c_ibi_def_callbacks);
	// if (ret != 0) {
	// 	LOG_ERR("Failed to request SIR, bus = %x, addr = %u", msg->target_addr, msg->bus);
	// }

	// ret = i3c_master_enable_ibi(target);
	// if (ret != 0) {
	// 	LOG_ERR("Failed to enable SIR, bus = %x, addr = %u", msg->target_addr, msg->bus);
	// }

	k_mutex_unlock(&mutex_dev[msg->bus]);

	return -ret;
}
#endif

int i3c_controller_ibi_read(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to receive messages to address 0x%x due to undefined bus%u",
			msg->target_addr, msg->bus);
		return -ENODEV;
	}

	struct i3c_device_desc *target;
	target = npcm_find_matching_desc(dev_i3c[msg->bus], msg->target_addr, NULL);
	if (target == NULL) {
		LOG_ERR("Failed to reveive messages to address 0x%x due to unknown address",
			msg->target_addr);
		return -ENODEV;
	}

	int idx = i3c_get_bus(target);
	if (idx < 0) {
		LOG_ERR("%s: find dev i3c idx failed. idx = %d", __func__, idx);
		return -ENODEV;
	}

	/* master device waits for the IBI from the target */
	k_sem_take(&i3c_ibi_dev_table[idx].ibi_complete, K_FOREVER);

	/* init the flag for the next loop */
	k_sem_init(&i3c_ibi_dev_table[idx].ibi_complete, 0, 1);

	/* check result: first byte (MDB) shall match the DT property mandatory-data-byte */
	if (IS_MDB_PENDING_READ_NOTIFY(i3c_ibi_dev_table[idx].i3c_payload.payload[0])) {
		k_yield();
		int ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
		if (ret) {
			LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
			return -1;
		}

		/* initiate a private read transfer to read the pending data */
		struct i3c_msg xfer[1];

		xfer[0].buf = (uint8_t *)i3c_ibi_dev_table[idx].i3c_payload.payload;
		xfer[0].len = IBI_PAYLOAD_SIZE;
		xfer[0].flags = I3C_MSG_READ | I3C_MSG_STOP;

		i3c_transfer(target, xfer, 1);

		msg->rx_len = xfer[0].len;
		memcpy(msg->data, i3c_ibi_dev_table[idx].i3c_payload.payload, IBI_PAYLOAD_SIZE);
		k_mutex_unlock(&mutex_dev[msg->bus]);
	}

	return msg->rx_len;
}

int i3c_controller_write(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	int ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	int pos = 0;
	struct i3c_device_desc *target;
	target = npcm_find_matching_desc(dev_i3c[msg->bus], msg->target_addr, &pos);
	if (target == NULL) {
		LOG_ERR("Failed to write messages to address 0x%x due to unknown address",
			msg->target_addr);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ENODEV;
	}

	struct i3c_msg xfer[1];

	xfer[0].buf = &msg->data[0];
	xfer[0].len = msg->tx_len;
	xfer[0].flags = I3C_MSG_WRITE | I3C_MSG_STOP;

	ret = i3c_transfer(target, xfer, 1);
	if (ret != 0) {
		LOG_ERR("Failed to write messages to bus 0x%d addr 0x%x, ret: %d", msg->bus,
			msg->target_addr, ret);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -1;
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return 0;
}

#endif
