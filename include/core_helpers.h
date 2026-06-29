#pragma once
// core_helpers.h
#include <Arduino.h>
#include <esp_now.h>
#include <esp_crc.h>
#include <LittleFS.h>
#include <Preferences.h>
#include "core_context.h"
#include "core_protocol.h"
#include "core_config.h"

extern Preferences preferences;

// =============================================================================
// HELPER UMUM
// =============================================================================
inline String macToString(const uint8_t *mac)
{
    char buf[18];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return String(buf);
}

inline int parseVersion(const String &v)
{
    int major = 0, minor = 0, patch = 0;
    sscanf(v.c_str(), "%d.%d.%d", &major, &minor, &patch);
    return major * 10000 + minor * 100 + patch;
}

inline bool isNewerVersion(const char *incoming, const String &current)
{
    return parseVersion(String(incoming)) > parseVersion(current);
}

inline void addPeerIfNew(const uint8_t *mac)
{
    if (!esp_now_is_peer_exist(mac))
    {
        esp_now_peer_info_t peer = {};
        memcpy(peer.peer_addr, mac, 6);
        peer.channel = WIFI_CHANNEL;
        esp_now_add_peer(&peer);
    }
}

// =============================================================================
// KIRIM CHUNK KE NODE (TaskReplyChunk)
// =============================================================================
inline void sendChunkFromFile(const uint8_t *dest, uint16_t chunkIndex)
{
    File f = LittleFS.open("/update.bin", "r");
    if (!f)
        return;
    f.seek(chunkIndex * CHUNK_SIZE);
    MsgChunk msg;
    msg.type = 5;
    msg.chunkIndex = chunkIndex;
    msg.dataLen = f.read(msg.data, CHUNK_SIZE);
    msg.crc32 = esp_crc32_le(0, msg.data, msg.dataLen);
    f.close();
    addPeerIfNew(dest);
    esp_now_send(dest, (uint8_t *)&msg, sizeof(MsgChunk));
}

// =============================================================================
// PROSES LAPORAN DARI NODE
// =============================================================================
inline void processSuccess(const uint8_t *mac, uint16_t fromCore, uint16_t fromPeer)
{
    String macStr = macToString(mac);
    if (distrib.updatedNodes.count(macStr))
        return;
    distrib.updatedNodes.insert(macStr);
    distrib.t_successTime[macStr] = millis();
    distrib.chunksFromCore[macStr] = fromCore;
    distrib.chunksFromPeer[macStr] = fromPeer;
    Serial.printf("[CORE] MsgSuccess: %s Core:%d Peer:%d (%d/%d)\n",
                  macStr.c_str(), fromCore, fromPeer,
                  distrib.updatedNodes.size(), distrib.registeredNodes.size());
}

inline void processFail(const uint8_t *mac, OTAFailReason reason)
{
    String macStr = macToString(mac);
    if (distrib.failedNodes.count(macStr))
        return;
    distrib.failedNodes.insert(macStr);
    Serial.printf("[CORE] MsgFail: %s reason=%d\n", macStr.c_str(), reason);
}

inline void processReady(const uint8_t *mac)
{
    String macStr = macToString(mac);
    if (distrib.readyNodes.count(macStr))
        return;
    distrib.readyNodes.insert(macStr);
    distrib.t_readyTime[macStr] = millis();
    Serial.printf("[CORE] MsgReady: %s (%d/%d)\n",
                  macStr.c_str(),
                  distrib.readyNodes.size(),
                  distrib.updatedNodes.size());
}

// =============================================================================
// KIRIM PESAN KE KLASTER
// =============================================================================
inline void broadcastManifest()
{
    MsgManifest manifest;
    manifest.type = 0;
    strlcpy(manifest.version, distrib.version.c_str(), sizeof(manifest.version));
    manifest.fileSize = distrib.fileSize;
    manifest.totalChunks = distrib.totalChunks;
    esp_now_send(broadcastAddr, (uint8_t *)&manifest, sizeof(MsgManifest));
}

inline void broadcastAbort()
{
    MsgAbort abort;
    abort.type = 11;
    abort.ttl = 2; // node penerima boleh relay hingga dua kali
    esp_now_send(broadcastAddr, (uint8_t *)&abort, sizeof(MsgAbort));
    Serial.println("[CORE] MsgAbort terkirim ke seluruh klaster");
}

inline void sendReboot(const uint8_t *mac)
{
    MsgReboot reboot;
    reboot.type = 10;
    memcpy(reboot.targetMac, mac, 6);
    reboot.ttl = 2; // node penerima boleh relay hingga dua kali
    addPeerIfNew(mac);
    esp_now_send(mac, (uint8_t *)&reboot, sizeof(MsgReboot));
    Serial.printf("[CORE] MsgReboot -> %s\n", macToString(mac).c_str());
}

// =============================================================================
// NVS SESSION MANAGEMENT
// =============================================================================
inline void saveSession()
{
    preferences.begin("session", false);
    preferences.putString("ver", distrib.version);
    preferences.putString("url", distrib.firmwareUrl);
    preferences.putUInt("size", distrib.fileSize);
    preferences.putUShort("chunks", distrib.totalChunks);
    preferences.end();
    Serial.println("[NVS] Session tersimpan");
}

inline void clearSession()
{
    preferences.begin("session", false);
    preferences.clear();
    preferences.end();
    Serial.println("[NVS] Session dihapus");
}

inline bool checkSessionRecovery(const char *incomingVersion)
{
    preferences.begin("session", true);
    bool hasSession = preferences.isKey("ver");
    if (!hasSession)
    {
        preferences.end();
        return false;
    }

    String savedVer = preferences.getString("ver");
    preferences.end();

    if (savedVer != String(incomingVersion))
        return false;
    if (!LittleFS.exists("/update.bin"))
        return false;

    File f = LittleFS.open("/update.bin", "r");
    if (!f || f.size() == 0)
    {
        if (f)
            f.close();
        return false;
    }

    distrib.fileSize = f.size();
    distrib.totalChunks = (distrib.fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE;
    f.close();

    Serial.println("[CORE] Session recovery — skip download");
    return true;
}