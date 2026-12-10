/**
 * 飲酒検出モジュール（ビールジョッキ用）
 *
 * ジョッキに入れた M5Stick の傾きから「飲んでいる」状態を検出し、
 * 傾けている間ゴクゴクと飲んでいるような振動を出す。
 *
 * 【操作】ボタン A
 * - 起動直後は停止中。A を押して離すと、その時の静止姿勢を「直立」の基準にして検出を始める。
 *   ジョッキを机に置いた状態で押すこと。静止するまで測り直し、取れたら短く、
 *   DRINK_CALIB_TIMEOUT_MS 以内に取れなければ長く振動する（取れなければ前の基準に戻る。なければ停止）。
 * - 検出中に A を短く押すと基準を取り直す。DRINK_STOP_HOLD_MS 以上長押しすると停止。
 *   ただし画面が消えているときの短押しは、画面を点けるだけ（手に持ったまま基準を取り直さないため）。
 *
 * 【検出】
 * - 基準からの傾きが DRINK_TILT_START_DEG を DRINK_START_HOLD_MS 続いたら飲み始め、
 *   DRINK_TILT_END_DEG を下回ったら飲み終わり（ヒステリシス）。
 * - 傾きの方向は問わない（M5Stick の入れ向きに依存しないため）。
 *
 * 【振動】DRINK_VIB_CONTINUOUS = 1（既定）は飲んでいる間ずっと振動する。
 *        0 は 1 回の「ゴクッ」= GULP_PATTERN のパルス列を繰り返す。傾きが深いほど間隔が短くなる。
 *        ゴクッ回数はどちらでも同じ間隔で数える。
 *        DRINK_VIB_MAX_MS を超えたら振動だけ止める（active とゴクッ回数はそのまま）。
 *
 * 【依存】accel（傾き）、vibration（振動）
 * 【送信データ】DrinkPayload 4 バイト
 * 【JSON】"drink":{"armed":1,"active":1,"tilt":52,"gulps":12}
 */

#include "config.h"
#if MODULE_DRINK_ENABLE

#include <M5Unified.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "core/display.h"
#include "core/log.h"
#include "core/protocol.h"
#include "modules/accel.h"
#include "modules/module.h"
#include "modules/vibration.h"

typedef struct __attribute__((packed)) {
    uint8_t  flags;      // DRINK_FLAG_*
    uint8_t  tilt_deg;   // 基準からの傾き [deg]
    uint16_t gulps;      // 起動からの累計ゴクッ回数
} DrinkPayload;

#define DRINK_FLAG_ACTIVE      0x01   // 飲んでいる
#define DRINK_FLAG_ARMED       0x02   // 検出中（基準が取れている）
#define DRINK_FLAG_CALIBRATING 0x04   // 基準を取得中

// =============================================
// ゴクッ 1 回分の振動パターン（ゴ・ク の 2 打）
// =============================================
typedef struct {
    uint8_t  strength;   // [%]
    uint16_t on_ms;
    uint16_t off_ms;     // 次のパルスまでの休み
} Pulse;

static const Pulse GULP_PATTERN[] = {
    {DRINK_GULP_STRENGTH, DRINK_GULP_ON1_MS, DRINK_GULP_GAP_MS},   // ゴ
    {DRINK_GULP_STRENGTH, DRINK_GULP_ON2_MS, 0},                   // ク
};
static constexpr size_t GULP_PULSES = sizeof(GULP_PATTERN) / sizeof(GULP_PATTERN[0]);
static constexpr uint32_t GULP_CYCLE_MS = DRINK_GULP_ON1_MS + DRINK_GULP_GAP_MS + DRINK_GULP_ON2_MS;   // 間隔を除く 1 回分

// =============================================
// 状態
// =============================================
typedef enum { ST_STOPPED, ST_CALIBRATING, ST_IDLE, ST_TILTING, ST_DRINKING } DrinkState;

static DrinkState s_state = ST_STOPPED;

// 姿勢
static float    s_ref[3]       = {0, 0, 1};   // 直立時の重力方向（単位ベクトル）
static float    s_filt[3]      = {0, 0, 0};   // ローパス後の加速度
static float    s_calibSum[3]  = {0, 0, 0};
static float    s_calibSqSum   = 0;           // |a|^2 の合計（ばらつきの計算用）
static uint16_t s_calibCount   = 0;
static uint32_t s_calibStartMs = 0;
static bool     s_hasRef       = false;       // 基準を 1 度でも取れたか
static float    s_tiltDeg      = 0;

// 遷移・振動タイミング
static uint32_t s_tiltSinceMs  = 0;
static uint32_t s_nextPulseMs  = 0;
static size_t   s_pulseIndex   = 0;
static uint32_t s_drinkStartMs = 0;           // 飲み始めた時刻（振動の上限用）
static uint16_t s_gulps        = 0;
static bool     s_prevBtn      = false;
static uint32_t s_btnDownMs    = 0;
static bool     s_btnWakeOnly  = false;       // この押下は画面の点灯だけに使う
static bool     s_event        = false;   // 状態が変わった（すぐ送る）

/**
 * @brief 基準の測定値を捨てて、最初から測り直す。
 */
static void resetCalibWindow(void)
{
    s_calibCount = 0;
    s_calibSqSum = 0;
    memset(s_calibSum, 0, sizeof(s_calibSum));
}

/**
 * @brief 直立基準の取り直しを始める。
 *
 * @param now 現在時刻 [ms]
 */
static void startCalibration(uint32_t now)
{
    s_state        = ST_CALIBRATING;
    s_event        = true;   // 飲んでいる途中なら「飲み終わり」をすぐ送る
    s_calibStartMs = now;
    resetCalibWindow();
    vibration_stop();
    LOG_I("Drink: calibrating... keep the mug upright and still");
}

/**
 * @brief 検出を止める（ボタン A 長押し）。
 */
static void stopDetection(void)
{
    s_state  = ST_STOPPED;
    s_hasRef = false;   // 止めている間に M5Stick を入れ直すことがあるので、前の基準は使わない
    s_event  = true;
    vibration_stop();
    LOG_I("Drink: stopped (press A to start)");
}

/**
 * @brief ボタン A を処理する。離した時点で判定する（押している間は姿勢が乱れるため）。
 */
static void handleButton(uint32_t now)
{
    bool btn = M5.BtnA.isPressed();
    if (btn && !s_prevBtn) {
        s_btnDownMs   = now;
        s_btnWakeOnly = (s_state != ST_STOPPED) && display_woke_from_off();
    }
    if (!btn && s_prevBtn) {
        if (now - s_btnDownMs >= DRINK_STOP_HOLD_MS) {
            stopDetection();
        } else if (!s_btnWakeOnly) {
            startCalibration(now);   // 停止中なら開始、検出中なら基準の取り直し
        }
    }
    s_prevBtn = btn;
}

/**
 * @brief 加速度ベクトルと基準のなす角 [deg] を求める。
 */
static float angleFromRef(const float *a)
{
    float norm = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if (norm < 0.1f) return s_tiltDeg;   // 自由落下に近いときは前回値を保つ

    float c = (a[0] * s_ref[0] + a[1] * s_ref[1] + a[2] * s_ref[2]) / norm;
    if (c > 1.0f)  c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    return acosf(c) * 180.0f / (float)M_PI;
}

/**
 * @brief 傾きに応じたゴクッの間隔 [ms]。深く傾けるほど短い。
 */
static uint32_t gulpInterval(float tilt)
{
    float r = (tilt - DRINK_TILT_START_DEG) / (90.0f - DRINK_TILT_START_DEG);
    if (r < 0) r = 0;
    if (r > 1) r = 1;
    return DRINK_GULP_INTERVAL_SLOW_MS
         - (uint32_t)(r * (DRINK_GULP_INTERVAL_SLOW_MS - DRINK_GULP_INTERVAL_FAST_MS));
}

/**
 * @brief 飲んでいる間の振動パターンを進める。
 */
static void runGulp(uint32_t now)
{
    if ((int32_t)(now - s_nextPulseMs) < 0) return;

    const Pulse &p = GULP_PATTERN[s_pulseIndex];
    if (now - s_drinkStartMs < DRINK_VIB_MAX_MS) vibration_start(p.strength, p.on_ms);

    if (s_pulseIndex == 0) s_gulps++;

    s_pulseIndex++;
    if (s_pulseIndex < GULP_PULSES) {
        s_nextPulseMs = now + p.on_ms + p.off_ms;
    } else {
        s_pulseIndex  = 0;
        s_nextPulseMs = now + p.on_ms + gulpInterval(s_tiltDeg);
    }
}

/**
 * @brief 飲んでいる間の連続振動を保ち、ゴクッ回数をパターン時と同じ間隔で数える。
 */
static void runContinuous(uint32_t now)
{
    if (now - s_drinkStartMs >= DRINK_VIB_MAX_MS) {
        if (vibration_is_active()) vibration_stop();
    } else if (!vibration_is_active()) {
        vibration_start(DRINK_CONTINUOUS_STRENGTH, 0);   // 電池警報が明けたら再開する
    }

    if ((int32_t)(now - s_nextPulseMs) < 0) return;
    s_gulps++;
    s_nextPulseMs = now + GULP_CYCLE_MS + gulpInterval(s_tiltDeg);
}

/**
 * @brief 直立基準の取得を進める。静止した 0.5 秒が取れたら検出を始める。
 *
 * @param now 現在時刻 [ms]
 * @param a   加速度 [g]（フィルタ前）
 */
static void runCalibration(uint32_t now, const float *a)
{
    if (now - s_calibStartMs < DRINK_CALIB_SETTLE_MS) return;

    for (int i = 0; i < 3; i++) {
        s_calibSum[i] += a[i];
        s_calibSqSum  += a[i] * a[i];
    }
    if (++s_calibCount < DRINK_CALIB_SAMPLES) return;

    float mean[3];
    for (int i = 0; i < 3; i++) mean[i] = s_calibSum[i] / s_calibCount;
    float norm2 = mean[0] * mean[0] + mean[1] * mean[1] + mean[2] * mean[2];
    float norm  = sqrtf(norm2);
    float var   = s_calibSqSum / s_calibCount - norm2;   // 平均からのずれの 2 乗平均
    float dev   = (var > 0) ? sqrtf(var) : 0;
    resetCalibWindow();

    if (dev <= DRINK_CALIB_STILL_G && norm >= DRINK_CALIB_NORM_MIN_G && norm <= DRINK_CALIB_NORM_MAX_G) {
        for (int i = 0; i < 3; i++) {
            s_ref[i]  = mean[i] / norm;
            s_filt[i] = mean[i];
        }
        s_hasRef = true;
        s_state  = ST_IDLE;
        s_event  = true;
        vibration_start(DRINK_CONTINUOUS_STRENGTH, DRINK_CUE_OK_MS);
        LOG_I("Drink: upright = (%.2f, %.2f, %.2f) dev=%.3f g", s_ref[0], s_ref[1], s_ref[2], dev);
        return;
    }

    LOG_I("Drink: not still (dev=%.3f g, norm=%.2f g), retrying", dev, norm);
    if (now - s_calibStartMs < DRINK_CALIB_TIMEOUT_MS) return;

    s_state = s_hasRef ? ST_IDLE : ST_STOPPED;
    s_event = true;
    vibration_start(DRINK_CONTINUOUS_STRENGTH, DRINK_CUE_FAIL_MS);
    LOG_W("Drink: calibration failed, %s", s_hasRef ? "keeping the previous reference" : "stopped");
}

// =============================================
// Module インターフェース
// =============================================
/**
 * @brief [Module.init] 停止状態（ボタン A 待ち）で始める。
 */
static bool drink_init(void)
{
    s_state = ST_STOPPED;
    LOG_I("Drink: press A to start");
    return true;
}

/**
 * @brief [Module.update] ボタン A を処理し、加速度をローパスして傾きを求め、
 *        状態（基準取得→待機→傾き中→飲んでいる）を進める。飲んでいる間はゴクッの振動を出す。
 */
static void drink_update(void)
{
    uint32_t now = millis();

    handleButton(now);
    if (s_state == ST_STOPPED) return;

    float a[3];
    if (!accel_get(&a[0], &a[1], &a[2])) return;

    // ローパスフィルタ（手ぶれ・液面の揺れを抑える）
    for (int i = 0; i < 3; i++) {
        s_filt[i] += DRINK_FILTER_ALPHA * (a[i] - s_filt[i]);
    }

    // ---- 直立基準の取得 ----
    if (s_state == ST_CALIBRATING) {
        runCalibration(now, a);
        return;
    }

    s_tiltDeg = angleFromRef(s_filt);

    // ---- 状態遷移 ----
    switch (s_state) {
    case ST_IDLE:
        if (s_tiltDeg >= DRINK_TILT_START_DEG) {
            s_state       = ST_TILTING;
            s_tiltSinceMs = now;
        }
        break;

    case ST_TILTING:
        if (s_tiltDeg < DRINK_TILT_END_DEG) {
            s_state = ST_IDLE;
        } else if (now - s_tiltSinceMs >= DRINK_START_HOLD_MS) {
            s_state       = ST_DRINKING;
            s_event       = true;
            s_pulseIndex  = 0;
            s_nextPulseMs = now;
            s_drinkStartMs = now;
            LOG_I("Drink: start (tilt %.0f deg)", s_tiltDeg);
        }
        break;

    case ST_DRINKING:
        if (s_tiltDeg < DRINK_TILT_END_DEG) {
            s_state = ST_IDLE;
            s_event = true;
            vibration_stop();
            LOG_I("Drink: stop (gulps %u)", s_gulps);
        } else {
#if DRINK_VIB_CONTINUOUS
            runContinuous(now);
#else
            runGulp(now);
#endif
        }
        break;

    default:
        break;
    }
}

/**
 * @brief [Module.take_event] 状態が変わっていれば true を返し、フラグを下ろす。
 */
static bool drink_take_event(void)
{
    bool e = s_event;
    s_event = false;
    return e;
}

/**
 * @brief [Module.encode] フラグ（飲んでいる / 検出中）・傾き・累計ゴクッ回数を 4 バイトにする。
 */
static size_t drink_encode(uint8_t *buf, size_t cap)
{
    if (cap < sizeof(DrinkPayload)) return 0;
    DrinkPayload p;
    p.flags    = 0;
    if (s_state == ST_DRINKING) p.flags |= DRINK_FLAG_ACTIVE;
    if (s_state == ST_CALIBRATING) p.flags |= DRINK_FLAG_CALIBRATING;
    else if (s_state != ST_STOPPED) p.flags |= DRINK_FLAG_ARMED;
    p.tilt_deg = (uint8_t)(s_tiltDeg + 0.5f);
    p.gulps    = s_gulps;
    memcpy(buf, &p, sizeof(p));
    return sizeof(p);
}

/**
 * @brief [Module.to_json] 受信データを "drink":{"armed","active","tilt","gulps"} にする。
 */
static int drink_to_json(const uint8_t *data, size_t len, char *out, size_t cap)
{
    if (len != sizeof(DrinkPayload)) return 0;
    DrinkPayload p;
    memcpy(&p, data, sizeof(p));
    return snprintf(out, cap, "\"drink\":{\"armed\":%u,\"active\":%u,\"tilt\":%u,\"gulps\":%u}",
                    (p.flags & DRINK_FLAG_ARMED) ? 1 : 0, (p.flags & DRINK_FLAG_ACTIVE) ? 1 : 0, p.tilt_deg, p.gulps);
}

/**
 * @brief [Module.to_text] 受信データを LCD 用の 1 行にする（停止中は "PRESS A"、基準の取得中は "HOLD STILL"）。
 */
static int drink_to_text(const uint8_t *data, size_t len, char *out, size_t cap)
{
    if (len != sizeof(DrinkPayload)) return 0;
    DrinkPayload p;
    memcpy(&p, data, sizeof(p));
    if (p.flags & DRINK_FLAG_CALIBRATING) return snprintf(out, cap, "HOLD STILL\n");
    if (!(p.flags & DRINK_FLAG_ARMED))    return snprintf(out, cap, "PRESS A\n");
    return snprintf(out, cap, "%s %3udeg #%u\n", (p.flags & DRINK_FLAG_ACTIVE) ? "GOKU" : "----", p.tilt_deg, p.gulps);
}

extern const Module module_drink;
const Module module_drink = {
    "drink",
    MODULE_ID_DRINK,
    DRINK_PERIOD_MS,
    drink_init,
    drink_update,
    drink_encode,
    drink_to_json,
    drink_to_text,
    nullptr,
    drink_take_event,
};

#endif  // MODULE_DRINK_ENABLE
