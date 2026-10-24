/*
 * Copyright (c) 2025 The OpenBIC Project
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * OBMF GPIO Channel
 *   Producer - Host sends Get/Set GPIO requests to us
 *   Consumer - We send Get/Set GPIO requests to host
 */
#ifdef CONFIG_USB_DEVICE_OBMF

#include "obmf_internal.h"

LOG_MODULE_DECLARE(obmf);

/* =====================================================================
 * GPIO Channel callbacks - indexed by OBMF channel number.
 * Channel 5 = VW GPIO (OBMF_ICP_VW_GPIO_CHANNEL)
 * Channel 6 = SGPIO1 (OBMF_ICP_SGPIO1_CHANNEL)
 * ===================================================================== */

static obmf_gpio_set_cb_t gpio_set_cb[OBMF_MAX_CHANNELS + 1];
static void              *gpio_set_cb_ctx[OBMF_MAX_CHANNELS + 1];
static obmf_gpio_get_cb_t gpio_get_cb[OBMF_MAX_CHANNELS + 1];
static void              *gpio_get_cb_ctx[OBMF_MAX_CHANNELS + 1];

/* Interrupt configuration set by the Consumer, per channel and GPIO index */
static uint8_t gpio_int_cfg[OBMF_MAX_CHANNELS + 1][OBMF_GPIO_MAX_INT_INDEX];

/* Most entries sent in one Interrupt Notify request */
#define OBMF_GPIO_NOTIFY_MAX 64

/*
 * Interrupt Notify entries not delivered yet, per channel and GPIO index.
 * obmf_gpio_report_level() marks an index; gpio_notify_work sends them.
 */
static atomic_t gpio_notify_pending[OBMF_MAX_CHANNELS + 1]
				   [ATOMIC_BITMAP_SIZE(OBMF_GPIO_MAX_INT_INDEX)];

static void gpio_notify_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(gpio_notify_work, gpio_notify_work_handler);

/* Generic per-channel registration */
void obmf_register_gpio_channel_get_cb(uint8_t channel,
				       obmf_gpio_get_cb_t cb, void *ctx)
{
	if (channel > OBMF_MAX_CHANNELS) {
		return;
	}
	gpio_get_cb[channel] = cb;
	gpio_get_cb_ctx[channel] = ctx;
}

void obmf_register_gpio_channel_set_cb(uint8_t channel,
				       obmf_gpio_set_cb_t cb, void *ctx)
{
	if (channel > OBMF_MAX_CHANNELS) {
		return;
	}
	gpio_set_cb[channel] = cb;
	gpio_set_cb_ctx[channel] = ctx;
}

/* Backward-compat: default to channel 5 (VW GPIO) */
void obmf_register_gpio_set_cb(obmf_gpio_set_cb_t cb, void *ctx)
{
	obmf_register_gpio_channel_set_cb(OBMF_ICP_VW_GPIO_CHANNEL, cb, ctx);
}

void obmf_register_gpio_get_cb(obmf_gpio_get_cb_t cb, void *ctx)
{
	obmf_register_gpio_channel_get_cb(OBMF_ICP_VW_GPIO_CHANNEL, cb, ctx);
}

/*
 * Check every entry of a Get/Set request against the channel's GPIO
 * Configuration Array: the index must be one the channel exposes, and Set
 * Values may only drive an output.  Nothing is applied unless all pass.
 */
static uint8_t gpio_check_entries(uint8_t channel, uint8_t command,
				  const obmf_gpio_entry_t *entries,
				  uint16_t count)
{
	const obmf_gpio_config_data_t *cfg = obmf_gpio_channel_config(channel);
	uint16_t n;

	if (!cfg) {
		return OBMF_ICP_SUCCESS;
	}
	n = MIN(cfg->gpio_count, OBMF_GPIO_MAX_ENTRIES);

	for (uint16_t i = 0; i < count; i++) {
		uint16_t index = OBMF_GPIO_ENTRY_GET_INDEX(&entries[i]);
		const obmf_gpio_config_entry_t *e = NULL;

		for (uint16_t j = 0; j < n; j++) {
			if ((cfg->entries[j].gpio_index & 0x0FFF) == index) {
				e = &cfg->entries[j];
				break;
			}
		}
		if (!e) {
			return OBMF_GPIO_STATUS_INDEX_NOT_SUPPORTED;
		}
		if (command == OBMF_GPIO_CMD_SET_VALUES &&
		    e->gpio_direction == OBMF_GPIO_DIR_INPUT) {
			return OBMF_GPIO_STATUS_INVALID_OPERATION;
		}
	}

	return OBMF_ICP_SUCCESS;
}

/*
 * Get / Set Interrupt Config. A Set request is validated as a whole before
 * any entry is applied, so a bad entry leaves the configuration untouched.
 */
static uint8_t gpio_handle_int_config(uint8_t channel, uint8_t command,
				      const obmf_gpio_entry_t *entries,
				      uint16_t count,
				      obmf_gpio_entry_t *rsp_entries)
{
	for (uint16_t i = 0; i < count; i++) {
		uint16_t index = OBMF_GPIO_ENTRY_GET_INDEX(&entries[i]);
		uint8_t cfg = OBMF_GPIO_ENTRY_GET_DATA(&entries[i]);

		if (index >= OBMF_GPIO_MAX_INT_INDEX) {
			return OBMF_GPIO_STATUS_INT_NOT_SUPPORTED;
		}
		if (command == OBMF_GPIO_CMD_SET_INT_CONFIG &&
		    cfg > OBMF_GPIO_INT_BOTH_EDGE) {
			return OBMF_ICP_ERR_CMD_NOT_SUPPORTED;
		}
	}

	for (uint16_t i = 0; i < count; i++) {
		uint16_t index = OBMF_GPIO_ENTRY_GET_INDEX(&entries[i]);

		if (command == OBMF_GPIO_CMD_SET_INT_CONFIG) {
			gpio_int_cfg[channel][index] =
				OBMF_GPIO_ENTRY_GET_DATA(&entries[i]);
		} else {
			OBMF_GPIO_ENTRY_SET(&rsp_entries[i], index,
					    gpio_int_cfg[channel][index]);
		}
	}

	return OBMF_ICP_SUCCESS;
}

void handle_gpio_request(obmf_icp_header_t *req_hdr,
			 uint8_t *payload, uint32_t payload_len,
			 uint8_t *rsp_buf, uint32_t *rsp_len)
{
	uint8_t channel = OBMF_ICP_GET_CHANNEL(req_hdr);

	obmf_gpio_get_cb_t get_cb =
		(channel <= OBMF_MAX_CHANNELS) ? gpio_get_cb[channel] : NULL;
	obmf_gpio_set_cb_t set_cb =
		(channel <= OBMF_MAX_CHANNELS) ? gpio_set_cb[channel] : NULL;
	void *get_ctx =
		(channel <= OBMF_MAX_CHANNELS) ? gpio_get_cb_ctx[channel] : NULL;
	void *set_ctx =
		(channel <= OBMF_MAX_CHANNELS) ? gpio_set_cb_ctx[channel] : NULL;

	if (payload_len < OBMF_GPIO_REQ_HDR_SIZE ||
	    (payload_len - OBMF_GPIO_REQ_HDR_SIZE) % sizeof(obmf_gpio_entry_t)) {
		LOG_ERR("GPIO ch%d malformed request (%d bytes)",
			channel, payload_len);
		obmf_build_err_response(req_hdr, OBMF_ICP_STATUS_INVALID_CMD,
					rsp_buf, rsp_len, false);
		return;
	}

	obmf_gpio_request_t *req = (obmf_gpio_request_t *)payload;
	uint8_t command = req->command;
	obmf_gpio_entry_t *entries =
		(obmf_gpio_entry_t *)(payload + OBMF_GPIO_REQ_HDR_SIZE);
	uint32_t entries_bytes = payload_len - OBMF_GPIO_REQ_HDR_SIZE;
	uint16_t num_entries = entries_bytes / sizeof(obmf_gpio_entry_t);

	/* Get responses echo every entry; they must fit the response buffer */
	if ((command == OBMF_GPIO_CMD_GET_VALUES ||
	     command == OBMF_GPIO_CMD_GET_INT_CONFIG) &&
	    OBMF_HEADER_SIZE + OBMF_GPIO_RSP_HDR_SIZE + entries_bytes >
	    OBMF_RSP_BUF_SIZE) {
		LOG_ERR("GPIO ch%d: %u entries do not fit a response",
			channel, num_entries);
		obmf_build_err_response(req_hdr,
					OBMF_ICP_STATUS_SIZE_NOT_SUPPORTED,
					rsp_buf, rsp_len, false);
		return;
	}

	/* Build response common header */
	obmf_icp_header_t *rsp_hdr = (obmf_icp_header_t *)rsp_buf;
	OBMF_ICP_SET_CHANNEL(rsp_hdr, channel);

	if (command <= OBMF_GPIO_CMD_SET_INT_CONFIG) {
		uint8_t status = gpio_check_entries(channel, command, entries,
						    num_entries);

		if (status != OBMF_ICP_SUCCESS) {
			obmf_gpio_response_t *rsp_e =
				(obmf_gpio_response_t *)(rsp_buf +
							 OBMF_HEADER_SIZE);

			LOG_WRN("GPIO ch%d command %d rejected: 0x%02x",
				channel, command, status);
			OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
				OBMF_ICP_MSG_TYPE_RESPONSE, status);
			rsp_e->command = command;
			OBMF_ICP_SET_SIZE(rsp_hdr, OBMF_GPIO_RSP_HDR_SIZE);
			*rsp_len = OBMF_HEADER_SIZE + OBMF_GPIO_RSP_HDR_SIZE;
			return;
		}
	}

	switch (command) {
	case OBMF_GPIO_CMD_GET_VALUES: {
		if (!get_cb) {
			OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
				OBMF_ICP_MSG_TYPE_RESPONSE,
				OBMF_ICP_ERR_CMD_NOT_SUPPORTED);
			obmf_gpio_response_t *rsp =
				(obmf_gpio_response_t *)(rsp_buf +
							 OBMF_HEADER_SIZE);
			rsp->command = command;
			OBMF_ICP_SET_SIZE(rsp_hdr, OBMF_GPIO_RSP_HDR_SIZE);
			*rsp_len = OBMF_HEADER_SIZE + OBMF_GPIO_RSP_HDR_SIZE;
			return;
		}

		OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
			OBMF_ICP_MSG_TYPE_RESPONSE, OBMF_ICP_SUCCESS);

		obmf_gpio_response_t *rsp =
			(obmf_gpio_response_t *)(rsp_buf + OBMF_HEADER_SIZE);
		rsp->command = command;

		obmf_gpio_entry_t *rsp_entries =
			(obmf_gpio_entry_t *)(rsp_buf + OBMF_HEADER_SIZE +
					      OBMF_GPIO_RSP_HDR_SIZE);

		for (uint16_t i = 0; i < num_entries; i++) {
			uint16_t index = OBMF_GPIO_ENTRY_GET_INDEX(&entries[i]);
			uint8_t val = get_cb(index, get_ctx);
			OBMF_GPIO_ENTRY_SET(&rsp_entries[i], index, val);
		}

		uint32_t rsp_payload_size = OBMF_GPIO_RSP_HDR_SIZE +
					    num_entries * sizeof(obmf_gpio_entry_t);
		OBMF_ICP_SET_SIZE(rsp_hdr, rsp_payload_size);
		*rsp_len = OBMF_HEADER_SIZE + rsp_payload_size;
		break;
	}
	case OBMF_GPIO_CMD_SET_VALUES: {
		uint8_t status = OBMF_ICP_SUCCESS;

		if (!set_cb) {
			OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
				OBMF_ICP_MSG_TYPE_RESPONSE,
				OBMF_ICP_ERR_CMD_NOT_SUPPORTED);
			obmf_gpio_response_t *rsp =
				(obmf_gpio_response_t *)(rsp_buf +
							 OBMF_HEADER_SIZE);
			rsp->command = command;
			OBMF_ICP_SET_SIZE(rsp_hdr, OBMF_GPIO_RSP_HDR_SIZE);
			*rsp_len = OBMF_HEADER_SIZE + OBMF_GPIO_RSP_HDR_SIZE;
			return;
		}

		/* Apply nothing unless every entry carries a valid level */
		for (uint16_t i = 0; i < num_entries; i++) {
			if (OBMF_GPIO_ENTRY_GET_DATA(&entries[i]) >
			    OBMF_GPIO_VALUE_HIGH) {
				status = OBMF_ICP_ERR_CMD_NOT_SUPPORTED;
				break;
			}
		}

		if (status == OBMF_ICP_SUCCESS) {
			for (uint16_t i = 0; i < num_entries; i++) {
				set_cb(OBMF_GPIO_ENTRY_GET_INDEX(&entries[i]),
				       OBMF_GPIO_ENTRY_GET_DATA(&entries[i]),
				       set_ctx);
			}
		}

		OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
			OBMF_ICP_MSG_TYPE_RESPONSE, status);

		obmf_gpio_response_t *rsp =
			(obmf_gpio_response_t *)(rsp_buf + OBMF_HEADER_SIZE);
		rsp->command = command;
		OBMF_ICP_SET_SIZE(rsp_hdr, OBMF_GPIO_RSP_HDR_SIZE);
		*rsp_len = OBMF_HEADER_SIZE + OBMF_GPIO_RSP_HDR_SIZE;
		break;
	}
	case OBMF_GPIO_CMD_GET_INT_CONFIG:
	case OBMF_GPIO_CMD_SET_INT_CONFIG: {
		obmf_gpio_response_t *rsp =
			(obmf_gpio_response_t *)(rsp_buf + OBMF_HEADER_SIZE);
		obmf_gpio_entry_t *rsp_entries =
			(obmf_gpio_entry_t *)(rsp_buf + OBMF_HEADER_SIZE +
					      OBMF_GPIO_RSP_HDR_SIZE);
		uint8_t status = gpio_handle_int_config(channel, command,
							entries, num_entries,
							rsp_entries);
		uint32_t rsp_payload_size = OBMF_GPIO_RSP_HDR_SIZE;

		/* Only a successful Get carries the entry array back */
		if (status == OBMF_ICP_SUCCESS &&
		    command == OBMF_GPIO_CMD_GET_INT_CONFIG) {
			rsp_payload_size += num_entries *
					    sizeof(obmf_gpio_entry_t);
		}

		OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
			OBMF_ICP_MSG_TYPE_RESPONSE, status);
		rsp->command = command;
		OBMF_ICP_SET_SIZE(rsp_hdr, rsp_payload_size);
		*rsp_len = OBMF_HEADER_SIZE + rsp_payload_size;
		break;
	}
	case OBMF_GPIO_CMD_INT_NOTIFY:
	case OBMF_GPIO_CMD_INT_NOTIFY_DGRAM:
		/* Interrupt notifications are sent by the Producer, not to it */
		LOG_DBG("GPIO ch%d command %d from host (unexpected)",
			channel, command);
		OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
			OBMF_ICP_MSG_TYPE_RESPONSE,
			OBMF_ICP_ERR_CMD_NOT_SUPPORTED);
		obmf_gpio_response_t *rsp_n =
			(obmf_gpio_response_t *)(rsp_buf + OBMF_HEADER_SIZE);
		rsp_n->command = command;
		OBMF_ICP_SET_SIZE(rsp_hdr, OBMF_GPIO_RSP_HDR_SIZE);
		*rsp_len = OBMF_HEADER_SIZE + OBMF_GPIO_RSP_HDR_SIZE;
		break;
	default:
		LOG_ERR("GPIO ch%d unsupported command: %d", channel, command);
		OBMF_ICP_SET_RQRESP_STATUS(rsp_hdr,
			OBMF_ICP_MSG_TYPE_RESPONSE,
			OBMF_ICP_ERR_CMD_NOT_SUPPORTED);
		obmf_gpio_response_t *rsp_d =
			(obmf_gpio_response_t *)(rsp_buf + OBMF_HEADER_SIZE);
		rsp_d->command = command;
		OBMF_ICP_SET_SIZE(rsp_hdr, OBMF_GPIO_RSP_HDR_SIZE);
		*rsp_len = OBMF_HEADER_SIZE + OBMF_GPIO_RSP_HDR_SIZE;
		break;
	}
}

int obmf_gpio_notify(const uint16_t *indices, const uint8_t *values,
		     uint16_t count, uint8_t channel)
{
	uint32_t total_len = OBMF_HEADER_SIZE + OBMF_GPIO_REQ_HDR_SIZE +
			     count * sizeof(obmf_gpio_entry_t);
	uint8_t *tx_buf = (uint8_t *)malloc(total_len);

	if (!tx_buf) {
		LOG_ERR("Failed to allocate GPIO notify buffer (%d bytes)",
			total_len);
		return -1;
	}
	memset(tx_buf, 0, total_len);

	/* Fill GPIO request header */
	obmf_gpio_request_t *req =
		(obmf_gpio_request_t *)(tx_buf + OBMF_HEADER_SIZE);
	req->command = OBMF_GPIO_CMD_INT_NOTIFY;

	/* Fill GPIO entries */
	obmf_gpio_entry_t *entries =
		(obmf_gpio_entry_t *)(tx_buf + OBMF_HEADER_SIZE +
				      OBMF_GPIO_REQ_HDR_SIZE);
	for (uint16_t i = 0; i < count; i++) {
		OBMF_GPIO_ENTRY_SET(&entries[i], indices[i], values[i]);
	}

	int rc;
	int retries = OBMF_REQUEST_MAX_RETRY;

	do {
		rc = obmf_send_request(channel, tx_buf, total_len);
		if (rc == -EBUSY) {
			k_msleep(OBMF_REQUEST_RETRY_DELAY_MS);
		}
	} while (rc == -EBUSY && --retries > 0);

	if (rc != 0 && retries == 0) {
		LOG_ERR("GPIO ch:%d write request failed after retries: %d", channel, rc);
	} else if (rc != 0 && rc != -ENETDOWN) {
		LOG_ERR("GPIO ch:%d write request failed: %d", channel, rc);
	}

	free(tx_buf);
	return rc;
}

int obmf_gpio_report_level(uint8_t channel, uint16_t index, bool high)
{
	bool notify;

	if (channel > OBMF_MAX_CHANNELS || index >= OBMF_GPIO_MAX_INT_INDEX) {
		return -EINVAL;
	}

	switch (gpio_int_cfg[channel][index]) {
	case OBMF_GPIO_INT_LEVEL_HIGH:
	case OBMF_GPIO_INT_RISING_EDGE:
		notify = high;
		break;
	case OBMF_GPIO_INT_LEVEL_LOW:
	case OBMF_GPIO_INT_FALLING_EDGE:
		notify = !high;
		break;
	case OBMF_GPIO_INT_BOTH_EDGE:
		notify = true;
		break;
	default:
		notify = false;
		break;
	}

	if (!notify) {
		return 0;
	}
	if (!obmf_channel_is_enabled(channel)) {
		return -ENETDOWN;
	}

	/* Delivered by gpio_notify_work, which retries while the channel is busy */
	atomic_set_bit(gpio_notify_pending[channel], index);
	obmf_channel_specific_status_set(channel, OBMF_GPIO_STS_INTERRUPT_PENDING,
					 true);
	k_work_reschedule(&gpio_notify_work, K_NO_WAIT);
	return 0;
}

/* Send one Interrupt Notify with @count entries, without waiting or retrying */
static int gpio_send_notify(uint8_t channel, const uint16_t *indices,
			    uint16_t count)
{
	uint8_t tx_buf[OBMF_HEADER_SIZE + OBMF_GPIO_REQ_HDR_SIZE +
		       OBMF_GPIO_NOTIFY_MAX * sizeof(obmf_gpio_entry_t)];
	obmf_gpio_request_t *req =
		(obmf_gpio_request_t *)(tx_buf + OBMF_HEADER_SIZE);
	obmf_gpio_entry_t *entries =
		(obmf_gpio_entry_t *)(tx_buf + OBMF_HEADER_SIZE +
				      OBMF_GPIO_REQ_HDR_SIZE);

	memset(tx_buf, 0, sizeof(tx_buf));
	req->command = OBMF_GPIO_CMD_INT_NOTIFY;
	for (uint16_t i = 0; i < count; i++) {
		OBMF_GPIO_ENTRY_SET(&entries[i], indices[i], 0);
	}
	return obmf_send_request(channel, tx_buf,
				 OBMF_HEADER_SIZE + OBMF_GPIO_REQ_HDR_SIZE +
				 count * sizeof(obmf_gpio_entry_t));
}

static bool gpio_notify_any_pending(uint8_t channel)
{
	for (size_t w = 0; w < ARRAY_SIZE(gpio_notify_pending[channel]); w++) {
		if (atomic_get(&gpio_notify_pending[channel][w])) {
			return true;
		}
	}
	return false;
}

/*
 * Deliver the pending Interrupt Notify entries of every GPIO channel, as
 * many per request as fit.  Only one request may be outstanding per
 * channel, so a busy channel keeps its entries and is retried shortly, and
 * again as soon as its outstanding request is answered.
 */
static void gpio_notify_work_handler(struct k_work *work)
{
	bool retry = false;

	ARG_UNUSED(work);

	for (uint8_t ch = 1; ch <= OBMF_MAX_CHANNELS; ch++) {
		uint16_t indices[OBMF_GPIO_NOTIFY_MAX];
		uint16_t n = 0;
		int rc;

		for (uint16_t i = 0; i < OBMF_GPIO_MAX_INT_INDEX &&
		     n < OBMF_GPIO_NOTIFY_MAX; i++) {
			if (atomic_test_and_clear_bit(gpio_notify_pending[ch],
						      i)) {
				indices[n++] = i;
			}
		}
		if (!n) {
			continue;
		}

		rc = gpio_send_notify(ch, indices, n);
		if (rc == -ENETDOWN) {
			/* Disabled by the host: nobody listens, drop them */
			memset(gpio_notify_pending[ch], 0,
			       sizeof(gpio_notify_pending[ch]));
		} else if (rc) {
			for (uint16_t i = 0; i < n; i++) {
				atomic_set_bit(gpio_notify_pending[ch],
					       indices[i]);
			}
			retry = true;
			continue;
		}
		if (gpio_notify_any_pending(ch)) {
			retry = true;
		} else {
			obmf_channel_specific_status_set(ch,
				OBMF_GPIO_STS_INTERRUPT_PENDING, false);
		}
	}

	if (retry) {
		k_work_reschedule(&gpio_notify_work,
				  K_MSEC(OBMF_REQUEST_RETRY_DELAY_MS));
	}
}

/* =====================================================================
 * GPIO Channel (Consumer) - We send Get/Set GPIO requests to host
 * ===================================================================== */

static obmf_gpio_rsp_cb_t gpio_rsp_cb;
static void *gpio_rsp_cb_ctx;

void obmf_register_gpio_rsp_cb(obmf_gpio_rsp_cb_t cb, void *ctx)
{
	gpio_rsp_cb = cb;
	gpio_rsp_cb_ctx = ctx;
}

void handle_gpio_response(obmf_icp_header_t *rsp_hdr,
			  uint8_t *payload, uint32_t payload_len)
{
	uint8_t channel = OBMF_ICP_GET_CHANNEL(rsp_hdr);
	uint8_t status = OBMF_ICP_GET_STATUS(rsp_hdr);

	channel_tags[channel].is_outstanding = false;

	/* The channel is free again: send what queued up meanwhile */
	if (gpio_notify_any_pending(channel)) {
		k_work_reschedule(&gpio_notify_work, K_NO_WAIT);
	}

	if (payload_len < OBMF_GPIO_REQ_HDR_SIZE) {
		LOG_ERR("GPIO response too short (%d bytes)", payload_len);
		return;
	}

	obmf_gpio_request_t *rsp = (obmf_gpio_request_t *)payload;
	uint8_t command = rsp->command;

	uint16_t entry_bytes = payload_len - OBMF_GPIO_REQ_HDR_SIZE;
	uint16_t count = entry_bytes / sizeof(obmf_gpio_entry_t);

	uint16_t indices[count];
	uint8_t values[count];
	obmf_gpio_entry_t *entries =
		(obmf_gpio_entry_t *)(payload + OBMF_GPIO_REQ_HDR_SIZE);

	for (uint16_t i = 0; i < count; i++) {
		indices[i] = OBMF_GPIO_ENTRY_GET_INDEX(&entries[i]);
		values[i] = OBMF_GPIO_ENTRY_GET_DATA(&entries[i]);
	}

	if (gpio_rsp_cb) {
		gpio_rsp_cb(command, indices, values, count, gpio_rsp_cb_ctx);
	} else {
		LOG_DBG("GPIO response (cmd=%d, status=0x%02x) dropped - "
			"no callback", command, status);
	}
}

int obmf_gpio_get_values(const uint16_t *indices, uint16_t count, uint8_t channel)
{
	uint32_t total_len = OBMF_HEADER_SIZE + OBMF_GPIO_REQ_HDR_SIZE +
			     count * sizeof(obmf_gpio_entry_t);
	uint8_t *tx_buf = (uint8_t *)malloc(total_len);

	if (!tx_buf) {
		LOG_ERR("Failed to allocate GPIO get_values buffer");
		return -1;
	}
	memset(tx_buf, 0, total_len);

	/* Fill GPIO request header */
	obmf_gpio_request_t *req =
		(obmf_gpio_request_t *)(tx_buf + OBMF_HEADER_SIZE);
	req->command = OBMF_GPIO_CMD_GET_VALUES;

	/* Fill GPIO entries (data field unused for GET) */
	obmf_gpio_entry_t *entries =
		(obmf_gpio_entry_t *)(tx_buf + OBMF_HEADER_SIZE +
				      OBMF_GPIO_REQ_HDR_SIZE);
	for (uint16_t i = 0; i < count; i++) {
		OBMF_GPIO_ENTRY_SET(&entries[i], indices[i], 0);
	}

	int rc;
	int retries = OBMF_REQUEST_MAX_RETRY;

	do {
		rc = obmf_send_request(channel, tx_buf, total_len);
		if (rc == -EBUSY) {
			k_msleep(OBMF_REQUEST_RETRY_DELAY_MS);
		}
	} while (rc == -EBUSY && --retries > 0);

	if (rc != 0 && retries == 0) {
		LOG_ERR("GPIO ch:%d write request failed after retries: %d", channel, rc);
	} else if (rc != 0 && rc != -ENETDOWN) {
		LOG_ERR("GPIO ch:%d write request failed: %d", channel, rc);
	}

	free(tx_buf);
	return rc;
}

int obmf_gpio_set_values(const uint16_t *indices, const uint8_t *values,
			 uint16_t count, uint8_t channel)
{
	uint32_t total_len = OBMF_HEADER_SIZE + OBMF_GPIO_REQ_HDR_SIZE +
			     count * sizeof(obmf_gpio_entry_t);
	uint8_t *tx_buf = (uint8_t *)malloc(total_len);

	if (!tx_buf) {
		LOG_ERR("Failed to allocate GPIO set_values buffer");
		return -1;
	}
	memset(tx_buf, 0, total_len);

	/* Fill GPIO request header */
	obmf_gpio_request_t *req =
		(obmf_gpio_request_t *)(tx_buf + OBMF_HEADER_SIZE);
	req->command = OBMF_GPIO_CMD_SET_VALUES;

	LOG_DBG("gpio_set_values: channel=%d, count=%d", channel, count);

	/* Fill GPIO entries */
	obmf_gpio_entry_t *entries =
		(obmf_gpio_entry_t *)(tx_buf + OBMF_HEADER_SIZE +
				      OBMF_GPIO_REQ_HDR_SIZE);
	for (uint16_t i = 0; i < count; i++) {
		LOG_DBG("gpio_set_values: index=%d, value=%d", indices[i], values[i]);
		OBMF_GPIO_ENTRY_SET(&entries[i], indices[i], values[i]);
	}

	int rc;
	int retries = OBMF_REQUEST_MAX_RETRY;

	do {
		rc = obmf_send_request(channel, tx_buf, total_len);
		if (rc == -EBUSY) {
			k_msleep(OBMF_REQUEST_RETRY_DELAY_MS);
		}
	} while (rc == -EBUSY && --retries > 0);

	if (rc != 0 && retries == 0) {
		LOG_ERR("GPIO ch:%d write request failed after retries: %d", channel, rc);
	} else if (rc != 0 && rc != -ENETDOWN) {
		LOG_ERR("GPIO ch:%d write request failed: %d", channel, rc);
	}

	free(tx_buf);
	return rc;
}

#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>

/*
 * Debug command that reports GPIO input changes exactly as the platform
 * GPIO callbacks do, for testing Interrupt Notify without driving pins:
 *   obmf_gpio report <channel> <first index> <count> <0|1>
 */
static int cmd_gpio_report(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t channel = strtoul(argv[1], NULL, 0);
	uint16_t first = strtoul(argv[2], NULL, 0);
	uint16_t count = strtoul(argv[3], NULL, 0);
	bool high = strtoul(argv[4], NULL, 0) != 0;
	uint16_t done = 0;

	for (uint16_t i = 0; i < count; i++) {
		int rc = obmf_gpio_report_level(channel, first + i, high);

		if (rc) {
			shell_error(sh, "index %u: %d", first + i, rc);
		} else {
			done++;
		}
	}
	shell_print(sh, "reported %u of %u, GPIO_STATUS 0x%02x", done, count,
		    gpio_notify_any_pending(channel) ?
		    OBMF_GPIO_STS_INTERRUPT_PENDING : 0);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(sub_obmf_gpio_cmds,
	SHELL_CMD_ARG(report, NULL, "report <channel> <first> <count> <0|1>",
		      cmd_gpio_report, 5, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(obmf_gpio, &sub_obmf_gpio_cmds,
		   "OBMF GPIO channel test commands", NULL);
#endif /* CONFIG_SHELL */

#endif /* CONFIG_USB_DEVICE_OBMF */
