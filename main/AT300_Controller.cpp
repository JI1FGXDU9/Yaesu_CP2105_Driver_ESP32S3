/* =========================================================
 * AT300_Controller.cpp
 * AT-300 Controller Main Application (ESP32-S3)
 * AT-300コントローラ メインアプリケーション（ESP32-S3）
 * =========================================================
 *
 * EN:
 * This file is the main control layer of the AT-300 controller.
 * It coordinates the overall system including:
 *
 *  - System initialization (USB, GPIO, I2C)
 *  - Main execution loop
 *  - State machine execution (process_tuning)
 *  - Communication polling (yaesu_poll)
 *
 * This module does NOT implement low-level USB or CAT logic.
 * Those are handled by the YAESU CP2105 driver.
 *
 * Responsibilities:
 *  - Start and manage system components
 *  - Execute the tuning state machine
 *  - Handle timing and scheduling
 *
 * Architecture:
 *  [Controller Layer]
 *      ├─ app_main()            ← entry point
 *      ├─ process_tuning()      ← state machine (external)
 *      ├─ GPIO control          ← local
 *      └─ yaesu_poll()          ← driver polling
 *
 *  [Driver Layer]
 *      └─ Yaesu_CP2105_driver_Ver0.0.2.cpp      ← USB / CP2105 / CAT handling
 *
 * JP:
 * 本ファイルはAT-300コントローラのメイン制御層であり、
 * システム全体の統括を行う。
 *
 * 主な役割：
 *
 *  - システム初期化（USB / GPIO / I2C）
 *  - メインループの実行
 *  - ステートマシン（process_tuning）の実行
 *  - YAESUドライバのポーリング処理（yaesu_poll）
 *
 * 本モジュールはUSBやCAT通信の低レベル処理は行わない。
 * それらはYAESU CP2105ドライバ側で処理される。
 *
 * 責務：
 *  - システム全体の起動と管理
 *  - チューニング制御ロジックの実行
 *  - タイミング制御およびスケジューリング
 *
 * 構成：
 *  [コントローラ層]
 *      ├─ app_main()            ← エントリーポイント
 *      ├─ process_tuning()      ← ステートマシン（外部）
 *      ├─ GPIO制御             ← 本ファイル内
 *      └─ yaesu_poll()          ← ドライバ処理呼び出し
 *
 *  [ドライバ層]
 *      └─ Yaesu_CP2105_driver_Ver0.0.2.cpp      ← USB / CP2105 / CAT通信
 *
 * =========================================================
 */
 
// =========================================================
// AT300 Controller - Include Section
// AT300コントローラ - インクルード定義
// =========================================================
//
// EN:
// This section includes all required headers for the controller.
// It brings in standard types, RTOS support, GPIO control,
// and project-specific modules such as LCD, board configuration,
// and state machine.
//
// JP:
// このセクションではコントローラに必要なヘッダを読み込む。
// 標準型定義、RTOS、GPIO制御に加え、LCD表示、
// ボード設定、状態管理（ステートマシン）を含む。
// =========================================================


// =========================================================
// Standard integer types
// 標準整数型定義
// =========================================================
//
// EN:
// Provides fixed-width integer types (uint8_t, uint16_t, etc.).
//
// JP:
// 固定長整数型（uint8_t など）を使用するためのヘッダ。
//
#include <stdint.h>


// =========================================================
// FreeRTOS core
// FreeRTOS コア
// =========================================================
//
// EN:
// Core FreeRTOS definitions and task management.
// Required for multitasking and delays.
//
// JP:
// FreeRTOSの基本機能とタスク制御。
// マルチタスクやディレイ処理に必要。
//
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"


// =========================================================
// GPIO driver
// GPIOドライバ
// =========================================================
//
// EN:
// Provides control of GPIO pins (input/output, level control, etc.).
// Used for controlling relays, buttons, or hardware signals.
//
// JP:
// GPIOピンの制御（入出力、レベル制御など）を行う。
// リレーやスイッチ、制御信号に使用。
//
#include "driver/gpio.h"


// =========================================================
// LCD module
// LCD表示モジュール
// =========================================================
//
// EN:
// Interface for LCD display (e.g., 16x2 via I2C).
// Used for status and debug messages.
//
// JP:
// LCD表示用インターフェース（例：I2C接続の16x2）。
// 状態表示やデバッグ表示に使用。
//
#include "lcd.h"


// =========================================================
// Board configuration
// ボード設定
// =========================================================
//
// EN:
// Defines hardware pin assignments and board-specific settings.
// Keeps hardware mapping separated from logic.
//
// JP:
// ピン配置やボード固有設定を定義。
// ハード依存部分をロジックから分離するためのヘッダ。
//
#include "board_pins.h"


// =========================================================
// State machine
// ステートマシン
// =========================================================
//
// EN:
// Controls the tuning sequence and overall system state.
// Central logic of the controller.
//
// JP:
// チューニング動作やシステム全体の状態を管理する。
// コントローラの中核ロジック。
//
#include "state_machine.h"


// =========================================================
// Function prototypes (internal)
// 内部関数プロトタイプ
// =========================================================
//
// EN:
// Local (static) functions used only within this file.
// These implement hardware initialization and tuning logic.
//
// JP:
// このファイル内でのみ使用されるローカル関数。
// GPIO初期化とチューニング処理の本体。
//
static void gpio_init_all();   // GPIO初期化

// =========================================================
// External YAESU driver interface (C linkage)
// YAESUドライバ インターフェース（Cリンケージ）
// =========================================================
//
// EN:
// These functions are implemented in the YAESU driver layer
// (CP2105 / USB / CAT).
// `extern "C"` is used to avoid C++ name mangling.
//
// JP:
// これらはYAESUドライバ層（CP2105 / USB / CAT）で実装される関数。
// C++の名前修飾を防ぐため extern "C" を使用。
//
extern "C" bool yaesu_is_ready(void);   // 無線機が使用可能か確認


extern "C" {
    esp_err_t yaesu_send(const char*);  // CATコマンド送信
    void requestRigStatus();            // 無線機状態取得要求
    void log_show(const char*, const char*, int); // 表示（LCD/LOG抽象化）
    void yaesu_poll(void);              // ドライバ定期処理（USB/状態更新）
    esp_err_t yaesu_init(void);         // ドライバ初期化
}


// =========================================================
// Shared state (saved parameters)
// 共有状態（保存パラメータ）
// =========================================================
//
// EN:
// Stores original rig settings before tuning.
// These values are restored after tuning completes.
//
// JP:
// チューニング前の無線機状態を保存。
// チューニング後に元へ戻すために使用。
//
//extern char saved_mode[16];   // モード保存（例: USB, CW）
//extern char saved_power[16];  // 出力保存（例: 010=10W）


// =========================================================
// Application entry point (FreeRTOS task)
// アプリケーションエントリポイント
// =========================================================
//
// EN:
// Main entry point called by ESP-IDF.
// Initializes driver, hardware, and starts main loop.
//
// Flow:
// 1. Initialize YAESU driver
// 2. Initialize GPIO and I2C (LCD etc.)
// 3. Loop:
//      - Execute tuning state machine
//      - Poll YAESU driver (USB/CAT processing)
//      - Small delay (10ms)
//
// JP:
// ESP-IDFから呼ばれるメイン関数。
// ドライバとハードを初期化し、メインループを実行。
//
// 処理の流れ：
// 1. YAESUドライバ初期化
// 2. GPIO / I2C 初期化
// 3. 無限ループ
//      - チューニング処理（ステートマシン）
//      - YAESUドライバのポーリング
//      - 10ms待機
//
extern "C" void app_main(void)
{
    yaesu_init();      // YAESUドライバ初期化（USB / CP2105）
    gpio_init_all();   // GPIO初期化
    i2c_init();        // I2C初期化（LCDなど）

    vTaskDelay(pdMS_TO_TICKS(50));   // ★追加（重要）

    lcd_init();                      // ★これ追加
    
    while (1)
    {
        process_tuning();  // チューニング状態管理

        yaesu_poll();      // USB/CAT処理（必須周期処理）

        vTaskDelay(pdMS_TO_TICKS(10)); // CPU負荷軽減
    }
}


/* =========================================================
 * STATE MACHINE
 * ステートマシン定義
 *
 * Arduino版と同じ状態遷移
 * ========================================================= */
enum STATE {
    IDLE,      // 待機状態
    REQUEST,   // チューニング開始待ち（CAT応答待ち）
    TUNING,    // チューニング中
    HOLD,      // チューニング終了後の待機
    ERROR      // エラー状態（LED点滅）
};

/* 現在の状態 */
static STATE state = IDLE;

/* =========================================================
 * LCD state tracking
 * LCD表示状態管理（同じ表示を繰り返さない）
 * ========================================================= */
static STATE lastState = (STATE)-1;
/* =========================================================
 * FLAGS
 * フラグ
 * ========================================================= */

/* LEDのON/OFF状態（点滅制御用） */
static bool ledState = false;

/* ERROR後にSWが一度離されたか確認 */
static bool swReleasedAfterError = true;


/* =========================================================
 * GPIO pin definition
 * GPIOピン定義
 * ========================================================= */
//const int pinDISP = 15;   // LED indicator / LED表示
//const int pinTS   = 16;   // AT-300 TS (Tune Start) / チューニング開始信号
//const int pinRIG  = 4;    // RIG select (unused now) / 未使用
//const int pinTT   = 6;    // AT-300 TT (Tune status) / チューニング状態入力
//const int pinSW   = 5;    // Tune switch / チューニング開始スイッチ




/* =========================================================
 * GPIO init
 * GPIO初期化
 * ========================================================= */
static void gpio_init_all()
{
    /* -----------------------------------------------------
     * Output pins
     * 出力ピン設定
     * ----------------------------------------------------- */
    gpio_config_t io_out = {};
    io_out.mode = GPIO_MODE_OUTPUT;
    io_out.pin_bit_mask =
        (1ULL << pinDISP) |
        (1ULL << pinTS);
    gpio_config(&io_out);

    /* -----------------------------------------------------
     * Input pins
     * 入力ピン設定
     * ----------------------------------------------------- */
    gpio_config_t io_in = {};
    io_in.mode = GPIO_MODE_INPUT;
    io_in.pin_bit_mask =
        (1ULL << pinTT) |
        (1ULL << pinSW);
    io_in.pull_up_en = GPIO_PULLUP_ENABLE;  // スイッチ用
    gpio_config(&io_in);

    /* 初期状態 */
    gpio_set_level((gpio_num_t)pinDISP, 0);
    gpio_set_level((gpio_num_t)pinTS,   0);
}


