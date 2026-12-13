#pragma once

#include <stddef.h>
#include <stdint.h>

// CRC-8 used by the Sensirion SHT3x: poly 0x31, init 0xFF, no reflection.
// Datasheet example: 0xBE 0xEF -> 0x92.
inline uint8_t sht3x_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFF;
    while (len--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++)
            crc = crc & 0x80 ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
}

// Raw 16-bit readings to physical units, from the datasheet
inline float sht3x_temp_c(uint16_t raw) { return -45.0f + 175.0f * raw / 65535.0f; }
inline float sht3x_rh(uint16_t raw) { return 100.0f * raw / 65535.0f; }
