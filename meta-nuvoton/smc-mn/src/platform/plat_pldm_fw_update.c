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
#include <stdlib.h>
#include <string.h>
#include <zephyr/logging/log.h>

#include "libutil.h"
#include "util_spi.h"

#include "pldm_firmware_update.h"
#include "plat_pldm_fw_update.h"
#include "plat_version.h"
#include "mctp_ctrl.h"

LOG_MODULE_REGISTER(plat_fwupdate);

enum FIRMWARE_COMPONENT {
	SD_COMPNT_BIC,
	SD_COMPNT_BIOS,
};

uint8_t MCTP_SUPPORTED_MESSAGES_TYPES[] = {
        TYPE_MCTP_CONTROL,
        TYPE_PLDM,
};

/*
 * NPCM5 has no flash driver on this Zephyr branch yet, so an incoming image is
 * accepted into a RAM window instead of being written to SPI. Everything past
 * the window is counted but discarded, which keeps the firmware device state
 * machine - RequestUpdate through ActivateFirmware - fully exercised for images
 * of any size. Point update_func back at pldm_bic_update once the FIU/SPIM
 * driver lands.
 */
#define PLAT_FW_STAGING_SIZE 0x2000

static uint8_t fw_staging[PLAT_FW_STAGING_SIZE];
static uint32_t fw_staging_received;

static uint8_t pldm_ram_update(void *fw_update_param)
{
	pldm_fw_update_param_t *p = (pldm_fw_update_param_t *)fw_update_param;

	CHECK_NULL_ARG_WITH_RETURN(p, 1);
	CHECK_NULL_ARG_WITH_RETURN(p->data, 1);

	if (p->data_ofs == 0) {
		fw_staging_received = 0;
		memset(fw_staging, 0, sizeof(fw_staging));
	}

	/* Ask for the next chunk, matching what pldm_fw_update() does for SPI */
	p->next_ofs = p->data_ofs + p->data_len;
	p->next_len = fw_update_cfg.max_buff_size;

	if (p->next_ofs < fw_update_cfg.image_size) {
		if (p->next_ofs + p->next_len > fw_update_cfg.image_size)
			p->next_len = fw_update_cfg.image_size - p->next_ofs;

		if (((p->next_ofs % SECTOR_SZ_64K) + p->next_len) > SECTOR_SZ_64K)
			p->next_len = SECTOR_SZ_64K - (p->next_ofs % SECTOR_SZ_64K);
	} else {
		/* Last packet: a zero next length tells the caller we are done */
		p->next_len = 0;
	}

	if (p->data_ofs < sizeof(fw_staging)) {
		uint32_t len = MIN(p->data_len, sizeof(fw_staging) - p->data_ofs);

		memcpy(fw_staging + p->data_ofs, p->data, len);
	}

	fw_staging_received += p->data_len;

	LOG_DBG("staged offset 0x%x length 0x%x, total 0x%x of 0x%x", p->data_ofs, p->data_len,
		fw_staging_received, fw_update_cfg.image_size);

	if (p->next_len == 0) {
		LOG_INF("Image received: 0x%x bytes (staged 0x%x in RAM, remainder discarded)",
			fw_staging_received, MIN(fw_staging_received, sizeof(fw_staging)));
	}

	return 0;
}

/*
 * GetFirmwareParameters skips any component without this callback, so leaving
 * it NULL makes the device report zero components. An update agent that matches
 * a package against that table - pldmd does - then finds nothing to update and
 * never offers the firmware, even though the descriptors match.
 */
#define PLAT_COMP_VER_STR_MAX 32

static bool plat_get_comp_fw_version(void *info_p, uint8_t *buf, uint8_t *len)
{
	CHECK_NULL_ARG_WITH_RETURN(info_p, false);
	CHECK_NULL_ARG_WITH_RETURN(buf, false);
	CHECK_NULL_ARG_WITH_RETURN(len, false);

	pldm_fw_update_info_t *info = (pldm_fw_update_info_t *)info_p;
	const char *name = (info->comp_identifier == SD_COMPNT_BIOS) ? "bios" : "bic";
	char ver[PLAT_COMP_VER_STR_MAX];

	int n = snprintf(ver, sizeof(ver), "%s-%02x%02x.%02x.%02x", name, BIC_FW_YEAR_MSB,
			 BIC_FW_YEAR_LSB, BIC_FW_WEEK, BIC_FW_VER);

	if (n <= 0 || n >= (int)sizeof(ver)) {
		return false;
	}

	/* The caller appends the string in place, so it is not NUL terminated */
	memcpy(buf, ver, (size_t)n);
	*len = (uint8_t)n;

	return true;
}

/* PLDM FW update table */
pldm_fw_update_info_t PLDMUPDATE_FW_CONFIG_TABLE[] = {
	{
		.enable = true,
		.comp_classification = COMP_CLASS_TYPE_DOWNSTREAM,
		.comp_identifier = SD_COMPNT_BIC,
		.comp_classification_index = 0x00,
		.pre_update_func = NULL,
		.update_func = pldm_ram_update,
		.pos_update_func = NULL,
		.inf = COMP_UPDATE_VIA_SPI,
		.activate_method = COMP_ACT_SELF,
		.self_act_func = pldm_bic_activate,
		.get_fw_version_fn = plat_get_comp_fw_version,
	},
	{
		.enable = true,
		.comp_classification = COMP_CLASS_TYPE_DOWNSTREAM,
		.comp_identifier = SD_COMPNT_BIOS,
		.comp_classification_index = 0x00,
		.pre_update_func = NULL,
		.update_func = pldm_ram_update,
		.pos_update_func = NULL,
		.inf = COMP_UPDATE_VIA_SPI,
		.activate_method = COMP_ACT_SELF,
		.self_act_func = NULL,
		.get_fw_version_fn = plat_get_comp_fw_version,
	},
};

uint8_t plat_pldm_query_device_identifiers(const uint8_t *buf, uint16_t len, uint8_t *resp,
					   uint16_t *resp_len)
{
	CHECK_NULL_ARG_WITH_RETURN(buf, false);
	CHECK_NULL_ARG_WITH_RETURN(resp, PLDM_ERROR);
	CHECK_NULL_ARG_WITH_RETURN(resp_len, PLDM_ERROR);

	struct pldm_query_device_identifiers_resp *resp_p =
		(struct pldm_query_device_identifiers_resp *)resp;

	resp_p->completion_code = PLDM_SUCCESS;
	resp_p->descriptor_count = 0x01;

	uint8_t iana[PLDM_FWUP_IANA_ENTERPRISE_ID_LENGTH] = { 0x00, 0x00, 0x10, 0x1D };

	// Allocate data for tlv which including descriptors data
	struct pldm_descriptor_tlv *tlv_ptr =
		malloc(sizeof(struct pldm_descriptor_tlv) + sizeof(iana) - 1);

	tlv_ptr->descriptor_type = PLDM_FWUP_IANA_ENTERPRISE_ID;
	tlv_ptr->descriptor_length = PLDM_FWUP_IANA_ENTERPRISE_ID_LENGTH;
	memcpy(tlv_ptr->descriptor_data, iana, sizeof(iana));

	// Set pointer to the end of identifiers
	uint8_t *end_of_id_ptr =
		(uint8_t *)resp + sizeof(struct pldm_query_device_identifiers_resp);

	uint8_t total_len_of_tlv = sizeof(struct pldm_descriptor_tlv) + sizeof(iana) - 1;

	// Copy tlv at end of identifiers
	memcpy(end_of_id_ptr, tlv_ptr, total_len_of_tlv);

	resp_p->device_identifiers_len = total_len_of_tlv;

	*resp_len = sizeof(struct pldm_query_device_identifiers_resp) + total_len_of_tlv;

	free(tlv_ptr);
	return PLDM_SUCCESS;
}


void load_pldmupdate_comp_config(void)
{
	if (comp_config) {
		LOG_WRN("PLDM update component table has already been load");
		return;
	}

	comp_config_count = ARRAY_SIZE(PLDMUPDATE_FW_CONFIG_TABLE);
	comp_config = malloc(sizeof(pldm_fw_update_info_t) * comp_config_count);
	if (!comp_config) {
		LOG_ERR("comp_config malloc failed");
		return;
	}

	memcpy(comp_config, PLDMUPDATE_FW_CONFIG_TABLE, sizeof(PLDMUPDATE_FW_CONFIG_TABLE));
}

int load_mctp_support_types(uint8_t *type_len, uint8_t *types)
{
	*type_len = sizeof(MCTP_SUPPORTED_MESSAGES_TYPES);

	memcpy(types, MCTP_SUPPORTED_MESSAGES_TYPES, sizeof(MCTP_SUPPORTED_MESSAGES_TYPES));

	return MCTP_SUCCESS;
}
