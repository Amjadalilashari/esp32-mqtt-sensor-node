#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>

#include "node.h"
#include "web_assets.h"   // generated from web/ by tools/embed_web.py

static WebServer server(80);

static void send_json(int code, const char *body)
{
    server.sendHeader("Cache-Control", "no-store");
    server.send(code, "application/json", body);
}

static void serve_assets()
{
    for (const auto &a : WEB_ASSETS) {
        server.on(a.path, HTTP_GET, [&a]() {
            server.sendHeader("Content-Encoding", "gzip");
            server.sendHeader("Cache-Control", "max-age=300");
            server.send_P(200, a.type, (const char *)a.data, a.len);
        });
    }
}

static void api_status()
{
    NodeStatus s;
    {
        Locked l;
        s = g_status;
    }
    // strings like the SSID can contain anything, so let ArduinoJson do the escaping
    JsonDocument doc;
    doc["node_id"] = s.node_id;
    doc["fw"] = FW_VERSION;
    doc["ip"] = s.ip;
    doc["ap_mode"] = s.ap_mode;
    doc["wifi"] = s.wifi_up;
    doc["ssid"] = g_config.wifi_ssid;
    doc["mqtt"] = s.mqtt_up;
    doc["broker"] = g_config.mqtt_uri;
    doc["sensor_ok"] = s.sensor_ok;
    doc["mqtt_connects"] = s.mqtt_connects;
    doc["published"] = s.published;
    doc["outbox"] = s.outbox;
    doc["dropped"] = s.dropped;
    doc["sensor_errors"] = s.sensor_errors;
    doc["heap"] = ESP.getFreeHeap();
    doc["heap_min"] = ESP.getMinFreeHeap();
    doc["uptime"] = millis() / 1000;
    doc["interval_s"] = g_config.interval_s;
    doc["last_error"] = s.last_error;

    char reading[200];
    format_reading(s.last, reading, sizeof reading);
    doc["reading"] = serialized(reading);

    String body;
    serializeJson(doc, body);
    send_json(200, body.c_str());
}

// readings as compact columns: [uptime, temp, rh, mV] ...
static void api_history()
{
    String out;
    out.reserve(180 * 32);
    out = "[";
    Locked l;
    for (size_t i = 0; i < g_history.size(); i++) {
        const Reading &r = g_history.at(i);
        char row[64];
        snprintf(row, sizeof row, "%s[%lu,%s,%s,%d]", i ? "," : "", (unsigned long)r.uptime_s,
                 isnan(r.temp_c) ? "null" : String(r.temp_c, 2).c_str(),
                 isnan(r.rh) ? "null" : String(r.rh, 1).c_str(), r.analog_mv);
        out += row;
    }
    out += "]";
    send_json(200, out.c_str());
}

static void api_config_get()
{
    char body[400];
    config_to_json(g_config, body, sizeof body);
    send_json(200, body);
}

static void restart_soon()
{
    // reply first, then restart from a short-lived task
    xTaskCreate([](void *) {
        vTaskDelay(pdMS_TO_TICKS(800));
        ESP.restart();
    }, "restart", 2048, nullptr, 1, nullptr);
}

static void api_config_post()
{
    char err[80] = "";
    NodeConfig c = g_config;
    if (!config_apply_json(c, server.arg("plain").c_str(), err, sizeof err)) {
        char body[120];
        snprintf(body, sizeof body, "{\"ok\":false,\"error\":\"%s\"}", err);
        send_json(400, body);
        return;
    }
    config_save(c);
    send_json(200, "{\"ok\":true,\"restarting\":true}");
    restart_soon();
}

// firmware upload from the page: POST /api/ota with the .bin as multipart
static void ota_upload()
{
    HTTPUpload &up = server.upload();
    if (up.status == UPLOAD_FILE_START) {
        if (!Update.begin(UPDATE_SIZE_UNKNOWN))
            set_error("OTA: %s", Update.errorString());
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (Update.write(up.buf, up.currentSize) != up.currentSize)
            set_error("OTA: %s", Update.errorString());
    } else if (up.status == UPLOAD_FILE_END) {
        if (!Update.end(true))
            set_error("OTA: %s", Update.errorString());
    }
}

static void ota_done()
{
    if (Update.hasError()) {
        char body[120];
        snprintf(body, sizeof body, "{\"ok\":false,\"error\":\"%s\"}", Update.errorString());
        send_json(400, body);
        return;
    }
    send_json(200, "{\"ok\":true,\"restarting\":true}");
    restart_soon();
}

void web_begin()
{
    serve_assets();
    server.on("/api/status", HTTP_GET, api_status);
    server.on("/api/history", HTTP_GET, api_history);
    server.on("/api/config", HTTP_GET, api_config_get);
    server.on("/api/config", HTTP_POST, api_config_post);
    server.on("/api/restart", HTTP_POST, []() {
        send_json(200, "{\"ok\":true}");
        restart_soon();
    });
    server.on("/api/identify", HTTP_POST, []() {
        g_identify = true;
        send_json(200, "{\"ok\":true}");
    });
    server.on("/api/ota", HTTP_POST, ota_done, ota_upload);
    server.onNotFound([]() { server.send(404, "text/plain", "not found"); });
    server.begin();
}

void web_loop()
{
    server.handleClient();
}
