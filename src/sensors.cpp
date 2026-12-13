#include <WiFi.h>
#include <Wire.h>
#include <math.h>

#include "node.h"
#include "sht3x_crc.h"

static constexpr uint8_t SHT3X_ADDR = 0x44;

void sensors_begin()
{
    Wire.begin(PIN_SDA, PIN_SCL, 100000);
    analogSetPinAttenuation(PIN_ANALOG, ADC_11db);   // ~0..3.1 V range
}

// Single-shot, high repeatability, no clock stretching (0x2400).
// Returns false if the sensor is missing or a CRC doesn't match.
static bool sht3x_read(float &temp, float &rh)
{
    Wire.beginTransmission(SHT3X_ADDR);
    Wire.write(0x24);
    Wire.write(0x00);
    if (Wire.endTransmission() != 0)
        return false;

    delay(16);                          // max conversion time is 15.5 ms
    if (Wire.requestFrom(SHT3X_ADDR, (uint8_t)6) != 6)
        return false;

    uint8_t b[6];
    for (auto &x : b)
        x = Wire.read();
    if (sht3x_crc8(b, 2) != b[2] || sht3x_crc8(b + 3, 2) != b[5])
        return false;

    temp = sht3x_temp_c(b[0] << 8 | b[1]);
    rh = sht3x_rh(b[3] << 8 | b[4]);
    return true;
}

Reading sensors_read()
{
    Reading r = {};
    time_t now = time(nullptr);
    r.epoch = now > 1700000000 ? (uint32_t)now : 0;   // 0 until SNTP has set the clock
    r.uptime_s = millis() / 1000;

    if (!sht3x_read(r.temp_c, r.rh)) {
        r.temp_c = r.rh = NAN;
        Locked l;
        g_status.sensor_errors++;
    }

    // analogReadMilliVolts uses the chip's eFuse calibration
    uint32_t sum = 0;
    for (int i = 0; i < 16; i++)
        sum += analogReadMilliVolts(PIN_ANALOG);
    r.analog_mv = sum / 16;

    r.rssi = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
    return r;
}
