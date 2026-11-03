#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# Wrap an SMC firmware image into a PLDM firmware update package.
#
#   make-pldm-pkg.sh <SMCNPCM_signed.bin> <output.bin> [version]
#
# The package uses ../../pldm_fw_package/npcm400.json, whose descriptor
# (IANA 0x0000101D) matches both SMC1 and SMC2. [version] becomes the
# ComponentImageSetVersionString pldmd reports after the update (default:
# the current date and time).
#
# The packaging tool pldm_fwup_pkg_creator.py comes from openbmc/pldm. It is
# looked up in $PLDM_PKG_CREATOR, next to this script, and finally
# downloaded from GitHub.

set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
IMG=${1:-}
OUT=${2:-}
VER=${3:-$(date +%Y.%m%d.%H%M)}
META=$HERE/../../pldm_fw_package/npcm400.json
URL=https://raw.githubusercontent.com/openbmc/pldm/master/tools/fw-update/pldm_fwup_pkg_creator.py

if [ -z "$IMG" ] || [ -z "$OUT" ]; then
	echo "Usage: $0 <SMCNPCM_signed.bin> <output.bin> [version]"
	exit 1
fi
[ -f "$IMG" ] || { echo "No such file: $IMG"; exit 1; }

CREATOR=${PLDM_PKG_CREATOR:-$HERE/pldm_fwup_pkg_creator.py}
if [ ! -f "$CREATOR" ]; then
	echo "Downloading pldm_fwup_pkg_creator.py from openbmc/pldm"
	curl -fsSL -o "$CREATOR" "$URL" || { echo "Download failed; set PLDM_PKG_CREATOR"; exit 1; }
fi
python3 -c "import bitarray" 2>/dev/null ||
	{ echo "Python module bitarray is missing: pip install bitarray"; exit 1; }

# Stamp the version so each package can be told apart after the update
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
python3 - "$META" "$TMP/meta.json" "$VER" <<'EOF'
import json, sys, datetime
m = json.load(open(sys.argv[1]))
m["PackageHeaderInformation"]["PackageReleaseDateTime"] = \
    datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
for d in m["FirmwareDeviceIdentificationArea"]:
    d["ComponentImageSetVersionString"] = sys.argv[3]
json.dump(m, open(sys.argv[2], "w"), indent=4)
EOF

python3 "$CREATOR" "$OUT" "$TMP/meta.json" "$IMG"
echo "PLDM package: $OUT (version $VER)"
