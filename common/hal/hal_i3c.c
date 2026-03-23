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

#include "hal_i3c.h"

#include <stdint.h>
#include <zephyr/drivers/i3c.h>
#include <zephyr/drivers/i3c/target_device.h>
#include <zephyr/drivers/i3c/ibi.h>
#include <zephyr/drivers/i3c/target/i3c_target_mqueue.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "libutil.h"


LOG_MODULE_REGISTER(hal_i3c);
struct i3c_target_payload {
	int size;
	void *buf;
};

const struct device *dev_i3c[I3C_MAX_NUM];
static const struct device *dev_i3c_smq[I3C_MAX_NUM];
#if 0
struct i3c_device_desc i3c_desc_table[I3C_MAX_NUM];
#endif
i3c_ibi_dev i3c_ibi_dev_table[I3C_MAX_NUM];
struct i3c_target_config i3c_target_config_table[I3C_MAX_NUM];
struct k_mutex mutex_dev[I3C_MAX_NUM];

static struct i3c_device_desc *find_matching_desc(const struct device *dev, uint8_t desc_addr,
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
		}
		else if (config->dev_list.i3c[i].dynamic_addr == desc_addr) {
			if (pos != NULL) {
				*pos = i;
			}
			return &config->dev_list.i3c[i];
		}
	}

	return NULL;
}

int i3c_smq_register(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c_smq[msg->bus]) {
		LOG_ERR("SMQ device not found for bus %u", msg->bus);
		return -ENODEV;
	}

	const struct i3c_target_driver_api *api =
		(const struct i3c_target_driver_api *)dev_i3c_smq[msg->bus]->api;
	return api->driver_register(dev_i3c_smq[msg->bus]);
}

/**
 * @brief api to read i3c message from target message queue
 *
 * @param msg i3c message structure
 * @return ret: return the data size
 */
int i3c_smq_read(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);
	if (!dev_i3c[msg->bus]) {
		return -ENODEV;
	}

	if (!dev_i3c_smq[msg->bus]) {
		return -ENODEV;
	}

	int ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	msg->rx_len =
		i3c_target_mqueue_read(dev_i3c_smq[msg->bus], &msg->data[0], I3C_MAX_DATA_SIZE);
	if (msg->rx_len == 0) {
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ENODATA;
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return msg->rx_len;
}

/**
 * @brief Blocking read from i3c target message queue
 *
 * This function waits for data to be available without holding the mutex,
 * allowing other I3C operations (like writes) to proceed concurrently.
 *
 * @param msg i3c message structure
 * @param timeout Timeout for waiting (K_FOREVER for indefinite)
 * @return ret: return the data size, 0 on timeout, negative on error
 */
int i3c_smq_read_blocking(I3C_MSG *msg, k_timeout_t timeout)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);
	if (!dev_i3c[msg->bus]) {
		return -ENODEV;
	}

	if (!dev_i3c_smq[msg->bus]) {
		return -ENODEV;
	}

	/*
	 * Call the blocking read WITHOUT holding the mutex.
	 * The blocking read waits on a semaphore for data to arrive.
	 * If we held the mutex here, we would block all other I3C operations
	 * (including writes/responses) while waiting for incoming data.
	 *
	 * The i3c_target_mqueue layer handles its own thread safety for the
	 * circular buffer operations.
	 */
	msg->rx_len = i3c_target_mqueue_read_blocking(dev_i3c_smq[msg->bus], &msg->data[0],
						      I3C_MAX_DATA_SIZE, timeout);
	if (msg->rx_len == 0) {
		return -ENODATA;
	}

	return msg->rx_len;
}

/**
 * @brief api to write i3c message to target message queue
 *
 * @param msg i3c message structure
 * @return 0: api to write i3c message to target message queue
 */
int i3c_smq_write(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Bus %u is not defined", msg->bus);
		return -ENODEV;
	}

	if (!dev_i3c_smq[msg->bus]) {
		return -ENODEV;
	}

	int ret;
	ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	ret = i3c_target_mqueue_write(dev_i3c_smq[msg->bus], &msg->data[0], msg->tx_len);
	k_mutex_unlock(&mutex_dev[msg->bus]);

	if (ret < 0) {
		LOG_ERR("I3C wrtie failed, ret = %d", ret);
		if (ret == -EIO) {
			// SIR timeout, reset I3C PID
			uint16_t slot_pid = 0;
			if (pal_get_slot_pid(&slot_pid) == true) {
				LOG_WRN("Reset PID = %x for Bus %u due to SIR timeout", slot_pid,
					msg->bus);
				i3c_set_pid(msg, slot_pid);
			}
		}
	}

	return ret;
}

__weak int i3c_attach(I3C_MSG *msg)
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

__weak int i3c_detach(I3C_MSG *msg)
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

int i3c_brocast_ccc(I3C_MSG *msg, uint8_t ccc_id, uint8_t ccc_addr)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to broadcast ccc 0x%x to addresses 0x%x due to undefined bus%u",
			ccc_id, ccc_addr, msg->bus);
		return -ENODEV;
	}

	int ret = 0;
	ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	struct i3c_ccc_payload ccc_payload;
	struct i3c_ccc_target_payload ccc_tgt_payload;

	ccc_tgt_payload.addr = ccc_addr;
	ccc_tgt_payload.rnw = I3C_WRITE_CMD;
	ccc_tgt_payload.data = &msg->data[0];
	ccc_tgt_payload.data_len = 0;

	memset(&ccc_payload, 0, sizeof(ccc_payload));
	ccc_payload.ccc.id = ccc_id;
	ccc_payload.targets.payloads = &ccc_tgt_payload;
	ccc_payload.targets.num_targets = 1;

	ret = i3c_do_ccc(dev_i3c[msg->bus], &ccc_payload);
	if (ret != 0) {
		LOG_ERR("Failed to broadcast ccc 0x%x to addresses 0x%x bus%u, ret%d", ccc_id,
			ccc_addr, msg->bus, ret);
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return ret;
}

int bic_i3c_transfer(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to transfer messages to address 0x%x due to undefined bus%u",
			msg->target_addr, msg->bus);
		return -ENODEV;
	}

	int ret = 0, pos = 0;
	struct i3c_device_desc *desc;
	struct i3c_msg xfer[I3C_MAX_BUFFER_COUNT];

	ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	desc = find_matching_desc(dev_i3c[msg->bus], msg->target_addr, &pos);
	if (desc == NULL) {
		LOG_ERR("Failed to transfer messages to address 0x%x due to unknown address",
			msg->target_addr);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ENODEV;
	}

	xfer[0].buf = (uint8_t *)&msg->data[0];
	xfer[0].len = msg->tx_len;
	xfer[0].flags = I3C_MSG_WRITE;

	xfer[1].buf = (uint8_t *)&msg->data[0];
	xfer[1].len = msg->rx_len;
	xfer[1].flags = I3C_MSG_RESTART | I3C_MSG_READ | I3C_MSG_STOP;

	ret = i3c_transfer(desc, xfer, I3C_MAX_BUFFER_COUNT);
	if (ret != 0) {
		LOG_ERR("Failed to transfer messages to addr 0x%x, ret: %d", msg->target_addr, ret);
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return ret;
}

/**
 * @brief data read for the JESD compliant devices
 * @param target the JESD compliant device
 * @param addr the address buffer
 * @param addr_size size of the address buffer in byte
 * @param data buffer to store the read data
 * @param data_size size of the read data in byte
 * @return 0 if success
 */
int i3c_jesd403_read(struct i3c_device_desc *target, uint8_t *addr, int addr_size, uint8_t *data,
		     int data_size)
{
	__ASSERT(target->bus, "Unregistered device\n");
	__ASSERT(!target->info.i2c_mode, "Not I3C device\n\n");

	struct i3c_msg xfer[I3C_MAX_BUFFER_COUNT];

	xfer[0].buf = addr;
	xfer[0].len = addr_size;
	xfer[0].flags = I3C_MSG_WRITE;

	xfer[1].buf = data;
	xfer[1].len = data_size;
	xfer[1].flags = I3C_MSG_RESTART | I3C_MSG_READ | I3C_MSG_STOP;

	return i3c_transfer(target, xfer, I3C_MAX_BUFFER_COUNT);
}

int i3c_spd_reg_read(I3C_MSG *msg, bool is_nvm)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to read spd 0x%x due to undefined bus%u", msg->target_addr,
			msg->bus);
		return -ENODEV;
	}

	int ret = 0, pos = 0;
	struct i3c_device_desc *desc;
	uint8_t addr = (msg->data[1] << 8 | msg->data[0]) % 64;
	uint8_t block_addr = (msg->data[1] << 8 | msg->data[0]) / 64;
	uint8_t offset0 = GETBIT(block_addr, 0) << 6 | (addr & GENMASK(5, 0));
	uint8_t offset1 = (block_addr >> 1) & 0xF;
	if (is_nvm) {
		offset0 = SETBIT(offset0, 7);
	} else {
		offset0 = CLEARBIT(offset0, 7);
	}
	uint8_t offset[2] = { offset0, offset1 };

	ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	desc = find_matching_desc(dev_i3c[msg->bus], msg->target_addr, &pos);
	if (desc == NULL) {
		LOG_ERR("Failed to transfer messages to address 0x%x due to unknown address",
			msg->target_addr);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ENODEV;
	}

	ret = i3c_jesd403_read(desc, offset, sizeof(offset), msg->data, msg->rx_len);
	if (ret != 0) {
		LOG_ERR("Failed to read SPD bus0x%x addr0x%x offset0x%x %x, ret: %d", msg->bus,
			msg->target_addr, offset[1], offset[0], ret);
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return ret;
}

__weak int i3c_controller_write(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	int ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	int pos = 0;
	struct i3c_device_desc *target;
	target = find_matching_desc(dev_i3c[msg->bus], msg->target_addr, &pos);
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

int i3c_set_pid(I3C_MSG *msg, uint16_t slot_pid)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	const struct device *target = dev_i3c[msg->bus];

	if (!target) {
		LOG_ERR("i3c_set_pid fail. i3c device not found");
		return false;
	}

	if (!device_is_ready(target)) {
		LOG_ERR("i3c_set_pid fail. i3c device not ready");
		return false;
	}

	int ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return false;
	}

	/* TODO: check pid runtime config is supported. */
	// ret = i3c_set_pid_extra_info(target, slot_pid);
	// if (ret != 0) {
	// 	LOG_ERR("Failed to set pid to bus 0x%d, ret: %d", msg->bus, ret);
	// 	k_mutex_unlock(&mutex_dev[msg->bus]);
	// 	return false;
	// }

	struct i3c_ibi req;
	req.ibi_type = I3C_IBI_HOTJOIN;

	ret = i3c_ibi_raise(target, &req);
	if (ret != 0) {
		LOG_ERR("Failed to sends Hot-join request,ret: %d", ret);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return false;
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return true;
}

void util_init_i3c(void)
{
#ifdef DEV_I3C_0
	dev_i3c[0] = DEVICE_DT_GET(DT_NODELABEL(i3c1));
#endif
#ifdef DEV_I3C_1
	dev_i3c[1] = DEVICE_DT_GET(DT_NODELABEL(i3c2));
#endif
#ifdef DEV_I3C_2
	dev_i3c[2] = DEVICE_DT_GET(DT_NODELABEL(i3c3));
#endif
#ifdef DEV_I3C_3
	dev_i3c[3] = DEVICE_DT_GET(DT_NODELABEL(i3c4));
#endif
#ifdef DEV_I3C_4
	dev_i3c[4] = DEVICE_DT_GET(DT_NODELABEL(i3c5));
#endif
#ifdef DEV_I3C_5
	dev_i3c[5] = DEVICE_DT_GET(DT_NODELABEL(i3c6));
#endif
#ifdef DEV_I3C_6
	dev_i3c[6] = DEVICE_DT_GET(DT_NODELABEL(i3c7));
#endif
#ifdef DEV_I3C_7
	dev_i3c[7] = DEVICE_DT_GET(DT_NODELABEL(i3c8));
#endif

#ifdef DEV_I3CSMQ_0
	dev_i3c_smq[0] = DEVICE_DT_GET(DT_NODELABEL(i3c1_smq));
#endif
#ifdef DEV_I3CSMQ_1
	dev_i3c_smq[1] = DEVICE_DT_GET(DT_NODELABEL(i3c2_smq));
#endif
#ifdef DEV_I3CSMQ_2
	dev_i3c_smq[2] = DEVICE_DT_GET(DT_NODELABEL(i3c3_smq));
#endif
#ifdef DEV_I3CSMQ_3
	dev_i3c_smq[3] = DEVICE_DT_GET(DT_NODELABEL(i3c4_smq));
#endif
#ifdef DEV_I3CSMQ_4
	dev_i3c_smq[4] = DEVICE_DT_GET(DT_NODELABEL(i3c5_smq));
#endif
#ifdef DEV_I3CSMQ_5
	dev_i3c_smq[5] = DEVICE_DT_GET(DT_NODELABEL(i3c6_smq));
#endif
#ifdef DEV_I3CSMQ_6
	dev_i3c_smq[6] = DEVICE_DT_GET(DT_NODELABEL(i3c7_smq));
#endif
#ifdef DEV_I3CSMQ_7
	dev_i3c_smq[7] = DEVICE_DT_GET(DT_NODELABEL(i3c8_smq));
#endif
	for (int i = 0; i < I3C_MAX_NUM; ++i) {
		if (k_mutex_init(&mutex_dev[i])) {
			LOG_ERR("Mutex %d init error.", i);
		}
	}

	/* Register SMQ target callbacks early so the I3C controller
	 * has a valid target_config before the master issues DAA. */
	for (int i = 0; i < I3C_MAX_NUM; ++i) {
		if (!dev_i3c_smq[i]) {
			continue;
		}
		const struct i3c_target_driver_api *api =
			(const struct i3c_target_driver_api *)dev_i3c_smq[i]->api;
		int ret = api->driver_register(dev_i3c_smq[i]);
		if (ret) {
			LOG_ERR("SMQ bus %d register failed: %d", i, ret);
		}
	}
}

__weak int i3c_get_bus(struct i3c_device_desc *target)
{
	return -1;
}

static int i3c_ibi_cb(struct i3c_device_desc *target, struct i3c_ibi_payload *payload)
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
static struct i3c_ibi_payload *ibi_write_requested(struct i3c_device_desc *desc)
{
	int idx = find_dev_i3c_idx(desc);
	if (idx < 0) {
		LOG_ERR("%s: find dev i3c idx failed. idx = %d", __func__, idx);
	}
	i3c_ibi_dev_table[idx].i3c_payload.max_payload_size = I3C_MAX_DATA_SIZE;
	i3c_ibi_dev_table[idx].i3c_payload.size = 0;
	i3c_ibi_dev_table[idx].i3c_payload.buf = i3c_ibi_dev_table[idx].data_rx;

	return &i3c_ibi_dev_table[idx].i3c_payload;
}

static void ibi_write_done(struct i3c_device_desc *desc)
{
	int idx = find_dev_i3c_idx(desc);
	if (idx < 0) {
		LOG_ERR("%s: find dev i3c idx failed. idx = %d", __func__, idx);
	}
	k_sem_give(&i3c_ibi_dev_table[idx].ibi_complete);
}

static struct i3c_ibi_callbacks i3c_ibi_def_callbacks = {
	.write_requested = ibi_write_requested,
	.write_done = ibi_write_done,
};
#endif

#if 1
__weak int i3c_controller_ibi_init(I3C_MSG *msg)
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
	target = find_matching_desc(dev_i3c[msg->bus], msg->target_addr, NULL);
	if (target == NULL) {
		LOG_ERR("Failed to reveive messages to address 0x%x due to unknown address",
			msg->target_addr);
		k_mutex_unlock(&mutex_dev[msg->bus]);
		return -ENODEV;
	}

	/* Register ibi callback */
	target->ibi_cb = i3c_ibi_cb;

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

__weak int i3c_controller_ibi_read(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		LOG_ERR("Failed to receive messages to address 0x%x due to undefined bus%u",
			msg->target_addr, msg->bus);
		return -ENODEV;
	}

	struct i3c_device_desc *target;
	target = find_matching_desc(dev_i3c[msg->bus], msg->target_addr, NULL);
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

#if 0
int i3c_target_set_address(I3C_MSG *msg)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);

	if (!dev_i3c[msg->bus]) {
		return -ENODEV;
	}

	int ret = k_mutex_lock(&mutex_dev[msg->bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	ret = i3c_slave_set_static_addr(dev_i3c[msg->bus], msg->target_addr);
	if (ret != 0) {
		k_mutex_unlock(&mutex_dev[msg->bus]);
		LOG_ERR("Failed to set address 0x%x, ret: %d", msg->target_addr, ret);
		return -1;
	}

	k_mutex_unlock(&mutex_dev[msg->bus]);
	return 0;
}
#endif

int i3c_target_get_dynamic_address(I3C_MSG *msg, uint8_t *dynamic_addr)
{
	CHECK_NULL_ARG_WITH_RETURN(msg, -EINVAL);
	CHECK_NULL_ARG_WITH_RETURN(dynamic_addr, -EINVAL);

	if (!dev_i3c_smq[msg->bus]) {
		return -ENODEV;
	}

	/*
	 * The SMQ device data starts with struct i3c_target_config as its
	 * first member (see i3c_target_mqueue_data in i3c_target_mqueue.c).
	 * The NPCM driver updates target_config.address with the dynamic
	 * address assigned during DAA (DACHG interrupt handler).
	 */
	const struct i3c_target_config *cfg = dev_i3c_smq[msg->bus]->data;

	if (cfg->address == 0) {
		LOG_ERR("Dynamic address not yet assigned for I3C bus %d", msg->bus);
		return -ENOTCONN;
	}

	*dynamic_addr = cfg->address;

	return 0;
}

__weak bool pal_get_slot_pid(uint16_t *pid)
{
	return false;
}

int i3c_mutex_lock(int bus)
{
	if (!dev_i3c[bus]) {
		return -ENODEV;
	}

	int ret = k_mutex_lock(&mutex_dev[bus], K_MSEC(2000));
	if (ret) {
		LOG_ERR("Failed to lock the mutex(%d), %s", ret, __func__);
		return -1;
	}

	return 0;
}

int i3c_mutex_unlock(int bus)
{
	k_mutex_unlock(&mutex_dev[bus]);
	return 0;
}
