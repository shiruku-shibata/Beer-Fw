#include "core/comm.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_now.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "core/log.h"
#include "core/protocol.h"

static char s_selfMac[18] = "";

/**
 * @brief MAC アドレス 6 バイトを "AA:BB:CC:DD:EE:FF" 形式の文字列にする。
 *
 * @param mac 6 バイトの MAC
 * @param out 出力先（18 バイト以上）
 */
void comm_mac_to_str(const uint8_t *mac, char *out)
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

/**
 * @brief 自機の MAC 文字列を返す（comm_init() 後に有効）。
 */
const char *comm_self_mac(void)
{
    return s_selfMac;
}

#if defined(ROLE_NODE) && !COMM_ENABLE
// =============================================
// node 単体動作: WiFi を起動しない（省電力）
// =============================================
#include <esp_system.h>

/**
 * @brief [単体動作] WiFi を起動せずに初期化を終える。自機 MAC は eFuse から読む
 *        （通信ありで書き込んだときに gateway が見る STA MAC と同じ値）。
 *
 * @return 常に true
 */
bool comm_init(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    comm_mac_to_str(mac, s_selfMac);
    LOG_I("Comm disabled (standalone). STA MAC: %s", s_selfMac);
    return true;
}

/**
 * @brief [単体動作] 送信しない。常に false。
 */
bool comm_send(const uint8_t *, size_t) { return false; }
/**
 * @brief [単体動作] 送信しないので常に false。
 */
bool comm_last_send_ok(void) { return false; }
/**
 * @brief [node] 受信機能はないので常に false。
 */
bool comm_receive(uint8_t *, uint8_t *, size_t *) { return false; }
/**
 * @brief [node] 受信しないので常に 0。
 */
uint32_t comm_dropped_count(void) { return 0; }

#elif defined(ROLE_NODE)
// =============================================
// node: 送信
//   COMM_LOW_POWER = 0: 無線を起動したまま送る
//   COMM_LOW_POWER = 1: 送信のたびに無線を起動し、送信完了後に止める（省電力）
// =============================================

static const uint8_t  GATEWAY_MAC[6] = COMM_GATEWAY_MAC;
static volatile bool  s_lastSendOk   = false;
static volatile bool  s_sendDone     = false;
static bool           s_radioUp      = false;

/**
 * @brief 送信結果コールバック（WiFi タスクから呼ばれる）。
 */
static void onDataSent(const uint8_t *mac, esp_now_send_status_t status)
{
    (void)mac;
    s_lastSendOk = (status == ESP_NOW_SEND_SUCCESS);
    s_sendDone   = true;
}

/**
 * @brief 無線と ESP-NOW を起動し、gateway をピア登録する。
 */
static bool radioUp(void)
{
    if (s_radioUp) return true;

    if (esp_wifi_start() != ESP_OK) {
        LOG_E("WiFi start failed");
        return false;
    }
    esp_wifi_set_channel(COMM_ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);

    if (esp_now_init() != ESP_OK) {
        LOG_E("ESP-NOW init failed");
        esp_wifi_stop();
        return false;
    }
    esp_now_register_send_cb(onDataSent);

    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, GATEWAY_MAC, 6);
    peer.channel = 0;   // 現在のチャンネルを使う
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) != ESP_OK) {
        LOG_E("Failed to add gateway peer");
        esp_now_deinit();
        esp_wifi_stop();
        return false;
    }

    s_radioUp = true;
    return true;
}

/**
 * @brief ESP-NOW と無線を止める（RF の消費電流をなくす）。
 */
static void radioDown(void)
{
    if (!s_radioUp) return;
    esp_now_deinit();
    esp_wifi_stop();
    s_radioUp = false;
}

/**
 * @brief [node] WiFi を STA モードで用意し、ESP-NOW を起動して gateway をピア登録する。
 *        低電力通信（COMM_LOW_POWER）では確認後すぐに無線を止める。
 *
 * @return 成功時 true
 */
bool comm_init(void)
{
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    strncpy(s_selfMac, WiFi.macAddress().c_str(), sizeof(s_selfMac) - 1);
    LOG_I("STA MAC: %s", s_selfMac);

    if (!radioUp()) return false;

    char gw[18];
    comm_mac_to_str(GATEWAY_MAC, gw);
    LOG_I("Gateway: %s (ch %d)%s", gw, COMM_ESPNOW_CHANNEL, COMM_LOW_POWER ? " [low power]" : "");

#if COMM_LOW_POWER
    radioDown();
#endif
    return true;
}

/**
 * @brief [node] gateway へ 1 パケット送る。
 *        低電力通信では無線を起動して送り、送信完了（最大 COMM_SEND_TIMEOUT_MS）を待ってから止める。
 *
 * @param data 送信データ
 * @param len  バイト数（1〜PROTOCOL_MAX_PAYLOAD）
 * @return esp_now_send() が受け付けたら true（届いたかは comm_last_send_ok()）
 */
bool comm_send(const uint8_t *data, size_t len)
{
    if (len == 0 || len > PROTOCOL_MAX_PAYLOAD) return false;
    uint32_t tStart = millis();
#if COMM_LOW_POWER
    s_lastSendOk = false;   // 起動失敗・時間切れのときに前回の結果を残さない
#endif
    if (!radioUp()) return false;

    s_sendDone = false;
    bool ok = (esp_now_send(GATEWAY_MAC, data, len) == ESP_OK);

#if COMM_LOW_POWER
    // 送信完了（gateway の ACK 受信 or 再送打ち切り）を待ってから無線を止める
    uint32_t t0 = millis();
    while (ok && !s_sendDone && millis() - t0 < COMM_SEND_TIMEOUT_MS) {
        delay(1);
    }
    radioDown();
    LOG_D("Radio burst %lu ms (ack %s)", (unsigned long)(millis() - tStart), s_sendDone ? "done" : "timeout");
#endif
    return ok;
}

/**
 * @brief [node] 直前の送信で gateway から受信確認（ACK）が返ったか。
 */
bool comm_last_send_ok(void)
{
    return s_lastSendOk;
}

/**
 * @brief [node] 受信機能はないので常に false。
 */
bool comm_receive(uint8_t *, uint8_t *, size_t *) { return false; }
/**
 * @brief [node] 受信しないので常に 0。
 */
uint32_t comm_dropped_count(void) { return 0; }

#else
// =============================================
// gateway: 受信（コールバック → リングバッファ → loop）
// =============================================
typedef struct {
    uint8_t mac[6];
    uint8_t len;
    uint8_t data[PROTOCOL_MAX_PAYLOAD];
} RxSlot;

static RxSlot            s_ring[COMM_RX_QUEUE_LEN];
static volatile uint16_t s_head    = 0;   // 次に書く位置（コールバック側）
static volatile uint16_t s_tail    = 0;   // 次に読む位置（loop 側）
static volatile uint32_t s_dropped = 0;
static portMUX_TYPE      s_mux     = portMUX_INITIALIZER_UNLOCKED;

/**
 * @brief 受信コールバック（WiFi タスクから呼ばれる）。重い処理はしない。
 */
static void onDataReceived(const uint8_t *mac, const uint8_t *data, int len)
{
    if (len <= 0 || len > PROTOCOL_MAX_PAYLOAD) return;

    portENTER_CRITICAL(&s_mux);
    uint16_t next = (s_head + 1) % COMM_RX_QUEUE_LEN;
    if (next == s_tail) {
        s_dropped++;
    } else {
        RxSlot &slot = s_ring[s_head];
        memcpy(slot.mac, mac, 6);
        memcpy(slot.data, data, len);
        slot.len = (uint8_t)len;
        s_head = next;
    }
    portEXIT_CRITICAL(&s_mux);
}

/**
 * @brief [gateway] WiFi を隠し AP（COMM_ESPNOW_CHANNEL）で起動し、ESP-NOW の受信を始める。
 *
 * @return 成功時 true
 */
bool comm_init(void)
{
    // AP モードで起動（ESP-NOW 安定動作のため）
    WiFi.mode(WIFI_AP);
#ifdef GATEWAY_AP_MAC_HEX
    // WiFi.mode() が本体の MAC を設定し直すので、必ずその後に変える
    static const uint8_t AP_MAC[6] = COMM_HEX_TO_MAC(GATEWAY_AP_MAC_HEX);
    esp_wifi_set_mac(WIFI_IF_AP, AP_MAC);
#endif
    WiFi.softAP("ESPNOW-RX", nullptr, COMM_ESPNOW_CHANNEL, 1);  // 隠し AP
    delay(200);

    strncpy(s_selfMac, WiFi.softAPmacAddress().c_str(), sizeof(s_selfMac) - 1);
#ifdef GATEWAY_AP_MAC_HEX
    // 変わっていないと node が 1 台も届かない。気づけるように起動を失敗させる
    char want[18];
    comm_mac_to_str(AP_MAC, want);
    if (strcasecmp(want, s_selfMac) != 0) {
        LOG_E("AP MAC override failed: want %s, got %s", want, s_selfMac);
        return false;
    }
#endif
    LOG_I("AP  MAC: %s  <- set this to COMM_GATEWAY_MAC", s_selfMac);
    LOG_I("STA MAC: %s", WiFi.macAddress().c_str());

    if (esp_now_init() != ESP_OK) {
        LOG_E("ESP-NOW init failed");
        return false;
    }
    esp_now_register_recv_cb(onDataReceived);
    return true;
}

/**
 * @brief [gateway] 受信リングバッファから最も古い 1 件を取り出す。
 *
 * @param mac 送信元 MAC の出力先（6 バイト）
 * @param buf データの出力先（PROTOCOL_MAX_PAYLOAD バイト以上）
 * @param len 受信バイト数の出力先
 * @return 取り出せたら true、空なら false
 */
bool comm_receive(uint8_t *mac, uint8_t *buf, size_t *len)
{
    bool got = false;

    portENTER_CRITICAL(&s_mux);
    if (s_tail != s_head) {
        RxSlot &slot = s_ring[s_tail];
        memcpy(mac, slot.mac, 6);
        memcpy(buf, slot.data, slot.len);
        *len   = slot.len;
        s_tail = (s_tail + 1) % COMM_RX_QUEUE_LEN;
        got    = true;
    }
    portEXIT_CRITICAL(&s_mux);

    return got;
}

/**
 * @brief [gateway] リングバッファが満杯で捨てたパケットの累計数。
 */
uint32_t comm_dropped_count(void)
{
    return s_dropped;
}

/**
 * @brief [gateway] 送信機能はないので常に false。
 */
bool comm_send(const uint8_t *, size_t) { return false; }
/**
 * @brief [gateway] 送信しないので常に false。
 */
bool comm_last_send_ok(void) { return false; }

#endif
