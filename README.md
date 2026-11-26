<img src="./docs/images/OpenBIC.svg" align="center" height="100%" width="100%" >

# OpenBIC for Nuvoton NPCM400 and NPCM500

OpenBIC is an open software framework for building complete BridgeIC firmware images.

This repository brings OpenBIC to Nuvoton NPCM400 and NPCM500 SMCs. These devices can be used as BMC-facing BridgeICs, local monitor/controller MCUs, or downstream MCTP endpoints, so platform teams can start from working, open-source SMC firmware instead of writing it from scratch.

> **Note:** This repository is Nuvoton's fork of the upstream [meta/OpenBIC](https://github.com/meta/OpenBIC). It tracks upstream and adds Nuvoton NPCM400 and NPCM500 support under `meta-nuvoton/`. For general OpenBIC usage and other platforms, refer to the upstream repository and its [documentation](https://meta.github.io/OpenBIC/).

## Table of Contents

- [At a Glance](#at-a-glance)
- [Firmware Variants](#firmware-variants)
- [Repository Layout](#repository-layout)
- [Quick Start](#quick-start)
- [Documentation](#documentation)
- [Contact](#contact)
- [License](#license)

---

## At a Glance

| Item | Details |
| --- | --- |
| **Supported SoCs** | Nuvoton NPCM400 and NPCM500 |
| **Reference boards** | NPCM400 EVB (`npcm400_evb`) and NPCM500 EVB (`npcm500_evb`) |
| **RTOS** | Zephyr, through the CMSIS RTOS API wrapper, so features stay RTOS-agnostic |
| **Zephyr tree** | [Nuvoton-Israel/zephyr](https://github.com/Nuvoton-Israel/zephyr/tree/npcm-v3.7), pinned by `west.yml` and fetched as `zephyr_nuvoton` |
| **Firmware variants** | Standard OpenBIC SMC firmware and OBMF firmware |

---

## Firmware Variants

Nuvoton provides two firmware roles for both NPCM400 and NPCM500:

| Variant | Role and behavior | Use it when |
| --- | --- | --- |
| **Standard OpenBIC SMC firmware** | The SMC runs the management stack itself and talks to the BMC over MCTP (USB, I3C target, I3C controller, or SMBus). It serves PLDM for sensors, FRU, OEM commands, and firmware update, as well as IPMI. | You want the SMC to own sensor monitoring and management logic, and the BMC to consume it through standard PLDM/IPMI. |
| **OBMF firmware** | The SMC acts as an OBMF-ICP device that exposes its local interfaces to the BMC as channels, including GPIO/SGPIO, I2C controller and target, I3C controller, serial/UART, SPI, MMIO, I/O, and IPMI. PLDM firmware update over MCTP is retained for SMC updates. | You want the BMC to drive the SMC's hardware interfaces directly while keeping the SMC firmware thin. |

The following is a simplified example of a BMC-to-SMC deployment. Actual links can vary widely:

```text
BMC -- USB --> SMC1 (OBMF bridge) -- I2C / I3C / serial / eSPI / other --> SMC2 and/or downstream devices
```

The BMC-to-SMC1 link is commonly USB. The SMC1-to-SMC2 or downstream-device link depends on the platform and may carry MCTP over I2C/I3C or native I2C/I3C traffic. It may also use serial, eSPI, or another supported interface. OBMF applies to the SMC1-facing topology; downstream packet and transport formats are independent of OBMF.

An NPCM400 or NPCM500 SMC does not have to run as a BridgeIC. The same firmware framework can support a local monitor/controller MCU or a standalone/downstream MCTP endpoint. In a system with both SMC1 and SMC2, the BMC-to-SMC1 transport and the SMC1-to-SMC2 transport depend on the platform hardware and enabled configuration.

Both variants for a platform are built from the corresponding application directory:

- NPCM400: `meta-nuvoton/smc-npcm400/`, with `npcm400_evb_smc2.conf` and `npcm400_evb_smc2.overlay` for SMC2.
- NPCM500: `meta-nuvoton/smc-npcm500/`, with `npcm500_evb_smc2.conf` and `npcm500_evb_smc2.overlay` for SMC2.

The default configuration builds SMC1 for each platform. The platform-specific extra configuration and overlay select SMC2.

---

## Repository Layout

| Path | Contents |
| --- | --- |
| `common/` | Upstream OpenBIC common code: HAL, services (MCTP, PLDM, IPMI, sensors, ...), device drivers, libraries, and shell commands |
| `meta-nuvoton/smc-npcm400/` | NPCM400 SMC firmware project: board support, SMC1 OBMF bridge, and SMC2 downstream MCTP endpoint |
| `meta-nuvoton/smc-npcm500/` | NPCM500 SMC firmware project: board support, SMC1 OBMF bridge, and SMC2 downstream MCTP endpoint |
| `meta-nuvoton/common/` | Common Nuvoton code, including the OBMF-ICP service (`service/obmf/`) with one handler per channel type |
| `meta-facebook/` | Upstream Meta platforms |
| `west.yml` | `west` manifest that pins the Nuvoton Zephyr revision and imports the required Zephyr modules (`cmsis`, `mcuboot`, and `mbedtls`) |

---

## Quick Start

### 1. Prepare the host

The development environment is Ubuntu 20.04 LTS or later with Bash.  See the [Zephyr 3.7.0 Getting Started Guide](https://docs.zephyrproject.org/3.7.0/develop/getting_started/index.html)

Minimum versions:
```
CMake: 3.20.5
Python: 3.10
Devicetree compiler: 1.4.6
```

Install the host packages:
```bash
sudo apt install --no-install-recommends git cmake ninja-build gperf \
ccache dfu-util device-tree-compiler wget \
python3-dev python3-pip python3-setuptools python3-tk python3-wheel xz-utils file \
make gcc gcc-multilib g++-multilib libsdl2-dev libmagic1
```

Install within virtual environment:
```bash
python3 -m venv ~/zephyrproject/.venv
source ~/zephyrproject/.venv/bin/activate
pip install west
```

Install the Zephyr SDK 0.16.8 toolchain into `~/zephyr-sdk-0.16.8`:
```bash
cd ~
wget https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v0.16.8/zephyr-sdk-0.16.8_linux-x86_64.tar.xz
wget -O - https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v0.16.8/sha256.sum | shasum --check --ignore-missing
tar xvf zephyr-sdk-0.16.8_linux-x86_64.tar.xz
cd zephyr-sdk-0.16.8
./setup.sh
```

### 2. Fetch the source

Initialize the `west` workspace using the `npcm-v3.7` manifest revision and fetch the projects defined by the manifest:

```bash
west init -m https://github.com/Nuvoton-Israel/OpenBIC \
  --mr npcm-v3.7 zephyrproject
cd zephyrproject
west update
```

This checks out OpenBIC as `openbic/` and the Nuvoton Zephyr tree as `zephyr_nuvoton/`.

The `west.yml` manifest pins the Nuvoton Zephyr tree to a specific revision and imports the required `cmsis`, `mcuboot`, and `mbedtls` modules.

Then install Zephyr's additional Python dependencies:

```bash
pip install -r ~/zephyrproject/zephyr_nuvoton/scripts/requirements.txt
```

### 3. Build

Run build commands from the `zephyrproject` workspace directory. By default, a build uses the application directory's `prj.conf`, the board-specific `.conf` file, and the board devicetree overlay.

Use a separate build directory for each platform or firmware variant so that Kconfig and devicetree selections do not mix between builds:

```bash
-d build/npcm400-smc1       # NPCM400 SMC1 build directory
-d build/npcm400-smc2       # NPCM400 SMC2 build directory
-d build/npcm500-smc1       # NPCM500 SMC1 build directory
-d build/npcm500-smc2       # NPCM500 SMC2 build directory
```

#### NPCM400

**SMC1 — OBMF bridge**

```bash
west -z zephyr_nuvoton build -p always -d build/npcm400-smc1 -b npcm400_evb \
  openbic/meta-nuvoton/smc-npcm400
```

**SMC2 — downstream MCTP endpoint**

```bash
west -z zephyr_nuvoton build -p always -d build/npcm400-smc2 -b npcm400_evb \
  openbic/meta-nuvoton/smc-npcm400 -- \
  -DEXTRA_CONF_FILE=boards/npcm400_evb_smc2.conf \
  -DDTC_OVERLAY_FILE=boards/npcm400_evb_smc2.overlay
```

#### NPCM500

**SMC1 — OBMF bridge**

The default NPCM500 configuration builds SMC1, which enables OBMF and MCTP over USB:

```bash
west -z zephyr_nuvoton build -p always -d build/npcm500-smc1 -b npcm500_evb \
  openbic/meta-nuvoton/smc-npcm500
```

**SMC2 — downstream MCTP endpoint**

SMC2 does not enable OBMF over USB. Pass both the SMC2 extra configuration and devicetree overlay so the application becomes an I2C SMBus and I3C MCTP endpoint:

```bash
west -z zephyr_nuvoton build -p always -d build/npcm500-smc2 -b npcm500_evb \
  openbic/meta-nuvoton/smc-npcm500 -- \
  -DEXTRA_CONF_FILE=boards/npcm500_evb_smc2.conf \
  -DDTC_OVERLAY_FILE=boards/npcm500_evb_smc2.overlay
```

Each build directory contains the generated firmware files used for flashing or packaging, including the `<KERNEL_BIN_NAME>` binary and the board's packaged flash image. Refer to the platform project README for the exact image names and flashing procedure.

### 4. Flash and verify

After building, follow the platform project README for supported flashing tools, board setup, console connections, and verification procedures:

- [`smc-npcm400` project README](meta-nuvoton/smc-npcm400/README.md)
- [`smc-npcm500` project README](meta-nuvoton/smc-npcm500/README.md)

The platform READMEs cover EVB power and debug console setup, J-Link and `NpcmFwProg` procedures, `west flash`, OBMF verification, and platform-specific hardware mappings.

---

## Documentation

- Upstream OpenBIC documentation: [meta.github.io/OpenBIC](https://meta.github.io/OpenBIC/)
- Upstream repository: [https://github.com/meta/OpenBIC](https://github.com/meta/OpenBIC)
- Nuvoton Zephyr tree: [https://github.com/Nuvoton-Israel/zephyr](https://github.com/Nuvoton-Israel/zephyr)
- BMC-side OBMF setup: [https://github.com/Nuvoton-Israel/openbmc/blob/npcm-master/meta-nuvoton-obmc/meta-evb-npcm845/README-OBMF.md](https://github.com/Nuvoton-Israel/openbmc/blob/npcm-master/meta-nuvoton-obmc/meta-evb-npcm845/README-OBMF.md)

---

## Contact

For product questions or support, please contact:

**Email:** bmc_marketing@nuvoton.com

---

## License

OpenBIC is Apache 2.0 licensed. See [LICENSE](LICENSE).
