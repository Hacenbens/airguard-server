#pragma once

// Your Wi-Fi network (2.4 GHz)
#define WIFI_SSID     "hoho"
#define WIFI_PASSWORD "houssem2"

// LilyGO mDNS / local endpoint on the same Wi-Fi
#define LILYGO_VIS_URL "http://airguard-lilygo.local:8080/vis"

// AirGuard server URL (your PC IP on 'hoho')
#define SERVER_URL     "http://10.116.120.224:8000/api/v1/vision/detect"

// Must match DEVICE_API_KEY in airguard-server/.env
#define DEVICE_API_KEY "k_3aVRulcP1EDaPnqG_-OMXv6Z4HByb9"
#define DEVICE_ID      "totem1"
