#!/usr/bin/env bash
# Cấu hình Pi cho 3 cảm biến (chạy MỘT lần trên Pi, rồi reboot):
#   - bật I²C (MPU-6050, DS3231)
#   - bật UART phần cứng cho GPS, tắt console qua serial, nhường UART chính (tắt Bluetooth)
#   - dùng DS3231 làm đồng hồ phần cứng (RTC) trên đường I²C THỨ HAI (phần mềm):
#       SDA = GPIO23 (pin 16), SCL = GPIO24 (pin 18)  -> MPU-6050 dùng riêng I²C chính (pin 3, 5)
# Chạy:  sudo bash ~/smart-dashcam/scripts/setup_pi.sh && sudo reboot
set -e
[ "$(id -u)" = 0 ] || { echo "Cần chạy bằng sudo"; exit 1; }
CFG=/boot/firmware/config.txt
CMD=/boot/firmware/cmdline.txt
cp -n "$CFG" "$CFG.before-sensors"
cp -n "$CMD" "$CMD.before-sensors"

echo "1) Bật I²C"
raspi-config nonint do_i2c 0

echo "2) UART cho GPS: tắt console qua serial, bật UART phần cứng"
raspi-config nonint do_serial_cons 1
raspi-config nonint do_serial_hw 0

echo "3) config.txt: tắt Bluetooth (nhường UART chính), bật RTC DS3231 trên GPIO23/24"
add_line() { grep -qxF "$1" "$CFG" || echo "$1" >> "$CFG"; }
grep -q "^\[all\]" "$CFG" || echo "[all]" >> "$CFG"
add_line "dtoverlay=disable-bt"
sed -i '/^dtoverlay=i2c-rtc,ds3231$/d' "$CFG"      # bỏ cấu hình cũ (RTC trên I²C chính)
add_line "dtoverlay=i2c-rtc-gpio,ds3231,i2c_gpio_sda=23,i2c_gpio_scl=24"
systemctl disable --now hciuart 2>/dev/null || true

echo "4) Công cụ đồng hồ phần cứng (hwclock)"
apt-get install -y util-linux-extra >/dev/null
if dpkg -s fake-hwclock >/dev/null 2>&1; then
  apt-get remove -y fake-hwclock >/dev/null
  echo "   đã gỡ fake-hwclock"
fi

echo
echo "== cmdline.txt (không còn console=serial0):"; cat "$CMD"
echo "== cuối config.txt:"; tail -5 "$CFG"
echo
echo "Xong. Hãy khởi động lại:  sudo reboot"
