#include "core_network.h"
#include "core_config.h"
#include "core_context.h"
#include "core_helpers.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <PubSubClient.h>

extern WiFiClient espClient;
extern PubSubClient mqttClient;

extern void OnDataRecv(const uint8_t *mac, const uint8_t *data, int len);

// =============================================================================
// WIFI
// =============================================================================
void connectWiFi()
{
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.print("[WIFI] Menghubungkan");
    int attempt = 0;
    while (WiFi.status() != WL_CONNECTED && attempt < 20)
    {
        delay(500);
        Serial.print(".");
        attempt++;
    }
    if (WiFi.status() != WL_CONNECTED)
    {
        Serial.println("\n[WIFI] Gagal terhubung — restart");
        esp_restart();
    }
    Serial.println("\n[WIFI] Terhubung: " + WiFi.localIP().toString());
}

// =============================================================================
// MQTT
// =============================================================================
void reconnectMQTT()
{
    while (!mqttClient.connected())
    {
        Serial.print("[MQTT] Menghubungkan...");
        if (mqttClient.connect("CoreNode"))
        {
            Serial.println(" OK");
            mqttClient.subscribe(TOPIC_TRIGGER);
            mqttClient.publish(TOPIC_STATUS, "{\"status\":\"Core Online\"}");
        }
        else
        {
            Serial.printf(" Gagal (rc=%d), coba 5s\n", mqttClient.state());
            delay(5000);
        }
    }
}

// =============================================================================
// DOWNLOAD FIRMWARE
// =============================================================================
bool downloadFirmware(const char *url)
{
    mqttClient.publish(TOPIC_STATUS, "{\"status\":\"Downloading...\"}");
    Serial.printf("[CORE] Download: %s\n", url);

    HTTPClient http;
    http.begin(url);
    if (http.GET() != HTTP_CODE_OK)
    {
        http.end();
        return false;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0)
    {
        Serial.println("[CORE] Content-Length tidak valid!");
        http.end();
        return false;
    }

    File f = LittleFS.open("/update.bin", "w");
    if (!f)
    {
        http.end();
        return false;
    }

    WiFiClient &stream = http.getStream();
    distrib.fileSize = (size_t)contentLength;
    distrib.totalChunks = (distrib.fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE;

    uint8_t buf[512];
    int remaining = distrib.fileSize;
    while (http.connected() && remaining > 0)
    {
        size_t avail = stream.available();
        if (avail)
        {
            int n = stream.readBytes(buf, min((int)avail, (int)sizeof(buf)));
            f.write(buf, n);
            remaining -= n;
        }
        delay(1);
    }
    f.close();
    http.end();
    distrib.t_downloadDone = millis();
    Serial.printf("[CORE] Download selesai. %d bytes, %d chunks\n",
                  distrib.fileSize, distrib.totalChunks);
    return true;
}

// =============================================================================
// INIT ESP-NOW
// =============================================================================
void initESPNow()
{
    delay(500);
    mqttClient.disconnect();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    delay(500);
    WiFi.mode(WIFI_STA);
    esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
    WiFi.macAddress(coreSelfMac);

    if (esp_now_init() != ESP_OK)
    {
        Serial.println("[CORE] ESP-NOW init gagal — restart");
        esp_restart();
    }
    esp_now_register_recv_cb(OnDataRecv);

    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, broadcastAddr, 6);
    peer.channel = WIFI_CHANNEL;
    esp_now_add_peer(&peer);
}

// =============================================================================
// MQTT CALLBACK
// =============================================================================
void mqttCallback(char *topic, byte *payload, unsigned int length)
{
    JsonDocument doc;
    if (deserializeJson(doc, payload, length))
        return;
    const char *version = doc["version"];
    const char *url = doc["url"];
    if (!version || !url)
        return;

    Serial.printf("[MQTT] Trigger: v%s\n", version);

    if (!isNewerVersion(version, lastDistributedVersion))
    {
        Serial.printf("[CORE] v%s tidak lebih baru — skip\n", version);
        mqttClient.publish(TOPIC_STATUS, "{\"status\":\"Version not newer, skipped.\"}");
        return;
    }

    distrib.t_triggerReceived = millis();
    distrib.version = String(version);
    distrib.firmwareUrl = String(url);

    bool skipped = checkSessionRecovery(version);
    if (!skipped)
    {
        if (!downloadFirmware(url))
            return;
    }
    else
    {
        distrib.t_downloadDone = millis();
    }

    saveSession();
    mqttClient.publish(TOPIC_STATUS, "{\"status\":\"Switching to ESP-NOW.\"}");
    distrib.currentChunk = 0;
    distrib.espnowStartTime = millis();
    initESPNow();
    currentState = MODE_MANIFEST_ANNOUNCE;
    Serial.println("\n[STATE] MODE_MANIFEST_ANNOUNCE");
}