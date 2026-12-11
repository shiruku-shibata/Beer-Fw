#include "core/power.h"

#include <M5Unified.h>
#include <esp_sleep.h>
#include "config.h"
#include "core/log.h"

static int      s_level      = -1;
static uint32_t s_lastCheck  = 0;
static bool     s_lowWarned  = false;
static int      s_history[POWER_LEVEL_WINDOW];   // 直近の測定値 [%]
static size_t   s_historyCount = 0;
static size_t   s_historyNext  = 0;

/**
 * @brief 電池残量を測り、直近 POWER_LEVEL_WINDOW 回の最大値を返す。
 *        M5StickC Plus2 の残量は電池電圧の読み取り値なので、振動中は電圧降下で低く出る。
 *        低い方にしかずれないため、最大値を取れば静止時の値に近くなる。
 *
 * @return 残量 [%]。取得できなければ負
 */
static int measureLevel(void)
{
    int sum = 0;
    for (int i = 0; i < POWER_LEVEL_SAMPLES; i++) {
        int level = M5.Power.getBatteryLevel();
        if (level < 0) return level;
        sum += level;
    }

    s_history[s_historyNext] = sum / POWER_LEVEL_SAMPLES;
    s_historyNext = (s_historyNext + 1) % POWER_LEVEL_WINDOW;
    if (s_historyCount < POWER_LEVEL_WINDOW) s_historyCount++;

    int best = 0;
    for (size_t i = 0; i < s_historyCount; i++) {
        if (s_history[i] > best) best = s_history[i];
    }
    return best;
}

/**
 * @brief 電池残量を初回取得してログに出す。
 */
void power_init(void)
{
    s_level     = measureLevel();
    s_lastCheck = millis();
    LOG_I("Battery: %d%%", s_level);
}

/**
 * @brief POWER_CHECK_PERIOD_MS ごとに電池残量を取り直し、POWER_LOW_PERCENT 以下になったら 1 回だけ警告ログを出す。
 *
 * @param now 現在時刻 [ms]
 */
void power_update(uint32_t now)
{
    if (now - s_lastCheck < POWER_CHECK_PERIOD_MS) return;
    s_lastCheck = now;

    s_level = measureLevel();

    bool low = (s_level >= 0 && s_level <= POWER_LOW_PERCENT);
    if (low && !s_lowWarned) {
        LOG_W("Battery low: %d%%", s_level);
    }
    s_lowWarned = low;
}

/**
 * @brief 最後に取得した電池残量 [%] を返す（未取得・取得失敗時は負）。
 */
int power_battery_level(void)
{
    return s_level;
}

/**
 * @brief 電源を切る。戻らない。
 */
void power_off(void)
{
    LOG_I("Power off");
    Serial.flush();
    // light sleep で使った復帰タイマーが残っていると、deep sleep からすぐ起きてしまう
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_37, 0);   // USB 給電中はボタン A で起きる
    M5.Power.powerOff();
}

/**
 * @brief 次の処理まで待つ。allow_sleep なら light sleep、そうでなければ delay()（CPU はアイドル）。
 *
 * @param ms 待ち時間 [ms]
 * @param allow_sleep light sleep してよいか（無線・PWM・画面が止まっていること）
 */
void power_wait(uint32_t ms, bool allow_sleep)
{
    if (ms == 0) return;

#if POWER_LIGHT_SLEEP_ENABLE
    if (allow_sleep && ms >= 2) {
        Serial.flush();   // 送信途中のログを出し切ってから眠る
        esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000);
        esp_light_sleep_start();
        return;
    }
#else
    (void)allow_sleep;
#endif

    delay(ms);
}
