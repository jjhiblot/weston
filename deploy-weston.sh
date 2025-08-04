#!/bin/bash
readonly TARGET_IP="$1"
readonly PROGRAM="$2"
readonly SRC_DIR="/work/viavi/yocto/ale2/tmp-glibc/work/cortexa53-crypto-imx-viavi-linux/weston/14.0.1/image"
readonly TARGET_DIR="/usr"


# Must match startsPattern in tasks.json
echo "Deploying to target"
ssh root@${TARGET_IP} 'killall weston'
scp -r ${SRC_DIR}/usr/bin/ ${SRC_DIR}/usr/lib/ ${SRC_DIR}/usr/libexec/ root@${TARGET_IP}:/usr
ssh root@${TARGET_IP} 'systemctl restart weston'
ssh -t root@${TARGET_IP} "sh -c 'gdbserver --attach localhost:3000 $(pidof weston)'"&
echo "gdb started"
echo done
