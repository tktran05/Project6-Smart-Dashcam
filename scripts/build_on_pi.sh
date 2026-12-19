#!/usr/bin/env bash
# Biên dịch NGAY TRÊN Pi (không cần laptop Linux, không cần cmake) – dùng khi máy tính là Windows/macOS.
#   cd ~/smart-dashcam && bash scripts/build_on_pi.sh      (~16 s)  ->  ./dashcam
set -e
cd "$(dirname "$0")/.."
gcc -std=gnu11 -O2 -Wall -ffp-contract=off -DINI_MAX_LINE=512 \
    -Isrc -Ithird_party/inih -Ithird_party/mongoose \
    src/*.c third_party/inih/ini.c third_party/mongoose/mongoose.c \
    -o dashcam -lpthread -lm
echo "Xong: $(pwd)/dashcam"
