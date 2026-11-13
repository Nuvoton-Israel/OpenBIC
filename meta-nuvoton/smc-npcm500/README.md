Nuvoton NPCM500 Evaluation Board

================

# Contact

For more product questions, please contact us at:
* bmc_marketing@nuvoton.com

# Table of Contents

- [Getting Started](#getting-started)
  * [Build OpenBIC project](#building-openbic-project)
  * [Flash Programing Tool](#flash-programing-tool)

# Getting Started

The documentation's [Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) to start developing.

## Build OpenBIC project

From the workspace root, use the following commands to build the default NPCM500 evaluation-board firmware.

For the `npcm500-evb` prototype build (default configuration):

```ruby
west -z zephyr build -p always -b npcm500_evb openbic/meta-nuvoton/smc-npcm500
```

For the EVB M7 prototype build:

```ruby
west -z zephyr build -p always -b npcm500_evb openbic/meta-nuvoton/smc-npcm500 -- -DEXTRA_CONF_FILE=boards/npcm500_evb_m7.conf -DDTC_OVERLAY_FILE=boards/npcm500_evb_m7.overlay
```

For the FPGA M7 prototype build:

```ruby
west -z zephyr build -p always -b npcm500_evb openbic/meta-nuvoton/smc-npcm500 -- -DEXTRA_CONF_FILE=boards/npcm500_fpga_m7.conf -DDTC_OVERLAY_FILE=boards/npcm500_fpga_m7.overlay
```

For the SMC2 build (downstream device behind an OBMF bridge, used to pair with
another `npcm500_evb` build to test MCTP/PLDM firmware update over I2C and
I3C):

```ruby
west build -p always -b npcm500_evb openbic/meta-nuvoton/smc-npcm500 -- -DEXTRA_CONF_FILE=boards/npcm500_evb_smc2.conf -DDTC_OVERLAY_FILE=boards/npcm500_evb_smc2.overlay
```

The generated firmware image is placed under the Zephyr build output directory and can be flashed with the standard `west flash` flow.

## Flash Programing Tool

NPCM500 support J-LINK falsh programming.

Please copy [NUVOTON](https://github.com/Nuvoton-Israel/zephyr/tree/openbic-v2.6/boards/arm/npcm400f_evb/NUVOTON) folder to the following path based on your operating system.

OS	| Location |
:-------------|:--------|
Windows	| C:\Users\<USER>\AppData\Roaming\SEGGER\JLinkDevices\ |
Linux	| $HOME/.config/SEGGER/JLinkDevices/
macOS	| $HOME/Library/Application Support/SEGGER/JLinkDevices/|

Flash image to your board
```ruby
cp build/zephyr/SMCNPCM_signed.bin build/zephyr/zephyr_signed.bin
west flash
```

