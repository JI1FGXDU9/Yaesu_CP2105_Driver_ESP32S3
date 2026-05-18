// =========================================================
// State Machine (Tuning Control)
// =========================================================
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#include "board_pins.h"
#include "lcd.h"
#include "state_machine.h"

/* =========================================================
 * TIMER VARIABLES
 * タイマー変数（millis相当）
 * ========================================================= */

/* REQUEST開始時間（TTがLOWになるまでの監視） */
static uint32_t requestStartTime = 0;

/* TUNING開始時間（TTがLOWのままの監視） */
static uint32_t tuningStartTime  = 0;

/* HOLD開始時間（終了後の待機） */
static uint32_t holdStartTime    = 0;

/* LED点滅用タイマー */
static uint32_t blinkTime        = 0;

extern "C" {
    bool yaesu_is_ready(void);
    esp_err_t yaesu_send(const char*);
    void requestRigStatus(void);
    void log_show(const char*, const char*, int);
}

// 状態定義
typedef enum {
    IDLE,
    REQUEST,
    TUNING,
    HOLD,
    ERROR
} STATE;

static STATE state = IDLE;
static STATE lastState = IDLE;

extern bool catReady;
extern char saved_mode[16];
extern char saved_power[16];

// =========================================================
// Main state machine
// =========================================================
/* =========================================================
 * process_tuning
 * ステートマシン本体（Arduino版完全移植）
 *
 * ・SWのみ → 20秒でERROR
 * ・TT LOWが15秒続く → ERROR
 * ・ERRORはSW再押しで解除
 * ========================================================= */
void process_tuning()
{
    if (!yaesu_is_ready()) {
        return;
    }
    /* -----------------------------------------------------
     * 入力取得
     * ----------------------------------------------------- */
    bool sw = gpio_get_level((gpio_num_t)pinSW);
    bool tt = gpio_get_level((gpio_num_t)pinTT);

    /* millis相当 */
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;

    /* -----------------------------------------------------
     * 状態変化時だけLCD表示
     * LCD display only when the state changes.
     * ----------------------------------------------------- */
    if (state != lastState)
    {
        lastState = state;
    
        switch (state)
        {
            case IDLE:
                log_show("READY", "", 0);         // LOG
                lcd_state("READY", "");           // LCD
                break;
    
            case REQUEST:
                log_show("TUNE REQUEST", "", 0);  // LOG
                lcd_state("TUNE", "");            // LCDは簡潔
                break;
    
            case TUNING:
                log_show("TUNE RUN", "", 0);
                lcd_state("TUNE", "");
                break;
    
            case HOLD:
                log_show("TUNE DONE", "", 0);
                lcd_state("TUNE", "");
                break;
    
            case ERROR:
                log_show("ERROR", "", 0);
                lcd_state("ERROR", "");
                break;
        }
    }
    switch (state)
    {
    /* =====================================================
     * IDLE（待機）
     * ===================================================== */
    case IDLE:

        gpio_set_level((gpio_num_t)pinTS, 0);
        gpio_set_level((gpio_num_t)pinDISP, 0);

        static bool ledState = false;
        static bool swReleasedAfterError = true;

        /* SW押されたら開始 */
        if (sw == 0) {
            log_show("TUNING", "START", 0);

            requestRigStatus();   // CAT取得

            requestStartTime = now;
            state = REQUEST;
        }
        break;


    /* =====================================================
     * REQUEST（TT LOW待ち）
     * ===================================================== */
    case REQUEST:

        /* CAT取得完了 */
        if (catReady) {

            catReady = false;

            /* モード + 出力 */
            yaesu_send("MD05;PC010;");

            /* TS ON */
            gpio_set_level((gpio_num_t)pinTS, 1);
            gpio_set_level((gpio_num_t)pinDISP, 1);

            /* TX開始（重要） */
            vTaskDelay(pdMS_TO_TICKS(500));
            yaesu_send("TX1;");

            requestStartTime = now;
        }

        /* TT LOW → チューニング開始 */
        if (tt == 0) {
            tuningStartTime = now;
            state = TUNING;
        }

        /* ★20秒でERROR（あなたの仕様） */
        if (now - requestStartTime > 20000) {

            yaesu_send("TX0;");
            vTaskDelay(pdMS_TO_TICKS(200));

            yaesu_send(saved_mode);
            yaesu_send(saved_power);

            gpio_set_level((gpio_num_t)pinTS, 0);

            log_show("ERROR", "NO TT", 0);

            blinkTime = now;
            state = ERROR;
            swReleasedAfterError = false;
        }
        break;


    /* =====================================================
     * TUNING（チューニング中）
     * ===================================================== */
    case TUNING:

        /* TT HIGH → 完了 */
        if (tt == 1) {
            vTaskDelay(pdMS_TO_TICKS(500));
            yaesu_send("TX0;");
            vTaskDelay(pdMS_TO_TICKS(1000));

            yaesu_send(saved_mode);
            yaesu_send(saved_power);

            holdStartTime = now;
            state = HOLD;
        }

        /* ★15秒でERROR（あなたの仕様） */
        else if (now - tuningStartTime > 15000) {

            yaesu_send("TX0;");
            vTaskDelay(pdMS_TO_TICKS(200));

            yaesu_send(saved_mode);
            yaesu_send(saved_power);

            gpio_set_level((gpio_num_t)pinTS, 0);

            log_show("ERROR", "TT STUCK", 0);

            blinkTime = now;
            state = ERROR;
            swReleasedAfterError = false;
        }
        break;


    /* =====================================================
     * HOLD（終了後待機）
     * ===================================================== */
    case HOLD:

        /* 1秒後に終了 */
        if (now - holdStartTime > 1000) {

            gpio_set_level((gpio_num_t)pinTS, 0);
            gpio_set_level((gpio_num_t)pinDISP, 0);

            log_show("READY", "", 0);

            state = IDLE;
        }
        break;


    /* =====================================================
     * ERROR（点滅）
     * ===================================================== */
    case ERROR:

        gpio_set_level((gpio_num_t)pinTS, 0);

        /* LED点滅（500ms） */
        if (now - blinkTime > 500) {
            blinkTime = now;
            ledState = !ledState;
            gpio_set_level((gpio_num_t)pinDISP, ledState);
        }

        /* SW離された */
        if (sw == 1) {
            swReleasedAfterError = true;
        }

        /* SW再押しで復帰 */
        if (swReleasedAfterError && sw == 0) {

            log_show("RETRY", "", 0);

            gpio_set_level((gpio_num_t)pinDISP, 0);

            requestRigStatus();

            requestStartTime = now;
            ledState = false;

            state = REQUEST;
        }
        break;
    }
}
