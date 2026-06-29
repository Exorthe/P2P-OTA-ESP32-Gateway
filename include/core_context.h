#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <set>
#include <map>
#include <vector>
#include "core_protocol.h"

// =============================================================================
// STATE MACHINE
// =============================================================================
enum CoreState
{
    MODE_INTERNET,
    MODE_MANIFEST_ANNOUNCE,
    MODE_SEEDING,
    MODE_P2P_MONITOR,
    MODE_STAGED_REBOOT,
    MODE_REPORT
};
extern CoreState currentState;

// =============================================================================
// KONTEKS DISTRIBUSI
// =============================================================================
struct DistribContext
{
    String version = "";
    String firmwareUrl = "";
    size_t fileSize = 0;
    uint16_t totalChunks = 0;
    uint16_t currentChunk = 0;
    File seedingFile;

    // Node tracking
    std::set<String> registeredNodes;
    std::vector<PeerMac> activePeers;
    std::set<String> updatedNodes;
    std::set<String> readyNodes;
    std::set<String> failedNodes;
    std::set<String> lateJoinNodes;

    // Timestamp
    unsigned long t_triggerReceived = 0;
    unsigned long t_downloadDone = 0;
    unsigned long allFinishedTime = 0;
    std::map<String, unsigned long> t_successTime;
    std::map<String, unsigned long> t_readyTime;
    std::map<String, uint16_t> chunksFromCore;
    std::map<String, uint16_t> chunksFromPeer;

    // Staged reboot
    std::vector<String> rebootQueue;
    int rebootIdx = 0;
    int batchSize = 1;
    unsigned long batchStartTime = 0;
    bool aborted = false;

    // Timer
    unsigned long lastManifestTime = 0;
    unsigned long lastPeriodicManifest = 0;
    unsigned long lastChunkTime = 0;
    unsigned long espnowStartTime = 0;

    int convNodeIdx = 0;
    bool convWaitingSuccess = false;

    void reset()
    {
        if (seedingFile)
            seedingFile.close();
        version = "";
        firmwareUrl = "";
        fileSize = 0;
        totalChunks = 0;
        currentChunk = 0;
        registeredNodes.clear();
        activePeers.clear();
        updatedNodes.clear();
        readyNodes.clear();
        failedNodes.clear();
        lateJoinNodes.clear();
        t_triggerReceived = 0;
        t_downloadDone = 0;
        allFinishedTime = 0;
        t_successTime.clear();
        t_readyTime.clear();
        chunksFromCore.clear();
        chunksFromPeer.clear();
        rebootQueue.clear();
        rebootIdx = 0;
        batchSize = 1;
        batchStartTime = 0;
        aborted = false;
        lastManifestTime = 0;
        lastPeriodicManifest = 0;
        lastChunkTime = 0;
        espnowStartTime = 0;
        convNodeIdx = 0;
        convWaitingSuccess = false;
    }
};
extern DistribContext distrib;

// =============================================================================
// VARIABEL GLOBAL
// =============================================================================
extern String lastDistributedVersion;
extern uint8_t broadcastAddr[6];
extern uint8_t coreSelfMac[6];
extern QueueHandle_t replyQueue;