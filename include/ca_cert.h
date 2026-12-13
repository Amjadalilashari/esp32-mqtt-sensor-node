#pragma once

// CA certificate of your broker, used when mqtt_uri starts with mqtts://.
// Paste the PEM between the quotes. Left empty, TLS connections are refused
// rather than made without checking the server.
static const char MQTT_CA_CERT[] = "";

// CA of the HTTPS server that hosts firmware images for the "ota" command.
// Empty means OTA over MQTT is refused; the web page upload still works.
static const char OTA_CA_CERT[] = "";
