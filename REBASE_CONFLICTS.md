# Rebase `npcm5-main-3.7-lts` onto `upstream/main` – conflict resolutions

Upstream: `facebook/OpenBIC` `ad02eee9` (160 new commits). Branch carried 94 commits.
Six commits conflicted; each is listed below with the resolution.

## 1. `22bb5288` common: service: kcs: add npcm kcs support
**File:** `common/service/host/kcs.c` (`kcs_read_task`, PLDM bridge path)

- Upstream renamed the bridge response buffer to `bridge_kcs_buff` and frees it with `SAFE_FREE(bridge_kcs_buff)`.
- The commit still freed `kcs_buff` and opened an `#if MAX_IPMB_ID` block right after.
- **Resolution:** kept upstream `SAFE_FREE(bridge_kcs_buff);` and the commit's `#if MAX_IPMB_ID` (closing the `if (!pal_is_interface_use_ipmb())` branch).

## 2. `9890402a` smc-mn: enable pldm sensors
**Files:** `common/service/sensor/sensor.c`, `common/service/sensor/sensor.h`

- Upstream added sensor drivers `tps25990`, `raa229140a`, `mp29526` (enum `0x51`–`0x53`); the commit added `npcm4xx_adc` as `0x51`.
- `sensor.c` also contained nested/stray conflict markers committed by an earlier branch commit.
- **Resolution:**
  - Kept all upstream entries in `sensor_type_name[]`, the init declarations and `sensor_drive_tbl[]`, and appended `npcm4xx_adc` last in each (order must match the enum).
  - `sensor_dev_npcm4xx_adc = 0x54` (after `mp29526 = 0x53`), so the upstream IDs are unchanged.
  - Removed all stray markers.

## 3. `25b69d2e` meta-nuvoton: smc-mn: add PLDM_OEM_GET/SET_RTC handler function
**File:** `common/service/pldm/pldm_oem.h`

- Upstream added `PLDM_OEM_FORCE_UPDATE_SETTING_CMD (0x06)`, `..._GETTING_CMD (0x07)`, `PLDM_OEM_READ_FLASH_DATA_CMD (0x08)`; the commit added `PLDM_OEM_GET_RTC (0xc)` / `PLDM_OEM_SET_RTC (0xd)`.
- **Resolution:** kept both sets of defines (no value overlap).

## 4. `abbf58f8` Adapt code for Zephyr RTOS compatibility
**Files:** `common/dev/tmp75.c`, `common/service/pldm/pldm_oem.c`

- `tmp75.c` (`get_tmp75_two_byte_limit`): upstream uses a signed integer computation (`((int8_t)d0 << 4 | d1 >> 4) * 1000 / 16`); the commit used float math.
  **Resolution:** kept upstream's integer version (correct for negative limits, no FPU use).
- `pldm_oem.c`: upstream's `pldm_oem_cmd_tbl[]` gained the force-update/read-flash entries; the commit defined `get_rtc`/`set_rtc` and a second table with the RTC entries (stray markers also present).
  **Resolution:** kept the `get_rtc`/`set_rtc` functions and a single `pldm_oem_cmd_tbl[]` containing the upstream entries plus `PLDM_OEM_GET_RTC` and `PLDM_OEM_SET_RTC`.

## 5. `0f0cf2fa` The project has been successfully built with the following fixes
**Files:** `common/service/host/kcs.c`, `common/service/sensor/sensor.c`

- `kcs.c`: commit reused `kcs_buff` for the bridge response; upstream uses a separate `bridge_kcs_buff`.
  **Resolution:** took upstream (`uint8_t *bridge_kcs_buff = malloc(3 + bridge_msg.data_len)`).
- `sensor.c`: upstream's `octeon`, `tps25990`, `raa229140a`, `mp29526` entries in the name table and drive table vs. the commit's removal/blank line.
  **Resolution:** kept all upstream entries, with `npcm4xx_adc` still last.

## 6. `72c86a55` meta-nuvoton: smc-mn: Add OBMF support
**File:** `common/hal/hal_gpio.h`

- Upstream added the `CONFIG_SGPIO_NPCM4XX` block (`sgpio_*` prototypes); the commit added `plat_obmf_gpio_irq_cb()` under `CONFIG_USB_DEVICE_OBMF`.
- **Resolution:** kept both blocks.

## Post-rebase build fixes (commit `30d4b2e9`)
Not conflicts, but needed for the merged tree to build:

- `common/shell/commands/sgpio_shell.h`: upstream's new header used `<shell/shell.h>`; changed to `<zephyr/shell/shell.h>` (Zephyr 3.7+).
- `meta-nuvoton/smc-npcm500/src/platform/plat_def.h`: added `#define DISABLE_TPS25990`; the new `tps25990` entry in `sensor_drive_tbl[]` otherwise referenced `tps25990_init`, which this platform does not compile (link error).

## Verification
- `ninja` in `/home/kwliu/zephyrproject_npcm500/build` succeeds (`NPCM5_flash.bin`).
- QEMU `npcm500-evb` boots the image; console (UART4, 4th `-serial`) shows the banner and a working shell, no faults.

## Alignment with `/home/kwliu/zephyrproject/openbic` (branch `npcm-v2.6`)
Compared every fixed file. After ignoring the Zephyr 2.6 vs 3.7 include style (`<zephyr/...>`) and `CONFIG_*_NPCM4XX` vs `CONFIG_*_NPCM` names, the resolutions match the reference:
- `sensor_dev_npcm4xx_adc = 0x54` after `mp29526 = 0x53`; same table order in `sensor.c`.
- `pldm_oem_cmd_tbl[]` identical (force-update, read-flash, GET/SET_RTC).
- `tmp75.c` integer computation identical.
- `hal_gpio.h` has both the SGPIO and `plat_obmf_gpio_irq_cb` blocks; `DISABLE_TPS25990` matches the NPCM400 platform.
- `cmd_type` enum aligned: removed the unused `VW_POST_COMPLETED = 0x08`, so `VW_GPIO = 0x08`, `FLASH_ACCESS = 0x09` (matches the reference).
