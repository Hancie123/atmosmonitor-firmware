# AtmosMonitor ESP32 node

Firmware for an outdoor air-quality node that reports to the AtmosMonitor telemetry API.

## Hardware

| Part | Purpose |
|---|---|
| ESP32 DevKit (ESP32-WROOM-32) | MCU + Wi-Fi |
| Plantower PMS5003 | PM1.0 / PM2.5 / PM10 (laser scattering) |
| DHT22 (AM2302) | Temperature / humidity |
| 5 V supply ≥ 1 A | PMS5003 fan needs 5 V |

### Wiring

| PMS5003 | ESP32 |
|---|---|
| VCC (pin 1) | 5V / VIN |
| GND (pin 2) | GND |
| TX (pin 5) | GPIO 16 (RX2) |
| RX (pin 4) | GPIO 17 (TX2) |

| DHT22 | ESP32 |
|---|---|
| VCC | 3V3 |
| DATA | GPIO 4 (10 kΩ pull-up to 3V3) |
| GND | GND |

Pins are configurable in `include/config.h`.

## Setup

1. **Register the device:** Admin panel → *Devices* → *Register a device*, or run
   `php artisan atmos:device:create "Rooftop node" --location=1`. Copy the token, which is shown only once.
2. `cp include/config.example.h include/config.h`, then set Wi-Fi, `ATMOS_API_URL` and `ATMOS_API_TOKEN`.
3. Flash with [PlatformIO](https://platformio.org/): `pio run -t upload && pio device monitor`.

For local development, the server must listen on your LAN:
`php artisan serve --host=0.0.0.0 --port=8000`, and use your PC's IP in `ATMOS_API_URL`.

## Behaviour

- One sample per report interval (default 60 s). The interval can be changed centrally via `ATMOS_DEVICE_REPORT_INTERVAL`.
- PMS5003 sleeps between samples (30 s warm-up), which extends its laser and fan lifetime.
- Samples are UTC-timestamped via NTP and buffered (60 by default) while offline, then sent as one batch.
- Server responses:
  - `202`: buffer cleared.
  - `401`: uploads stop until the token is replaced.
  - `422`: the batch is discarded.
  - Anything else: retried next cycle.

## API contract

```http
POST /api/v1/telemetry
Authorization: Bearer atm_…
Content-Type: application/json

{"firmware":"1.0.0","readings":[{"recorded_at":"2026-11-30T05:00:00Z","pm1_0":8.1,"pm2_5":12.4,"pm10":19.0,"temperature":21.5,"humidity":55,"rssi":-61}]}
```

Optional metrics are also accepted: `co2` (ppm), `tvoc` (ppb) and `pressure` (hPa), for nodes with SCD4x / SGP30 / BME280 sensors.

## Related repositories

| Repository | Purpose |
|---|---|
| [atmosmonitor](https://github.com/Hancie123/atmosmonitor) | Laravel backend: issues device tokens (Admin → Devices) |
| [atmosmonitor-services](https://github.com/Hancie123/atmosmonitor-services) | Gateway and ingestion service that receive this firmware's telemetry |
| [atmosmonitor-frontend](https://github.com/Hancie123/atmosmonitor-frontend) | React SPA (public site and admin panel) |
| [atmosmonitor-infra](https://github.com/Hancie123/atmosmonitor-infra) | Kubernetes deployment on Azure (AKS). Point `ATMOS_API_URL` at the deployed gateway |
