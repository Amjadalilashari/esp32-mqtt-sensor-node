// ESP32 sensor node: SHT3x temperature/humidity + one analog input,
// published over MQTT, with a local web page for status and setup.
//
// Tasks (FreeRTOS, via the Arduino core):
//   sensor  - samples every interval_s and queues the reading      (core 1)
//   net     - Wi-Fi, MQTT, outbox, commands                         (core 0)
//   loop()  - the web server and the status LED                     (core 1)

#include <WiFi.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>
#include <stdarg.h>

#include "node.h"

NodeConfig g_config;
NodeStatus g_status;
SemaphoreHandle_t g_lock;
QueueHandle_t g_readings;
RingBuffer<Reading, 180> g_history;
volatile bool g_identify;

// Survives deep sleep (not a reset). Plain arrays on purpose: a C++ object
// here would be re-constructed, and so wiped, on every wake-up.
RTC_DATA_ATTR static Reading rtc_backlog[24];
RTC_DATA_ATTR static uint8_t rtc_count;

void set_error(const char *fmt, ...)
{
    char msg[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    Serial.printf("[error] %s\n", msg);
    Locked l;
    strcpy(g_status.last_error, msg);
}

static void sensor_task(void *)
{
    esp_task_wdt_add(nullptr);
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        Reading r = sensors_read();
        {
            Locked l;
            g_status.last = r;
            g_status.sensor_ok = !isnan(r.temp_c);
            g_history.push(r);
        }
        if (xQueueSend(g_readings, &r, 0) != pdTRUE)
            set_error("reading queue full");
        // Wait for the next period in 1 s steps: the interval can be up to an
        // hour, the watchdog wants to hear from us every 30 s. Counting from
        // `last` keeps the period steady however long sampling took.
        last += pdMS_TO_TICKS(g_config.interval_s * 1000UL);
        for (;;) {
            esp_task_wdt_reset();
            int32_t left = (int32_t)(last - xTaskGetTickCount());
            if (left <= 0)
                break;
            vTaskDelay(left > (int32_t)pdMS_TO_TICKS(1000) ? pdMS_TO_TICKS(1000) : left);
        }
    }
}

static void watchdog_setup()
{
    esp_task_wdt_config_t cfg = {};
    cfg.timeout_ms = 30000;
    cfg.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&cfg) != ESP_OK)
        esp_task_wdt_init(&cfg);
}

static void start_access_point()
{
    // No Wi-Fi configured yet: open a setup network. The password is derived
    // from the MAC and printed on the serial console at boot.
    char pass[13];
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(pass, sizeof pass, "%02x%02x%02x%02x", mac[2] ^ 0x5a, mac[3], mac[4], mac[5]);
    WiFi.mode(WIFI_AP);
    WiFi.softAP(g_status.node_id, pass);
    Serial.printf("setup mode: join Wi-Fi \"%s\" (password %s), open http://192.168.4.1\n",
                  g_status.node_id, pass);
    Locked l;
    g_status.ap_mode = true;
    snprintf(g_status.ip, sizeof g_status.ip, "192.168.4.1");
}

// Battery mode: one reading per wake-up. If the broker can't be reached the
// reading waits in RTC memory and goes out with the next successful wake-up.
[[noreturn]] static void battery_cycle()
{
    Reading r = sensors_read();
    if (rtc_count < sizeof rtc_backlog / sizeof rtc_backlog[0])
        rtc_backlog[rtc_count++] = r;
    else {
        memmove(rtc_backlog, rtc_backlog + 1, sizeof rtc_backlog - sizeof r);
        rtc_backlog[rtc_count - 1] = r;
    }

    WiFi.mode(WIFI_STA);
    if (net_publish_once(rtc_backlog, rtc_count, 15000))
        rtc_count = 0;
    Serial.printf("sleeping %u s, %u reading(s) kept for later\n", g_config.sleep_s, rtc_count);
    Serial.flush();
    WiFi.mode(WIFI_OFF);
    esp_sleep_enable_timer_wakeup((uint64_t)g_config.sleep_s * 1000000ULL);
    esp_deep_sleep_start();
}

void setup()
{
    Serial.begin(115200);
    pinMode(PIN_LED, OUTPUT);
    pinMode(PIN_BOOT, INPUT_PULLUP);

    g_lock = xSemaphoreCreateMutex();
    g_readings = xQueueCreate(32, sizeof(Reading));

    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(g_status.node_id, sizeof g_status.node_id, "node-%02x%02x%02x", mac[3], mac[4], mac[5]);

    config_load(g_config);
    sensors_begin();
    Serial.printf("\n%s, firmware %s\n", g_status.node_id, FW_VERSION);

    bool configured = g_config.wifi_ssid[0] != '\0';
    bool stay_awake = digitalRead(PIN_BOOT) == LOW;   // BOOT held: skip battery mode

    if (configured && g_config.sleep_s && !stay_awake)
        battery_cycle();

    watchdog_setup();
    configTime(0, 0, "pool.ntp.org", "time.google.com");

    if (configured) {
        WiFi.mode(WIFI_STA);
        WiFi.setHostname(g_status.node_id);
        xTaskCreatePinnedToCore(net_task, "net", 8192, nullptr, 2, nullptr, 0);
    } else {
        start_access_point();
    }
    xTaskCreatePinnedToCore(sensor_task, "sensor", 4096, nullptr, 1, nullptr, 1);
    web_begin();
}

void loop()
{
    web_loop();

    // LED: fast blink while identifying, solid when MQTT is up, slow blink otherwise
    static uint32_t identify_until;
    uint32_t now = millis();
    if (g_identify) {
        g_identify = false;
        identify_until = now + 10000;
    }
    bool mqtt_up;
    {
        Locked l;
        mqtt_up = g_status.mqtt_up;
    }
    bool on;
    if (now < identify_until)
        on = (now / 100) % 2;
    else if (mqtt_up)
        on = true;
    else
        on = (now / 1000) % 2;
    digitalWrite(PIN_LED, on);

    delay(2);
}
