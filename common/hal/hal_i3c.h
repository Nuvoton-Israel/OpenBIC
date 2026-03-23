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

#ifndef HAL_I3C_H
#define HAL_I3C_H

#include "zephyr/toolchain.h"
#include <zephyr/kernel.h>
#include <zephyr/drivers/i3c.h>

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c1), okay)
#define DEV_I3C_0
#endif

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c2), okay)
#define DEV_I3C_1
#endif

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c3), okay)
#define DEV_I3C_2
#endif

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c4), okay)
#define DEV_I3C_3
#endif

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c5), okay)
#define DEV_I3C_4
#endif

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c6), okay)
#define DEV_I3C_5
#endif

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c7), okay)
#define DEV_I3C_6
#endif

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i3c8), okay)
#define DEV_I3C_7
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c1_smq))
#define DEV_I3CSMQ_0
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c2_smq))
#define DEV_I3CSMQ_1
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c3_smq))
#define DEV_I3CSMQ_2
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c4_smq))
#define DEV_I3CSMQ_3
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c5_smq))
#define DEV_I3CSMQ_4
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c6_smq))
#define DEV_I3CSMQ_5
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c7_smq))
#define DEV_I3CSMQ_6
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(i3c8_smq))
#define DEV_I3CSMQ_7
#endif

#define DEV_I3C(n) DEV_I3C_##n
#define DEV_I3CSMQ(n) DEV_I3CSMQ_##n

#define I3C_MAX_NUM 8
#define I3C_MAX_DATA_SIZE CONFIG_I3C_IBI_MAX_PAYLOAD_SIZE
#define I3C_DEBUG 0
#define I3C_SMQ_SUCCESS 0
#define I3C_MAX_BUFFER_COUNT 2
#define IBI_PAYLOAD_SIZE 256

#define I3C_DEV_STR_LEN 8
#define I3C_BUS_STR_LEN 4

enum I3C_WRITE_READ_CMD {
	I3C_WRITE_CMD = 0,
	I3C_READ_CMD,
};

/* MIPI I3C MDB definition: see https://www.mipi.org/MIPI_I3C_mandatory_data_byte_values_public */
#define IBI_MDB_ID(grp, id)		((((grp) << 5) & GENMASK(7, 5)) | ((id) & GENMASK(4, 0)))
#define IBI_MDB_GET_GRP(m)		(((m) & GENMASK(7, 5)) >> 5)
#define IBI_MDB_GET_ID(m)		((m) & GENMASK(4, 0))

#define IBI_MDB_GRP_PENDING_READ_NOTIF	0x5
#define IS_MDB_PENDING_READ_NOTIFY(m)	(IBI_MDB_GET_GRP(m) == IBI_MDB_GRP_PENDING_READ_NOTIF)
#define IBI_MDB_MIPI_DBGDATAREADY	IBI_MDB_ID(IBI_MDB_GRP_PENDING_READ_NOTIF, 0xd)
#define IBI_MDB_MCTP			IBI_MDB_ID(IBI_MDB_GRP_PENDING_READ_NOTIF, 0xe)

typedef struct _I3C_MSG_ {
	uint8_t bus;
	uint8_t target_addr;
	uint8_t tx_len;
	int rx_len;
	uint8_t data[I3C_MAX_DATA_SIZE];
} I3C_MSG;

typedef struct _i3c_ibi_dev {
	struct i3c_ibi_payload i3c_payload;
	struct k_sem ibi_complete;
} i3c_ibi_dev;

void util_init_i3c(void);
int i3c_mutex_lock(int bus);
int i3c_mutex_unlock(int bus);
int i3c_smq_register(I3C_MSG *msg);
int i3c_smq_read(I3C_MSG *msg);
int i3c_smq_read_blocking(I3C_MSG *msg, k_timeout_t timeout);
int i3c_smq_write(I3C_MSG *msg);
int i3c_target_mqueue_read(const struct device *dev, uint8_t *dest, int budget);
int i3c_target_mqueue_write(const struct device *dev, uint8_t *src, int size);

__weak int i3c_attach(I3C_MSG *msg);
__weak int i3c_detach(I3C_MSG *msg);
int bic_i3c_transfer(I3C_MSG *msg);
int i3c_brocast_ccc(I3C_MSG *msg, uint8_t ccc_id, uint8_t ccc_addr);
int i3c_spd_reg_read(I3C_MSG *msg, bool is_nvm);
int i3c_set_pid(I3C_MSG *msg, uint16_t slot_pid);

__weak int i3c_controller_write(I3C_MSG *msg);
#if 1
__weak int i3c_controller_ibi_init(I3C_MSG *msg);
#endif
__weak int i3c_controller_ibi_read(I3C_MSG *msg);
#if 0
int i3c_target_set_address(I3C_MSG *msg);
#endif
int i3c_target_get_dynamic_address(I3C_MSG *msg, uint8_t *dynamic_addr);

__weak bool pal_get_slot_pid(uint16_t *pid);

#endif
