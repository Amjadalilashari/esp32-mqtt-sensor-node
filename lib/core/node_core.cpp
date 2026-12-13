#include "node_core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy(char *dst, size_t size, const char *src)
{
    strncpy(dst, src ? src : "", size - 1);
    dst[size - 1] = '\0';
}

static void put_float(JsonDocument &doc, const char *key, float v, int decimals)
{
    if (isnan(v)) {
        doc[key] = nullptr;
        return;
    }
    float scale = powf(10.0f, (float)decimals);
    doc[key] = roundf(v * scale) / scale;
}

size_t format_reading(const Reading &r, char *out, size_t size)
{
    JsonDocument doc;
    if (r.epoch)
        doc["ts"] = r.epoch;
    else
        doc["ts"] = nullptr;
    doc["uptime"] = r.uptime_s;
    put_float(doc, "temp", r.temp_c, 2);
    put_float(doc, "rh", r.rh, 1);
    doc["analog_mv"] = r.analog_mv;
    doc["rssi"] = r.rssi;
    return serializeJson(doc, out, size);
}

void config_defaults(NodeConfig &c)
{
    memset(&c, 0, sizeof c);
    copy(c.mqtt_uri, sizeof c.mqtt_uri, "mqtt://192.168.1.10:1883");
    copy(c.base_topic, sizeof c.base_topic, "nodes");
    c.interval_s = 10;
    c.sleep_s = 0;
    c.ha_discovery = true;
}

bool parse_mqtt_uri(const char *uri, MqttTarget &t)
{
    const char *rest;
    if (strncmp(uri, "mqtt://", 7) == 0) {
        t.tls = false;
        rest = uri + 7;
    } else if (strncmp(uri, "mqtts://", 8) == 0) {
        t.tls = true;
        rest = uri + 8;
    } else {
        return false;
    }

    const char *colon = strchr(rest, ':');
    size_t host_len = colon ? (size_t)(colon - rest) : strlen(rest);
    if (host_len == 0 || host_len >= sizeof t.host)
        return false;
    memcpy(t.host, rest, host_len);
    t.host[host_len] = '\0';

    if (colon) {
        char *end;
        long port = strtol(colon + 1, &end, 10);
        if (*end != '\0' || port < 1 || port > 65535)
            return false;
        t.port = (uint16_t)port;
    } else {
        t.port = t.tls ? 8883 : 1883;
    }
    return true;
}

static bool fail(char *err, size_t size, const char *msg)
{
    if (err && size)
        copy(err, size, msg);
    return false;
}

// copy a string field if present and short enough
static bool take_str(JsonDocument &doc, const char *key, char *dst, size_t size, char *err, size_t err_size)
{
    JsonVariant v = doc[key];
    if (v.isNull())
        return true;
    if (!v.is<const char *>())
        return fail(err, err_size, key);
    const char *s = v.as<const char *>();
    if (strlen(s) >= size)
        return fail(err, err_size, key);
    copy(dst, size, s);
    return true;
}

static bool take_secret(JsonDocument &doc, const char *key, char *dst, size_t size, char *err, size_t err_size)
{
    const char *s = doc[key] | "";
    if (strlen(s) >= size)
        return fail(err, err_size, key);
    if (*s)
        copy(dst, size, s);
    return true;
}

bool config_apply_json(NodeConfig &c, const char *json, char *err, size_t err_size)
{
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok || !doc.is<JsonObject>())
        return fail(err, err_size, "not a JSON object");

    NodeConfig n = c;   // work on a copy: all or nothing
    if (!take_str(doc, "wifi_ssid", n.wifi_ssid, sizeof n.wifi_ssid, err, err_size) ||
        !take_str(doc, "mqtt_uri", n.mqtt_uri, sizeof n.mqtt_uri, err, err_size) ||
        !take_str(doc, "mqtt_user", n.mqtt_user, sizeof n.mqtt_user, err, err_size) ||
        !take_str(doc, "base_topic", n.base_topic, sizeof n.base_topic, err, err_size))
        return false;

    // an empty password field on the form means "keep the current one"
    if (!take_secret(doc, "wifi_pass", n.wifi_pass, sizeof n.wifi_pass, err, err_size) ||
        !take_secret(doc, "mqtt_pass", n.mqtt_pass, sizeof n.mqtt_pass, err, err_size))
        return false;

    if (!doc["interval_s"].isNull()) {
        int v = doc["interval_s"] | -1;
        if (v < 2 || v > 3600)
            return fail(err, err_size, "interval_s must be 2..3600");
        n.interval_s = (uint16_t)v;
    }
    if (!doc["sleep_s"].isNull()) {
        int v = doc["sleep_s"] | -1;
        if (v != 0 && (v < 10 || v > 86400 / 2))
            return fail(err, err_size, "sleep_s must be 0 or 10..43200");
        n.sleep_s = (uint16_t)v;
    }
    if (!doc["ha_discovery"].isNull())
        n.ha_discovery = doc["ha_discovery"].as<bool>();

    MqttTarget t;
    if (!parse_mqtt_uri(n.mqtt_uri, t))
        return fail(err, err_size, "mqtt_uri must look like mqtt://host:1883");
    if (n.base_topic[0] == '\0' || strpbrk(n.base_topic, "#+ "))
        return fail(err, err_size, "base_topic can't be empty or contain # + or spaces");

    c = n;
    return true;
}

size_t config_to_json(const NodeConfig &c, char *out, size_t size)
{
    JsonDocument doc;
    doc["wifi_ssid"] = c.wifi_ssid;
    doc["wifi_pass_set"] = c.wifi_pass[0] != '\0';
    doc["mqtt_uri"] = c.mqtt_uri;
    doc["mqtt_user"] = c.mqtt_user;
    doc["mqtt_pass_set"] = c.mqtt_pass[0] != '\0';
    doc["base_topic"] = c.base_topic;
    doc["interval_s"] = c.interval_s;
    doc["sleep_s"] = c.sleep_s;
    doc["ha_discovery"] = c.ha_discovery;
    return serializeJson(doc, out, size);
}

Command parse_command(const char *json, size_t len)
{
    Command cmd = {};
    cmd.type = CommandType::Invalid;

    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok)
        return cmd;

    copy(cmd.id, sizeof cmd.id, doc["id"] | "");
    const char *name = doc["cmd"] | "";

    if (strcmp(name, "reboot") == 0) {
        cmd.type = CommandType::Reboot;
    } else if (strcmp(name, "identify") == 0) {
        cmd.type = CommandType::Identify;
    } else if (strcmp(name, "publish") == 0) {
        cmd.type = CommandType::Publish;
    } else if (strcmp(name, "interval") == 0) {
        int v = doc["seconds"] | -1;
        if (v >= 2 && v <= 3600) {
            cmd.type = CommandType::SetInterval;
            cmd.interval_s = (uint16_t)v;
        }
    } else if (strcmp(name, "ota") == 0) {
        const char *url = doc["url"] | "";
        // https only: an OTA image over plain http can be swapped on the way
        if (strncmp(url, "https://", 8) == 0 && strlen(url) < sizeof cmd.url) {
            cmd.type = CommandType::Ota;
            copy(cmd.url, sizeof cmd.url, url);
        }
    }
    return cmd;
}
