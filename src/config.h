/**
 * コンパイル時設定
 *
 * 【方針】
 * - ここには既定値だけを置く。個体ごとの値（NODE_ID など）は
 *   platformio.ini の build_flags で上書きする。
 * - プロトコル定数・モジュール ID は core/protocol.h に置く（互換性に関わるため）。
 */
#pragma once

// =============================================
// 役割（platformio.ini の環境で -D 指定）
// =============================================
#if defined(ROLE_NODE) && defined(ROLE_GATEWAY)
#error "ROLE_NODE と ROLE_GATEWAY は同時に指定できません"
#endif
#if !defined(ROLE_NODE) && !defined(ROLE_GATEWAY)
#error "ROLE_NODE か ROLE_GATEWAY を build_flags で指定してください"
#endif

// =============================================
// モジュール有効/無効
// =============================================
// 汎用モジュール（センサー・出力・電池監視）は既定で有効。
// ゲーム専用モジュールは既定で無効にし、ゲームごとの環境（platformio.ini）で有効にする。
// gateway は受信データを JSON にするため、ゲーム専用モジュールもすべて有効にする
// （gateway は scheduler を回さない。init / update を呼ぶのは GATEWAY_ACCEL_ENABLE 時の accel だけで、
//   振動・電池監視などは動かない）。
#if defined(ROLE_GATEWAY)
#define MODULE_GAME_DEFAULT     1
#else
#define MODULE_GAME_DEFAULT     0
#endif

// ---- 汎用 ----
#ifndef MODULE_ACCEL_ENABLE
#define MODULE_ACCEL_ENABLE     1
#endif
#ifndef MODULE_VIBRATION_ENABLE
#define MODULE_VIBRATION_ENABLE 1       // Vibration Hat（U159）
#endif
#ifndef MODULE_LOWBAT_ENABLE
#define MODULE_LOWBAT_ENABLE    1       // 電池残量監視（20% フラグ・切れ警報。vibration が必要）
#endif

// ---- ゲーム専用 ----
#ifndef MODULE_DRINK_ENABLE
#define MODULE_DRINK_ENABLE     MODULE_GAME_DEFAULT   // 飲酒検出・ビールジョッキ（accel + vibration が必要）
#endif

// =============================================
// モジュール別パラメータ
// =============================================
#define ACCEL_PERIOD_MS         20      // 加速度の取得周期 [ms]（50 Hz）

#define VIBRATION_PERIOD_MS     20      // 停止時刻の確認周期 [ms]（振動時間の分解能）
#define VIBRATION_PIN           26      // Hat の制御ピン
#define VIBRATION_LEDC_CHANNEL  1       // 7 は LCD バックライトが使用
#define VIBRATION_PWM_FREQ      10000   // [Hz]
#define VIBRATION_PWM_BITS      8
#ifndef VIBRATION_BOOT_TEST_MS
#define VIBRATION_BOOT_TEST_MS  0       // >0 で起動時にその時間だけ振動（動作確認用）
#endif

#define DRINK_PERIOD_MS               20     // 判定周期 [ms]
// 感度（飲み始めの角度 [deg]）。ゆるい順。B ボタンの長押しで切り替え、本体に保存する
#define DRINK_SENS_LEVELS             {10, 15, 20, 30, 40}
#define DRINK_SENS_DEFAULT            2      // 保存された値がないときの感度（上の表の 0 始まりの位置）
#define DRINK_SENS_HOLD_MS            1000   // ボタン B をこの時間長押しで感度を切り替え [ms]
#define DRINK_SENS_SHOW_MS            3000   // 切り替えた感度を画面に出す時間 [ms]
#define DRINK_TILT_END_PERCENT        75     // 飲み始めの角度のこの割合を下回ったら飲み終わり [%]（20° なら 15°）
// 元の位置まで戻さなくても次の一口に移れるようにする判定
#define DRINK_RETURN_DEG              25     // 一番深い傾きからこれだけ戻ったら飲み終わり [deg]。0 = 使わない
#define DRINK_RETIP_DEG               15     // 戻したところからこれだけ傾け直したら飲み始め候補 [deg]
#define DRINK_PEAK_ALPHA              0.1f   // 一番深い傾きを求めるローパス係数（傾けた勢いの行き過ぎを無視する）
#define DRINK_PEAK_LEAK_DPS           10     // 一番深い傾きの記録を下げる速さ [deg/s]（ゆっくりした姿勢の変化では終わらせない）
#define DRINK_START_HOLD_MS           20     // 飲み始めと判定するまでの継続時間 [ms]
#ifndef DRINK_VIB_CONTINUOUS
#define DRINK_VIB_CONTINUOUS          1      // 1: 飲んでいる間ずっと振動 / 0: ゴクッのパターンを繰り返す
#endif
#define DRINK_CONTINUOUS_STRENGTH     60     // 連続振動の強さ [%]（電池のため 100 より下げている）
#define DRINK_VIB_KICK_MS             150    // 振動の立ち上がりで 100 % にする時間 [ms]（弱いままだと回り始めが遅い）
#define DRINK_VIB_MAX_MS              5000   // 1 回の「飲んでいる」で振動する上限 [ms]（基準の間違いで電池が切れるまで振動するのを防ぐ）
#define DRINK_GULP_STRENGTH           100    // ゴクッの強さ [%]
#define DRINK_GULP_ON1_MS             160    // 「ゴ」の振動時間 [ms]（モーターの立ち上がりに約 50 ms 必要）
#define DRINK_GULP_GAP_MS             40     // 「ゴ」と「ク」の間 [ms]
#define DRINK_GULP_ON2_MS             120    // 「ク」の振動時間 [ms]
#define DRINK_GULP_INTERVAL_SLOW_MS   650    // 浅い傾きでのゴクッ間隔 [ms]
#define DRINK_GULP_INTERVAL_FAST_MS   350    // 90° 傾けたときのゴクッ間隔 [ms]
#define DRINK_CALIB_SAMPLES           25     // 直立基準を取るサンプル数（× DRINK_PERIOD_MS）
#define DRINK_CALIB_SETTLE_MS         300    // A ボタンを離してから測り始めるまで [ms]（手の揺れを避ける）
#define DRINK_CALIB_TIMEOUT_MS        10000  // この時間静止しなければ基準の取得をあきらめる [ms]
#define DRINK_CALIB_STILL_G           0.04f  // 加速度のばらつき（標準偏差）がこれ以下なら静止とみなす [g]
#define DRINK_CALIB_NORM_MIN_G        0.85f  // 静止時の加速度の大きさの下限 [g]（IMU の個体差を含めて 1 g ± 15 %）
#define DRINK_CALIB_NORM_MAX_G        1.15f  // 同 上限 [g]
#define DRINK_CUE_OK_MS               150    // 基準が取れた合図の振動 [ms]
#define DRINK_CUE_FAIL_MS             800    // 基準が取れなかった合図の振動 [ms]
#define DRINK_FILTER_ALPHA            0.6f   // ローパス係数（小さいほど滑らか・遅い）
#define DRINK_STOP_HOLD_MS            1000   // ボタン A をこの時間以上長押しで検出停止 [ms]

#define LOWBAT_PERIOD_MS              1000   // 電池残量の確認周期 [ms]
#ifndef LOWBAT_ALARM_PERCENT
#define LOWBAT_ALARM_PERCENT          5      // この残量以下で警報振動（連続）[%]
#endif
#ifndef LOWBAT_LOW_PERCENT
#define LOWBAT_LOW_PERCENT            20     // この残量以下で「残量低下」フラグを gateway へ送る [%]
#endif
#define LOWBAT_HYSTERESIS             5      // しきい値 + この値まで戻れば解除 [%]

// =============================================
// 通信
// =============================================
#ifndef COMM_ENABLE
#define COMM_ENABLE             1       // 0: node 単体動作（WiFi / ESP-NOW を起動しない。省電力）
#endif
#ifndef COMM_SERIAL_BAUD
#if defined(ROLE_GATEWAY)
#define COMM_SERIAL_BAUD        1500000 // gateway → PC。node 0 の行を 100 Hz で出すため 115200 では足りない。
                                        // 460800 / 921600 は macOS 標準ドライバ（FTDI / CH9102）で化けるため、書き込みと同じ 1500000
#else
#define COMM_SERIAL_BAUD        115200
#endif
#endif
#define COMM_ESPNOW_CHANNEL     1       // gateway の AP チャンネル
#ifndef COMM_LOW_POWER
#define COMM_LOW_POWER          0       // 1: 送信時だけ無線を起動（省電力。node は受信できない）
#endif
#ifndef COMM_TX_PERIOD_MS
#define COMM_TX_PERIOD_MS       100     // node の定期送信周期 [ms]（状態変化時はすぐ送る）
#endif
#define COMM_SEND_TIMEOUT_MS    30      // 低電力通信で送信完了を待つ上限 [ms]
#define COMM_RX_QUEUE_LEN       16      // gateway の受信リングバッファ段数

// 低電力通信で、状態変化の送信が届かなかったときの再送
#define COMM_EVENT_RETRY_MAX    3       // 再送する回数
#define COMM_EVENT_RETRY_MS     50      // 再送の間隔 [ms]

// node の送信先（gateway の AP MAC）
// build_flags で変えるときは数値 1 個で渡す（中かっこはシェルに展開されて壊れるため）:
//   -DCOMM_GATEWAY_MAC_HEX=0x004B12A24C5D
#define COMM_HEX_TO_MAC(hex)    {(uint8_t)((uint64_t)(hex) >> 40), (uint8_t)((uint64_t)(hex) >> 32), \
                                 (uint8_t)((uint64_t)(hex) >> 24), (uint8_t)((uint64_t)(hex) >> 16), \
                                 (uint8_t)((uint64_t)(hex) >> 8), (uint8_t)(hex)}
#if defined(COMM_GATEWAY_MAC_HEX)
#define COMM_GATEWAY_MAC        COMM_HEX_TO_MAC(COMM_GATEWAY_MAC_HEX)
#elif !defined(COMM_GATEWAY_MAC)
#define COMM_GATEWAY_MAC        {0x00, 0x4B, 0x12, 0xA2, 0x4C, 0x5D}
#endif

// 予備の gateway に、壊れた gateway の AP MAC を名乗らせる（node を書き込み直さずに交換できる）。
// gateway の書き込み時に build_flags で渡す: -DGATEWAY_AP_MAC_HEX=0x004B12A24C5D
// 同じ MAC の gateway を 2 台同時に動かさないこと。

// node の識別番号（1〜255）。個体ごとに build_flags で上書きする
#ifndef NODE_ID
#define NODE_ID                 1
#endif

#define GATEWAY_MAX_NODES       8       // gateway が同時に扱う node 数

// gateway の node 対応表（MAC → JSON の "node" 番号 1〜255）
// 表にある node は、書き込み時の NODE_ID に関係なくこの番号で出力する。
// 表にない node は NODE_ID のまま出力し、追加用の 1 行をログに出す。
// MAC は node の B ボタンで出る My MAC（= STA MAC）。gateway のログにも出る。
#ifndef GATEWAY_NODE_TABLE
#define GATEWAY_NODE_TABLE \
    {"64:B7:08:85:64:54", 1},   /* node（2026-10-18 登録） */
#endif

// gateway 自身の加速度・角速度。node の JSON と同じシリアルに "node":0 の行として出す
#ifndef GATEWAY_ACCEL_ENABLE
#define GATEWAY_ACCEL_ENABLE    1
#endif
#ifndef GATEWAY_ACCEL_PERIOD_MS
#define GATEWAY_ACCEL_PERIOD_MS 10      // 出力周期 [ms]（100 Hz。ゲームのジャイロ閾値は 99 Hz で測定）
#endif
#define GATEWAY_SELF_NODE_ID    0       // gateway 自身の行の "node"（node は 1〜255 なので重ならない）

// =============================================
// 電源
// =============================================
#define POWER_CHECK_PERIOD_MS   5000
#define POWER_LOW_PERCENT       15
#ifndef POWER_AUTO_OFF_MS
#define POWER_AUTO_OFF_MS       0       // node: 動かず操作もなければこの時間で電源を切る [ms]。0 = 切らない
#endif
#define POWER_AUTO_OFF_MOVE_G   0.15f   // 加速度がこれ以上変わったら「動いた」とみなす [g]
#define POWER_LEVEL_SAMPLES     8       // 1 回の測定で平均する読み取り回数
#define POWER_LEVEL_WINDOW      6       // この回数ぶん（× POWER_CHECK_PERIOD_MS）の最大値を残量とする（振動中の電圧降下を避ける）
#define POWER_CPU_FREQ_MHZ      80      // CPU クロック [MHz]（WiFi・UART が動く下限）
#ifndef POWER_LIGHT_SLEEP_ENABLE
#define POWER_LIGHT_SLEEP_ENABLE 1      // 待ち時間を light sleep にする（通信なし・画面オフ・振動なしのときだけ）
#endif

// =============================================
// 表示
// =============================================
#define DISPLAY_PERIOD_MS       100     // LCD 更新の最小間隔 [ms]
#ifndef DISPLAY_AUTO_OFF_MS
#if defined(ROLE_NODE)
#define DISPLAY_AUTO_OFF_MS     10000   // 操作がなければこの時間で画面を消す [ms]。0 = 常時点灯
#else
#define DISPLAY_AUTO_OFF_MS     0       // gateway は USB 給電前提なので常時点灯
#endif
#endif
#define DISPLAY_BRIGHTNESS      64      // 点灯時の明るさ 0〜255

// =============================================
// ログ（LOG_LEVEL_* は core/log.h で定義）
// =============================================
#ifndef LOG_LEVEL
#define LOG_LEVEL               LOG_LEVEL_INFO
#endif

// =============================================
// 整合性チェック
// =============================================
#if NODE_ID < 1 || NODE_ID > 255
#error "NODE_ID は 1〜255 で指定してください"
#endif
#if defined(ROLE_GATEWAY) && !COMM_ENABLE
#error "gateway は COMM_ENABLE=1 が必要です"
#endif
#if defined(ROLE_GATEWAY) && GATEWAY_ACCEL_ENABLE && !MODULE_ACCEL_ENABLE
#error "GATEWAY_ACCEL_ENABLE には MODULE_ACCEL_ENABLE が必要です"
#endif
#if GATEWAY_ACCEL_PERIOD_MS < 10
#error "GATEWAY_ACCEL_PERIOD_MS は 10 以上にしてください（シリアルが埋まるため）"
#endif
#if MODULE_DRINK_ENABLE && !(MODULE_ACCEL_ENABLE && MODULE_VIBRATION_ENABLE)
#error "MODULE_DRINK_ENABLE には MODULE_ACCEL_ENABLE と MODULE_VIBRATION_ENABLE が必要です"
#endif
#if LOWBAT_ALARM_PERCENT >= LOWBAT_LOW_PERCENT
#error "LOWBAT_ALARM_PERCENT は LOWBAT_LOW_PERCENT より小さくしてください"
#endif
#if MODULE_LOWBAT_ENABLE && !MODULE_VIBRATION_ENABLE
#error "MODULE_LOWBAT_ENABLE には MODULE_VIBRATION_ENABLE が必要です"
#endif
#if POWER_AUTO_OFF_MS > 0 && !MODULE_ACCEL_ENABLE
#error "POWER_AUTO_OFF_MS には MODULE_ACCEL_ENABLE が必要です"
#endif
#if DRINK_TILT_END_PERCENT >= 100
#error "DRINK_TILT_END_PERCENT は 100 より小さくしてください"
#endif
#if defined(GATEWAY_AP_MAC_HEX) && ((GATEWAY_AP_MAC_HEX) & 0xFF) == 0
#error "GATEWAY_AP_MAC_HEX の末尾が 00 の MAC は使えません"
#endif
