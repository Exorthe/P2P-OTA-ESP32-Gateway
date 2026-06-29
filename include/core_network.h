#pragma once
#include <Arduino.h>
// =============================================================================
// DEKLARASI FUNGSI NETWORK
// =============================================================================

// Hubungkan ke WiFi — restart jika gagal setelah 20 percobaan
void connectWiFi();

// Hubungkan/reconnect ke broker MQTT
void reconnectMQTT();

// Download firmware dari URL ke LittleFS
// Return true jika berhasil
bool downloadFirmware(const char *url);

// Inisialisasi ESP-NOW — putus WiFi, set channel, register callback
void initESPNow();

// MQTT callback — dipanggil saat trigger OTA masuk
void mqttCallback(char *topic, byte *payload, unsigned int length);