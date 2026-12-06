#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <ESPmDNS.h>
#include "config.h"

HardwareSerial ModemSerial(1);
HardwareSerial CamSerial(2);
WebServer server(LILYGO_HTTP_PORT);

enum TotemState {
  STATE_VEILLE,
  STATE_FILTRATION,
  STATE_ALERTE
};

static bool          visionOnline    = false;
static bool          cigDetected     = false;
static float         cigConfidence   = 0.0f;
static unsigned long lastVisionOkMs  = 0;

static bool          gpsValid        = false;
static double        gpsLat          = 0.0;
static double        gpsLon          = 0.0;
static bool          modemReady      = false;

static unsigned long lastControlMs   = 0;
static unsigned long lastTelemetryMs = 0;
static unsigned long lastGpsMs       = 0;
static unsigned long lastFanCmdMs    = 0;
static String fanOverride            = "auto";
static String uartBuf;

// ---------- Fan & LEDs ----------
static void initPwmFan() {
#if FAN_USE_RELAY
  pinMode(FAN_PWM_PIN, OUTPUT);
  digitalWrite(FAN_PWM_PIN, FAN_RELAY_ACTIVE_LOW ? HIGH : LOW); // start OFF
#elif defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttach(FAN_PWM_PIN, FAN_PWM_FREQ, FAN_PWM_RES);
#else
  ledcSetup(0, FAN_PWM_FREQ, FAN_PWM_RES);
  ledcAttachPin(FAN_PWM_PIN, 0);
#endif
}

static void setFanPercent(int pct) {
  pct = constrain(pct, 0, 100);
#if FAN_USE_RELAY
  bool on = (pct > 0);
  digitalWrite(FAN_PWM_PIN, on ? (FAN_RELAY_ACTIVE_LOW ? LOW : HIGH)
                               : (FAN_RELAY_ACTIVE_LOW ? HIGH : LOW));
#else
  uint32_t duty = (uint32_t)((pct * 255) / 100);
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcWrite(FAN_PWM_PIN, duty);
#else
  ledcWrite(0, duty);
#endif
#endif
}

static void setLeds(TotemState st) {
  digitalWrite(LED_GREEN_PIN,  st == STATE_VEILLE     ? HIGH : LOW);
  digitalWrite(LED_ORANGE_PIN, st == STATE_FILTRATION ? HIGH : LOW);
  digitalWrite(LED_RED_PIN,    st == STATE_ALERTE     ? HIGH : LOW);
}

static const char* stateName(TotemState st) {
  switch (st) {
    case STATE_VEILLE:     return "veille";
    case STATE_FILTRATION: return "filtration";
    case STATE_ALERTE:     return "alerte";
  }
  return "veille";
}

// ---------- Built-in Battery ----------
static float readBatteryVoltage() {
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) {
    sum += analogRead(BAT_ADC_PIN);
    delay(2);
  }
  float raw = sum / 8.0f;
  // 12-bit ADC (0-4095), 3.3V ref, 2:1 voltage divider, ~1.1 calibration
  return (raw / 4095.0f) * 3.3f * 2.0f * 1.08f;
}

static int batteryPercent(float v) {
  float pct = ((v - BAT_MIN_V) / (BAT_MAX_V - BAT_MIN_V)) * 100.0f;
  return constrain((int)pct, 0, 100);
}

// ---------- A7670E 4G & GPS AT Helpers ----------
static String sendAT(const String& cmd, uint32_t timeoutMs = 1500) {
  while (ModemSerial.available()) ModemSerial.read();
  ModemSerial.println(cmd);
  String resp;
  unsigned long start = millis();
  while ((millis() - start) < timeoutMs) {
    while (ModemSerial.available()) {
      resp += (char)ModemSerial.read();
    }
    if (resp.indexOf("OK") >= 0 || resp.indexOf("ERROR") >= 0) break;
    delay(10);
  }
  return resp;
}

static void initModem() {
  pinMode(MODEM_POWER_PIN, OUTPUT);
  digitalWrite(MODEM_POWER_PIN, HIGH);
  pinMode(MODEM_PWRKEY_PIN, OUTPUT);
  digitalWrite(MODEM_PWRKEY_PIN, LOW);
  delay(100);
  digitalWrite(MODEM_PWRKEY_PIN, HIGH);
  delay(1000);
  digitalWrite(MODEM_PWRKEY_PIN, LOW);

  ModemSerial.begin(MODEM_BAUD, SERIAL_8N1, MODEM_RX_PIN, MODEM_TX_PIN);
  delay(2000);

  for (int i = 0; i < 5; i++) {
    if (sendAT("AT", 1000).indexOf("OK") >= 0) {
      modemReady = true;
      break;
    }
    delay(500);
  }

  if (!modemReady) {
    Serial.println("[4G] Modem not responding (USB/battery power check)");
    return;
  }

  Serial.println("[4G] Modem ready");
  if (ENABLE_4G_TELEMETRY) {
    sendAT("AT+CGDCONT=1,\"IP\",\"" + String(CELLULAR_APN) + "\"", 2000);
    sendAT("AT+CGACT=1,1", 4000);
  }
  if (ENABLE_GPS) {
    sendAT("AT+CGNSSPWR=1", 2000);
    Serial.println("[GPS] GNSS powered on");
  }
}

// Parse +CGNSSINFO: <mode>,<GPS-SVs>,...,<lat>,<N/S>,<lon>,<E/W>,...
static void pollGps() {
  if (!modemReady || !ENABLE_GPS) return;
  String resp = sendAT("AT+CGNSSINFO", 1000);
  int idx = resp.indexOf("+CGNSSINFO:");
  if (idx < 0) return;

  String line = resp.substring(idx + 11);
  line.trim();
  // Quick check: empty fix starts with ",,,"
  if (line.startsWith(",,,")) {
    gpsValid = false;
    return;
  }

  // Extract comma-separated fields: lat is field 5, N/S is 6, lon is 7, E/W is 8
  String parts[12];
  int p = 0;
  int start = 0;
  for (int i = 0; i < (int)line.length() && p < 12; i++) {
    if (line[i] == ',' || line[i] == '\n') {
      parts[p++] = line.substring(start, i);
      start = i + 1;
    }
  }
  if (p >= 9 && parts[5].length() > 0 && parts[7].length() > 0) {
    gpsLat = parts[5].toDouble();
    if (parts[6] == "S") gpsLat = -gpsLat;
    gpsLon = parts[7].toDouble();
    if (parts[8] == "W") gpsLon = -gpsLon;
    gpsValid = (gpsLat != 0.0 || gpsLon != 0.0);
  }
}

static void postTelemetry4G(const String& jsonPayload) {
  if (!modemReady || !ENABLE_4G_TELEMETRY) return;
  if (String(PUBLIC_SERVER_URL).indexOf("your-server-url") >= 0) return;

  sendAT("AT+HTTPTERM", 500);
  if (sendAT("AT+HTTPINIT", 1500).indexOf("OK") < 0) return;
  sendAT("AT+HTTPPARA=\"URL\",\"" + String(PUBLIC_SERVER_URL) + "\"", 1500);
  sendAT("AT+HTTPPARA=\"CONTENT\",\"application/json\"", 1000);
  sendAT("AT+HTTPPARA=\"USERDATA\",\"X-API-Key: " + String(DEVICE_API_KEY) + "\"", 1000);

  String dataCmd = "AT+HTTPDATA=" + String(jsonPayload.length()) + ",5000";
  if (sendAT(dataCmd, 1500).indexOf("DOWNLOAD") >= 0) {
    ModemSerial.print(jsonPayload);
    delay(300);
    sendAT("AT+HTTPACTION=1", 6000);
  }
  sendAT("AT+HTTPTERM", 1000);
}

// ---------- Vision Input (Wi-Fi AP + UART Fallback) ----------
static void applyVisionUpdate(const String& status, int cig, float conf) {
  if (status == "OK") {
    visionOnline   = true;
    cigDetected    = (cig == 1);
    cigConfidence  = conf;
    lastVisionOkMs = millis();
  } else {
    visionOnline  = false;
    cigDetected   = false;
    cigConfidence = 0.0f;
  }
}

static void handleHttpVis() {
  String status = server.hasArg("status") ? server.arg("status") : "NOSRV";
  int cig       = server.hasArg("cig")    ? server.arg("cig").toInt() : 0;
  float conf    = server.hasArg("conf")   ? server.arg("conf").toFloat() : 0.0f;
  applyVisionUpdate(status, cig, conf);
  server.send(200, "application/json", "{\"ok\":true}");
}

static void handleVisionLine(const String& line) {
  if (!line.startsWith("VIS,")) return;
  int c1 = line.indexOf(',');
  int c2 = line.indexOf(',', c1 + 1);
  int c3 = line.indexOf(',', c2 + 1);
  if (c1 < 0 || c2 < 0 || c3 < 0) return;
  applyVisionUpdate(
    line.substring(c1 + 1, c2),
    line.substring(c2 + 1, c3).toInt(),
    line.substring(c3 + 1).toFloat()
  );
}

static void pollCameraUart() {
  while (CamSerial.available()) {
    char ch = (char)CamSerial.read();
    if (ch == '\n') {
      uartBuf.trim();
      if (uartBuf.length() > 0) handleVisionLine(uartBuf);
      uartBuf = "";
    } else if (ch != '\r') {
      if (uartBuf.length() < 96) uartBuf += ch;
      else uartBuf = "";
    }
  }
}

static void parseFanOverride(const String& body) {
  if (body.indexOf("\"on\"") >= 0 || body.indexOf(": \"on\"") >= 0) {
    fanOverride = "on";
  } else if (body.indexOf("\"off\"") >= 0 || body.indexOf(": \"off\"") >= 0) {
    fanOverride = "off";
  } else if (body.indexOf("\"auto\"") >= 0 || body.indexOf(": \"auto\"") >= 0) {
    fanOverride = "auto";
  }
}

static void pollFanCommand() {
  if (WiFi.status() != WL_CONNECTED) return;
  String url = String(WIFI_SERVER_URL);
  url.replace("/telemetry", "/fan-command");
  HTTPClient http;
  http.setTimeout(1500);
  if (http.begin(url)) {
    int code = http.GET();
    if (code == 200) {
      parseFanOverride(http.getString());
    }
    http.end();
  }
}

void setup() {
  Serial.begin(115200);
  CamSerial.begin(CAM_UART_BAUD, SERIAL_8N1, CAM_UART_RX_PIN, -1);

  pinMode(MQ2_AO_PIN, INPUT);
  pinMode(MQ2_DO_PIN, INPUT);
  pinMode(BAT_ADC_PIN, INPUT);
  pinMode(LED_GREEN_PIN, OUTPUT);
  pinMode(LED_ORANGE_PIN, OUTPUT);
  pinMode(LED_RED_PIN, OUTPUT);

  initPwmFan();
  setFanPercent(FAN_PCT_VEILLE);
  setLeds(STATE_VEILLE);

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  WiFi.begin(STA_SSID, STA_PASSWORD);
  Serial.printf("\n[AirGuard LilyGO] Connecting to Wi-Fi '%s'", STA_SSID);
  unsigned long wStart = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - wStart) < 10000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[AirGuard LilyGO] Connected to '%s', IP: %s\n",
                  STA_SSID, WiFi.localIP().toString().c_str());
  }
  MDNS.begin("airguard-lilygo");
  Serial.printf("[AirGuard LilyGO] SoftAP '%s' IP: %s | mDNS: airguard-lilygo.local\n",
                AP_SSID, WiFi.softAPIP().toString().c_str());

  server.on("/vis", HTTP_GET, handleHttpVis);
  server.begin();

  initModem();
}

void loop() {
  server.handleClient();
  pollCameraUart();

  unsigned long now = millis();
  if (visionOnline && (now - lastVisionOkMs) > VISION_TIMEOUT_MS) {
    visionOnline  = false;
    cigDetected   = false;
    cigConfidence = 0.0f;
  }

  if ((now - lastGpsMs) >= GPS_POLL_INTERVAL_MS) {
    lastGpsMs = now;
    pollGps();
  }

  if ((now - lastFanCmdMs) >= 2000) {
    lastFanCmdMs = now;
    pollFanCommand();
  }

  if ((now - lastControlMs) >= CONTROL_INTERVAL_MS) {
    lastControlMs = now;

    int gasRaw = analogRead(MQ2_AO_PIN);
    bool mq2DigitalAlert = USE_MQ2_DO && (digitalRead(MQ2_DO_PIN) == LOW);
    float batV = readBatteryVoltage();
    int batPct = batteryPercent(batV);
    bool lowBat = (batV > 2.50f && batV < BAT_CRITICAL_V);

    TotemState nextState = STATE_VEILLE;
    if (!lowBat) {
      if ((visionOnline && cigDetected) || gasRaw >= GAS_ALERT_THRESHOLD) {
        nextState = STATE_ALERTE;
      } else if (gasRaw >= GAS_FILTRATION_THRESHOLD || mq2DigitalAlert) {
        nextState = STATE_FILTRATION;
      }
    }

    int fanPct = FAN_PCT_VEILLE;
    if (nextState == STATE_FILTRATION) fanPct = FAN_PCT_FILTRATION;
    if (nextState == STATE_ALERTE)     fanPct = FAN_PCT_ALERTE;

    if (fanOverride == "on")  fanPct = 100;
    if (fanOverride == "off") fanPct = 0;

    setFanPercent(fanPct);
    setLeds(nextState);

    if ((now - lastTelemetryMs) >= TELEMETRY_INTERVAL_MS) {
      lastTelemetryMs = now;
      const char* mode = visionOnline ? "sensors_vision" : "sensors";
      char json[320];
      snprintf(
        json, sizeof(json),
        "{\"gas_raw\":%d,\"mq2_do\":%d,\"fan_pwm\":%d,"
        "\"cigarette\":%s,\"cigarette_confidence\":%.2f,"
        "\"battery_v\":%.2f,\"battery_pct\":%d,"
        "\"gps_valid\":%s,\"lat\":%.6f,\"lon\":%.6f,"
        "\"state\":\"%s\",\"mode\":\"%s\"}",
        gasRaw, mq2DigitalAlert ? 1 : 0, fanPct,
        (visionOnline && cigDetected) ? "true" : "false", cigConfidence,
        batV, batPct,
        gpsValid ? "true" : "false", gpsLat, gpsLon,
        stateName(nextState), mode
      );
      Serial.println(json);
      if (WiFi.status() == WL_CONNECTED) {
        HTTPClient http;
        http.setTimeout(2500);
        if (http.begin(WIFI_SERVER_URL)) {
          http.addHeader("Content-Type", "application/json");
          http.addHeader("X-API-Key", DEVICE_API_KEY);
          int code = http.POST(json);
          if (code == 201) {
            parseFanOverride(http.getString());
          }
          http.end();
        }
      } else {
        postTelemetry4G(String(json));
      }
    }
  }
}
