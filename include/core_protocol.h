#pragma once
#include <stdint.h>
#include "core_config.h"

// =============================================================================
// ENUM FAIL REASON
// =============================================================================
enum OTAFailReason : uint8_t
{
    FAIL_OTA_END_CHECKSUM = 1,
    FAIL_SET_BOOT_PARTITION = 2,
    FAIL_FLASH_WRITE = 3,
    FAIL_MAX_RETRY_EXCEEDED = 4,
    FAIL_PARTITION_NOT_FOUND = 5,
    FAIL_OUT_OF_MEMORY = 6,
    FAIL_ABORTED_BY_CORE = 7
};

// =============================================================================
// STRUCT PROTOKOL — type 0-11
// =============================================================================
typedef struct __attribute__((packed))
{
    uint8_t type; // 0: MsgManifest
    char version[10];
    uint32_t fileSize;
    uint16_t totalChunks;
} MsgManifest;

typedef struct __attribute__((packed))
{
    uint8_t type; // 1: MsgRelay
    uint8_t relayerMac[6];
    char version[10];
    uint32_t fileSize;
    uint16_t totalChunks;
    uint8_t coreMac[6];
} MsgRelay;

typedef struct __attribute__((packed))
{
    uint8_t type;       // 2: MsgRegister
    uint8_t mac[6];     // MAC node pengirim asli
    uint8_t coreMac[6]; // MAC Core Node tujuan (untuk relay)
    uint8_t ttl;        // Time-To-Live relay
} MsgRegister;

// type 3: MsgHave
typedef struct __attribute__((packed))
{
    uint8_t type; // 4: MsgRequestP2P
    uint8_t requesterMac[6];
    uint16_t chunkIndex;
} MsgRequestP2P;

typedef struct __attribute__((packed))
{
    uint8_t type; // 5: MsgChunk
    uint16_t chunkIndex;
    uint8_t dataLen;
    uint32_t crc32;
    uint8_t data[CHUNK_SIZE];
} MsgChunk;

typedef struct __attribute__((packed))
{
    uint8_t type; // 6: MsgSuccess
    uint8_t mac[6];
    uint16_t chunksFromCore;
    uint16_t chunksFromPeer;
} MsgSuccess;

typedef struct __attribute__((packed))
{
    uint8_t type; // 7: MsgFail
    uint8_t mac[6];
    OTAFailReason reason;
} MsgFail;

typedef struct __attribute__((packed))
{
    uint8_t type; // 8: MsgRelayReport
    uint8_t relayerMac[6];
    uint8_t originalMac[6];
    uint8_t reportType; // 6=Success, 7=Fail, 9=Ready
    uint16_t chunksFromCore;
    uint16_t chunksFromPeer;
    OTAFailReason reason;
} MsgRelayReport;

typedef struct __attribute__((packed))
{
    uint8_t type; // 9: MsgReady
    uint8_t mac[6];
} MsgReady;

typedef struct __attribute__((packed))
{
    uint8_t type;         // 10: MsgReboot
    uint8_t targetMac[6]; // MAC node yang diizinkan reboot
    uint8_t ttl;          // Time-To-Live relay: 1 = boleh relay sekali
} MsgReboot;

typedef struct __attribute__((packed))
{
    uint8_t type; // 11: MsgAbort
    uint8_t ttl;  // Time-To-Live relay: 1 = boleh relay sekali
} MsgAbort;

// =============================================================================
// STRUCT INTERNAL
// =============================================================================
struct PendingReply
{
    uint8_t mac[6];
    uint16_t chunkIndex;
};
struct PeerMac
{
    uint8_t mac[6];
};