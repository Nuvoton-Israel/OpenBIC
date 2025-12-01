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
//#include "fru.h"
#include "hal_i2c.h"
//#include "hal_i3c.h"
#include "hal_wdt.h"
//#include "ipmi.h"

#ifdef CONFIG_IPMI_KCS_ASPEED
#include "kcs.h"
#endif

//#include "sensor.h"
#include "timer.h"
//#include "usb.h"
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>

__weak void pal_pre_init()
{
	return;
}

__weak void pal_post_init()
{
	return;
}

__weak void pal_device_init()
{
	return;
}

__weak void pal_set_sys_status()
{
	return;
}

// int main(void)
// {
// 	printf("Hello, welcome to OpenBIC REBASE#1\n");

// 	wdt_init();
// 	util_init_timer();

// 	pal_pre_init();

// 	pal_device_init();
// 	pal_set_sys_status();
// 	pal_post_init();
// }
