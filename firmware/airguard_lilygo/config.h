#pragma once

// --- LilyGO T-SIM A7670E Built-in Modem & Battery Pins ---
#define MODEM_TX_PIN       26
#define MODEM_RX_PIN       27
#define MODEM_PWRKEY_PIN   4
#define MODEM_POWER_PIN    12   // Board power enable (if applicable)
#define MODEM_BAUD         115200
#define BAT_ADC_PIN        35   // Built-in 18650 voltage divider (2:1)

// --- 4G LTE & Public Server Configuration ---
#define ENABLE_4G_TELEMETRY true
#define CELLULAR_APN        "internet" // e.g. "mobilis", "djezzy", "ooredoo", "internet"
#define PUBLIC_SERVER_URL   "https://your-server-url/api/v1/devices/totem1/telemetry"
#define DEVICE_API_KEY      "k_3aVRulcP1EDaPnqG_-OMXv6Z4HByb9"
#define DEVICE_ID           "totem1"

// --- GPS (A7670E built-in GNSS) ---
#define ENABLE_GPS          true
#define GPS_POLL_INTERVAL_MS 10000

// --- MQ-2 Flying-Fish Gas Sensor ---
// VCC -> 5V, GND -> GND, AO -> GPIO 34, DO -> GPIO 33
#define MQ2_AO_PIN         34
#define MQ2_DO_PIN         33
#define USE_MQ2_DO         true
#define GAS_FILTRATION_THRESHOLD  1500
#define GAS_ALERT_THRESHOLD       2600

// --- Wi-Fi Network ('hoho') + Backup SoftAP ---
#define STA_SSID           "hoho"
#define STA_PASSWORD       "houssem2"
#define WIFI_SERVER_URL    "http://10.116.120.224:8000/api/v1/devices/totem1/telemetry"
#define AP_SSID            "AirGuard_AP"
#define AP_PASSWORD        "airguard1234"
#define LILYGO_HTTP_PORT   8080
#define CAM_UART_RX_PIN    22
#define CAM_UART_BAUD      115200

// --- 12V Fan via Relay (GPIO 32) ---
#define FAN_PWM_PIN           32
#define FAN_USE_RELAY         true
#define FAN_RELAY_ACTIVE_LOW  true   // true for most optocoupler relays (IN=LOW -> ON), false for Active-HIGH
#define FAN_PWM_FREQ          25000
#define FAN_PWM_RES           8
#define FAN_PCT_VEILLE        0
#define FAN_PCT_FILTRATION    100
#define FAN_PCT_ALERTE        100

// --- Status LEDs (conflict-free GPIOs) ---
#define LED_GREEN_PIN      14   // veille
#define LED_ORANGE_PIN     15   // filtration
#define LED_RED_PIN        2    // alerte

// --- Battery thresholds (Li-Ion 18650) ---
#define BAT_MIN_V          3.20f
#define BAT_MAX_V          4.20f
#define BAT_CRITICAL_V     3.30f

#define VISION_TIMEOUT_MS     5000
#define CONTROL_INTERVAL_MS   500
#define TELEMETRY_INTERVAL_MS 5000
