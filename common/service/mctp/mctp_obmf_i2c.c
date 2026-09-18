/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "plat_def.h"

#ifdef ENABLE_MCTP_OBMF_I2C

#include "mctp_obmf_i2c.h"
#include "obmf.h"
#include "plat_i2c.h"
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/crc.h>
#include <string.h>

LOG_MODULE_DECLARE(mctp, LOG_LEVEL_DBG);

#define MCTP_SMBUS_CMD_CODE 0x0F
#define MCTP_SMBUS_PEC_POLY 0x07
#define MCTP_OBMF_I2C_PEC_SIZE 1

struct mctp_obmf_i2c_smbus_header {
	uint8_t cmd_code;
	uint8_t byte_count;
	uint8_t src_addr;
} __attribute__((packed));

static uint8_t mctp_obmf_i2c_pec(uint8_t dest_addr, const uint8_t *frame,
					uint32_t frame_len)
{
	uint8_t pec = crc8(&dest_addr, 1, MCTP_SMBUS_PEC_POLY, 0x00, false);

	return crc8(frame, frame_len, MCTP_SMBUS_PEC_POLY, pec, false);
}

static uint16_t mctp_obmf_i2c_read(void *mctp_p, uint8_t *buf, uint32_t len,
					mctp_ext_params *ext_params)
{
	ARG_UNUSED(mctp_p);
	ARG_UNUSED(buf);
	ARG_UNUSED(len);
	ARG_UNUSED(ext_params);

	/* RX traffic arrives through the paired physical SMBus MCTP instance. */
	k_sleep(K_MSEC(MCTP_POLL_TIME_MS));
	return 0;
}

static uint16_t mctp_obmf_i2c_write(void *mctp_p, uint8_t *buf, uint32_t len,
					 mctp_ext_params ext_params)
{
	if (mctp_p == NULL || buf == NULL || len == 0 ||
	    ext_params.type != MCTP_MEDIUM_TYPE_OBMF_I2C) {
		return MCTP_ERROR;
	}

	mctp *mctp_inst = mctp_p;
	uint32_t frame_len = sizeof(struct mctp_obmf_i2c_smbus_header) + len +
			     MCTP_OBMF_I2C_PEC_SIZE;
	uint8_t frame[frame_len];
	struct mctp_obmf_i2c_smbus_header *header =
		(struct mctp_obmf_i2c_smbus_header *)frame;

	header->cmd_code = MCTP_SMBUS_CMD_CODE;
	header->byte_count = 1 + (uint8_t)len;
	header->src_addr = mctp_inst->medium_conf.smbus_conf.addr | 0x01;
	memcpy(frame + sizeof(*header), buf, len);

	uint8_t destination = ext_params.smbus_ext_params.addr & 0xFE;
	frame[frame_len - 1] = mctp_obmf_i2c_pec(destination, frame, frame_len - 1);

	uint8_t target_channel;

	switch (mctp_inst->medium_conf.smbus_conf.bus) {
	case I2C_BUS1:
		target_channel = OBMF_I2C_TGT_CHAN_NUM(0);
		break;
	case I2C_BUS2:
		target_channel = OBMF_I2C_TGT_CHAN_NUM(1);
		break;
	default:
		LOG_ERR("No OBMF I2C Target channel for bus %d",
			mctp_inst->medium_conf.smbus_conf.bus);
		return MCTP_ERROR;
	}

	int ret = obmf_i2c_target_write(target_channel, destination >> 1,
					frame, (uint16_t)frame_len);

	return ret == 0 ? MCTP_SUCCESS : MCTP_ERROR;
}

uint8_t mctp_obmf_i2c_init(mctp *mctp_inst, mctp_medium_conf medium_conf)
{
	if (mctp_inst == NULL) {
		return MCTP_ERROR;
	}

	mctp_inst->medium_conf = medium_conf;
	mctp_inst->read_data = mctp_obmf_i2c_read;
	mctp_inst->write_data = mctp_obmf_i2c_write;
	return MCTP_SUCCESS;
}

uint8_t mctp_obmf_i2c_deinit(mctp *mctp_inst)
{
	if (mctp_inst == NULL) {
		return MCTP_ERROR;
	}

	mctp_inst->read_data = NULL;
	mctp_inst->write_data = NULL;
	memset(&mctp_inst->medium_conf, 0, sizeof(mctp_inst->medium_conf));
	return MCTP_SUCCESS;
}

#endif /* ENABLE_MCTP_OBMF_I2C */