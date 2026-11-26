# Nuvoton NPCM500 Evaluation Board

This repository provides support for the Nuvoton NPCM500 Evaluation Board (EVB) within the OpenBIC framework.

## Table of Contents
- [Getting Started](#getting-started)
  - [Prerequisites](#prerequisites)
  - [Building the Project](#building-the-project)
  - [Flash Programming](#flash-programming)
    - [Method 1: J-Link](#j-link)
    - [Method 2: NpcmFwProg](#npcmfwprog)
- [Features & Verification](#features--verification)
  - [OBMF](#obmf)
  - [OBMF Channel Mapping](#obmf-channel-mapping)
- [Contact Information](#contact-information)

---

## Getting Started

### Prerequisites
Refer to the [Zephyr Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) to set up your development environment.

### Power Supply Configuration
The NPCM500 EVB provides **DC IN 5V Power** power supply option, power must be supplied by plugging a Type B USB cable.

### Debug Console (UART)
To view the debug log, connect a UART-to-USB adapter to the UART pins on the board. By default, CR_UART3 (Caliptra MCU), CR_UART4 (M7).

### Building the Project
Run the following command to build the OpenBIC firmware for NPCM500 (silicon M7 bring-up configuration, `boards/npcm500_evb.conf` is merged in automatically):
```bash
west -z zephyr_nuvoton build -p always -d build/npcm500-smc1 -b npcm500_evb \
  openbic/meta-nuvoton/smc-npcm500
```

This is the OBMF bridge (SMC1) image: OBMF and MCTP over USB to the BMC.

To build the downstream device (SMC2) image instead, which has no OBMF and is
an MCTP endpoint over SMBus (I2C target 0x20 on I2C_BUS1) and over I3C (target
on the I3C5 pins) towards SMC1:
```bash
west -z zephyr_nuvoton build -p always -d build/npcm500-smc2 -b npcm500_evb \
  openbic/meta-nuvoton/smc-npcm500 -- \
  -DEXTRA_CONF_FILE=boards/npcm500_evb_smc2.conf \
  -DDTC_OVERLAY_FILE=boards/npcm500_evb_smc2.overlay
```
The SMC2 image reports MCTP UUID node 2 so mctpd does not merge it with SMC1.

### Flash Programming

#### J-Link
The NPCM500 supports J-Link flash programming.

1. With a J-Link V11 or later probe, copy the SEGGER flash loader NPCM500_MCP.FLM and NPCM500_MCP.xml ([LINK1][def1]) to %AppData%\SEGGER\JLinkDevices\NPCM500_MCP, and select device NPCM500_MCP.

2. With an earlier J-Link (no RISC-V attach), copy the SEGGER flash loader NPCM500_MCP.FLM, NPCM500_MCP.xml ([LINK1][def1]), and the Python script mcp_jlink.py ([LINK2][def2]), then place the flash image as shown:
    ```bash
    ./
    ├── NPCM5_flash.bin
    ├── jlink
    │   ├── NPCM500_MCP.FLM
    │   └── NPCM500_MCP.xml
    └── mcp_jlink.py
    ```

    Run the Python script:
    ```bash
    python mcp_jlink.py --speed 4000 --jlink-lib "C:\Program Files\SEGGER\JLink_V990\JLink_x64.dll" --reset write NPCM5_flash.bin 0x0

    // --jlink-lib: link to the JJLink_x64.dll installed
    ```

3. west flash on npcm500_evb now writes the packed <KERNEL_BIN_NAME>_flash.bin into the MCP SPI flash, with OpenOCD as the default or a J-Link (--tool jlink).
   ```bash
   west flash
   or
   west flash --tool jlink
   ```

[def1]: https://github.com/Nuvoton-Israel/zephyr/tree/npcm-v3.7/boards/nuvoton/npcm500_evb/support/jlink
[def2]: https://github.com/nuvoton-Israel/zephyr/tree/npcm-v3.7/boards/nuvoton/npcm500_evb/support

#### NpcmFwProg
`NpcmFwProg` is a tool to program firmware over a TTY serial connection. Refer to the [npcmFwProg repository](https://github.com/Nuvoton-Israel/npcmFwProg) for details.
   ```bash
    NpcmFwProg:
    Support NPCM400F/NPCM500 flash programming
      -m, --platform    [npcm400/npcm500]       select platform (default: npcm400)
      -c, --comport     [#]                     host uart comport number
      -w, --prog        [mcp/shd/pvt/backup]    program flash data (must assign --in)
      -r, --read        [mcp/shd/pvt/backup]    read flash data
      -e, --erase       [mcp/shd/pvt/backup]    erase flash data
      -i, --in          [file-name]             only available with --prog option, write file data to flash
      -o, --out         [file-name]             only available with --read option, read flash data to file
      -a, --addr        [hex-value]             prog/read/erase address (prog or erase must align 4K size)
      -l, --len         [hex-value]             prog/read/erase length  (prog or erase must align 4K size)
      -n, --no-verify                           no need verify flash program data
      -d, --debug                               show uart tx/rx data
      -D, --direct-boot                         upload firmware to SOC MAIN RAM and execute (NPCM500 only)
      -b, --reboot                              reboot system

    NPCM500 flash types: mcp, shd, pvt
      [mcp]              = NPCM500 FIU2 internal flash (use for NPCM500 firmware)
      [shd/pvt]          = NPCM500 FIU0 external flash (use for bios or private data)

    Use Case Examples (NPCM500):
      NpcmFwProg -m npcm500 -c 9 -w shd -i firmware.bin
      NpcmFwProg -m npcm500 -c 9 -w mcp -i firmware.bin -b
      NpcmFwProg -m npcm500 -c 9 -r shd -a 0x0 -l 0x1000 -o dump.bin
      NpcmFwProg -m npcm500 -c 9 -e shd -a 0x0 -l 0x1000
      NpcmFwProg -m npcm500 -c 9 -D -i m7_firmware.bin
      NpcmFwProg -m npcm500 -c 9 -D -i m7_firmware.bin -n
   ```
> **Note**: Execute the command `flash erase mcp_flash@0 0x10000 0x10000` in the SMC console before using the `npcmFwProg` tool to update the SMC firmware.

---

## Features & Verification

### OBMF
For OBMF setup and verification steps, refer to the [OpenBMC NPCM845 EVB OBMF README](https://github.com/Nuvoton-Israel/openbmc/blob/npcm-master/meta-nuvoton-obmc/meta-evb-npcm845/README-OBMF.md).

### OBMF Channel Mapping
The table below lists every OBMF-ICP channel this firmware exposes and the NPCM500 hardware behind it. Channel numbers are defined in [`meta-nuvoton/common/service/obmf/obmf.h`](../common/service/obmf/obmf.h); the channel table and bus bindings are defined in [`src/platform/plat_obmf.c`](src/platform/plat_obmf.c) and [`boards/npcm500_evb.overlay`](boards/npcm500_evb.overlay).

**Direction:** *BMC → SMC* means the BMC sends requests and the SMC executes them on local hardware. *SMC → BMC* means the SMC sends requests to the BMC.

| Ch | Type | Macro | NPCM500 hardware | Direction | Notes |
| --- | --- | --- | --- | --- | --- |
| 0 | Config | `OBMF_ICP_CONTROL_CHANNEL` | - | - | Channel discovery and configuration |
| 1 | MMIO | `OBMF_ICP_MMIO_CHANNEL` | SMC local register state | Both | Also carries a POST code region |
| 2 | Serial | `OBMF_ICP_SERIAL_CHANNEL_0` | `uart2` (CR_UART2), bridged by `plat_uart_bridge.c` via the `openbic,obmf-serial-0` chosen node | Both | |
| 3 | IPMI | `OBMF_ICP_IPMI_CHANNEL_NUM` | Host KCS (`KCS1`) | SMC → BMC | Host IPMI requests received on KCS are forwarded to the BMC |
| 4 | Memory Device | `OBMF_ICP_MEM_DEV_CHANNEL` | Storage device exposed by the BMC (eSPI flash access path, EDAF) | SMC → BMC | Byte-addressable read/write/erase; 0x4000000 address range, LRU page cache |
| 5 | GPIO | `OBMF_ICP_SMC_GPIO_CHANNEL` | SMC GPIOs | Both | Every GPIO enabled (`is_init`) in `plat_gpio.c`, indexed in table order |
| 6 | GPIO | `OBMF_ICP_SGPIO0_CHANNEL` | SGPIO group 0 | Both | Requires `CONFIG_SGPIO_NPCM4XX` |
| 7 | GPIO | `OBMF_ICP_SGPIO1_CHANNEL` | SGPIO group 1 | Both | Requires `CONFIG_SGPIO_NPCM4XX` |
| 8 | GPIO | `OBMF_ICP_VW_GPIO_CHANNEL` | eSPI Virtual Wire GPIOs | Both | `plat_vw_gpio.c` |
| 9 | I/O | `OBMF_ICP_IO_CHANNEL` | I/O ports 0x80-0x83 | BMC → SMC | POST code capture |
| 10 | I2C Controller | `OBMF_ICP_I2C_CONTROLLER_CHANNEL_0` | `I2C_BUS1` (`i2c1a`) | BMC → SMC | |
| 11 | I2C Controller | `OBMF_ICP_I2C_CONTROLLER_CHANNEL_1` | `I2C_BUS2` (`i2c2a`) | BMC → SMC | |
| 12 | I2C Controller | `OBMF_ICP_I2C_CONTROLLER_CHANNEL_2` | `I2C_BUS3` (`i2c3a`) | BMC → SMC | |
| 13 | I2C Controller | `OBMF_ICP_I2C_CONTROLLER_CHANNEL_3` | `I2C_BUS5` (`i2c5a`) | BMC → SMC | |
| 14 | I2C Target | `OBMF_ICP_I2C_TARGET_CHANNEL_0` | `I2C_BUS1` (`i2c1a`), target address 0x24 (8-bit) | SMC → BMC | Writes from external controllers are passed through to the BMC |
| 15 | I2C Target | `OBMF_ICP_I2C_TARGET_CHANNEL_1` | `I2C_BUS2` (`i2c2a`), target address 0x28 (8-bit) | SMC → BMC | Same as channel 14 |
| 16 | Serial | `OBMF_ICP_SERIAL_CHANNEL_1` | `uart1` (CR_UART1), bridged via the `openbic,obmf-serial-1` chosen node | Both | |
| 17 | SPI Controller | `OBMF_ICP_SPI_CHANNEL` | SPI flash on FIU0 CS1 (`spi_fiu0_cs1`) | BMC → SMC | JEDEC ID, read, status, page program, 4K/32K/64K erase |
| 18 | I3C Controller | `OBMF_ICP_I3C_CONTROLLER_CHANNEL` | `i3c5` (I3C_BUS5, controller-to-hub) | BMC → SMC | |

#### Defining OBMF channels
Each exposed channel is one entry in `plat_obmf_channels[]` in [`src/platform/plat_obmf.c`](src/platform/plat_obmf.c). The OBMF core builds the discovery structure from this table, so no core code needs to change:

```c
static const struct obmf_plat_channel plat_obmf_channels[] = {
	OBMF_CHANNEL_SERIAL(OBMF_ICP_SERIAL_CHANNEL_0, "Serial", 115200),
	OBMF_CHANNEL_I2C(OBMF_ICP_I2C_CONTROLLER_CHANNEL_0, "I2C0", I2C_BUS1, 100000),
	OBMF_CHANNEL_I3C(OBMF_ICP_I3C_CONTROLLER_CHANNEL, "I3C0", I3C_BUS5_CONTROLLER_TO_OBMF),
	/* ... */
};
```

- To add a channel, add an `OBMF_CHANNEL_*()` entry. The helper macros are in [`obmf.h`](../common/service/obmf/obmf.h).
- To bind a controller channel to a different bus, change the `bus` argument.
- To hide a channel, remove its entry. The BMC then sees offset 0 for that channel and gets `UNKNOWN_CHANNEL` for any request to it.

> **Note:** The SMC's own firmware flash is not exposed through OBMF. It is updated through PLDM firmware update over MCTP.

---

## Contact Information
For product questions or support, please contact:
* **Email**: bmc_marketing@nuvoton.com

