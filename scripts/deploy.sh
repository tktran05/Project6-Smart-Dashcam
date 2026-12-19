#!/usr/bin/env bash
# Cross-compile trên laptop rồi chép sang Pi:   scripts/deploy.sh
# Pi nhận ~/smart-dashcam/{dashcam, config, web, demo, systemd, scripts}
# Chỉ định Pi bằng tài khoản@IP:                   PI=pi@192.168.0.10 scripts/deploy.sh
set -e
cd "$(dirname "$0")/.."
SSH_OPTS="-o ConnectTimeout=8"
[ -n "$PI_IP" ] && SSH_OPTS="$SSH_OPTS -o HostName=$PI_IP -o HostKeyAlias=dashcam.local"
PI=${PI:-dashcam}

cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64.cmake >/dev/null
cmake --build build -j
ssh $SSH_OPTS "$PI" 'mkdir -p ~/smart-dashcam ~/dashcam_data'
rsync -a -e "ssh $SSH_OPTS" build/dashcam config web demo systemd scripts "$PI":~/smart-dashcam/
echo "Đã chép lên $PI:~/smart-dashcam"
