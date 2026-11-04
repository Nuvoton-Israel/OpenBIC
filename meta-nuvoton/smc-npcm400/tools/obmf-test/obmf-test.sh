#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# Run OBMF channel checks and PLDM firmware update tests from your own PC.
# Everything happens on the BMC over SSH; nothing has to be copied there by
# hand. See README.md in this directory for the full procedure.
#
#   obmf-test.sh -b <bmc-ip> check
#   obmf-test.sh -b <bmc-ip> --smc1-fw <file> usb [count]
#   obmf-test.sh -b <bmc-ip> --smc2-fw <file> i2c [count]
#   obmf-test.sh -b <bmc-ip> --smc2-fw <file> i3c [count]
#
# <file> may be a PLDM firmware package or a plain SMCNPCM_signed.bin; a plain
# image is wrapped into a package with make-pldm-pkg.sh first.

set -u

HERE=$(cd "$(dirname "$0")" && pwd)
BMC=""
BMC_USER=root
BMC_PASS=0penBmc
SMC1_FW=""
SMC2_FW=""
SMC1_USB=""
OBMF_N=""
RECOVER_S=240	# how long the devices get to come back after an update
UPDATE_S=900	# how long one update may take
MAX_CONSEC_FAIL=5

usage() {
	cat <<EOF
Usage: $0 -b <bmc-ip> [options] <command> [count]

Commands:
  check        Check that every OBMF channel and MCTP endpoint is present
  usb          Update SMC1 over MCTP over USB      (needs --smc1-fw)
  i2c          Update SMC2 over MCTP over OBMF I2C (needs --smc2-fw)
  i3c          Update SMC2 over MCTP over OBMF I3C (needs --smc2-fw)

Options:
  -b, --bmc <ip>        BMC IP address (required)
  -u, --user <name>     BMC user name     (default: root)
  -p, --password <pw>   BMC password      (default: 0penBmc)
  --smc1-fw <file>      SMC1 firmware: PLDM package or SMCNPCM_signed.bin
  --smc2-fw <file>      SMC2 firmware: PLDM package or SMCNPCM_signed.bin
  count                 How many updates to run (default: 1)

Example:
  $0 -b 192.168.11.2 check
  $0 -b 192.168.11.2 --smc2-fw SMC2_pldm.bin i3c 20
EOF
	exit 1
}

while [ $# -gt 0 ]; do
	case $1 in
	-b|--bmc) BMC=$2; shift 2 ;;
	-u|--user) BMC_USER=$2; shift 2 ;;
	-p|--password) BMC_PASS=$2; shift 2 ;;
	--smc1-fw) SMC1_FW=$2; shift 2 ;;
	--smc2-fw) SMC2_FW=$2; shift 2 ;;
	-h|--help) usage ;;
	-*) echo "Unknown option $1"; usage ;;
	*) break ;;
	esac
done
CMD=${1:-}
COUNT=${2:-1}
[ -n "$BMC" ] && [ -n "$CMD" ] || usage
command -v sshpass >/dev/null || { echo "Please install sshpass: sudo apt install sshpass"; exit 1; }

CTL=$(mktemp -u /tmp/obmf-test-ssh.XXXXXX)
SSH_OPTS=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null
	-o LogLevel=ERROR -o ConnectTimeout=10 -o ServerAliveInterval=10
	-o ControlMaster=auto -o ControlPath="$CTL" -o ControlPersist=60)
trap 'ssh "${SSH_OPTS[@]}" -O exit "$BMC_USER@$BMC" 2>/dev/null' EXIT

# Helpers that run on the BMC (BusyBox sh). The topology names below match
# the NPCM845 EVB + NPCM400 SMC1/SMC2 setup described in README.md.
read -r -d '' REMOTE_LIB <<'EOF'
IF_USB=mctpusb0		# MCTP over USB to SMC1
IF_I2C=mctpi2c27	# MCTP over OBMF I2C target channel to SMC2
IF_I3C=mctpi3c0		# MCTP over OBMF I3C controller channel to SMC2
# SMC1_USB (USB port SMC1 is plugged into) and N (OBMF instance number)
# are detected after login: vr-interposer-npcm845 is 1-1.2 / 1, the
# NPCM845 EVB is 1-1 / 0.
SMC2_TTY=ttyOBMF${N}_1	# OBMF serial channel wired to the SMC2 console

# EID behind an MCTP interface that answers PLDM GetTID like the SMC (TID 134)
smc_eid() {
	for e in $(mctp route 2>/dev/null | grep " dev $1 " | awk '{print $3}'); do
		pldmtool base GetTID -m $e 2>/dev/null | grep -q '"Response": 134' && { echo $e; return; }
	done
}
# Firmware inventory object pldmd created for transport $1
getobj() {
	busctl tree xyz.openbmc_project.PLDM 2>/dev/null |
		grep -oE "/xyz/openbmc_project/software/[^ ]*${1}[^ ]*_Component_[0-9_]*" | head -1
}
npid() { systemctl show pldmd -p MainPID --value; }
devnum() { cat /sys/bus/usb/devices/$SMC1_USB/devnum 2>/dev/null; }
# One line per item: OK|FAIL|WARN <name> <what it is>. WARN marks an item
# that nothing depends on, so it never counts as missing.
report() {
	r() { if eval "$2"; then echo "OK   $1"; else echo "FAIL $1"; fi; }
	w() { if eval "$2"; then echo "OK   $1"; else echo "WARN $1"; fi; }
	r "ch3     IPMI (host KCS)             /dev/ipmi-obmf$N-3" "[ -e /dev/ipmi-obmf$N-3 ]"
	r "ch4+17  memory device + SPI flash   /proc/mtd" "[ \$(grep -cE 'npcm-(espi|spi)-flash' /proc/mtd) = 2 ]"
	r "ch5-8   GPIO (4 gpiochips)          gpiodetect" "[ \$(gpiodetect 2>/dev/null | grep -c obmf$N-gpio-ch) = 4 ]"
	r "ch9     I/O port (POST code)        /dev/obmf$N-io-9" "[ -e /dev/obmf$N-io-9 ]"
	r "ch10-13 I2C controllers (4 buses)   i2cdetect -l" "[ \$(i2cdetect -l | grep -c 'OBMF$N I2C ch1[0-3]') = 4 ]"
	r "ch14-15 I2C targets (MCTP)          mctpi2c27/28" "[ -e /sys/class/net/mctpi2c27 ] && [ -e /sys/class/net/mctpi2c28 ]"
	r "ch2     serial 0 console            ttyOBMF${N}_0" "[ -e /dev/ttyOBMF${N}_0 ] && systemctl -q is-active obmc-console@ttyOBMF${N}_0"
	r "ch16    serial 1 = SMC2 console     $SMC2_TTY (SSH port 2231)" "[ -e /dev/$SMC2_TTY ] && systemctl -q is-active obmc-console@$SMC2_TTY"
	r "ch18    I3C bus to SMC2             i3c-0" "[ -e /sys/bus/i3c/devices/i3c-0 ]"
	# Nothing is wired to ch19; without a target and pull-ups its bus init
	# can fail, so it must not hold up the wait for the devices to come back
	w "ch19    I3C bus (nothing attached)  i3c-1" "[ -e /sys/bus/i3c/devices/i3c-1 ]"
	r "eid-usb SMC1 over USB               EID $(smc_eid $IF_USB)" "[ -n \"\$(smc_eid $IF_USB)\" ]"
	r "eid-i2c SMC2 over OBMF I2C          EID $(smc_eid $IF_I2C)" "[ -n \"\$(smc_eid $IF_I2C)\" ]"
	r "eid-i3c SMC2 over OBMF I3C          EID $(smc_eid $IF_I3C)" "[ -n \"\$(smc_eid $IF_I3C)\" ]"
	r "fw-obj  firmware objects (3) named from the board config" "[ -n \"\$(getobj MCTP_USB)\" ] && [ -n \"\$(getobj MCTP_I2C__OBMF)\" ] && [ -n \"\$(getobj MCTP_I3C__OBMF)\" ]"
}
# Names of the missing items, empty when everything is there
missing() { report | grep '^FAIL' | awk '{print $2}' | tr '\n' ' '; }
# SMC2 uptime in seconds, asked over its console on the OBMF serial channel
smc2_up() {
	L=/var/log/obmc-console-${SMC2_TTY#tty}.log; N=$(wc -c <$L 2>/dev/null || echo 0)
	# End the line with CR like a terminal: after an LF the Zephyr shell
	# ignores CR, so Enter would do nothing on the SSH console (port 2231)
	(sleep 0.5; printf 'kernel uptime\r'; sleep 2) | obmc-console-client -i $SMC2_TTY >/dev/null 2>&1 &
	sleep 4
	tail -c +$((N+1)) $L 2>/dev/null | sed -n 's/.*Uptime: \([0-9]*\) ms.*/\1/p' | tail -1 | awk '{print int($1/1000)}'
}
# Result of the update started at $1 (BMC time) on EID $2 with pldmd pid $3
update_state() {
	J=$(journalctl -u pldmd --since "$1" --no-pager -o cat 2>/dev/null | grep "endpoint ID")
	if echo "$J" | grep -q "endpoint ID '$2' with .* apply complete"; then echo applied
	elif echo "$J" | grep -o "endpoint ID '[0-9]*'" | grep -qv "'$2'"; then echo "wrong_endpoint"
	elif echo "$J" | grep -qiE "fail|cancel|no response"; then echo "failed: $(echo "$J" | grep -iE 'fail|cancel|no response' | head -1)"
	elif [ "$(npid)" != "$3" ]; then echo pldmd_crashed
	else echo running; fi
}
EOF

# Run shell code on the BMC with the helpers above loaded. ssh exits with
# 255 when the connection itself fails; retry for up to a minute so a short
# network drop between this PC and the BMC is not reported as a test failure.
rsh() {
	local n rc
	for n in 1 2 3 4 5 6; do
		{ printf 'SMC1_USB=%s N=%s\n' "$SMC1_USB" "$OBMF_N"; printf '%s\n' "$REMOTE_LIB"; printf '%s\n' "$*"; } |
			sshpass -p "$BMC_PASS" ssh "${SSH_OPTS[@]}" "$BMC_USER@$BMC" sh -s
		rc=$?
		[ $rc -ne 255 ] && return $rc
		sleep 10
	done
	return $rc
}
ts() { date '+%F %T'; }

mkdir -p "$HERE/logs"
LOG="$HERE/logs/$(date +%Y%m%d-%H%M%S)-$CMD.log"
exec > >(tee -a "$LOG") 2>&1
TEE_PID=$!
# Let tee print the last lines before the shell prompt comes back
trap 'ssh "${SSH_OPTS[@]}" -O exit "$BMC_USER@$BMC" 2>/dev/null; exec >&- 2>&-; wait $TEE_PID' EXIT

echo "$(ts) BMC $BMC, command $CMD, log $LOG"
rsh 'true' || { echo "Cannot log in to $BMC_USER@$BMC. Check the IP and password."; exit 1; }
# The obmf driver binds interface <port>:1.1 of SMC1; the tty name carries N.
read -r SMC1_USB OBMF_N < <(rsh 'p=$(ls -d /sys/bus/usb/drivers/obmf/*:1.* 2>/dev/null | head -1); p=${p##*/}
	if [ -z "$p" ]; then
		# Not bound (e.g. an older SMC1 image): PLDM over MCTP-USB still works
		p=$(grep -l "NPCM400 USBD" /sys/bus/usb/devices/*/product 2>/dev/null | head -1)
		p=${p%/product}
	fi
	p=${p##*/}
	echo "${p%%:*} $(ls /dev | sed -n "s/^ttyOBMF\([0-9]*\)_0\$/\1/p" | head -1)"')
[ -n "$SMC1_USB" ] || { echo "No SMC1 USB device on $BMC (SMC1 not enumerated?)"; exit 1; }
[ -n "$OBMF_N" ] || { echo "$(ts) OBMF not bound; using SMC1 port $SMC1_USB, instance 0"; OBMF_N=0; }
echo "$(ts) SMC1 on USB port $SMC1_USB, OBMF instance $OBMF_N"

if [ "$CMD" = check ]; then
	rsh report
	echo "SMC2 uptime over the serial console: $(rsh smc2_up)s"
	M=$(rsh missing)
	if [ -z "$M" ]; then echo "RESULT check PASS"; exit 0; fi
	echo "RESULT check FAIL, missing: $M"; exit 1
fi

case $CMD in
usb) FW=$SMC1_FW; IF=mctpusb0;  KEY=MCTP_USB;       WHO=SMC1 ;;
i2c) FW=$SMC2_FW; IF=mctpi2c27; KEY=MCTP_I2C__OBMF; WHO=SMC2 ;;
i3c) FW=$SMC2_FW; IF=mctpi3c0;  KEY=MCTP_I3C__OBMF; WHO=SMC2 ;;
*) usage ;;
esac
[ -n "$FW" ] || { echo "$CMD needs --$(echo $WHO | tr A-Z a-z)-fw <file>"; exit 1; }
[ -f "$FW" ] || { echo "No such file: $FW"; exit 1; }

# A PLDM package starts with this package header identifier
if [ "$(head -c 16 "$FW" | od -An -tx1 | tr -d ' \n')" != f018878ccb7d49439800a02f059aca02 ]; then
	echo "$FW is not a PLDM package, making one"
	PKG=$(mktemp /tmp/obmf-test-pkg.XXXXXX)
	"$HERE/make-pldm-pkg.sh" "$FW" "$PKG" || exit 1
	FW=$PKG
fi
REMOTE_PKG=/tmp/obmf-test-$WHO.bin
sshpass -p "$BMC_PASS" scp -O "${SSH_OPTS[@]}" -q "$FW" "$BMC_USER@$BMC:$REMOTE_PKG" ||
	{ echo "Copying the package to the BMC failed"; exit 1; }
echo "$(ts) package $FW -> $BMC:$REMOTE_PKG"

PASS=0; FAIL=0; CF=0; O_FIRST=""
for i in $(seq "$COUNT"); do
	# Wait for the endpoint and its firmware inventory object
	read -r E O < <(rsh "for w in \$(seq 60); do E=\$(smc_eid $IF); O=\$(getobj $KEY);
		[ -n \"\$E\" ] && [ -n \"\$O\" ] && break; sleep 3; done; echo \"\$E \$O\"")
	if [ -z "${O:-}" ]; then
		echo "$(ts) #$i FAIL $WHO has no MCTP endpoint or firmware object on $IF, missing: [$(rsh missing)]"
		FAIL=$((FAIL+1)); CF=$((CF+1))
		[ $CF -ge $MAX_CONSEC_FAIL ] && break; continue
	fi
	# The object path must stay the same across updates
	[ -z "$O_FIRST" ] && O_FIRST=$O
	read -r D0 P0 C0 < <(rsh 'echo "$(devnum) $(npid) $(date +%Y-%m-%d_%H:%M:%S)"')
	C0=${C0/_/ }
	T0=$(date +%s)
	R=$(rsh "busctl call xyz.openbmc_project.PLDM $O xyz.openbmc_project.Software.Update StartUpdate \
		hs 3 xyz.openbmc_project.Software.ApplyTime.RequestedApplyTimes.Immediate 3< $REMOTE_PKG 2>&1")
	if ! echo "$R" | grep -q '"/xyz'; then
		echo "$(ts) #$i FAIL StartUpdate on $O: $R"
		FAIL=$((FAIL+1)); CF=$((CF+1)); sleep 10
		[ $CF -ge $MAX_CONSEC_FAIL ] && break; continue
	fi

	RES=timeout
	while [ $(( $(date +%s) - T0 )) -lt $UPDATE_S ]; do
		RES=$(rsh "update_state '$C0' $E $P0")
		[ "$RES" != running ] && break
		sleep 3
	done
	[ "$RES" = running ] && RES=timeout
	T1=$(date +%s)

	# The SMC reboots into the new firmware; wait until everything is back
	sleep 10; M="?"
	while [ $(( $(date +%s) - T1 )) -lt $RECOVER_S ]; do
		M=$(rsh missing)
		[ $CMD = usb ] && [ "$(rsh devnum)" = "$D0" ] && M="${M}smc1-not-reenumerated "
		[ -z "$M" ] && break
		sleep 5
	done
	T2=$(date +%s)

	# Check that the right SMC rebooted, and only that one
	# The console can drop a reply right after SMC2 boots; ask up to 3 times
	for n in 1 2 3; do UP=$(rsh smc2_up); [ -n "$UP" ] && break; done
	RB=ok
	[ -z "$UP" ] && RB=smc2_console_no_reply
	if [ $CMD = usb ]; then
		[ "$(rsh devnum)" = "$D0" ] && RB=smc1_not_rebooted
	else
		[ -n "$UP" ] && [ "$UP" -gt $(( $(date +%s) - T1 + 15 )) ] && RB="smc2_not_rebooted"
		[ "$(rsh devnum)" != "$D0" ] && RB="$RB+smc1_also_reset"
	fi
	[ "$(rsh npid)" != "$P0" ] && RES="$RES+pldmd_restarted"

	[ "$O" != "$O_FIRST" ] && RB="$RB+object_path_changed"

	if [ "$RES" = applied ] && [ -z "$M" ] && [ "$RB" = ok ]; then
		PASS=$((PASS+1)); r=PASS; CF=0
	else
		FAIL=$((FAIL+1)); r=FAIL; CF=$((CF+1))
	fi
	echo "$(ts) #$i $r update=$RES took=$((T1-T0))s back_in=$((T2-T1))s eid=$E reboot=$RB smc2_uptime=${UP}s missing=[$M] object=$O"
	[ $CF -ge $MAX_CONSEC_FAIL ] && { echo "$MAX_CONSEC_FAIL failures in a row, stopping"; break; }
done
echo "$(ts) RESULT $CMD PASS=$PASS FAIL=$FAIL / $COUNT"
[ $FAIL = 0 ]
