#include <WiFi.h>
#include <HTTPClient.h>
#include "esp_camera.h"
#include "secrets.h"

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

// Optional UART fallback (ESP32-CAM GPIO 13 TX -> LilyGO GPIO 22 RX)
#define LILYGO_UART_TX    13
#define LILYGO_UART_BAUD  115200

#define CAPTURE_INTERVAL_MS 1500
#define HTTP_TIMEOUT_MS     4000

HardwareSerial LilySerial(2);

static bool initCamera() {
  camera_config_t config;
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
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;

  if (psramFound()) {
    config.frame_size   = FRAMESIZE_XGA; // 1024x768
    config.jpeg_quality = 12;
    config.fb_count     = 2;
  } else {
    config.frame_size   = FRAMESIZE_SVGA;
    config.jpeg_quality = 14;
    config.fb_count     = 1;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[CAM] Init failed: 0x%x\n", err);
    return false;
  }
  return true;
}

static void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("[WIFI] Connecting to %s", WIFI_SSID);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < 10000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[WIFI] Connected, IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("[WIFI] Connection failed");
  }
}

static void notifyLilyGo(const char* status, int cigarette, float confidence) {
  // 1. UART fallback
  char line[48];
  snprintf(line, sizeof(line), "VIS,%s,%d,%.2f\n", status, cigarette, confidence);
  LilySerial.print(line);

  // 2. Private Wi-Fi AP HTTP call to LilyGO (192.168.4.1:8080/vis)
  if (WiFi.status() == WL_CONNECTED) {
    char url[128];
    snprintf(url, sizeof(url), "%s?status=%s&cig=%d&conf=%.2f",
             LILYGO_VIS_URL, status, cigarette, confidence);
    HTTPClient lilyHttp;
    lilyHttp.setTimeout(1500);
    if (lilyHttp.begin(url)) {
      int r = lilyHttp.GET();
      lilyHttp.end();
      Serial.printf("[WiFi -> LilyGO] %s -> HTTP %d\n", url, r);
    }
  }
}

static bool parseDetectionJson(const String& json, bool& outCig, float& outConf) {
  outCig = json.indexOf("\"cigarette\":true") >= 0 || json.indexOf("\"cigarette\": true") >= 0;

  int idx = json.indexOf("\"confidence\":");
  if (idx < 0) return false;
  idx += 13;
  while (idx < (int)json.length() && json[idx] == ' ') idx++;
  outConf = json.substring(idx).toFloat();
  return true;
}

void setup() {
  Serial.begin(115200);
  LilySerial.begin(LILYGO_UART_BAUD, SERIAL_8N1, -1, LILYGO_UART_TX);
  Serial.println("\n[AirGuard CAM] Booting...");

  if (!initCamera()) {
    Serial.println("[AirGuard CAM] Camera init failed, halting.");
    while (true) {
      notifyLilyGo("NOSRV", 0, 0.0f);
      delay(1500);
    }
  }

  connectWiFi();
}

void loop() {
  unsigned long cycleStart = millis();

  if (WiFi.status() != WL_CONNECTED) {
    notifyLilyGo("NOWIFI", 0, 0.0f);
    connectWiFi();
    delay(CAPTURE_INTERVAL_MS);
    return;
  }

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("[CAM] Frame capture failed");
    notifyLilyGo("NOSRV", 0, 0.0f);
    delay(CAPTURE_INTERVAL_MS);
    return;
  }

  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (http.begin(SERVER_URL)) {
    http.addHeader("Content-Type", "image/jpeg");
    http.addHeader("X-API-Key", DEVICE_API_KEY);
    http.addHeader("X-Device-Id", DEVICE_ID);

    int code = http.POST(fb->buf, fb->len);
    esp_camera_fb_return(fb);
    fb = nullptr;

    if (code == 200) {
      String payload = http.getString();
      bool cig = false;
      float conf = 0.0f;
      if (parseDetectionJson(payload, cig, conf)) {
        notifyLilyGo("OK", cig ? 1 : 0, conf);
      } else {
        notifyLilyGo("NOSRV", 0, 0.0f);
      }
    } else {
      Serial.printf("[HTTP] Server error: %d\n", code);
      notifyLilyGo("NOSRV", 0, 0.0f);
    }
    http.end();
  } else {
    esp_camera_fb_return(fb);
    notifyLilyGo("NOSRV", 0, 0.0f);
  }

  unsigned long elapsed = millis() - cycleStart;
  if (elapsed < CAPTURE_INTERVAL_MS) {
    delay(CAPTURE_INTERVAL_MS - elapsed);
  }
}
