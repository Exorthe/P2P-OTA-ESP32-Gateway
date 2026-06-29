// main core.cpp
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <LittleFS.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <set>
#include <map>
#include <vector>
#include <algorithm>

#include "core_config.h"
#include "core_protocol.h"
#include "core_context.h"
#include "core_helpers.h"
#include "core_network.h"

// =============================================================================
// DEFINISI VARIABEL GLOBAL
// =============================================================================
CoreState currentState = MODE_INTERNET;
DistribContext distrib;
String lastDistributedVersion = "0.0.0";
uint8_t broadcastAddr[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
uint8_t coreSelfMac[6] = {0};
QueueHandle_t replyQueue = nullptr;
Preferences preferences;

WiFiClient espClient;
PubSubClient mqttClient(espClient);

// =============================================================================
// CALLBACK ESP-NOW
// =============================================================================
void OnDataRecv(const uint8_t *mac, const uint8_t *data, int len)
{
    if (len < 1)
        return;
    uint8_t type = data[0];

    // --- MsgRegister (type 2) ---
    if (type == 2 && len == sizeof(MsgRegister))
    {
        MsgRegister reg;
        memcpy(&reg, data, sizeof(MsgRegister));
        String macStr = macToString(reg.mac);

        if (distrib.registeredNodes.find(macStr) ==
            distrib.registeredNodes.end())
        {
            distrib.registeredNodes.insert(macStr);
            addPeerIfNew(reg.mac);

            if (currentState == MODE_MANIFEST_ANNOUNCE)
            {
                PeerMac p;
                memcpy(p.mac, reg.mac, 6);
                distrib.activePeers.push_back(p);
                Serial.printf("[CORE] Node register: %s (total: %d)\n",
                              macStr.c_str(),
                              distrib.registeredNodes.size());
            }
            else
            {
                distrib.lateJoinNodes.insert(macStr);
                Serial.printf("[CORE] Late join: %s\n", macStr.c_str());
            }
        }
    }

    // --- MsgRequestP2P (type 4) ---
    else if (type == 4 && len == sizeof(MsgRequestP2P))
    {
        MsgRequestP2P req;
        memcpy(&req, data, sizeof(MsgRequestP2P));
        PendingReply rep;
        memcpy(rep.mac, req.requesterMac, 6);
        rep.chunkIndex = req.chunkIndex;
        xQueueSendFromISR(replyQueue, &rep, nullptr);
    }

    // --- MsgSuccess (type 6) ---
    else if (type == 6 && len == sizeof(MsgSuccess))
    {
        MsgSuccess success;
        memcpy(&success, data, sizeof(MsgSuccess));
        processSuccess(success.mac,
                       success.chunksFromCore,
                       success.chunksFromPeer);

#if CONVENTIONAL_OTA
        distrib.convWaitingSuccess = false;
        Serial.printf("[CONV] MsgSuccess dari %s — lanjut ke node berikutnya\n",
                      macToString(success.mac).c_str());
#endif
    }

    // --- MsgFail (type 7) ---
    else if (type == 7 && len == sizeof(MsgFail))
    {
        MsgFail fail;
        memcpy(&fail, data, sizeof(MsgFail));
        processFail(fail.mac, fail.reason);

#if CONVENTIONAL_OTA
        distrib.convWaitingSuccess = false;
        Serial.printf("[CONV] MsgFail dari %s — lanjut ke node berikutnya\n",
                      macToString(fail.mac).c_str());
#endif
    }

    // --- MsgRelayReport (type 8) ---
    else if (type == 8 && len == sizeof(MsgRelayReport))
    {
        MsgRelayReport relay;
        memcpy(&relay, data, sizeof(MsgRelayReport));
        String original = macToString(relay.originalMac);
        Serial.printf("[CORE] RelayReport via %s for %s type=%d\n",
                      macToString(relay.relayerMac).c_str(),
                      original.c_str(), relay.reportType);

        if (distrib.registeredNodes.find(original) ==
            distrib.registeredNodes.end())
        {
            distrib.registeredNodes.insert(original);
            distrib.lateJoinNodes.insert(original);
        }

        if (relay.reportType == 6)
            processSuccess(relay.originalMac,
                           relay.chunksFromCore,
                           relay.chunksFromPeer);
        else if (relay.reportType == 7)
            processFail(relay.originalMac, relay.reason);
        else if (relay.reportType == 9)
            processReady(relay.originalMac);
    }

    // --- MsgReady (type 9) ---
    else if (type == 9 && len == sizeof(MsgReady))
    {
        MsgReady ready;
        memcpy(&ready, data, sizeof(MsgReady));
        processReady(ready.mac);
    }
}

// =============================================================================
// TASK: REPLY CHUNK — Core 0, priority 2
// =============================================================================
void TaskReplyChunk(void *pvParameters)
{
    PendingReply rep;
    for (;;)
    {
        if (xQueueReceive(replyQueue, &rep, portMAX_DELAY) == pdPASS)
        {
            sendChunkFromFile(rep.mac, rep.chunkIndex);
            vTaskDelay(5 / portTICK_PERIOD_MS);
        }
    }
}

// =============================================================================
// TASK: MAIN STATE MACHINE — Core 1
// =============================================================================
void TaskMain(void *pvParameters)
{
    if (!LittleFS.begin(true))
    {
        Serial.println("[FS] LittleFS gagal!");
        esp_restart();
    }

    preferences.begin("ota", true);
    lastDistributedVersion = preferences.getString("lastVer", "0.0.0");
    preferences.end();
    Serial.printf("[CORE] lastDistributedVersion: %s\n",
                  lastDistributedVersion.c_str());

    connectWiFi();
    mqttClient.setServer(MQTT_SERVER_ADDR, MQTT_PORT_NUM);
    mqttClient.setCallback(mqttCallback);
    reconnectMQTT();
    mqttClient.setBufferSize(2048);

#if CONVENTIONAL_OTA
    Serial.println("[CORE] Mode: KONVENSIONAL (sequential per node)");
#else
    Serial.println("[CORE] Mode: P2P (sharded seeding)");
#endif
    Serial.println("[CORE] Siap. Menunggu trigger OTA...");

    for (;;)
    {
        switch (currentState)
        {

        // -----------------------------------------------------------------
        // MODE_INTERNET
        // -----------------------------------------------------------------
        case MODE_INTERNET:
        {
            if (!mqttClient.connected())
                reconnectMQTT();
            mqttClient.loop();
            vTaskDelay(10 / portTICK_PERIOD_MS);
            break;
        }

        // -----------------------------------------------------------------
        // MODE_MANIFEST_ANNOUNCE
        // -----------------------------------------------------------------
        case MODE_MANIFEST_ANNOUNCE:
        {
            if (millis() - distrib.lastManifestTime > 500)
            {
                broadcastManifest();
                distrib.lastManifestTime = millis();
                Serial.printf("[ANNOUNCE] Manifest broadcast — node: %d\n",
                              distrib.activePeers.size());
            }
            if (millis() - distrib.espnowStartTime > ANNOUNCE_WINDOW_MS)
            {
                if (distrib.activePeers.empty())
                {
                    Serial.println("[CORE] Tidak ada node -> MODE_REPORT");
                    currentState = MODE_REPORT;
                }
                else
                {
                    distrib.lastChunkTime = millis();
                    distrib.lastPeriodicManifest = millis();
                    currentState = MODE_SEEDING;
#if CONVENTIONAL_OTA
                    Serial.printf("\n[STATE] MODE_SEEDING (konvensional)"
                                  " — sequential ke %d node\n",
                                  distrib.activePeers.size());
#else
                    Serial.printf("\n[STATE] MODE_SEEDING"
                                  " — sharded ke %d node\n",
                                  distrib.activePeers.size());
#endif
                }
            }
            break;
        }

        // -----------------------------------------------------------------
        // MODE_SEEDING
        // -----------------------------------------------------------------
        case MODE_SEEDING:
        {
            if (millis() - distrib.lastPeriodicManifest > MANIFEST_PERIODIC_MS)
            {
                broadcastManifest();
                distrib.lastPeriodicManifest = millis();
                Serial.println("[SEEDING] Periodic manifest broadcast");
            }

            if (!distrib.seedingFile)
            {
                distrib.seedingFile = LittleFS.open("/update.bin", "r");
                if (!distrib.seedingFile)
                {
                    Serial.println("[SEEDING] Gagal buka firmware file!");
                    currentState = MODE_REPORT;
                    break;
                }
            }

#if CONVENTIONAL_OTA
            // ── KONVENSIONAL: sequential per node ────────────────────────

            // 1. Cek apakah semua node sudah dilayani
            if (distrib.convNodeIdx >= (int)distrib.activePeers.size())
            {
                distrib.seedingFile.close();
                distrib.lastPeriodicManifest = millis();
                currentState = MODE_P2P_MONITOR;
                Serial.println("\n[STATE] MODE_P2P_MONITOR (konvensional)");
                break;
            }

            // 2. Tunggu MsgSuccess dari node saat ini
            if (distrib.convWaitingSuccess)
                break;

            // 3. Kirim chunk berikutnya ke node saat ini
            if (millis() - distrib.lastChunkTime > CHUNK_INTERVAL)
            {
                uint8_t *target =
                    distrib.activePeers[distrib.convNodeIdx].mac;

                distrib.seedingFile.seek(distrib.currentChunk * CHUNK_SIZE);
                MsgChunk msg;
                msg.type = 5;
                msg.chunkIndex = distrib.currentChunk;
                msg.dataLen = distrib.seedingFile.read(
                    msg.data, CHUNK_SIZE);
                msg.crc32 = esp_crc32_le(0, msg.data, msg.dataLen);

                addPeerIfNew(target);
                esp_now_send(target, (uint8_t *)&msg, sizeof(MsgChunk));

                distrib.currentChunk++;
                distrib.lastChunkTime = millis();

                // 4. Selesai kirim semua chunk ke node ini
                if (distrib.currentChunk >= distrib.totalChunks)
                {
                    Serial.printf("[CONV] Selesai kirim ke node %d (%s)"
                                  " — tunggu MsgSuccess...\n",
                                  distrib.convNodeIdx,
                                  macToString(target).c_str());
                    distrib.currentChunk = 0;
                    distrib.seedingFile.seek(0);
                    distrib.convNodeIdx++;
                    distrib.convWaitingSuccess = true;
                }
            }

#else
            // ── P2P: sharded seeding round-robin ─────────────────────────
            if (millis() - distrib.lastChunkTime > CHUNK_INTERVAL)
            {
                uint8_t *target = distrib.activePeers[distrib.currentChunk % distrib.activePeers.size()].mac;

                distrib.seedingFile.seek(distrib.currentChunk * CHUNK_SIZE);
                MsgChunk msg;
                msg.type = 5;
                msg.chunkIndex = distrib.currentChunk;
                msg.dataLen = distrib.seedingFile.read(msg.data, CHUNK_SIZE);
                msg.crc32 = esp_crc32_le(0, msg.data, msg.dataLen);

                addPeerIfNew(target);
                esp_now_send(target, (uint8_t *)&msg, sizeof(MsgChunk));

                distrib.currentChunk++;
                distrib.lastChunkTime = millis();

                if (distrib.currentChunk >= distrib.totalChunks)
                {
                    distrib.seedingFile.close();
                    distrib.lastPeriodicManifest = millis();
                    currentState = MODE_P2P_MONITOR;
                    Serial.println("\n[STATE] MODE_P2P_MONITOR");
                }
            }
#endif
            break;
        }

        // -----------------------------------------------------------------
        // MODE_P2P_MONITOR
        // -----------------------------------------------------------------
        case MODE_P2P_MONITOR:
        {
            if (millis() - distrib.lastPeriodicManifest >
                MANIFEST_PERIODIC_MS)
            {
                broadcastManifest();
                distrib.lastPeriodicManifest = millis();
            }

            int finishedCount = distrib.updatedNodes.size() + distrib.failedNodes.size();
            bool allFinished = !distrib.registeredNodes.empty() &&
                               (finishedCount >= (int)distrib.registeredNodes.size());

            if (!allFinished)
            {
                if (millis() - distrib.espnowStartTime >
                    FALLBACK_TIMEOUT_MS)
                {
                    Serial.println("[CORE] Timeout -> MODE_STAGED_REBOOT");
                    currentState = MODE_STAGED_REBOOT;
                }
                break;
            }

            if (distrib.allFinishedTime == 0)
            {
                distrib.allFinishedTime = millis();
                float failRate =
                    (float)distrib.failedNodes.size() /
                    (float)distrib.registeredNodes.size();

                if (failRate > FAIL_THRESHOLD)
                {
                    Serial.printf("[CORE] Fail rate %.0f%% -> MsgAbort!\n",
                                  failRate * 100);
                    broadcastAbort();
                    currentState = MODE_REPORT;
                }
                else
                {
                    currentState = MODE_STAGED_REBOOT;
                    Serial.println("\n[STATE] MODE_STAGED_REBOOT");
                }
            }
            break;
        }

        // -----------------------------------------------------------------
        // MODE_STAGED_REBOOT
        // -----------------------------------------------------------------
        case MODE_STAGED_REBOOT:
        {
            if (distrib.rebootQueue.empty() &&
                !distrib.updatedNodes.empty())
            {
                for (const String &mac : distrib.updatedNodes)
                    distrib.rebootQueue.push_back(mac);

                int total = distrib.rebootQueue.size();
                distrib.batchSize =
                    max(1, (int)ceil(total * REBOOT_BATCH_RATIO));
                distrib.rebootIdx = 0;
                Serial.printf("[REBOOT] Total: %d node, batch: %d\n",
                              total, distrib.batchSize);

                int firstEnd = min((int)distrib.rebootQueue.size(),
                                   distrib.batchSize);
                for (int i = 0; i < firstEnd; i++)
                {
                    uint8_t mac[6];
                    sscanf(distrib.rebootQueue[i].c_str(),
                           "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
                           &mac[0], &mac[1], &mac[2],
                           &mac[3], &mac[4], &mac[5]);
                    sendReboot(mac);
                }
                distrib.batchStartTime = millis();
                break;
            }

            if (distrib.rebootQueue.empty())
            {
                currentState = MODE_REPORT;
                break;
            }

            int batchEnd = min((int)distrib.rebootQueue.size(),
                               distrib.rebootIdx + distrib.batchSize);
            bool batchDone = true;
            int batchFail = 0;

            for (int i = distrib.rebootIdx; i < batchEnd; i++)
            {
                const String &mac = distrib.rebootQueue[i];
                bool gotReady = distrib.readyNodes.count(mac) > 0;
                bool gotFail = distrib.failedNodes.count(mac) > 0;
                bool timedOut = (millis() - distrib.batchStartTime) > REBOOT_BATCH_TIMEOUT_MS;
                if (!gotReady && !gotFail && !timedOut)
                    batchDone = false;
                if (gotFail)
                    batchFail++;
            }

            if (!batchDone)
                break;

            float batchFailRate = (float)batchFail / (float)(batchEnd - distrib.rebootIdx);
            Serial.printf("[REBOOT] Batch selesai. Fail: %d (%.0f%%)\n",
                          batchFail, batchFailRate * 100);

            if (batchFailRate > FAIL_THRESHOLD)
            {
                Serial.println("[REBOOT] Fail rate tinggi — MsgAbort!");
                broadcastAbort();
                distrib.aborted = true;
                currentState = MODE_REPORT;
                break;
            }

            distrib.rebootIdx += distrib.batchSize;

            if (distrib.rebootIdx >=
                (int)distrib.rebootQueue.size())
            {
                Serial.println("[REBOOT] Semua batch selesai -> MODE_REPORT");
                currentState = MODE_REPORT;
            }
            else
            {
                vTaskDelay(STAGED_REBOOT_DELAY_MS / portTICK_PERIOD_MS);
                int nextEnd = min((int)distrib.rebootQueue.size(),
                                  distrib.rebootIdx + distrib.batchSize);
                for (int i = distrib.rebootIdx; i < nextEnd; i++)
                {
                    uint8_t mac[6];
                    sscanf(distrib.rebootQueue[i].c_str(),
                           "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
                           &mac[0], &mac[1], &mac[2],
                           &mac[3], &mac[4], &mac[5]);
                    sendReboot(mac);
                }
                distrib.batchStartTime = millis();
                Serial.printf("[REBOOT] Batch berikutnya: %d-%d\n",
                              distrib.rebootIdx, nextEnd - 1);
            }
            break;
        }

        // -----------------------------------------------------------------
        // MODE_REPORT
        // -----------------------------------------------------------------
        case MODE_REPORT:
        {
            Serial.println("\n[STATE] MODE_REPORT");
            esp_now_deinit();

            if (!distrib.aborted)
            {
                lastDistributedVersion = distrib.version;
                preferences.begin("ota", false);
                preferences.putString("lastVer", lastDistributedVersion);
                preferences.end();
            }

            clearSession();

            unsigned long t_download = distrib.t_downloadDone - distrib.t_triggerReceived;
            JsonDocument doc;
            doc["status"] = distrib.aborted
                                ? "OTA_ABORTED_HIGH_FAIL_RATE"
                                : "OTA_DISTRIBUTION_FINISHED";
            doc["firmware_version"] = distrib.version;
            doc["conventional_ota"] = (bool)CONVENTIONAL_OTA;
            doc["registered_nodes"] = distrib.registeredNodes.size();
            doc["active_peers"] = distrib.activePeers.size();
            doc["late_join_nodes"] = distrib.lateJoinNodes.size();
            doc["updated_nodes"] = distrib.updatedNodes.size();
            doc["failed_count"] = distrib.failedNodes.size();
            doc["aborted"] = distrib.aborted;
            doc["T_download_ms"] = t_download;

            JsonArray nodes = doc["nodes"].to<JsonArray>();
            for (const String &mac : distrib.registeredNodes)
            {
                JsonObject node = nodes.add<JsonObject>();
                node["mac"] = mac;
                node["late_join"] = distrib.lateJoinNodes.count(mac) > 0;
                bool success = distrib.updatedNodes.count(mac);
                bool failed = distrib.failedNodes.count(mac);
                bool ready = distrib.readyNodes.count(mac);
                bool abortedNode = distrib.aborted && !success && !failed;

                if (abortedNode)
                    node["status"] = "aborted";
                else if (success)
                    node["status"] = ready
                                         ? "success"
                                         : "success_no_ready";
                else if (failed)
                    node["status"] = "failed";
                else
                    node["status"] = "timeout";

                if (success && distrib.t_successTime.count(mac))
                {
                    unsigned long t_install =
                        distrib.t_successTime[mac] -
                        distrib.t_downloadDone;
                    node["T_install_ms"] = t_install;
                    node["chunks_from_core"] =
                        distrib.chunksFromCore.count(mac)
                            ? distrib.chunksFromCore[mac]
                            : 0;
                    node["chunks_from_peer"] =
                        distrib.chunksFromPeer.count(mac)
                            ? distrib.chunksFromPeer[mac]
                            : 0;
                    if (ready && distrib.t_readyTime.count(mac))
                    {
                        unsigned long t_reboot =
                            distrib.t_readyTime[mac] -
                            distrib.t_successTime[mac];
                        node["T_reboot_ms"] = t_reboot;
                        node["T_total_ms"] =
                            t_download + t_install + t_reboot;
                    }
                }
                if (failed)
                    node["fail_reason"] = "see MsgFail reason code";
            }

            JsonArray failedArr = doc["failed_nodes"].to<JsonArray>();
            for (const String &mac : distrib.failedNodes)
                failedArr.add(mac);

            connectWiFi();
            reconnectMQTT();

            String report;
            serializeJson(doc, report);
            mqttClient.publish(TOPIC_STATUS, report.c_str());
            Serial.println("[MQTT] Laporan terkirim: " + report);

            distrib.reset();
            currentState = MODE_INTERNET;
            break;
        }
        }
        vTaskDelay(10 / portTICK_PERIOD_MS);
    }
}

// =============================================================================
// SETUP
// =============================================================================
void setup()
{
    Serial.begin(115200);
    delay(500);
    Serial.println("\n[CORE] Booting...");

    replyQueue = xQueueCreate(REPLY_QUEUE_SIZE, sizeof(PendingReply));

    xTaskCreatePinnedToCore(TaskReplyChunk, "TaskReply",
                            8192, nullptr, 2, nullptr, 0);
    xTaskCreatePinnedToCore(TaskMain, "TaskMain",
                            16384, nullptr, 1, nullptr, 1);
}

void loop() { vTaskDelete(NULL); }