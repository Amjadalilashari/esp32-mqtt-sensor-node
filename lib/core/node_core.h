#pragma once

// Everything here is plain C++ plus ArduinoJson, so it builds and is
// unit-tested on a PC (pio test -e native) as well as on the ESP32.

#include <stddef.h>
#include <stdint.h>

#include <ArduinoJson.h>

struct Reading {
    uint32_t epoch;        // 0 if the clock wasn't set yet
    uint32_t uptime_s;
    float temp_c;          // NAN if no sensor
    float rh;
    int16_t analog_mv;
    int8_t rssi;
};

// Telemetry message. Missing values become null, never a made-up 0.
size_t format_reading(const Reading &r, char *out, size_t size);

struct NodeConfig {
    char wifi_ssid[33];
    char wifi_pass[65];
    char mqtt_uri[96];     // mqtt://host:1883 or mqtts://host:8883
    char mqtt_user[33];
    char mqtt_pass[65];
    char base_topic[33];
    uint16_t interval_s;   // sample period
    uint16_t sleep_s;      // 0 = always on; >0 = deep sleep between readings
    bool ha_discovery;
};

void config_defaults(NodeConfig &c);

// Apply a JSON object (from the web form or an MQTT command) on top of `c`.
// Unknown keys are ignored, bad values rejected with a message; on error `c`
// is left untouched.
bool config_apply_json(NodeConfig &c, const char *json, char *err, size_t err_size);

// Settings as JSON for the web page. Passwords are never sent back.
size_t config_to_json(const NodeConfig &c, char *out, size_t size);

struct MqttTarget {
    bool tls;
    char host[64];
    uint16_t port;
};

bool parse_mqtt_uri(const char *uri, MqttTarget &t);

enum class CommandType { Invalid, Reboot, SetInterval, Identify, Ota, Publish };

struct Command {
    CommandType type;
    uint16_t interval_s;
    char url[160];
    char id[24];           // echoed in the ack so the sender can match it up
};

Command parse_command(const char *json, size_t len);
