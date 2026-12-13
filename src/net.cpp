#include <HTTPUpdate.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>

#include "backoff.h"
#include "ca_cert.h"
#include "node.h"

static WiFiClient plain;
static WiFiClientSecure secure;
static PubSubClient mqtt;
static MqttTarget target;

static RingBuffer<Reading, 256> outbox;   // readings waiting for the broker
static Backoff wifi_backoff(2000, 60000);
static Backoff mqtt_backoff(1000, 120000);

static char topic_base[80];

static void topic(char *out, size_t size, const char *leaf)
{
    snprintf(out, size, "%s/%s", topic_base, leaf);
}

// ---- commands from <base>/<id>/cmd -----------------------------------------

static Command pending;
static volatile bool has_pending;

static void on_message(char *t, uint8_t *payload, unsigned int len)
{
    (void)t;
    pending = parse_command((const char *)payload, len);
    has_pending = true;   // handled in the task, not in the client's callback
}

static void ack(const Command &c, bool ok, const char *detail)
{
    char t[96], body[160];
    topic(t, sizeof t, "cmd/ack");
    snprintf(body, sizeof body, "{\"id\":\"%s\",\"ok\":%s,\"detail\":\"%s\"}", c.id, ok ? "true" : "false", detail);
    mqtt.publish(t, body);
}

static void run_command(const Command &c)
{
    switch (c.type) {
    case CommandType::Reboot:
        ack(c, true, "rebooting");
        mqtt.loop();
        delay(200);
        ESP.restart();
        break;
    case CommandType::SetInterval:
        g_config.interval_s = c.interval_s;
        config_save(g_config);
        ack(c, true, "interval saved");
        break;
    case CommandType::Identify:
        g_identify = true;
        ack(c, true, "blinking for 10 s");
        break;
    case CommandType::Publish: {
        Reading r = sensors_read();
        xQueueSend(g_readings, &r, 0);
        ack(c, true, "queued");
        break;
    }
    case CommandType::Ota: {
        if (OTA_CA_CERT[0] == '\0') {
            ack(c, false, "no OTA CA cert in include/ca_cert.h");
            break;
        }
        ack(c, true, "starting OTA");
        mqtt.loop();
        // the WDT would bite during a long download
        esp_task_wdt_delete(nullptr);
        WiFiClientSecure tls;
        tls.setCACert(OTA_CA_CERT);
        httpUpdate.rebootOnUpdate(true);
        HTTPUpdateResult res = httpUpdate.update(tls, c.url);
        set_error("OTA failed: %s", httpUpdate.getLastErrorString().c_str());
        ack(c, false, res == HTTP_UPDATE_NO_UPDATES ? "no update" : "failed");
        esp_task_wdt_add(nullptr);
        break;
    }
    default:
        ack(c, false, "unknown or invalid command");
    }
}

// ---- Home Assistant discovery --------------------------------------------------

static void publish_discovery()
{
    struct Entity {
        const char *key, *name, *unit, *device_class;
    };
    static const Entity entities[] = {
        { "temp", "Temperature", "°C", "temperature" },
        { "rh", "Humidity", "%", "humidity" },
        { "analog_mv", "Analog input", "mV", "voltage" },
        { "rssi", "Wi-Fi signal", "dBm", "signal_strength" },
    };
    char t[128], body[600], state[96];
    topic(state, sizeof state, "telemetry");
    for (const auto &e : entities) {
        snprintf(t, sizeof t, "homeassistant/sensor/%s_%s/config", g_status.node_id, e.key);
        snprintf(body, sizeof body,
                 "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\",\"stat_t\":\"%s\",\"unit_of_meas\":\"%s\","
                 "\"dev_cla\":\"%s\",\"stat_cla\":\"measurement\",\"val_tpl\":\"{{ value_json.%s }}\","
                 "\"avty_t\":\"%s/status\",\"dev\":{\"ids\":[\"%s\"],\"name\":\"Sensor node %s\","
                 "\"mf\":\"DIY\",\"sw\":\"%s\"}}",
                 e.name, g_status.node_id, e.key, state, e.unit, e.device_class, e.key,
                 topic_base, g_status.node_id, g_status.node_id + 5, FW_VERSION);
        mqtt.publish(t, body, true);
    }
}

// ---- connection handling -------------------------------------------------------

static bool mqtt_connect()
{
    char will[96], info_t[96], cmd[96], info[200];
    topic(will, sizeof will, "status");

    bool ok = mqtt.connect(g_status.node_id,
                           g_config.mqtt_user[0] ? g_config.mqtt_user : nullptr,
                           g_config.mqtt_user[0] ? g_config.mqtt_pass : nullptr,
                           will, 1, true, "offline", true);
    if (!ok) {
        set_error("MQTT connect failed (state %d)", mqtt.state());
        return false;
    }

    mqtt.publish(will, "online", true);
    topic(info_t, sizeof info_t, "info");
    snprintf(info, sizeof info, "{\"fw\":\"%s\",\"ip\":\"%s\",\"mac\":\"%s\",\"reset\":%d}",
             FW_VERSION, WiFi.localIP().toString().c_str(), WiFi.macAddress().c_str(),
             (int)esp_reset_reason());
    mqtt.publish(info_t, info, true);
    topic(cmd, sizeof cmd, "cmd");
    mqtt.subscribe(cmd, 1);
    if (g_config.ha_discovery)
        publish_discovery();
    return true;
}

static bool publish_reading(const Reading &r)
{
    char t[96], body[200];
    topic(t, sizeof t, "telemetry");
    format_reading(r, body, sizeof body);
    return mqtt.publish(t, body);
}

static void setup_client()
{
    snprintf(topic_base, sizeof topic_base, "%s/%s", g_config.base_topic, g_status.node_id);
    if (!parse_mqtt_uri(g_config.mqtt_uri, target)) {
        set_error("bad mqtt_uri");
        return;
    }
    if (target.tls) {
        if (MQTT_CA_CERT[0] == '\0') {
            set_error("mqtts:// needs a CA cert in include/ca_cert.h");
            target.port = 0;
            return;
        }
        secure.setCACert(MQTT_CA_CERT);
        mqtt.setClient(secure);
    } else {
        mqtt.setClient(plain);
    }
    mqtt.setServer(target.host, target.port);
    mqtt.setBufferSize(768);
    mqtt.setKeepAlive(30);
    mqtt.setCallback(on_message);
}

void net_task(void *)
{
    esp_task_wdt_add(nullptr);
    setup_client();

    uint32_t wifi_retry_at = 0, mqtt_retry_at = 0;
    bool was_mqtt = false;

    for (;;) {
        esp_task_wdt_reset();
        uint32_t now = millis();
        bool wifi = WiFi.status() == WL_CONNECTED;

        if (!wifi && now >= wifi_retry_at) {
            WiFi.disconnect();
            WiFi.begin(g_config.wifi_ssid, g_config.wifi_pass);
            wifi_retry_at = now + wifi_backoff.next(esp_random() & 0xFFFF);
        }
        if (wifi)
            wifi_backoff.reset();

        if (wifi && !mqtt.connected() && target.port && now >= mqtt_retry_at) {
            if (mqtt_connect()) {
                mqtt_backoff.reset();
                Locked l;
                g_status.mqtt_connects++;
            } else {
                mqtt_retry_at = now + mqtt_backoff.next(esp_random() & 0xFFFF);
            }
        }
        bool up = mqtt.connected();
        if (up)
            mqtt.loop();
        if (was_mqtt && !up)
            set_error("lost the broker, buffering readings");
        was_mqtt = up;

        // new readings go to the outbox first, so the order is kept
        Reading r;
        while (xQueueReceive(g_readings, &r, 0) == pdTRUE)
            outbox.push(r);

        // drain a few at a time so one big backlog can't starve mqtt.loop()
        for (int i = 0; up && i < 10 && !outbox.empty(); i++) {
            if (!publish_reading(outbox.front()))
                break;
            outbox.pop();
            Locked l;
            g_status.published++;
        }

        if (has_pending && up) {
            has_pending = false;
            run_command(pending);
        }

        {
            Locked l;
            g_status.wifi_up = wifi;
            g_status.mqtt_up = up;
            g_status.outbox = outbox.size();
            g_status.dropped = outbox.dropped();
            snprintf(g_status.ip, sizeof g_status.ip, "%s", wifi ? WiFi.localIP().toString().c_str() : "");
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// Battery mode: connect, publish what we have, return. Called from setup().
bool net_publish_once(const Reading *readings, size_t n, uint32_t timeout_ms)
{
    setup_client();
    if (!target.port)
        return false;

    uint32_t start = millis();
    WiFi.begin(g_config.wifi_ssid, g_config.wifi_pass);
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - start > timeout_ms)
            return false;
        delay(50);
    }
    while (!mqtt_connect()) {
        if (millis() - start > timeout_ms)
            return false;
        delay(500);
    }
    bool ok = true;
    for (size_t i = 0; i < n && ok; i++)
        ok = publish_reading(readings[i]);
    // PubSubClient hands QoS 0 to the TCP stack; give it a moment before sleeping
    for (int i = 0; i < 10; i++) {
        mqtt.loop();
        delay(20);
    }
    mqtt.disconnect();
    return ok;
}
