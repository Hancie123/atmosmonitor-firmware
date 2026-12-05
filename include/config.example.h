#pragma once

// Copy this file to config.h and fill in your values. config.h is git-ignored.

// ---- Wi-Fi ----------------------------------------------------------------
#define WIFI_SSID       "your-wifi-ssid"
#define WIFI_PASSWORD   "your-wifi-password"

// ---- AtmosMonitor API -------------------------------------------------------
// Shown in Admin → Devices after registering the device (token is shown once).
// Local development: use your PC's LAN IP and run `php artisan serve --host=0.0.0.0`.
#define ATMOS_API_URL   "http://192.168.1.50:8000/api/v1/telemetry"
#define ATMOS_API_TOKEN "atm_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"

// For https:// URLs, paste the server's root CA (PEM). Leave empty to skip
// certificate verification (development only — not recommended in production).
#define ATMOS_ROOT_CA   ""

// ---- Pins -------------------------------------------------------------------
#define PMS_RX_PIN      16   // ESP32 RX2  <- PMS5003 TX
#define PMS_TX_PIN      17   // ESP32 TX2  -> PMS5003 RX
#define DHT_PIN         4    // DHT22 data
#define DHT_TYPE        DHT22

// ---- Behaviour --------------------------------------------------------------
#define DEFAULT_REPORT_INTERVAL_S 60   // overridden by the server's report_interval_seconds
#define PMS_WARMUP_MS             30000 // PMS5003 needs ~30 s after wake for stable readings
#define BUFFER_CAPACITY           60    // readings kept while offline (max batch on server: 100)
