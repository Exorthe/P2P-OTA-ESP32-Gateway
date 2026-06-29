#pragma once

// =============================================================================
// KONFIGURASI WIFI + MQTT
// =============================================================================

#define WIFI_SSID "WIFI"
#define WIFI_PASSWORD "PASSWORD"
#define MQTT_SERVER_ADDR "xxx.xxx.xxx.xxx"
#define MQTT_PORT_NUM 1883
#define TOPIC_TRIGGER "esp32/ota/trigger"
#define TOPIC_STATUS "esp32/ota/status"

// =============================================================================
// KONFIGURASI DISTRIBUSI
// =============================================================================
#define WIFI_CHANNEL 1
#define CHUNK_SIZE 200
#define ANNOUNCE_WINDOW_MS 5000       // ms: jendela kumpulkan node
#define CHUNK_INTERVAL 5              // ms: interval antar chunk saat seeding
#define MANIFEST_PERIODIC_MS 10000    // ms: interval periodic manifest
#define FALLBACK_TIMEOUT_MS 600000    // ms: 10 menit fallback timeout
#define READY_TIMEOUT_MS 30000        // ms: timeout tunggu MsgReady per batch
#define REPLY_QUEUE_SIZE 60           // ukuran queue untuk MsgRequestP2P
#define FAIL_THRESHOLD 0.5f           // abort jika >50% node batch gagal
#define REBOOT_BATCH_RATIO 0.25f      // 25% node per batch reboot
#define REBOOT_BATCH_TIMEOUT_MS 45000 // ms: timeout per batch staged reboot
#define STAGED_REBOOT_DELAY_MS 3000   // ms: delay antar batch reboot

#ifndef CONVENTIONAL_OTA
#define CONVENTIONAL_OTA 0
#endif