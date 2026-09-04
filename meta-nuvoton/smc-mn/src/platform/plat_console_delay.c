/*
 * Copyright (c) 2025 Nuvoton Technology Corporation.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Console attach window.
 *
 * The firmware is downloaded to M7 RAM over uart3, which is also the console,
 * so a terminal can only be attached some seconds after the transfer finishes.
 * Without this delay the boot banner and every init-time message have already
 * scrolled past by then.
 *
 * Runs at POST_KERNEL priority 0 - after the console and system timer are up,
 * before the application init hooks - so everything the platform prints during
 * boot lands inside the window.
 */

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#define PLAT_CONSOLE_DELAY_SEC 10

static int plat_console_delay(void)
{
	printk("\n[boot] console attach window, %d seconds\n", PLAT_CONSOLE_DELAY_SEC);

	for (int i = PLAT_CONSOLE_DELAY_SEC; i > 0; i--) {
		printk("[boot] %d\n", i);
		k_busy_wait(1000000);
	}

	printk("[boot] continuing\n");

	return 0;
}

SYS_INIT(plat_console_delay, POST_KERNEL, 0);
