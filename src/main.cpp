/*
 * AtmosMonitor ESP32 sensor node
 *
 * Hardware: ESP32 DevKit + Plantower PMS5003 (PM1.0/PM2.5/PM10) + DHT22 (temperature/humidity)
 *
 * Every report interval the node:
 *   1. wakes the PMS5003, waits for the fan to stabilise, takes a reading, puts it back to sleep;
 *   2. reads the DHT22;
 *   3. timestamps the sample (NTP/UTC) and appends it to a ring buffer;
 *   4. uploads the whole buffer as one batch to POST /api/v1/telemetry.
 * Samples stay buffered while Wi-Fi or the server is unavailable; the server upserts on
 * (device, recorded_at), so retries never create duplicates.
 */

#include <Arduino.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <HTTPClient.h>
#include <PMS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#if __has_include("config.h")
#include "config.h"
#else
#error "Missing include/config.h — copy include/config.example.h to include/config.h and edit it."
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "dev"
#endif

struct Sample {
    time_t recordedAt;
    float pm1_0, pm2_5, pm10;
    float temperature, humidity;
    int rssi;
};

static PMS pms(Serial2);
static DHT dht(DHT_PIN, DHT_TYPE);

static Sample buffer[BUFFER_CAPACITY];
static size_t bufferHead = 0;   // index of oldest sample
static size_t bufferCount = 0;

static uint32_t reportIntervalS = DEFAULT_REPORT_INTERVAL_S;
static bool tokenRejected = false;

// ---------------------------------------------------------------------------
// Connectivity
// ---------------------------------------------------------------------------

static bool ensureWifi(uint32_t timeoutMs = 15000) {
    if (WiFi.status() == WL_CONNECTED) return true;

    Serial.printf("[wifi] connecting to %s", WIFI_SSID);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    const uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        delay(500);
        Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[wifi] connection failed");
        return false;
    }
    Serial.printf("[wifi] connected, IP %s, RSSI %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    return true;
}

static bool syncClock(uint32_t timeoutMs = 10000) {
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    const uint32_t start = millis();
    while (time(nullptr) < 1700000000 && millis() - start < timeoutMs) delay(250);
    const bool ok = time(nullptr) >= 1700000000;
    Serial.printf("[ntp] %s\n", ok ? "time synchronised" : "sync failed (server time will be used)");
    return ok;
}

static bool clockValid() { return time(nullptr) >= 1700000000; }

// ---------------------------------------------------------------------------
// Sensors
// ---------------------------------------------------------------------------

static bool readParticulates(float &pm1, float &pm25, float &pm10) {
    PMS::DATA data;
    pms.wakeUp();
    delay(PMS_WARMUP_MS);
    pms.requestRead();
    const bool ok = pms.readUntil(data, 2000);
    pms.sleep();

    if (!ok) {
        Serial.println("[pms] no data");
        return false;
    }
    pm1 = data.PM_AE_UG_1_0;
    pm25 = data.PM_AE_UG_2_5;
    pm10 = data.PM_AE_UG_10_0;
    return true;
}

static void takeSample() {
    Sample s{};
    s.recordedAt = clockValid() ? time(nullptr) : 0;
    s.rssi = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;

    if (!readParticulates(s.pm1_0, s.pm2_5, s.pm10)) {
        s.pm1_0 = s.pm2_5 = s.pm10 = NAN;
    }
    s.temperature = dht.readTemperature();
    s.humidity = dht.readHumidity();

    if (isnan(s.pm2_5) && isnan(s.temperature)) {
        Serial.println("[sample] all sensors failed, skipping");
        return;
    }

    // Ring buffer: overwrite the oldest sample when full.
    const size_t index = (bufferHead + bufferCount) % BUFFER_CAPACITY;
    buffer[index] = s;
    if (bufferCount < BUFFER_CAPACITY) {
        bufferCount++;
    } else {
        bufferHead = (bufferHead + 1) % BUFFER_CAPACITY;
    }

    Serial.printf("[sample] PM2.5=%.1f PM10=%.1f T=%.1f RH=%.0f (buffered: %u)\n", s.pm2_5, s.pm10, s.temperature, s.humidity, (unsigned)bufferCount);
}

// ---------------------------------------------------------------------------
// Upload
// ---------------------------------------------------------------------------

static void addMetric(JsonObject obj, const char *key, float value, int decimals = 1) {
    if (!isnan(value)) obj[key] = serialized(String(value, decimals));
}

static String buildPayload() {
    JsonDocument doc;
    doc["firmware"] = FIRMWARE_VERSION;
    JsonArray readings = doc["readings"].to<JsonArray>();

    for (size_t i = 0; i < bufferCount; i++) {
        const Sample &s = buffer[(bufferHead + i) % BUFFER_CAPACITY];
        JsonObject r = readings.add<JsonObject>();

        if (s.recordedAt > 0) {
            char ts[25];
            strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", gmtime(&s.recordedAt));
            r["recorded_at"] = ts;
        }
        addMetric(r, "pm1_0", s.pm1_0);
        addMetric(r, "pm2_5", s.pm2_5);
        addMetric(r, "pm10", s.pm10);
        addMetric(r, "temperature", s.temperature);
        addMetric(r, "humidity", s.humidity, 0);
        if (s.rssi != 0) r["rssi"] = s.rssi;
    }

    String out;
    serializeJson(doc, out);
    return out;
}

static void upload() {
    if (bufferCount == 0 || tokenRejected || !ensureWifi()) return;

    const String url = ATMOS_API_URL;
    const bool https = url.startsWith("https://");

    WiFiClient plain;
    WiFiClientSecure secure;
    if (https) {
        if (strlen(ATMOS_ROOT_CA) > 0) secure.setCACert(ATMOS_ROOT_CA);
        else secure.setInsecure();
    }

    HTTPClient http;
    http.setTimeout(10000);
    if (!http.begin(https ? static_cast<WiFiClient &>(secure) : plain, url)) {
        Serial.println("[http] invalid URL");
        return;
    }
    http.addHeader("Content-Type", "application/json");
    http.addHeader("Accept", "application/json");
    http.addHeader("Authorization", String("Bearer ") + ATMOS_API_TOKEN);
    http.addHeader("X-Firmware-Version", FIRMWARE_VERSION);

    const int status = http.POST(buildPayload());
    const String body = http.getString();
    http.end();

    if (status == 202) {
        JsonDocument res;
        if (!deserializeJson(res, body)) {
            const uint32_t interval = res["report_interval_seconds"] | DEFAULT_REPORT_INTERVAL_S;
            if (interval >= 10 && interval <= 3600) reportIntervalS = interval;
            Serial.printf("[http] accepted %d reading(s); next in %us\n", res["accepted"].as<int>(), (unsigned)reportIntervalS);
        }
        bufferHead = bufferCount = 0;
    } else if (status == 401) {
        Serial.println("[http] 401 — token invalid or revoked. Update ATMOS_API_TOKEN and reflash.");
        tokenRejected = true;
    } else if (status == 422) {
        // Validation failure would repeat forever; drop the batch.
        Serial.printf("[http] 422 — batch rejected, discarding: %s\n", body.c_str());
        bufferHead = bufferCount = 0;
    } else {
        Serial.printf("[http] upload failed (%d); keeping %u reading(s) buffered\n", status, (unsigned)bufferCount);
    }
}

// ---------------------------------------------------------------------------

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.printf("\nAtmosMonitor node, firmware %s\n", FIRMWARE_VERSION);

    Serial2.begin(9600, SERIAL_8N1, PMS_RX_PIN, PMS_TX_PIN);
    pms.passiveMode();
    pms.sleep();
    dht.begin();

    if (ensureWifi()) syncClock();
}

void loop() {
    const uint32_t cycleStart = millis();

    if (!clockValid() && WiFi.status() == WL_CONNECTED) syncClock(3000);

    takeSample();
    upload();

    const uint32_t elapsed = millis() - cycleStart;
    const uint32_t intervalMs = reportIntervalS * 1000UL;
    if (elapsed < intervalMs) delay(intervalMs - elapsed);
}
