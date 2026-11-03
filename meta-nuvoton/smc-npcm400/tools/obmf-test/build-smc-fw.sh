#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# Build the SMC1 and/or SMC2 firmware and wrap each into a PLDM package.
#
#   build-smc-fw.sh <smc1|smc2|all|npcm500-smc1> [output-dir]
#
#   smc1          NPCM400 EVB as SMC1 (the OBMF bridge on the BMC's USB port)
#   smc2          NPCM400 EVB as SMC2 (the device behind SMC1)
#   all           smc1 + smc2
#   npcm500-smc1  NPCM500 EVB as SMC1 (meta-nuvoton/smc-npcm500); build only,
#                 the package has not been tried on an NPCM500 EVB yet
#
# Run it from anywhere inside the west workspace, with the Zephyr
# environment set up (see README.md). Results in [output-dir] (default:
# ./out):
#   SMC1_SMCNPCM_signed.bin  SMC1_pldm.bin
#   SMC2_SMCNPCM_signed.bin  SMC2_pldm.bin
#   NPCM500_SMC1_NPCM5_signed.bin  NPCM500_SMC1_pldm.bin

set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
APP=$(cd "$HERE/../.." && pwd)
APP500=$(cd "$APP/../smc-npcm500" && pwd)
WHICH=${1:-}
OUT=$(mkdir -p "${2:-out}" && cd "${2:-out}" && pwd)

case $WHICH in
smc1|smc2|all|npcm500-smc1) ;;
*) echo "Usage: $0 <smc1|smc2|all|npcm500-smc1> [output-dir]"; exit 1 ;;
esac
command -v west >/dev/null || { echo "west not found; activate the Zephyr venv first (README.md)"; exit 1; }

# build <name> <board> <app> <image> [west build args...]
# <image> is the signed file `west flash` writes at flash offset 0; a PLDM
# update writes the package payload to the same place, so it goes in the
# package as is.
build() {
	local name=$1 board=$2 app=$3 img=$4; shift 4
	local dir=$OUT/build-$name
	echo "=== Building $name"
	west build -p always -b "$board" -d "$dir" "$app" "$@"
	cp "$dir/zephyr/$img" "$OUT/${name}_$img"
	"$HERE/make-pldm-pkg.sh" "$OUT/${name}_$img" "$OUT/${name}_pldm.bin"
}

case $WHICH in
smc1|all)
	# SMC1: the OBMF bridge on the BMC's USB port
	build SMC1 npcm400_evb "$APP" SMCNPCM_signed.bin ;;
esac
case $WHICH in
smc2|all)
	# SMC2: the device behind SMC1, reached over OBMF serial, I2C and I3C
	build SMC2 npcm400_evb "$APP" SMCNPCM_signed.bin -- \
		-DEXTRA_CONF_FILE=boards/npcm400_evb_smc2.conf \
		-DDTC_OVERLAY_FILE=boards/npcm400_evb_smc2.overlay ;;
npcm500-smc1)
	# NPCM500 EVB in the SMC1 role (OBMF bridge on the BMC's USB port).
	# Same PLDM descriptor (IANA 0x0000101D) as the NPCM400 SMCs.
	build NPCM500_SMC1 npcm500_evb "$APP500" NPCM5_signed.bin
	echo "NOTE: NPCM500_SMC1_pldm.bin has not been tested on an NPCM500 EVB yet;"
	echo "      obmf-test.sh is written for the NPCM400 SMC1 + SMC2 setup." ;;
esac

ls -l "$OUT"/*.bin
