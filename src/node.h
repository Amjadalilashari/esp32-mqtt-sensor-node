#pragma once

// Shared state between the tasks. Everything in g_status and g_history is
// protected by g_lock; the config is only written at boot or just before a
// restart, so readers don't need the lock for it.

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include "node_core.h"
#include "ring_buffer.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

static constexpr int PIN_LED = 2;
static constexpr int PIN_ANALOG = 34;   // input-only pin, ADC1 (works while Wi-Fi is on)
static constexpr int PIN_SDA = 21;
static constexpr int PIN_SCL = 22;
static constexpr int PIN_BOOT = 0;      // hold at reset to stay awake in battery mode

struct NodeStatus {
    Reading last;
    bool sensor_ok;
    bool wifi_up;
    bool mqtt_up;
    bool ap_mode;
    char ip[16];
    char node_id[20];
    uint32_t mqtt_connects;
    uint32_t published;
    uint32_t outbox;
    uint32_t dropped;
    uint32_t sensor_errors;
    char last_error[64];
};

extern NodeConfig g_config;
extern NodeStatus g_status;
extern SemaphoreHandle_t g_lock;
extern QueueHandle_t g_readings;
extern RingBuffer<Reading, 180> g_history;   // what the web page charts
extern volatile bool g_identify;

struct Locked {
    Locked() { xSemaphoreTake(g_lock, portMAX_DELAY); }
    ~Locked() { xSemaphoreGive(g_lock); }
};

void set_error(const char *fmt, ...);

// storage.cpp
void config_load(NodeConfig &c);
void config_save(const NodeConfig &c);

// sensors.cpp
void sensors_begin();
Reading sensors_read();

// net.cpp
void net_task(void *);
bool net_publish_once(const Reading *readings, size_t n, uint32_t timeout_ms);

// web.cpp
void web_begin();
void web_loop();
