# ESP32-CAM Security Camera
Stream video, phát hiện chuyển động, nhận dạng người (YOLOv8) và gửi ảnh cảnh báo qua Discord.

## Phần cứng
ESP32-CAM, mạch nạp USB, camera OV2640.

## Cài đặt
1. Cài Python, sau đó chạy: `pip install flask opencv-python numpy requests ultralytics`
2. Cài Arduino IDE và gói board "esp32" của Espressif.

## Cách chạy
1. Đặt webhook và chạy server (PowerShell):
   ```
   $env:DISCORD_WEBHOOK="link_webhook_cua_ban"
   python server.py
   ```
2. Trong file `.ino`, điền WiFi và đổi `SERVER_URL` thành IP của laptop.
3. Nạp code vào ESP32-CAM, mở Serial Monitor (115200) để lấy IP.
4. Xem stream tại `http://IP_ESP32:81/stream`

## Demo
![demo](demo.gif)
