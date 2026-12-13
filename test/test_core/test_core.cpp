// Host tests for lib/core:  pio test -e native

#include <math.h>
#include <string.h>
#include <unity.h>

#include "backoff.h"
#include "node_core.h"
#include "ring_buffer.h"
#include "sht3x_crc.h"

void setUp() {}
void tearDown() {}

static void test_sht3x_crc_and_conversion()
{
    const uint8_t example[] = { 0xBE, 0xEF };            // from the datasheet
    TEST_ASSERT_EQUAL_HEX8(0x92, sht3x_crc8(example, 2));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -45.0f, sht3x_temp_c(0));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 130.0f, sht3x_temp_c(0xFFFF));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 50.0f, sht3x_rh(0x7FFF) + 0.0008f);
}

static void test_ring_buffer_drops_oldest()
{
    RingBuffer<int, 3> rb;
    for (int i = 1; i <= 5; i++)
        rb.push(i);
    TEST_ASSERT_EQUAL(3, rb.size());
    TEST_ASSERT_EQUAL(2, rb.dropped());
    TEST_ASSERT_EQUAL(3, rb.front());
    rb.pop();
    TEST_ASSERT_EQUAL(4, rb.front());
    TEST_ASSERT_EQUAL(5, rb.at(1));
}

static void test_backoff_doubles_with_jitter_and_caps()
{
    Backoff b(1000, 8000);
    TEST_ASSERT_EQUAL_UINT32(1000, b.next(32768));       // middle of the jitter range
    TEST_ASSERT_EQUAL_UINT32(2000, b.next(32768));
    TEST_ASSERT_EQUAL_UINT32(4000, b.next(32768));
    TEST_ASSERT_EQUAL_UINT32(8000, b.next(32768));
    TEST_ASSERT_EQUAL_UINT32(8000, b.next(32768));       // capped
    TEST_ASSERT_EQUAL_UINT32(6000, b.next(0));           // -25 %
    TEST_ASSERT_UINT32_WITHIN(1, 10000, b.next(65535));  // +25 %
    b.reset();
    TEST_ASSERT_EQUAL_UINT32(1000, b.next(32768));
}

static void test_reading_uses_null_not_zero()
{
    Reading r = { 0, 42, NAN, NAN, 1234, -61 };
    char out[200];
    format_reading(r, out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("{\"ts\":null,\"uptime\":42,\"temp\":null,\"rh\":null,\"analog_mv\":1234,\"rssi\":-61}", out);

    r = { 1765600000, 43, 21.456f, 48.04f, 0, -70 };
    format_reading(r, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "\"temp\":21.46"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"rh\":48"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"ts\":1765600000"));
}

static void test_mqtt_uri()
{
    MqttTarget t;
    TEST_ASSERT_TRUE(parse_mqtt_uri("mqtt://10.0.0.5:1884", t));
    TEST_ASSERT_FALSE(t.tls);
    TEST_ASSERT_EQUAL_STRING("10.0.0.5", t.host);
    TEST_ASSERT_EQUAL(1884, t.port);
    TEST_ASSERT_TRUE(parse_mqtt_uri("mqtts://broker.example.com", t));
    TEST_ASSERT_TRUE(t.tls);
    TEST_ASSERT_EQUAL(8883, t.port);
    TEST_ASSERT_FALSE(parse_mqtt_uri("http://x:1883", t));
    TEST_ASSERT_FALSE(parse_mqtt_uri("mqtt://:1883", t));
    TEST_ASSERT_FALSE(parse_mqtt_uri("mqtt://host:99999", t));
    TEST_ASSERT_FALSE(parse_mqtt_uri("mqtt://host:12ab", t));
}

static void test_config_is_all_or_nothing()
{
    NodeConfig c;
    config_defaults(c);
    char err[80];

    TEST_ASSERT_TRUE(config_apply_json(c, "{\"wifi_ssid\":\"lab\",\"wifi_pass\":\"secret123\",\"interval_s\":30}", err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("lab", c.wifi_ssid);
    TEST_ASSERT_EQUAL(30, c.interval_s);

    // one bad field: nothing changes
    TEST_ASSERT_FALSE(config_apply_json(c, "{\"wifi_ssid\":\"other\",\"interval_s\":1}", err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("lab", c.wifi_ssid);
    TEST_ASSERT_EQUAL_STRING("interval_s must be 2..3600", err);

    // empty password on the form keeps the stored one
    TEST_ASSERT_TRUE(config_apply_json(c, "{\"wifi_pass\":\"\"}", err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("secret123", c.wifi_pass);

    TEST_ASSERT_FALSE(config_apply_json(c, "{\"base_topic\":\"a/#\"}", err, sizeof err));
    TEST_ASSERT_FALSE(config_apply_json(c, "{\"mqtt_uri\":\"broker:1883\"}", err, sizeof err));
    TEST_ASSERT_FALSE(config_apply_json(c, "[1,2]", err, sizeof err));
    TEST_ASSERT_FALSE(config_apply_json(c, "{\"sleep_s\":5}", err, sizeof err));
}

static void test_config_json_hides_passwords()
{
    NodeConfig c;
    config_defaults(c);
    strcpy(c.wifi_pass, "hunter22");
    char out[400];
    config_to_json(c, out, sizeof out);
    TEST_ASSERT_NULL(strstr(out, "hunter22"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"wifi_pass_set\":true"));
}

static void test_commands()
{
    const char *j = "{\"cmd\":\"interval\",\"seconds\":60,\"id\":\"a1\"}";
    Command c = parse_command(j, strlen(j));
    TEST_ASSERT_TRUE(c.type == CommandType::SetInterval);
    TEST_ASSERT_EQUAL(60, c.interval_s);
    TEST_ASSERT_EQUAL_STRING("a1", c.id);

    j = "{\"cmd\":\"ota\",\"url\":\"http://plain.example/fw.bin\"}";
    TEST_ASSERT_TRUE(parse_command(j, strlen(j)).type == CommandType::Invalid);   // https only
    j = "{\"cmd\":\"ota\",\"url\":\"https://fw.example/node.bin\"}";
    TEST_ASSERT_TRUE(parse_command(j, strlen(j)).type == CommandType::Ota);

    j = "{\"cmd\":\"interval\",\"seconds\":1}";
    TEST_ASSERT_TRUE(parse_command(j, strlen(j)).type == CommandType::Invalid);
    j = "not json";
    TEST_ASSERT_TRUE(parse_command(j, strlen(j)).type == CommandType::Invalid);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_sht3x_crc_and_conversion);
    RUN_TEST(test_ring_buffer_drops_oldest);
    RUN_TEST(test_backoff_doubles_with_jitter_and_caps);
    RUN_TEST(test_reading_uses_null_not_zero);
    RUN_TEST(test_mqtt_uri);
    RUN_TEST(test_config_is_all_or_nothing);
    RUN_TEST(test_config_json_hides_passwords);
    RUN_TEST(test_commands);
    return UNITY_END();
}
