#include "esp_camera.h"
#include <WiFi.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include "esp_http_server.h"

// =================== CẤU HÌNH (chỉ cần sửa phần này) ===================
const char* WIFI_SSID  = "TEN_WIFI";
const char* WIFI_PASS  = "MAT_KHAU";
const char* SERVER_URL = "IPv4_CUA_LAPTOP:5000/upload";   // IPv4 của laptop (ipconfig)

const unsigned long INTERVAL_MS = 5000;   // chụp + gửi mỗi 5 giây
const int XCLK_HZ = 20000000;             // nếu còn lỗi camera, thử hạ xuống 10000000
// =======================================================================

// AI-Thinker ESP32-CAM pinout
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

unsigned long lastCapture = 0;
volatile bool streaming = false;        // true khi đang có người xem stream
httpd_handle_t streamServer = NULL;

// ---------------------------------------------------------------------
bool initCamera() {
  camera_config_t config = {};   // khởi tạo toàn bộ = 0 để không dính giá trị rác
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = XCLK_HZ;
  config.pixel_format = PIXFORMAT_JPEG;

  if (psramFound()) {
    config.frame_size   = FRAMESIZE_VGA;      // 640x480
    config.jpeg_quality = 12;                 // số nhỏ = đẹp hơn, nặng hơn
    config.fb_count     = 2;
    config.fb_location  = CAMERA_FB_IN_PSRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;
  } else {
    config.frame_size   = FRAMESIZE_QVGA;     // 320x240
    config.jpeg_quality = 15;
    config.fb_count     = 1;
    config.fb_location  = CAMERA_FB_IN_DRAM;
    config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  }

  return esp_camera_init(&config) == ESP_OK;
}

// ---------------------------------------------------------------------
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.print("Dang ket noi WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  WiFi.setSleep(false);   // tắt ngủ WiFi cho ổn định

  unsigned long t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 20000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi OK, IP: " + WiFi.localIP().toString());
    Serial.println("Xem stream: http://" + WiFi.localIP().toString() + ":81/stream");
  } else {
    Serial.println("\nKet noi WiFi that bai (kiem tra ten/pass, WiFi phai la 2.4GHz)");
  }
}

// ---------------------------------------------------------------------
// Stream MJPEG: chạy trong task riêng của web server, nên không bị đứng khi loop() đang POST
esp_err_t streamHandler(httpd_req_t *req) {
  esp_err_t res = httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=frame");
  if (res != ESP_OK) return res;

  streaming = true;
  char header[80];

  while (res == ESP_OK) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
      delay(20);
      continue;
    }

    int n = snprintf(header, sizeof(header),
                     "\r\n--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                     (unsigned)fb->len);
    res = httpd_resp_send_chunk(req, header, n);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len);

    esp_camera_fb_return(fb);
  }

  streaming = false;     // trình duyệt đã đóng
  return res;
}

void startStreamServer() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = 81;

  httpd_uri_t uri = {};
  uri.uri = "/stream";
  uri.method = HTTP_GET;
  uri.handler = streamHandler;

  if (httpd_start(&streamServer, &cfg) == ESP_OK) {
    httpd_register_uri_handler(streamServer, &uri);
  } else {
    Serial.println("Khong mo duoc stream server");
  }
}

// ---------------------------------------------------------------------
void sendSnapshot(const uint8_t *buf, size_t len) {
  connectWiFi();
  if (WiFi.status() != WL_CONNECTED) return;

  Serial.printf("Gui anh %u bytes...\n", (unsigned)len);

  WiFiClient client;
  HTTPClient http;
  http.begin(client, SERVER_URL);
  http.setTimeout(20000);                       // chờ tối đa 20s (YOLO + Discord khá lâu)
  http.addHeader("Content-Type", "image/jpeg");

  int code = http.POST((uint8_t *)buf, len);

  if (code > 0) {
    Serial.printf("POST /upload -> %d\n", code);
    Serial.println(http.getString());
  } else {
    // -1 = khong ket noi duoc (sai IP / firewall), -11 = timeout
    Serial.printf("POST /upload LOI %d: %s\n", code, http.errorToString(code).c_str());
  }
  http.end();
}

// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== ESP32-CAM khoi dong ===");
  Serial.printf("PSRAM found: %d\n", psramFound());

  if (!initCamera()) {
    Serial.println("Init camera LOI -> khoi dong lai sau 3s");
    delay(3000);
    ESP.restart();
  }
  Serial.println("Camera OK");

  connectWiFi();
  startStreamServer();
}

// ---------------------------------------------------------------------
void loop() {
  if (millis() - lastCapture < INTERVAL_MS) {
    // Không ai xem stream thì vẫn lấy/trả frame để tránh lỗi "cam_hal: FB-OVF"
    if (!streaming) {
      camera_fb_t *fb = esp_camera_fb_get();
      if (fb) esp_camera_fb_return(fb);
    }
    delay(30);
    return;
  }

  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    delay(20);
    return;
  }

  // Copy ảnh ra vùng nhớ riêng rồi trả frame NGAY, để stream không phải chờ POST
  size_t len = fb->len;
  uint8_t *copy = (uint8_t *)(psramFound() ? ps_malloc(len) : malloc(len));
  if (copy) memcpy(copy, fb->buf, len);
  esp_camera_fb_return(fb);

  lastCapture = millis();
  if (copy) {
    sendSnapshot(copy, len);
    free(copy);
  } else {
    Serial.println("Het bo nho, bo qua anh nay");
  }
}
