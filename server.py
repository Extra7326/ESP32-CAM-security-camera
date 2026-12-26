import os
import time
import threading
import cv2
import numpy as np
import requests
from flask import Flask, request, jsonify
from ultralytics import YOLO

app = Flask(__name__)

# =================== CẤU HÌNH ===================
# Dán webhook MỚI vào đây (hoặc đặt biến môi trường DISCORD_WEBHOOK)
WEBHOOK_URL = os.environ.get("DISCORD_WEBHOOK", "DAN_WEBHOOK_MOI_VAO_DAY")

SAVE_DIR = "captured_images"
CONFIDENCE = 0.35        # độ tin cậy tối thiểu của YOLO (thấp hơn = dễ bắt người hơn)
COOLDOWN = 30            # giây giữa 2 lần gửi cảnh báo Discord
KEEP_ALL_IMAGES = True   # True: giữ cả ảnh không có người để debug. Chạy thật đổi False

# --- Phát hiện chuyển động (frame differencing) ---
MOTION_PIXEL_THRESH = 25    # điểm ảnh thay đổi quá mức này (0-255) mới tính là "đổi"
MOTION_AREA_RATIO = 0.01    # tỉ lệ diện tích thay đổi tối thiểu (0.01 = 1% khung hình)
MOTION_BLUR = (21, 21)      # làm mờ để giảm nhiễu hạt
MOTION_SIZE = (160, 120)    # thu nhỏ ảnh khi so sánh cho nhanh
# ================================================

os.makedirs(SAVE_DIR, exist_ok=True)

last_alert = 0
prev_gray = None                 # khung hình xám trước đó
state_lock = threading.Lock()    # tránh 2 request xử lý cùng lúc

# YOLOv8n: bản nhẹ nhất, lần đầu chạy sẽ tự tải yolov8n.pt (~6MB)
model = YOLO("yolov8n.pt")


def detect_motion(img):
    """So sánh khung hình hiện tại với khung trước. Trả về (có_chuyển_động, tỉ_lệ_thay_đổi)."""
    global prev_gray

    small = cv2.resize(img, MOTION_SIZE)
    gray = cv2.cvtColor(small, cv2.COLOR_BGR2GRAY)
    gray = cv2.GaussianBlur(gray, MOTION_BLUR, 0)

    if prev_gray is None:          # khung đầu tiên: chưa có gì để so, cho chạy AI luôn
        prev_gray = gray
        return True, 1.0

    diff = cv2.absdiff(prev_gray, gray)
    _, thresh = cv2.threshold(diff, MOTION_PIXEL_THRESH, 255, cv2.THRESH_BINARY)
    thresh = cv2.dilate(thresh, None, iterations=2)
    ratio = cv2.countNonZero(thresh) / thresh.size

    prev_gray = gray
    return ratio >= MOTION_AREA_RATIO, ratio


def send_discord_alert(image_path, person_count):
    """Chạy ở luồng riêng để không làm ESP32 phải chờ."""
    try:
        payload = {
            "content": f"🚨 **CẢNH BÁO AN NINH:** Phát hiện **{person_count} người** trước camera!"
        }
        with open(image_path, "rb") as img:
            files = {"file": ("alert.jpg", img, "image/jpeg")}
            res = requests.post(WEBHOOK_URL, data=payload, files=files, timeout=10)
        print(f"[Discord] status = {res.status_code}")
    except Exception as e:
        print(f"[Discord] LOI: {e}")


@app.route("/", methods=["GET"])
def home():
    # Mở http://IP_LAPTOP:5000 bằng điện thoại để kiểm tra mạng/firewall
    return "Server dang chay OK", 200


@app.route("/upload", methods=["POST"])
def upload_image():
    global last_alert

    # Nhận ảnh: hỗ trợ cả form-data lẫn raw binary (ESP32 gửi raw image/jpeg)
    if "file" in request.files:
        image_bytes = request.files["file"].read()
    else:
        image_bytes = request.get_data()

    if not image_bytes:
        print("[Upload] Khong nhan duoc du lieu anh")
        return jsonify({"status": "error", "message": "Không nhận được dữ liệu ảnh"}), 400

    # Giải mã JPEG (ảnh hỏng/thiếu dữ liệu sẽ trả về None)
    img = cv2.imdecode(np.frombuffer(image_bytes, np.uint8), cv2.IMREAD_COLOR)
    if img is None:
        print("[Upload] Anh bi hong, bo qua")
        return jsonify({"status": "error", "message": "Ảnh JPEG bị hỏng"}), 400

    with state_lock:
        # --- Bước 1: phát hiện chuyển động ---
        moved, ratio = detect_motion(img)
        print(f"[Upload] {len(image_bytes)} bytes | thay doi: {ratio*100:.2f}% | "
              f"{'CO chuyen dong' if moved else 'khong chuyen dong'}")

        if not moved:
            # Không có chuyển động thì bỏ qua, không tốn công chạy YOLO
            return jsonify({"status": "no_motion",
                            "motion": round(ratio, 4),
                            "person_detected": 0}), 200

        # --- Bước 2: có chuyển động mới chạy AI nhận dạng người ---
        filename = f"cam_{int(time.time())}.jpg"
        filepath = os.path.join(SAVE_DIR, filename)
        with open(filepath, "wb") as f:
            f.write(image_bytes)

        results = model.predict(source=img, classes=[0], conf=CONFIDENCE, verbose=False)
        person_count = len(results[0].boxes)
        print(f"[AI] thay {person_count} nguoi")

        status = "motion_no_person"

        if person_count > 0:
            if time.time() - last_alert > COOLDOWN:
                last_alert = time.time()
                annotated_path = os.path.join(SAVE_DIR, f"box_{filename}")
                results[0].save(filename=annotated_path)
                threading.Thread(
                    target=send_discord_alert,
                    args=(annotated_path, person_count),
                    daemon=True,
                ).start()
                status = "alert_queued"
            else:
                status = "cooldown"
        elif not KEEP_ALL_IMAGES:
            os.remove(filepath)

    return jsonify({"status": status,
                    "motion": round(ratio, 4),
                    "person_detected": person_count}), 200


if __name__ == "__main__":
    # host 0.0.0.0 để ESP32 trong cùng WiFi gọi vào được
    app.run(host="0.0.0.0", port=5000, debug=False)
