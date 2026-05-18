// =========================================================
// YAESU CAT Driver (ESP-IDF / CP2105 / USB Host)
// YAESU CATドライバー（ESP-IDF / CP2105 / USB Host）
// yaesu_cat_driver_Ver0.0.2.cpp
// =========================================================
//
// EN:
// CP2105-based USB Host driver for ESP32-S3.
// This driver communicates with YAESU transceivers via CAT over USB.
//
// Logging is handled by log_show(), which outputs to ESP_LOG.
// LCD display is handled separately by lcd_state().
//
// Note:
// This driver is responsible only for rig control (CAT).
// Tuner control (e.g. AT-300) and UI handling are implemented
// in higher-level logic (state machine).
//
// JP:
// ESP32-S3用のCP2105ベースUSBホストドライバー。
// USB経由でYAESU無線機をCAT制御する。
//
// ログ出力は log_show() により ESP_LOG に出力される。
// LCD表示は lcd_state() により別管理される。
//
// 注意：
// 本ドライバーは無線機制御（CAT）のみを担当する。
// チューナー制御（AT-300）や表示処理は、
// 上位ロジック（ステートマシン）で実装する。
// =========================================================


#include <stdio.h>
#include <string.h>
#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_err.h"


#include "usb/usb_host.h"
#include "usb/usb_types_ch9.h"
#include "lcd.h"
#include "state_machine.h"


// ---------------------------------------------------------
// Log tag / ログタグ
// ---------------------------------------------------------
static const char *TAG = "CP2105_MIN";


// =========================================================
// Control transfer synchronization flag
// 制御転送同期フラグ
// =========================================================
//
// EN:
// Flag used to wait for completion of USB control transfers.
// Set to true inside callback when transfer is finished.
//
// JP:
// USB制御転送の完了待ちに使用するフラグ。
// コールバック内で完了時にtrueになる。
//
static volatile bool done_flag = false;

// =========================================================
// Shared CAT state (GLOBAL)
// =========================================================
bool catReady = false;
/* =========================================================
 * SAVED RIG STATE
 * 無線機状態保存
 * ========================================================= */
/* 元のモード（例: MD02; など） */
char saved_mode[16] = {0};
/* 元の出力（例: PC100; など） */
char saved_power[16] = {0};

// ---------------------------------------------------------
// Control transfer callback
// 制御転送コールバック
// ---------------------------------------------------------
//
// EN:
// Called when a control transfer completes.
// Used to signal main loop that transfer is done.
//
// JP:
// 制御転送完了時に呼ばれる。
// メイン処理に完了を通知するために使用。
//
static void ctrl_transfer_cb(usb_transfer_t *t)
{
    done_flag = true;
}


// =========================================================
// HUB interrupt transfer synchronization flag
// HUB割り込み転送同期フラグ
// =========================================================
//
// EN:
// Used to detect completion of HUB interrupt transfers
// (e.g., port status change notifications).
//
// JP:
// HUBの割り込み転送（ポート状態変化通知など）の
// 完了検出に使用するフラグ。
//
static volatile bool hub_int_done = false;


// ---------------------------------------------------------
// HUB interrupt callback
// HUB割り込みコールバック
// ---------------------------------------------------------
//
// EN:
// Called when HUB interrupt transfer completes.
// Signals that port status change has been received.
//
// JP:
// HUB割り込み転送完了時に呼ばれる。
// ポート状態変化の通知受信を示す。
//
static void hub_int_cb(usb_transfer_t *t)
{
    hub_int_done = true;
}


// =========================================================
// HUB control helper functions (forward declaration)
// HUB制御補助関数（前方宣言）
// =========================================================
//
// EN:
// Functions to control HUB port features such as power and reset.
// Implemented later in this file.
//
// JP:
// HUBポートの電源ON/OFFやリセットなどを制御する関数。
// 実装はこのファイルの後半にある。
//
static esp_err_t hub_set_port_feature(
        usb_device_handle_t dev_hdl,
        uint8_t port,
        uint16_t feature);

static esp_err_t hub_clear_port_feature(
        usb_device_handle_t dev_hdl,
        uint8_t port,
        uint16_t feature);


/* =========================================================
 * CP2105 modem control (from Linux cp210x.c)
 * CP2105 モデム制御（Linux cp210x.c 由来）
 * =========================================================
 *
 * EN:
 * Definitions for controlling DTR/RTS signals via CP2105.
 * Used to enable/disable modem control lines.
 *
 * JP:
 * CP2105のDTR/RTS制御用定義。
 * モデム制御ラインのON/OFFに使用する。
 * =========================================================
 */

#define CP210X_SET_MHS              0x07   // EN: Set modem handshake signals
                                            // JP: モデム制御信号設定

#define CONTROL_DTR                 0x0001 // EN: DTR signal
                                            // JP: DTR信号

#define CONTROL_RTS                 0x0002 // EN: RTS signal
                                            // JP: RTS信号

#define CONTROL_WRITE_DTR           0x0100 // EN: Apply DTR change
                                            // JP: DTR変更適用

#define CONTROL_WRITE_RTS           0x0200 // EN: Apply RTS change
                                            // JP: RTS変更適用

#define CP210X_PURGE                0x12   // EN: Purge buffers
                                            // JP: バッファクリア

#define PURGE_TX                    0x0004 // EN: Clear TX buffer
                                            // JP: 送信バッファクリア


/* =========================================================
 * LOG output
 * ログ出力関数（シリアル専用）
 *
 * EN:
 * Outputs messages to the serial log (ESP_LOG).
 * LCD display is handled separately by lcd_state().
 *
 * JP:
 * シリアルログ（ESP_LOG）専用の出力関数。
 * LCD表示は lcd_state() で別管理する。
 * ========================================================= */
extern "C" void log_show(const char *line1, const char *line2, int delay_ms)
{
    /* -----------------------------------------------------
     * Output to serial log
     * シリアルログ出力
     * ----------------------------------------------------- */
    if (line2 && strlen(line2) > 0) {
        ESP_LOGI(TAG, "%s %s", line1, line2);
    } else {
        ESP_LOGI(TAG, "%s", line1);
    }

    /* -----------------------------------------------------
     * Optional delay
     * 必要に応じて待機
     * ----------------------------------------------------- */
    if (delay_ms > 0) {
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

/* =========================================================
 * CP2105 definitions (from Linux cp210x.c)
 * CP2105 定義（Linux cp210x.c 由来）
 * =========================================================
 *
 * EN:
 * Definitions for Silicon Labs CP2105 USB-to-UART bridge.
 * Used to control YAESU transceiver via CAT over USB.
 * This uses a vendor-specific protocol (not CDC).
 *
 * JP:
 * Silicon Labs製 CP2105 USB-UARTブリッジ用定義。
 * USB経由でYAESU無線機のCAT制御を行う。
 * CDCではなくベンダー独自プロトコルを使用する。
 *
 * =========================================================
 */

// ---------------------------------------------------------
// Device identification / デバイス識別
// ---------------------------------------------------------
#define CP2105_VID                 0x10C4   // EN: Silicon Labs Vendor ID
                                            // JP: Silicon LabsのベンダーID

#define CP2105_PID                 0xEA70   // EN: CP2105 Product ID
                                            // JP: CP2105のプロダクトID


// ---------------------------------------------------------
// Max packet size (Bulk transfer) / 最大パケットサイズ
// ---------------------------------------------------------
#define CP2105_MPS                 64       // EN: Bulk endpoint max packet size (64 bytes)
                                            // JP: Bulkエンドポイント最大サイズ（64バイト）


// ---------------------------------------------------------
// USB request type (vendor specific) / USBリクエストタイプ
// ---------------------------------------------------------
#define REQTYPE_HOST_TO_INTERFACE  0x41     // EN: Host → Interface (vendor-specific control transfer)
                                            // JP: ホスト→インターフェース（ベンダー制御転送）


// =========================================================
// CP210x control requests / CP210x制御コマンド
// =========================================================

#define CP210X_IFC_ENABLE          0x00     // EN: Enable/disable UART
                                            // JP: UART有効/無効

#define CP210X_SET_LINE_CTL        0x03     // EN: Set data format (8N1, etc.)
                                            // JP: 通信フォーマット設定（8N1など）

#define CP210X_PURGE               0x12     // EN: Clear buffers
                                            // JP: バッファクリア

#define CP210X_SET_BAUDRATE        0x1E     // EN: Set baud rate
                                            // JP: ボーレート設定


// =========================================================
// UART parameters / UARTパラメータ
// =========================================================

#define UART_ENABLE                0x0001   // EN: Enable UART
                                            // JP: UART有効

#define UART_DISABLE               0x0000   // EN: Disable UART
                                            // JP: UART無効

#define PURGE_ALL                  0x000F   // EN: Clear TX/RX buffers
                                            // JP: 送受信バッファクリア


// ---------------------------------------------------------
// Serial format (LINE_CTL) / シリアルフォーマット
// ---------------------------------------------------------

#define BITS_DATA_8                0x0800   // EN: 8 data bits
                                            // JP: データ8ビット

#define BITS_PARITY_NONE           0x0000   // EN: No parity
                                            // JP: パリティなし

#define BITS_STOP_1                0x0000   // EN: 1 stop bit
                                            // JP: ストップビット1

#define LINE_CTL_8N1               (BITS_DATA_8 | BITS_PARITY_NONE | BITS_STOP_1)
// EN: 8N1 standard serial format
// JP: 標準的な8N1フォーマット


// =========================================================
// USB class definitions / USBクラス定義
// =========================================================

#define USB_CLASS_HUB              0x09     // EN: HUB class
                                            // JP: HUBクラス（FTDX3000内部HUB検出用）


// =========================================================
// HUB request types / HUBリクエストタイプ
// =========================================================
//
// EN:
// bmRequestType format:
//  [7] Direction (1=IN, 0=OUT)
//  [6:5] Type (Class)
//  [4:0] Recipient
//
// JP:
// bmRequestType のビット構成：
//  [7] 転送方向（1=IN, 0=OUT）
//  [6:5] タイプ（クラス）
//  [4:0] 宛先
//

#define USB_RT_HUB                 0xA0     // EN: IN  | CLASS | DEVICE
                                            // JP: デバイス向けクラスIN転送

#define USB_RT_PORT_IN             0xA3     // EN: IN  | CLASS | PORT
                                            // JP: ポート向けクラスIN転送

#define USB_RT_PORT_OUT            0x23     // EN: OUT | CLASS | PORT
                                            // JP: ポート向けクラスOUT転送
                                            
/* =========================================================
 * HUB / CP2105 related definitions
 * HUB / CP2105 関連定義
 * (Based on Linux hub.c / cp210x.c)
 * （Linux hub.c / cp210x.c 由来）
 * =========================================================
 *
 * EN:
 * HUB-related definitions:
 * Standard USB requests and feature selectors used for HUB control.
 *
 * CP2105-related definitions:
 * Communication parameters for the CP2105 USB-to-Serial converter.
 * Includes interface numbers and endpoint settings.
 *
 * All variables are internal to this driver (static).
 * Do NOT access directly from outside.
 *
 * JP:
 * HUB関連：
 * USBハブ制御で使用する標準リクエストおよびFeature番号。
 *
 * CP2105関連：
 * USB-シリアル変換チップ（CP2105）の通信設定。
 * インターフェース番号やエンドポイント情報を保持。
 *
 * すべてドライバー内部専用（static）。
 * 外部から直接アクセスしないこと。
 * =========================================================
 */


// ---------------------------------------------------------
// HUB descriptor type / HUBディスクリプタタイプ
// ---------------------------------------------------------
#define HUB_DESCRIPTOR_TYPE        0x29   // EN: HUB Descriptor type
                                          // JP: HUBディスクリプタ種別（USB規格定義）


/* ---------------------------------------------------------
 * HUB port feature selectors
 * HUBポート制御用 Feature selector
 * --------------------------------------------------------- */
#define USB_PORT_FEAT_POWER        8      // EN: Port power ON/OFF
                                          // JP: ポート電源ON/OFF

#define USB_PORT_FEAT_RESET        4      // EN: Port reset
                                          // JP: ポートリセット


/* ---------------------------------------------------------
 * HUB control requests (standard USB)
 * HUB制御リクエスト（標準USB request）
 * --------------------------------------------------------- */
#define USB_B_REQUEST_GET_STATUS   0x00   // EN: Get port/device status
                                          // JP: 状態取得

#define USB_B_REQUEST_SET_FEATURE  0x03   // EN: Set feature (e.g., POWER, RESET)
                                          // JP: 機能ON（例：POWER, RESET）


/* =========================================================
 * CP2105 runtime communication settings
 * CP2105 通信設定（ランタイムで変更される）
 * ========================================================= */

// ---------------------------------------------------------
// Interface number / インターフェース番号
// ---------------------------------------------------------
// EN:
// Interface used for CP2105 communication (usually 0).
// May change dynamically when behind HUB (e.g., FTDX3000).
//
// JP:
// CP2105通信で使用するインターフェース番号（通常は0）。
// FTDX3000のように内部HUB配下の場合、動的に変わる可能性あり。
static uint8_t CP2105_IFACE = 0;


// ---------------------------------------------------------
// Alternate setting / オルタネート設定
// ---------------------------------------------------------
// EN: Alternate setting (usually fixed at 0)
// JP: Alternate設定（通常は0固定）
static const uint8_t CP2105_ALT = 0;


// ---------------------------------------------------------
// Endpoint configuration / エンドポイント設定
// ---------------------------------------------------------
//
// EN:
// OUT: ESP32 → Transceiver (TX)
// IN : Transceiver → ESP32 (RX)
//
// Initial values are temporary (0x01 / 0x81).
// Actual endpoints are re-detected during enumeration.
//
// JP:
// OUT: ESP32 → 無線機（送信）
// IN : 無線機 → ESP32（受信）
//
// 初期値は仮設定（0x01 / 0x81）。
// 実際の値はenumeration時に再検出される。
static uint8_t CP2105_EP_OUT = 0x01;
static uint8_t CP2105_EP_IN  = 0x81;


// ---------------------------------------------------------
// Detected USB device info / 検出されたUSBデバイス情報
// ---------------------------------------------------------
//
// EN:
// Stores VID/PID for debugging and device identification.
//
// JP:
// デバッグおよび識別用にVID/PIDを保持。
static uint16_t g_vid = 0;
static uint16_t g_pid = 0;


// ---------------------------------------------------------
// HUB interrupt transfer handle
// HUB割り込み転送用ハンドル
// ---------------------------------------------------------
//
// EN:
// Used to monitor HUB status changes (port connect/disconnect).
// Currently only initialized, but can be extended for hot-plug detection.
//
// JP:
// HUBの状態変化（ポート接続/切断）を監視するための転送。
// 現在は初期化のみだが、将来的にデバイス抜き差し検出に使用可能。
static usb_transfer_t *s_hub_int_xfer = NULL;

//---------

// =========================================================
// Internal USB communication functions (CP2105 Bulk transfer)
// 内部USB通信関数（CP2105 Bulk転送）
// =========================================================
//
// EN:
// These functions handle low-level USB Bulk transfers for CP2105.
// They are strictly internal to this driver.
//
// IMPORTANT:
// Do NOT call these functions from outside this file.
//
// Reason for 'static':
// - Limit scope to this file only
// - Prevent external misuse
// - Isolate changes and reduce side effects
//
// Always use wrapper functions instead:
//   yaesu_send()
//   yaesu_recv()
//
// JP:
// これらはCP2105の低レベルUSB Bulk転送を扱う内部関数。
// ドライバー内部専用であり、外部から直接呼び出してはいけない。
//
// ※重要：
// 外部ファイルから直接呼ばないこと
//
// staticにしている理由：
// ・このファイル内限定で使用するため（スコープ制限）
// ・外部からの誤使用を防ぐ
// ・変更時の影響範囲を限定する
//
// 外部からは必ずラッパー関数を使用する：
//   yaesu_send()
//   yaesu_recv()
//
// =========================================================

// ---------------------------------------------------------
// Bulk OUT (TX) / 送信
// ---------------------------------------------------------
//
// EN:
// Send a CAT command string to CP2105 Bulk OUT endpoint.
// Example: "MD05;", "TX1;"
//
// JP:
// CP2105のBulk OUTエンドポイントへCATコマンドを送信する。
// 例: "MD05;", "TX1;"
static esp_err_t bulk_send_string(const char *str);


// ---------------------------------------------------------
// Bulk IN (RX) / 受信
// ---------------------------------------------------------
//
// EN:
// Receive one response from CP2105 Bulk IN endpoint.
//
// buf        : receive buffer
// bufsize    : buffer size
// timeout_ms : timeout in milliseconds
//
// JP:
// CP2105のBulk INエンドポイントから1回受信する。
//
// buf        : 受信バッファ
// bufsize    : バッファサイズ
// timeout_ms : タイムアウト（ミリ秒）
static esp_err_t bulk_recv_once(char *buf, size_t bufsize, int timeout_ms);


// =========================================================
// YAESU CAT Driver wrapper API (external interface)
// YAESU CATドライバー ラッパーAPI（外部公開）
// =========================================================
//
// EN:
// These are the only functions that should be used from outside.
// They provide a safe abstraction over low-level USB communication.
//
// JP:
// 外部から使用するのはこのAPIのみ。
// 低レベルUSB処理を隠蔽した安全なインターフェース。
// =========================================================


// ---------------------------------------------------------
// Send command (debug) / コマンド送信（ログ付き）
// ---------------------------------------------------------
extern "C" esp_err_t yaesu_send(const char* cmd)
{
    ESP_LOGI("YAESU", "SEND %s", cmd);
    return bulk_send_string(cmd);
}


// ---------------------------------------------------------
// Receive response / 応答受信
// ---------------------------------------------------------
esp_err_t yaesu_recv(char* buf, size_t size)
{
    return bulk_recv_once(buf, size, 1000);
}


// =========================================================
// CAT command helpers / CATコマンド補助関数
// =========================================================


// ---------------------------------------------------------
// Get mode / モード取得
// ---------------------------------------------------------
//
// EN:
// Query current operating mode (e.g. "MD05;")
//
// JP:
// 現在のモードを取得（例: "MD05;"）
esp_err_t yaesu_get_mode(char* out)
{
    esp_err_t err = yaesu_send("MD0;");
    if (err != ESP_OK) return err;

    return yaesu_recv(out, 16);
}


// ---------------------------------------------------------
// Get power / 出力取得
// ---------------------------------------------------------
//
// EN:
// Query current output power (e.g. "PC100;")
//
// JP:
// 現在の送信出力を取得（例: "PC100;"）
esp_err_t yaesu_get_power(char* out)
{
    esp_err_t err = yaesu_send("PC;");
    if (err != ESP_OK) return err;

    return yaesu_recv(out, 16);
}


// ---------------------------------------------------------
// Set mode / モード設定
// ---------------------------------------------------------
//
// EN:
// Set operating mode using raw CAT command
// Example: "MD05;" (AM)
//
// JP:
// CATコマンドでモード設定
// 例: "MD05;"（AM）
esp_err_t yaesu_set_mode(const char* mode_cmd)
{
    return yaesu_send(mode_cmd);
}


// ---------------------------------------------------------
// Set power / 出力設定
// ---------------------------------------------------------
//
// EN:
// Set output power in watts (converted to "PCxxx;")
//
// JP:
// 出力（W）を設定（"PCxxx;"形式に変換）
esp_err_t yaesu_set_power(int watt)
{
    char cmd[16];

    // EN: zero-padded 3-digit format (YAESU requirement)
    // JP: 3桁ゼロ埋め（YAESU仕様）
    snprintf(cmd, sizeof(cmd), "PC%03d;", watt);

    return yaesu_send(cmd);
}


// ---------------------------------------------------------
// TX ON / 送信開始
// ---------------------------------------------------------
esp_err_t yaesu_tx_on()
{
    return yaesu_send("TX1;");
}


// ---------------------------------------------------------
// TX OFF / 送信停止
// ---------------------------------------------------------
esp_err_t yaesu_tx_off()
{
    return yaesu_send("TX0;");
}

/* =========================================================
 * Driver state definitions
 * ドライバー状態定義
 * =========================================================
 *
 * EN:
 * Structures and variables to manage USB device state,
 * transfer status, and driver lifecycle.
 *
 * JP:
 * USBデバイスの状態、転送状態、およびドライバーの
 *ライフサイクルを管理するための構造体と変数。
 * =========================================================
 */


// =========================================================
// CP2105 driver context
// CP2105ドライバーコンテキスト
// =========================================================
//
// EN:
// Holds the current USB device state and connection status.
//
// JP:
// USBデバイスの接続状態や現在の状態を保持する構造体。
//
typedef struct {
    usb_host_client_handle_t client_hdl;   // EN: USB host client handle
                                           // JP: USBホストクライアントハンドル

    usb_device_handle_t dev_hdl;           // EN: Device handle
                                           // JP: デバイスハンドル

    uint8_t dev_addr;                      // EN: Assigned USB device address
                                           // JP: USBデバイスアドレス

    volatile bool new_dev;                 // EN: New device detected flag
                                           // JP: 新規デバイス検出フラグ

    volatile bool dev_gone;                // EN: Device removed flag
                                           // JP: デバイス切断フラグ

    volatile bool dev_pending;             // EN: Device waiting for processing
                                           // JP: 処理待ちデバイスフラグ

} cp2105_driver_t;


// =========================================================
// Transfer wait structure
// 転送待ち構造体
// =========================================================
//
// EN:
// Used to track completion and status of USB transfers.
//
// JP:
// USB転送の完了状態および結果を管理する構造体。
//
typedef struct {
    volatile bool done;                    // EN: Transfer completion flag
                                           // JP: 転送完了フラグ

    usb_transfer_status_t status;          // EN: Transfer status (OK, STALL, etc.)
                                           // JP: 転送ステータス（成功・失敗など）

    int actual_num_bytes;                  // EN: Number of bytes transferred
                                           // JP: 実際に転送されたバイト数

} xfer_wait_t;


// =========================================================
// Driver global state
// ドライバーグローバル状態
// =========================================================
//
// EN:
// Global instances used throughout the driver.
// These should only be accessed within this module.
//
// JP:
// ドライバー内で使用するグローバル状態。
// このファイル内のみで使用すること。
//
static cp2105_driver_t s_drv = {};


// ---------------------------------------------------------
// USB transfer buffers / 転送バッファ
// ---------------------------------------------------------
//
// EN:
// Pre-allocated USB transfer structures for control and bulk transfers.
//
// JP:
// 制御転送およびBulk転送用のUSB転送構造体。
//
static usb_transfer_t *s_ctrl_xfer     = nullptr;  // EN: Control transfer
                                                   // JP: 制御転送

static usb_transfer_t *s_bulk_out_xfer = nullptr;  // EN: Bulk OUT (TX)
                                                   // JP: 送信（Bulk OUT）

static usb_transfer_t *s_bulk_in_xfer  = nullptr;  // EN: Bulk IN (RX)
                                                   // JP: 受信（Bulk IN）


// ---------------------------------------------------------
// Control transfer completion flag
// 制御転送完了フラグ
// ---------------------------------------------------------
//
// EN:
// Indicates completion of control transfer.
// Used for synchronization between callback and main loop.
//
// JP:
// 制御転送の完了を示すフラグ。
// コールバックとメイン処理の同期に使用。
//
static volatile bool ctrl_done = false;

/* =========================================================
 * USB Host daemon task
 * USBホスト デーモンタスク
 * =========================================================
 *
 * EN:
 * Background task that continuously processes USB host events.
 * This must run to keep USB host stack alive.
 *
 * JP:
 * USBホストのイベントを処理し続けるバックグラウンドタスク。
 * これが動作していないとUSBスタックは機能しない。
 * =========================================================*/
/* =========================================================
 * USB daemon task
 * USBデーモンタスク
 * ========================================================= */
static void usb_daemon_task(void *arg)
{
    /* -------------------------------------------------
     * EN: Daemon start log
     * JP: デーモン開始ログ
     * ------------------------------------------------- */
    log_show("USB DAEMON", "START", 0);

    while (1)
    {
        uint32_t event_flags;

        /* -------------------------------------------------
         * EN: Handle USB host library events (REQUIRED)
         * JP: USBホストライブラリのイベント処理（必須）
         * ------------------------------------------------- */
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);

        /* -------------------------------------------------
         * EN: Handle client events (REQUIRED)
         * JP: クライアントイベント処理（必須）
         * ------------------------------------------------- */
        usb_host_client_handle_events(s_drv.client_hdl, 0);

    }
}

/* =========================================================
 * USB client callback
 * USBクライアントイベントコールバック
 * =========================================================
 *
 * EN:
 * Called when USB device events occur (attach/detach).
 * Updates driver state flags.
 *
 * JP:
 * USBデバイスの接続・切断イベント時に呼ばれる。
 * ドライバーの状態フラグを更新する。
 * ========================================================= */
static void client_event_cb(
    const usb_host_client_event_msg_t *event_msg,
    void *arg)
{
    cp2105_driver_t *drv = (cp2105_driver_t *)arg;

    switch (event_msg->event) {

    // -----------------------------------------------------
    // New device detected / 新規デバイス検出
    // -----------------------------------------------------
    case USB_HOST_CLIENT_EVENT_NEW_DEV:

        /* -------------------------------------------------
         * EN: Debug log (use unified log_show)
         * JP: デバッグログ（log_showに統一）
         * ------------------------------------------------- */
        {
            char line[32];
            snprintf(line, sizeof(line),
                     "ADDR=%d",
                     event_msg->new_dev.address);

            log_show("NEW DEVICE", line, 0);
        }

        // EN: Save device address
        // JP: デバイスアドレス保存
        drv->dev_addr = event_msg->new_dev.address;

        // EN: Mark new device flag
        // JP: 新規デバイスフラグON
        drv->new_dev = true;

        // EN: Mark device pending for processing
        // JP: 処理待ちフラグON
        drv->dev_pending = true;

        break;


    // -----------------------------------------------------
    // Device removed / デバイス切断
    // -----------------------------------------------------
    case USB_HOST_CLIENT_EVENT_DEV_GONE:

        log_show("DEVICE", "GONE", 0);

        // EN: Mark device gone flag
        // JP: デバイス切断フラグON
        drv->dev_gone = true;

        break;

    default:
        break;
    }
}

/* =========================================================
 * Transfer completion callback
 * 転送完了コールバック
 * =========================================================
 *
 * EN:
 * Called when a USB transfer (control/bulk) completes.
 * Updates transfer status and signals completion.
 *
 * JP:
 * USB転送（制御・Bulk）が完了したときに呼ばれる。
 * 転送状態を更新し、完了を通知する。
 * =========================================================
 */
static void transfer_cb(usb_transfer_t *transfer)
{
    xfer_wait_t *wait = (xfer_wait_t *)transfer->context;

    // EN: Save transfer result status
    // JP: 転送ステータス保存
    wait->status = transfer->status;

    // EN: Save actual transferred byte count
    // JP: 実際の転送バイト数保存
    wait->actual_num_bytes = transfer->actual_num_bytes;

    // EN: Mark transfer complete
    // JP: 転送完了フラグON
    wait->done = true;
}

/* =========================================================
 * Helper functions
 * 補助関数群
 * =========================================================
 *
 * EN:
 * Utility functions for synchronization, error handling,
 * and USB transfer setup.
 *
 * JP:
 * 同期制御・エラー表示・USB転送準備のための補助関数。
 * =========================================================
 */


// =========================================================
// Wait for transfer completion
// 転送完了待ち
// =========================================================
//
// EN:
// Waits until a USB transfer is completed or timeout occurs.
// Processes USB events during waiting.
//
// JP:
// USB転送の完了を待つ（タイムアウト付き）。
// 待機中もUSBイベント処理を継続する。
//
static bool wait_for_transfer_done(xfer_wait_t *wait, int timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();
    const TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);

    while (!wait->done) {

        // EN: Process USB events while waiting
        // JP: 待機中もUSBイベント処理を実行
        usb_host_client_handle_events(s_drv.client_hdl, pdMS_TO_TICKS(10));

        // EN: Check timeout
        // JP: タイムアウト判定
        if ((xTaskGetTickCount() - start) > timeout_ticks) {
            return false;
        }
    }

    return true;
}


// =========================================================
// Wait for new USB device
// 新規USBデバイス待ち
// =========================================================
//
// EN:
// Waits until a new USB device is detected.
// Returns false on timeout.
//
// JP:
// 新しいUSBデバイスが接続されるまで待機。
// タイムアウト時はfalseを返す。
//
static bool wait_for_new_device(int timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();
    const TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);

    while (!s_drv.new_dev) {

        // EN: Process USB events while waiting
        // JP: 待機中もUSBイベント処理を実行
        usb_host_client_handle_events(s_drv.client_hdl, pdMS_TO_TICKS(50));

        // EN: Check timeout
        // JP: タイムアウト判定
        if ((xTaskGetTickCount() - start) > timeout_ticks) {
            return false;
        }
    }

    return true;
}


// =========================================================
// Show USB error
// USBエラー表示
// =========================================================
//
// EN:
// Displays USB error using unified UI function (log_show).
//
// JP:
// USBエラーをlog_showで表示する。
//
static void show_usb_error(const char *l1, esp_err_t err)
{
    char line2[17];

    // EN: Format error code
    // JP: エラーコード文字列生成
    snprintf(line2, sizeof(line2), "ERR=%d", (int)err);

    log_show(l1, line2, 0);
}


// =========================================================
// Allocate USB transfers
// USB転送バッファ確保
// =========================================================
//
// EN:
// Allocates control and bulk transfer structures.
// Must be called before any USB communication.
//
// JP:
// 制御転送およびBulk転送用バッファを確保。
// USB通信前に必ず呼ぶ必要がある。
//
static esp_err_t alloc_transfers()
{
    esp_err_t err;

    // -----------------------------------------------------
    // Control transfer (setup + payload)
    // 制御転送（setup + データ）
    // -----------------------------------------------------
    //
    // EN: 8 bytes setup + up to 8 bytes payload
    // JP: setup 8バイト + データ最大8バイト
    err = usb_host_transfer_alloc(8 + 8, 0, &s_ctrl_xfer);
    if (err != ESP_OK) return err;


    // -----------------------------------------------------
    // Bulk OUT (TX)
    // 送信（Bulk OUT）
    // -----------------------------------------------------
    err = usb_host_transfer_alloc(CP2105_MPS, 0, &s_bulk_out_xfer);
    if (err != ESP_OK) return err;


    // -----------------------------------------------------
    // Bulk IN (RX)
    // 受信（Bulk IN）
    // -----------------------------------------------------
    err = usb_host_transfer_alloc(CP2105_MPS, 0, &s_bulk_in_xfer);
    if (err != ESP_OK) return err;

    return ESP_OK;
}


// =========================================================
// Build USB setup packet
// USBセットアップパケット生成
// =========================================================
//
// EN:
// Fills USB setup packet fields for control transfer.
//
// JP:
// 制御転送用USBセットアップパケットを生成する。
//
static void build_setup_packet(
    usb_setup_packet_t *setup,
    uint8_t bmRequestType,
    uint8_t bRequest,
    uint16_t wValue,
    uint16_t wIndex,
    uint16_t wLength)
{
    setup->bmRequestType = bmRequestType; // EN: Request type
                                          // JP: リクエストタイプ

    setup->bRequest = bRequest;           // EN: Request code
                                          // JP: リクエストコード

    setup->wValue = wValue;               // EN: Value parameter
                                          // JP: 値パラメータ

    setup->wIndex = wIndex;               // EN: Index parameter
                                          // JP: インデックス

    setup->wLength = wLength;             // EN: Data length
                                          // JP: データ長
}


/* =========================================================
 * HUB: get hub descriptor
 * HUBディスクリプタ取得
 * =========================================================
 *
 * EN:
 * Retrieves HUB descriptor via control transfer.
 * Used to determine number of downstream ports.
 *
 * JP:
 * 制御転送を使用してHUBディスクリプタを取得する。
 * 下流ポート数を取得するために使用。
 * =========================================================
 */
static esp_err_t hub_get_descriptor(
        usb_device_handle_t dev_hdl,
        uint8_t *num_ports)
{
    usb_transfer_t *t;
    esp_err_t err;

    // -----------------------------------------------------
    // Argument check / 引数チェック
    // -----------------------------------------------------
    //
    // EN: num_ports must not be null
    // JP: num_portsはNULL不可
    if (num_ports == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }


    // -----------------------------------------------------
    // Allocate transfer buffer
    // 転送バッファ確保
    // -----------------------------------------------------
    //
    // EN: Allocate 64 bytes for setup + data
    // JP: setup + データ用に64バイト確保
    err = usb_host_transfer_alloc(64, 0, &t);
    if (err != ESP_OK) return err;

    memset(t->data_buffer, 0, 64);


    // -----------------------------------------------------
    // Build setup packet
    // セットアップパケット生成
    // -----------------------------------------------------
    //
    // EN:
    // Request HUB descriptor (Class request)
    //
    // JP:
    // HUBディスクリプタ取得要求（クラスリクエスト）
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)t->data_buffer;

    build_setup_packet(
        setup,
        USB_RT_HUB,                         // EN: 0xA0 = IN | CLASS | DEVICE
                                            // JP: デバイス向けクラスIN転送

        USB_B_REQUEST_GET_DESCRIPTOR,       // EN: GET_DESCRIPTOR
                                            // JP: ディスクリプタ取得

        (HUB_DESCRIPTOR_TYPE << 8),         // EN: Descriptor type (HUB)
                                            // JP: HUBディスクリプタ指定

        0,                                  // EN: Index
                                            // JP: インデックス

        16);                                // EN: Expected length
                                            // JP: 取得サイズ（16バイト）


    // -----------------------------------------------------
    // Setup transfer parameters
    // 転送設定
    // -----------------------------------------------------
    t->device_handle = dev_hdl;
    t->bEndpointAddress = 0;               // EN: Control endpoint (EP0)
                                           // JP: 制御エンドポイント

    t->num_bytes = 8 + 16;                // EN: setup (8) + data (16)
                                           // JP: setup + データ

    t->timeout_ms = 1000;
    t->callback = ctrl_transfer_cb;


    // -----------------------------------------------------
    // Submit transfer
    // 転送開始
    // -----------------------------------------------------
    done_flag = false;

    log_show("USB HUB", "GET DESC", 0);

    err = usb_host_transfer_submit_control(
            s_drv.client_hdl, t);

    if (err != ESP_OK) {
        usb_host_transfer_free(t);
        log_show("SUBMIT NG", "", 0);
        return err;
    }


    // -----------------------------------------------------
    // Wait for completion
    // 転送完了待ち
    // -----------------------------------------------------
    //
    // EN: Poll events until done_flag is set
    // JP: done_flagが立つまでイベント処理
    while (!done_flag) {
        usb_host_client_handle_events(
            s_drv.client_hdl,
            pdMS_TO_TICKS(10));
        vTaskDelay(pdMS_TO_TICKS(1));
    }


    // -----------------------------------------------------
    // Check transfer result
    // 転送結果確認
    // -----------------------------------------------------
    if (t->status != USB_TRANSFER_STATUS_COMPLETED) {
        usb_host_transfer_free(t);
        log_show("DESC FAIL", "", 0);
        return ESP_FAIL;
    }


    // -----------------------------------------------------
    // Parse descriptor
    // ディスクリプタ解析
    // -----------------------------------------------------
    //
    // EN:
    // HUB descriptor starts after setup packet (offset 8)
    // Byte[2] = number of ports
    //
    // JP:
    // setupの後（+8）にディスクリプタ本体
    // 2バイト目にポート数が入る
    uint8_t *desc = t->data_buffer + 8;
    *num_ports = desc[2];


    // -----------------------------------------------------
    // Cleanup
    // 後処理
    // -----------------------------------------------------
    usb_host_transfer_free(t);

    return ESP_OK;
}

/* =========================================================
 * HUB: get port status
 * HUBポート状態取得
 * =========================================================
 *
 * EN:
 * Retrieves the status of a specific HUB port via control transfer.
 * Returns connection, enable, reset, and power state.
 *
 * JP:
 * 指定したHUBポートの状態を制御転送で取得する。
 * 接続状態、有効状態、リセット状態、電源状態などを取得。
 * =========================================================
 */
static esp_err_t hub_get_port_status(
        usb_device_handle_t dev_hdl,
        uint8_t port,
        uint32_t *status)
{
    usb_transfer_t *t;
    esp_err_t err;

    // -----------------------------------------------------
    // Argument check / 引数チェック
    // -----------------------------------------------------
    if (!status) return ESP_ERR_INVALID_ARG;
    *status = 0;


    // -----------------------------------------------------
    // Allocate transfer buffer
    // 転送バッファ確保
    // -----------------------------------------------------
    //
    // EN: setup (8 bytes) + status (4 bytes)
    // JP: setup 8バイト + ステータス4バイト
    err = usb_host_transfer_alloc(8 + 4, 0, &t);
    if (err != ESP_OK) return err;

    memset(t->data_buffer, 0, 8 + 4);


    // -----------------------------------------------------
    // Build setup packet
    // セットアップパケット生成
    // -----------------------------------------------------
    //
    // EN:
    // Request port status (Class request, recipient = port)
    //
    // JP:
    // ポート状態取得（クラスリクエスト、宛先=ポート）
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)t->data_buffer;

    build_setup_packet(
        setup,
        USB_RT_PORT_IN,                  // EN: IN | CLASS | PORT (0xA3)
                                         // JP: ポート向けクラスIN転送

        USB_B_REQUEST_GET_STATUS,        // EN: GET_STATUS
                                         // JP: 状態取得

        0,                               // EN: wValue
                                         // JP: 値なし

        (0 << 8) | port,                 // EN: wIndex = port number
                                         // JP: 対象ポート番号

        4);                              // EN: 4 bytes status
                                         // JP: 4バイト取得


    // -----------------------------------------------------
    // Setup transfer parameters
    // 転送設定
    // -----------------------------------------------------
    t->device_handle = dev_hdl;
    t->bEndpointAddress = 0;             // EN: Control endpoint (EP0)
                                         // JP: 制御エンドポイント

    t->num_bytes = 8 + 4;
    t->timeout_ms = 1000;
    t->callback = ctrl_transfer_cb;
    t->context = nullptr;


    // -----------------------------------------------------
    // Submit transfer
    // 転送開始
    // -----------------------------------------------------
    done_flag = false;

    err = usb_host_transfer_submit_control(
            s_drv.client_hdl, t);

    if (err != ESP_OK) {
        usb_host_transfer_free(t);
        return err;
    }


    // -----------------------------------------------------
    // Wait for completion
    // 転送完了待ち
    // -----------------------------------------------------
    while (!done_flag) {
        usb_host_client_handle_events(
            s_drv.client_hdl,
            pdMS_TO_TICKS(10));
        vTaskDelay(pdMS_TO_TICKS(1));
    }


    // -----------------------------------------------------
    // Check transfer result
    // 転送結果確認
    // -----------------------------------------------------
    if (t->status != USB_TRANSFER_STATUS_COMPLETED) {
        char line[17];
        snprintf(line, sizeof(line), "TS=%d", (int)t->status);
        log_show("PORT ST FAIL", line, 0);

        usb_host_transfer_free(t);
        return ESP_FAIL;
    }


    // -----------------------------------------------------
    // Debug: received length
    // デバッグ：受信サイズ
    // -----------------------------------------------------
    {
        char line[17];
        snprintf(line, sizeof(line), "LEN=%d", (int)t->actual_num_bytes);
        log_show("PORT ST OK", line, 0);
    }


    // -----------------------------------------------------
    // Validate data length
    // データ長チェック
    // -----------------------------------------------------
    //
    // EN: Must be at least 12 bytes (setup + data)
    // JP: 最低12バイト必要（setup + データ）
    if (t->actual_num_bytes < 12) {
        log_show("PORT ST", "SHORT", 0);
        usb_host_transfer_free(t);
        return ESP_FAIL;
    }


    // -----------------------------------------------------
    // Parse status data
    // ステータス解析
    // -----------------------------------------------------
    //
    // EN:
    // Data starts after setup packet (offset 8)
    //
    // JP:
    // setupの後（+8）からデータ
    uint8_t *p = t->data_buffer + 8;


    // -----------------------------------------------------
    // Debug: raw data
    // デバッグ：生データ
    // -----------------------------------------------------
    {
        char line[17];
        snprintf(line, sizeof(line), "%02X %02X %02X %02X",
                 p[0], p[1], p[2], p[3]);
        log_show("RAW PORT", line, 0);
    }


    // -----------------------------------------------------
    // Convert to 32-bit status
    // 32ビットステータスへ変換
    // -----------------------------------------------------
    //
    // EN:
    // Little-endian conversion from 4 bytes
    //
    // JP:
    // リトルエンディアンで32ビットへ変換
    *status =
        ((uint32_t)p[0])       |
        ((uint32_t)p[1] << 8)  |
        ((uint32_t)p[2] << 16) |
        ((uint32_t)p[3] << 24);


    // -----------------------------------------------------
    // Cleanup
    // 後処理
    // -----------------------------------------------------
    usb_host_transfer_free(t);

    return ESP_OK;
}

/* =========================================================
 * HUB: reset port and wait until device is ready
 * HUB: ポートをリセットし、デバイス接続を待つ
 * ========================================================= */
static esp_err_t hub_reset_and_wait_port(
        usb_device_handle_t dev_hdl,
        uint8_t port)
{
    esp_err_t err;
    uint32_t st = 0;

    /* -----------------------------------------------------
     * Send PORT RESET request
     * ポートリセット要求を送る
     * ----------------------------------------------------- */
    err = hub_set_port_feature(dev_hdl, port, USB_PORT_FEAT_RESET);
    if (err != ESP_OK) {
        log_show("HUB", "RESET NG", 0);  // Reset failed / リセット失敗
        return err;
    }

    log_show("HUB", "PORT RESET", 0);    // Reset issued / リセット発行
    vTaskDelay(pdMS_TO_TICKS(300));       // Wait reset settle / リセット安定待ち

    /* -----------------------------------------------------
     * Poll port status until device is connected
     * デバイス接続が確認できるまでポート状態を監視
     * ----------------------------------------------------- */
    for (int i = 0; i < 30; i++) {

        /* Get current port status
           ポート状態取得 */
        err = hub_get_port_status(dev_hdl, port, &st);

        if (err == ESP_OK) {

            /* -------------------------------------------------
             * Debug display of port bits
             * ポート状態ビットのデバッグ表示
             *
             * bit0: CONNECT  接続状態
             * bit1: ENABLE   有効状態
             * bit4: RESET    リセット中
             * bit8: POWER    電源供給
             * ------------------------------------------------- */
            char bits[20];

            snprintf(bits, sizeof(bits),
                     "C%d E%d R%d P%d",
                     (st & 0x01) ? 1 : 0,     // CONNECT / 接続
                     (st & 0x02) ? 1 : 0,     // ENABLE / 有効
                     (st & 0x10) ? 1 : 0,     // RESET / リセット状態
                     (st & 0x100) ? 1 : 0);   // POWER / 電源

            log_show("PORT", bits, 0);

            /* -------------------------------------------------
             * Check if device is connected
             * デバイス接続確認
             * ------------------------------------------------- */
            if (st & 0x0001) {
                log_show("HUB PORT", "READY", 0); // Device ready / デバイス準備完了
                return ESP_OK;
            }
        }

        /* -------------------------------------------------
         * Handle USB host events
         * USBイベント処理（重要）
         * ------------------------------------------------- */
        usb_host_client_handle_events(s_drv.client_hdl, pdMS_TO_TICKS(10));

        /* Wait before next poll
           次のポーリングまで待機 */
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    /* -----------------------------------------------------
     * Timeout
     * タイムアウト（接続失敗）
     * ----------------------------------------------------- */
    log_show("HUB PORT", "TIMEOUT", 0);
    return ESP_ERR_TIMEOUT;
}

/* =========================================================
 * CP2105: send vendor control write (16-bit value)
 * CP2105: ベンダー制御転送（16bit値書き込み）
 * ========================================================= */
static esp_err_t cp2105_ctrl_write_u16(uint8_t req, uint16_t value)
{
    /* -----------------------------------------------------
     * Clear control transfer buffer
     * コントロール転送バッファを初期化
     * ----------------------------------------------------- */
    memset(s_ctrl_xfer->data_buffer, 0, s_ctrl_xfer->data_buffer_size);

    /* -----------------------------------------------------
     * Build USB setup packet
     * USBセットアップパケット構築
     *
     * bmRequestType: Host → Interface（ベンダー要求）
     * bRequest     : CP210x request code
     * wValue       : 16bit value
     * wIndex       : interface number
     * wLength      : 0（OUTなのでデータなし）
     * ----------------------------------------------------- */
    usb_setup_packet_t *setup = (usb_setup_packet_t *)s_ctrl_xfer->data_buffer;
    build_setup_packet(setup,
                       REQTYPE_HOST_TO_INTERFACE,
                       req,
                       value,
                       CP2105_IFACE,
                       0);

    /* -----------------------------------------------------
     * Prepare transfer context (wait object)
     * 転送完了待ち用コンテキスト
     * ----------------------------------------------------- */
    xfer_wait_t wait = {};

    s_ctrl_xfer->device_handle     = s_drv.dev_hdl;
    s_ctrl_xfer->bEndpointAddress  = 0x00;  // Control endpoint / 制御EP
    s_ctrl_xfer->num_bytes         = 8;     // Setup only / セットアップのみ
    s_ctrl_xfer->callback          = transfer_cb;
    s_ctrl_xfer->context           = &wait;
    s_ctrl_xfer->timeout_ms        = 1000;

    /* -----------------------------------------------------
     * Submit control transfer
     * コントロール転送送信
     * ----------------------------------------------------- */
    esp_err_t err = usb_host_transfer_submit_control(
                        s_drv.client_hdl,
                        s_ctrl_xfer);

    if (err != ESP_OK) {
        return err;
    }

    /* -----------------------------------------------------
     * Wait for completion
     * 転送完了待ち
     * ----------------------------------------------------- */
    if (!wait_for_transfer_done(&wait, 1200)) {
        return ESP_ERR_TIMEOUT;
    }

    /* -----------------------------------------------------
     * Check transfer result
     * 転送結果確認
     * ----------------------------------------------------- */
    return (wait.status == USB_TRANSFER_STATUS_COMPLETED)
            ? ESP_OK
            : ESP_FAIL;
}


/* =========================================================
 * CP2105: safe shutdown sequence
 * CP2105: 安全なシャットダウン処理
 * ========================================================= */
static void cp2105_safe_shutdown()
{
    log_show("CP2105", "CLOSING", 0);

    /* -----------------------------------------------------
     * Disable UART interface
     * UARTインターフェース無効化
     *
     * CP210X_IFC_ENABLE = UART_DISABLE
     * ----------------------------------------------------- */
    cp2105_ctrl_write_u16(CP210X_IFC_ENABLE, UART_DISABLE);

    vTaskDelay(pdMS_TO_TICKS(50));  // settle / 安定待ち

    /* -----------------------------------------------------
     * Turn off DTR and RTS signals
     * DTR / RTS 信号をOFFにする
     *
     * CONTROL_WRITE_DTR / RTS のみ指定
     * → 実際の値は0（OFF）
     * ----------------------------------------------------- */
    cp2105_ctrl_write_u16(
        CP210X_SET_MHS,
        CONTROL_WRITE_DTR |
        CONTROL_WRITE_RTS
    );

    vTaskDelay(pdMS_TO_TICKS(50));  // settle / 安定待ち

    log_show("CP2105", "UART OFF", 0);
}

/* =========================================================
 * CP2105: control write with 32-bit payload
 * CP2105: 32bitデータ付きコントロール転送
 * ========================================================= */
static esp_err_t cp2105_ctrl_write_u32(uint8_t req, uint32_t value)
{
    /* -----------------------------------------------------
     * Clear transfer buffer
     * 転送バッファ初期化
     * ----------------------------------------------------- */
    memset(s_ctrl_xfer->data_buffer, 0, s_ctrl_xfer->data_buffer_size);

    /* -----------------------------------------------------
     * Build setup packet (OUT + payload 4 bytes)
     * セットアップパケット構築（OUT + 4バイトデータ）
     *
     * wValue  : 0（payload側にデータを持つため）
     * wLength : 4（32bitデータ）
     * ----------------------------------------------------- */
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)s_ctrl_xfer->data_buffer;

    build_setup_packet(setup,
                       REQTYPE_HOST_TO_INTERFACE,
                       req,
                       0,
                       CP2105_IFACE,
                       4);

    /* -----------------------------------------------------
     * Write payload (Little Endian)
     * ペイロード書き込み（リトルエンディアン）
     * ----------------------------------------------------- */
    uint8_t *payload = s_ctrl_xfer->data_buffer + 8;

    payload[0] = (uint8_t)(value & 0xFF);
    payload[1] = (uint8_t)((value >> 8) & 0xFF);
    payload[2] = (uint8_t)((value >> 16) & 0xFF);
    payload[3] = (uint8_t)((value >> 24) & 0xFF);

    /* -----------------------------------------------------
     * Prepare transfer context
     * 転送待ちコンテキスト準備
     * ----------------------------------------------------- */
    xfer_wait_t wait = {};

    s_ctrl_xfer->device_handle    = s_drv.dev_hdl;
    s_ctrl_xfer->bEndpointAddress = 0x00;   // Control EP / 制御EP
    s_ctrl_xfer->num_bytes        = 8 + 4;  // Setup + payload
    s_ctrl_xfer->callback         = transfer_cb;
    s_ctrl_xfer->context          = &wait;
    s_ctrl_xfer->timeout_ms       = 1000;

    /* -----------------------------------------------------
     * Submit control transfer
     * 転送送信
     * ----------------------------------------------------- */
    esp_err_t err = usb_host_transfer_submit_control(
                        s_drv.client_hdl,
                        s_ctrl_xfer);

    if (err != ESP_OK) {
        return err;
    }

    /* -----------------------------------------------------
     * Wait for completion
     * 完了待ち
     * ----------------------------------------------------- */
    if (!wait_for_transfer_done(&wait, 1200)) {
        return ESP_ERR_TIMEOUT;
    }

    /* -----------------------------------------------------
     * Check result
     * 結果確認
     * ----------------------------------------------------- */
    return (wait.status == USB_TRANSFER_STATUS_COMPLETED)
            ? ESP_OK
            : ESP_FAIL;
}


/* =========================================================
 * CP2105: initialize UART (38400 / 8N1)
 * CP2105: UART初期化（38400 / 8N1）
 * ========================================================= */
static esp_err_t cp2105_init_uart_38400_8n1()
{
    esp_err_t err;

    /* -----------------------------------------------------
     * Enable UART interface
     * UART有効化
     * ----------------------------------------------------- */
    err = cp2105_ctrl_write_u16(CP210X_IFC_ENABLE, UART_ENABLE);
    if (err != ESP_OK) return err;

    log_show("CP2105", "IFC_ENABLE OK", 0);

    /* -----------------------------------------------------
     * Assert DTR first
     * まずDTRをON
     *
     * ※CP2105はDTRが上がらないと通信しない場合あり
     * ----------------------------------------------------- */
    cp2105_ctrl_write_u16(
        CP210X_SET_MHS,
        CONTROL_WRITE_DTR | CONTROL_DTR
    );
    vTaskDelay(pdMS_TO_TICKS(50));

    /* -----------------------------------------------------
     * Then assert RTS
     * 次にRTSをON
     *
     * ※順番重要（Linuxでもほぼ同様）
     * ----------------------------------------------------- */
    cp2105_ctrl_write_u16(
        CP210X_SET_MHS,
        CONTROL_WRITE_RTS | CONTROL_RTS
    );
    vTaskDelay(pdMS_TO_TICKS(50));

    /* -----------------------------------------------------
     * Set baud rate (38400)
     * ボーレート設定
     * ----------------------------------------------------- */
    err = cp2105_ctrl_write_u32(CP210X_SET_BAUDRATE, 38400);
    if (err != ESP_OK) return err;

    log_show("CP2105", "BAUD 38400 OK", 0);

    /* -----------------------------------------------------
     * Set line control (8N1)
     * データフォーマット設定（8N1）
     * ----------------------------------------------------- */
    err = cp2105_ctrl_write_u16(CP210X_SET_LINE_CTL, LINE_CTL_8N1);
    if (err != ESP_OK) return err;

    log_show("CP2105", "LINE 8N1 OK", 0);

    /* -----------------------------------------------------
     * Final MHS state (DTR + RTS ON)
     * 最終状態（DTR/RTS両方ON）
     * ----------------------------------------------------- */
    err = cp2105_ctrl_write_u16(
        CP210X_SET_MHS,
        CONTROL_DTR |
        CONTROL_RTS |
        CONTROL_WRITE_DTR |
        CONTROL_WRITE_RTS
    );
    if (err != ESP_OK) return err;

    log_show("CP2105", "MHS DTRRTS OK", 0);

    /* -----------------------------------------------------
     * Wait for device ready
     * デバイス安定待ち
     * ----------------------------------------------------- */
    vTaskDelay(pdMS_TO_TICKS(300));

    return ESP_OK;
}

/* =========================================================
 * CP2105: close UART (cleanup)
 * CP2105: UARTクローズ処理（後始末）
 * ========================================================= */
static esp_err_t cp2105_close_uart()
{
    /* -----------------------------------------------------
     * Purge TX/RX buffers
     * 送受信バッファをクリア
     *
     * ※未送信データやゴミを排除
     * ----------------------------------------------------- */
    cp2105_ctrl_write_u16(CP210X_PURGE, PURGE_ALL);

    /* -----------------------------------------------------
     * Disable UART interface
     * UARTインターフェース無効化
     * ----------------------------------------------------- */
    return cp2105_ctrl_write_u16(
        CP210X_IFC_ENABLE,
        UART_DISABLE
    );
}


/* =========================================================
 * CP2105: send string via bulk OUT
 * CP2105: Bulk OUTで文字列送信
 * ========================================================= */
static esp_err_t bulk_send_string(const char *s)
{
    size_t len = strlen(s);

    /* -----------------------------------------------------
     * Check buffer size
     * バッファサイズチェック
     * ----------------------------------------------------- */
    if (len > s_bulk_out_xfer->data_buffer_size) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* -----------------------------------------------------
     * Prepare TX buffer
     * 送信バッファ準備
     * ----------------------------------------------------- */
    memset(s_bulk_out_xfer->data_buffer, 0,
           s_bulk_out_xfer->data_buffer_size);

    memcpy(s_bulk_out_xfer->data_buffer, s, len);

    /* -----------------------------------------------------
     * Setup transfer
     * 転送設定
     * ----------------------------------------------------- */
    xfer_wait_t wait = {};

    s_bulk_out_xfer->device_handle    = s_drv.dev_hdl;
    s_bulk_out_xfer->bEndpointAddress = CP2105_EP_OUT; // Bulk OUT
    s_bulk_out_xfer->num_bytes        = len;
    s_bulk_out_xfer->callback         = transfer_cb;
    s_bulk_out_xfer->context          = &wait;
    s_bulk_out_xfer->timeout_ms       = 1000;

    /* -----------------------------------------------------
     * Submit transfer
     * 転送送信
     * ----------------------------------------------------- */
    esp_err_t err = usb_host_transfer_submit(s_bulk_out_xfer);

    if (err != ESP_OK) {
        return err;
    }

    /* -----------------------------------------------------
     * Wait for completion
     * 完了待ち
     * ----------------------------------------------------- */
    if (!wait_for_transfer_done(&wait, 1200)) {
        return ESP_ERR_TIMEOUT;
    }

    /* -----------------------------------------------------
     * Check result
     * 結果確認
     * ----------------------------------------------------- */
    return (wait.status == USB_TRANSFER_STATUS_COMPLETED)
            ? ESP_OK
            : ESP_FAIL;
}


/* =========================================================
 * CP2105: receive once via bulk IN
 * CP2105: Bulk INで1回受信
 * ========================================================= */
static esp_err_t bulk_recv_once(char *out,
                               size_t out_size,
                               int timeout_ms)
{
    /* -----------------------------------------------------
     * Clear RX buffer
     * 受信バッファ初期化
     * ----------------------------------------------------- */
    memset(s_bulk_in_xfer->data_buffer, 0,
           s_bulk_in_xfer->data_buffer_size);

    /* -----------------------------------------------------
     * Setup transfer
     * 転送設定
     * ----------------------------------------------------- */
    xfer_wait_t wait = {};

    s_bulk_in_xfer->device_handle    = s_drv.dev_hdl;
    s_bulk_in_xfer->bEndpointAddress = CP2105_EP_IN; // Bulk IN
    s_bulk_in_xfer->num_bytes        = CP2105_MPS;   // Max packet size
    s_bulk_in_xfer->callback         = transfer_cb;
    s_bulk_in_xfer->context          = &wait;
    s_bulk_in_xfer->timeout_ms       = timeout_ms;

    /* -----------------------------------------------------
     * Submit transfer
     * 転送開始
     * ----------------------------------------------------- */
    esp_err_t err = usb_host_transfer_submit(s_bulk_in_xfer);

    if (err != ESP_OK) {
        return err;
    }

    /* -----------------------------------------------------
     * Wait for completion
     * 完了待ち
     * ----------------------------------------------------- */
    if (!wait_for_transfer_done(&wait, timeout_ms + 200)) {
        return ESP_ERR_TIMEOUT;
    }

    /* -----------------------------------------------------
     * Check transfer status
     * 転送状態確認
     * ----------------------------------------------------- */
    if (wait.status != USB_TRANSFER_STATUS_COMPLETED) {
        return ESP_FAIL;
    }

    /* -----------------------------------------------------
     * Copy received data safely
     * 受信データ安全コピー
     * ----------------------------------------------------- */
    int n = wait.actual_num_bytes;

    if (n < 0) n = 0;
    if ((size_t)n >= out_size) n = out_size - 1;

    memcpy(out, s_bulk_in_xfer->data_buffer, n);
    out[n] = '\0';   // Null terminate / 終端

    return ESP_OK;
}

/* =========================================================
 * Open device and verify CP2105
 * デバイスを開いてCP2105か確認
 * ========================================================= */
static esp_err_t open_and_verify_device()
{
    /* -----------------------------------------------------
     * Open USB device
     * USBデバイスをオープン
     * ----------------------------------------------------- */
    esp_err_t err =
        usb_host_device_open(
            s_drv.client_hdl,
            s_drv.dev_addr,
            &s_drv.dev_hdl);

    if (err != ESP_OK) {
        return err;
    }

    /* -----------------------------------------------------
     * Get Device Descriptor
     * デバイスディスクリプタ取得
     * ----------------------------------------------------- */
    const usb_device_desc_t *dev_desc = nullptr;

    err = usb_host_get_device_descriptor(
            s_drv.dev_hdl,
            &dev_desc);

    if (err != ESP_OK) {
        return err;
    }

    /* Show VID:PID for debug
       VID:PID表示（デバッグ） */
    char l2[17];
    snprintf(l2, sizeof(l2),
             "%04X:%04X",
             dev_desc->idVendor,
             dev_desc->idProduct);

    log_show("DEV DESC OK", l2, 0);

    /* -----------------------------------------------------
     * Get Active Configuration Descriptor
     * アクティブコンフィグ取得
     * ----------------------------------------------------- */
    const usb_config_desc_t *config_desc = nullptr;

    err = usb_host_get_active_config_descriptor(
              s_drv.dev_hdl,
              &config_desc);

    if (err != ESP_OK || config_desc == nullptr) {
        log_show("CFG DESC NG", "", 0);
        return err;
    }

    log_show("CFG DESC", "OK", 0);

    /* -----------------------------------------------------
     * Verify CP2105 VID/PID
     * CP2105のVID/PID確認
     * ----------------------------------------------------- */
    if (dev_desc->idVendor != CP2105_VID ||
        dev_desc->idProduct != CP2105_PID)
    {
        /* Not CP2105 device
           CP2105ではない */
        return ESP_ERR_NOT_SUPPORTED;
    }

    /* -----------------------------------------------------
     * Wait for internal hub device ready (FTDX3000)
     * 内蔵HUB配下デバイス安定待ち（重要）
     * ----------------------------------------------------- */
    vTaskDelay(pdMS_TO_TICKS(300));

    return ESP_OK;
}


/* =========================================================
 * Scan interface and find bulk endpoints
 * インターフェースとBulk EP探索
 * ========================================================= */
static esp_err_t cp2105_scan_interface(
        usb_device_handle_t dev_hdl,
        uint8_t *iface_out,
        uint8_t *ep_in,
        uint8_t *ep_out)
{
    const usb_config_desc_t *config;
    esp_err_t err;

    /* Initialize outputs
       出力初期化 */
    *ep_in = 0;
    *ep_out = 0;

    /* -----------------------------------------------------
     * Get configuration descriptor
     * コンフィグディスクリプタ取得
     * ----------------------------------------------------- */
    err = usb_host_get_active_config_descriptor(dev_hdl, &config);
    if (err != ESP_OK) return err;

    const uint8_t *p = (const uint8_t *)config;
    int len = config->wTotalLength;

    uint8_t current_iface = 0xFF;

    /* -----------------------------------------------------
     * Walk through all descriptors
     * 全ディスクリプタを順に解析
     * ----------------------------------------------------- */
    while (len > 0) {

        const usb_standard_desc_t *desc =
            (const usb_standard_desc_t *)p;

        /* -------------------------------------------------
         * Interface descriptor
         * インターフェース検出
         * ------------------------------------------------- */
        if (desc->bDescriptorType ==
            USB_B_DESCRIPTOR_TYPE_INTERFACE) {

            const usb_intf_desc_t *ifd =
                (const usb_intf_desc_t *)p;

            /* -------------------------------------------------
             * CP2105 uses vendor-specific class (0xFF)
             * CP2105はVendor Class (0xFF)
             * ------------------------------------------------- */
            if (ifd->bInterfaceClass == 0xFF&&
                ifd->bNumEndpoints >= 2) {
                current_iface = ifd->bInterfaceNumber;
            } else {
                current_iface = 0xFF;
            }

            /* Reset endpoints when new interface starts
               新しいIFに入ったらEPリセット */
            *ep_in = 0;
            *ep_out = 0;
        }

        /* -------------------------------------------------
         * Endpoint descriptor
         * エンドポイント検出
         * ------------------------------------------------- */
        if (desc->bDescriptorType ==
            USB_B_DESCRIPTOR_TYPE_ENDPOINT &&
            current_iface != 0xFF) {

            const usb_ep_desc_t *ep =
                (const usb_ep_desc_t *)p;

            /* Check BULK endpoint
               BULKエンドポイントのみ対象 */
            if ((ep->bmAttributes & 0x03) ==
                 USB_BM_ATTRIBUTES_XFER_BULK) {

                if (ep->bEndpointAddress & 0x80)
                    *ep_in = ep->bEndpointAddress;   // IN
                else
                    *ep_out = ep->bEndpointAddress;  // OUT

                /* -------------------------------------------------
                 * Return immediately when both endpoints found
                 * IN/OUTペアが揃ったら即終了（超重要）
                 * ------------------------------------------------- */
                if (*ep_in && *ep_out) {

                    *iface_out = current_iface;

                    return ESP_OK;
                }
            }
        }

        /* Move to next descriptor
           次のディスクリプタへ */
        p += desc->bLength;
        len -= desc->bLength;
    }

    /* No suitable interface found
       該当インターフェースなし */
    return ESP_ERR_NOT_FOUND;
}

/* =========================================================
 * USB: Set configuration
 * USB: コンフィグレーション設定
 * ========================================================= */
static esp_err_t usb_set_config(
        usb_device_handle_t dev_hdl,
        uint8_t cfg)
{
    usb_transfer_t *t;
    esp_err_t err;

    /* -----------------------------------------------------
     * Allocate control transfer
     * コントロール転送確保
     * ----------------------------------------------------- */
    err = usb_host_transfer_alloc(64, 0, &t);
    if (err != ESP_OK) return err;

    memset(t->data_buffer, 0, 64);

    /* -----------------------------------------------------
     * Build SET_CONFIGURATION request
     * SET_CONFIGURATION要求作成
     *
     * bmRequestType = 0x00 (Standard, Device, Host→Device)
     * bRequest      = SET_CONFIGURATION
     * wValue        = configuration number
     * ----------------------------------------------------- */
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)t->data_buffer;

    build_setup_packet(
        setup,
        0x00,
        USB_B_REQUEST_SET_CONFIGURATION,
        cfg,
        0,
        0);

    /* -----------------------------------------------------
     * Setup transfer parameters
     * 転送パラメータ設定
     * ----------------------------------------------------- */
    t->device_handle    = dev_hdl;
    t->bEndpointAddress = 0;     // Control EP / 制御EP
    t->num_bytes        = 8;     // Setup only / SETUPのみ
    t->timeout_ms       = 1000;
    t->callback         = ctrl_transfer_cb;

    done_flag = false;

    /* -----------------------------------------------------
     * Submit transfer
     * 転送送信
     * ----------------------------------------------------- */
    err = usb_host_transfer_submit(t);

    if (err != ESP_OK) {
        usb_host_transfer_free(t);
        return err;
    }

    /* -----------------------------------------------------
     * Wait for completion (blocking)
     * 完了待ち（ブロッキング）
     * ----------------------------------------------------- */
    while (!done_flag) {
        uint32_t flags;
        usb_host_lib_handle_events(
            portMAX_DELAY,
            &flags);
    }

    /* -----------------------------------------------------
     * Check result
     * 結果確認
     * ----------------------------------------------------- */
    esp_err_t ret =
        (t->status == USB_TRANSFER_STATUS_COMPLETED)
        ? ESP_OK
        : ESP_FAIL;

    usb_host_transfer_free(t);

    return ret;
}


/* =========================================================
 * HUB: set port feature (e.g. RESET)
 * HUB: ポート機能設定（RESET等）
 * ========================================================= */
static esp_err_t hub_set_port_feature(
        usb_device_handle_t dev_hdl,
        uint8_t port,
        uint16_t feature)
{
    usb_transfer_t *t;
    esp_err_t err =
        usb_host_transfer_alloc(8, 0, &t);

    if (err != ESP_OK) return err;

    memset(t->data_buffer, 0, 8);

    /* -----------------------------------------------------
     * Build SET_FEATURE (Hub class request)
     * SET_FEATURE要求作成（Hubクラス）
     *
     * bmRequestType = 0x23
     *   → Host→Device | Class | Other (Port)
     *
     * bRequest = 0x03 (SET_FEATURE)
     * wValue   = feature (e.g. RESET)
     * wIndex   = port number
     * ----------------------------------------------------- */
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)t->data_buffer;

    setup->bmRequestType = 0x23;
    setup->bRequest      = 0x03;
    setup->wValue        = feature;
    setup->wIndex        = port;
    setup->wLength       = 0;

    /* -----------------------------------------------------
     * Setup transfer
     * 転送設定
     * ----------------------------------------------------- */
    t->device_handle     = dev_hdl;
    t->bEndpointAddress  = 0;   // Control EP
    t->num_bytes         = 8;   // Setup only
    t->timeout_ms        = 1000;
    t->callback          = ctrl_transfer_cb;
    t->context           = nullptr;

    done_flag = false;

    /* -----------------------------------------------------
     * Submit control transfer
     * コントロール転送送信
     * ----------------------------------------------------- */
    err = usb_host_transfer_submit_control(
            s_drv.client_hdl,
            t);

    if (err != ESP_OK) {
        usb_host_transfer_free(t);
        return err;
    }

    /* -----------------------------------------------------
     * Wait for completion (polling)
     * 完了待ち（ポーリング）
     * ----------------------------------------------------- */
    while (!done_flag) {
        usb_host_client_handle_events(
            s_drv.client_hdl,
            pdMS_TO_TICKS(10));

        vTaskDelay(pdMS_TO_TICKS(1));
    }

    /* -----------------------------------------------------
     * Check result
     * 結果確認
     * ----------------------------------------------------- */
    err = (t->status == USB_TRANSFER_STATUS_COMPLETED)
            ? ESP_OK
            : ESP_FAIL;

    usb_host_transfer_free(t);

    return err;
}

/* =========================================================
 * HUB: clear port feature (e.g. RESET, ENABLE)
 * HUB: ポート機能クリア（RESET/ENABLE解除など）
 * ========================================================= */
static esp_err_t hub_clear_port_feature(
        usb_device_handle_t dev_hdl,
        uint8_t port,
        uint16_t feature)
{
    usb_transfer_t *t;
    esp_err_t err = usb_host_transfer_alloc(8, 0, &t);
    if (err != ESP_OK) return err;

    memset(t->data_buffer, 0, 8);

    /* -----------------------------------------------------
     * Build CLEAR_FEATURE request (Hub class)
     * CLEAR_FEATURE要求作成（Hubクラス）
     *
     * bmRequestType = 0x23
     *   → Host→Device | Class | Other (Port)
     *
     * bRequest = CLEAR_FEATURE (0x01)
     * wValue   = feature
     * wIndex   = port number
     * ----------------------------------------------------- */
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)t->data_buffer;

    setup->bmRequestType = 0x23;
    setup->bRequest      = 0x01;
    setup->wValue        = feature;
    setup->wIndex        = port;
    setup->wLength       = 0;

    t->device_handle     = dev_hdl;
    t->bEndpointAddress  = 0;   // Control EP
    t->num_bytes         = 8;   // Setup only
    t->timeout_ms        = 1000;
    t->callback          = ctrl_transfer_cb;
    t->context           = nullptr;

    done_flag = false;

    /* -----------------------------------------------------
     * Submit control transfer
     * 転送送信
     * ----------------------------------------------------- */
    err = usb_host_transfer_submit_control(
            s_drv.client_hdl, t);

    if (err != ESP_OK) {
        usb_host_transfer_free(t);
        return err;
    }

    /* -----------------------------------------------------
     * Wait for completion
     * 完了待ち
     * ----------------------------------------------------- */
    while (!done_flag) {
        usb_host_client_handle_events(
            s_drv.client_hdl,
            pdMS_TO_TICKS(10));
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    /* -----------------------------------------------------
     * Check result
     * 結果確認
     * ----------------------------------------------------- */
    err = (t->status == USB_TRANSFER_STATUS_COMPLETED)
            ? ESP_OK : ESP_FAIL;

    usb_host_transfer_free(t);
    return err;
}


/* =========================================================
 * USB: set configuration
 * USB: コンフィグレーション設定
 * ========================================================= */
static esp_err_t hub_set_configuration(
        usb_device_handle_t dev_hdl,
        uint8_t config_value)
{
    usb_transfer_t *t;
    esp_err_t err = usb_host_transfer_alloc(8, 0, &t);
    if (err != ESP_OK) return err;

    memset(t->data_buffer, 0, 8);

    /* -----------------------------------------------------
     * Build SET_CONFIGURATION request
     * SET_CONFIGURATION要求作成
     *
     * bmRequestType = 0x00
     *   → Host→Device | Standard | Device
     * ----------------------------------------------------- */
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)t->data_buffer;

    setup->bmRequestType = 0x00;
    setup->bRequest      = 0x09;   // SET_CONFIGURATION
    setup->wValue        = config_value;
    setup->wIndex        = 0;
    setup->wLength       = 0;

    t->device_handle    = dev_hdl;
    t->bEndpointAddress = 0;
    t->num_bytes        = 8;
    t->timeout_ms       = 1000;
    t->callback         = ctrl_transfer_cb;

    done_flag = false;

    err = usb_host_transfer_submit_control(
            s_drv.client_hdl, t);

    if (err != ESP_OK) {
        usb_host_transfer_free(t);
        return err;
    }

    while (!done_flag) {
        usb_host_client_handle_events(
            s_drv.client_hdl,
            pdMS_TO_TICKS(10));
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    err = (t->status == USB_TRANSFER_STATUS_COMPLETED)
            ? ESP_OK : ESP_FAIL;

    usb_host_transfer_free(t);
    return err;
}


/* =========================================================
 * USB: set interface (alternate setting)
 * USB: インターフェース設定（Alt設定）
 * ========================================================= */
static esp_err_t hub_set_interface(
        usb_device_handle_t dev_hdl,
        uint8_t intf,
        uint8_t alt)
{
    usb_transfer_t *t;
    esp_err_t err = usb_host_transfer_alloc(8, 0, &t);
    if (err != ESP_OK) return err;

    memset(t->data_buffer, 0, 8);

    /* -----------------------------------------------------
     * Build SET_INTERFACE request
     * SET_INTERFACE要求作成
     *
     * bmRequestType = 0x01
     *   → Host→Device | Standard | Interface
     *
     * wValue = alt setting
     * wIndex = interface number
     * ----------------------------------------------------- */
    usb_setup_packet_t *setup =
        (usb_setup_packet_t *)t->data_buffer;

    setup->bmRequestType = 0x01;
    setup->bRequest      = 0x0B;   // SET_INTERFACE
    setup->wValue        = alt;
    setup->wIndex        = intf;
    setup->wLength       = 0;

    t->device_handle    = dev_hdl;
    t->bEndpointAddress = 0;
    t->num_bytes        = 8;
    t->timeout_ms       = 1000;
    t->callback         = ctrl_transfer_cb;
    t->context          = nullptr;

    done_flag = false;

    err = usb_host_transfer_submit_control(
            s_drv.client_hdl, t);

    if (err != ESP_OK) {
        usb_host_transfer_free(t);
        return err;
    }

    while (!done_flag) {
        usb_host_client_handle_events(
            s_drv.client_hdl,
            pdMS_TO_TICKS(10));
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    err = (t->status == USB_TRANSFER_STATUS_COMPLETED)
            ? ESP_OK : ESP_FAIL;

    usb_host_transfer_free(t);
    return err;
}


/* =========================================================
 * Request current rig status
 * 無線機の現在状態取得
 *
 * ・現在のモード（MD0;）
 * ・現在の出力（PC;）
 *
 * Arduino版の requestRigStatus() 相当
 * ========================================================= */
extern "C" void requestRigStatus()
{
    /* -----------------------------------------------------
     * 初期化
     * 初回呼び出し時はフラグをリセット
     * ----------------------------------------------------- */
    catReady = false;

    /* -----------------------------------------------------
     * 1. 現在のモード取得
     * ----------------------------------------------------- */
    log_show("CAT", "GET MODE", 0);

    bulk_send_string("MD0;");   // モード問い合わせ

    /* 応答受信 */
    if (bulk_recv_once(saved_mode, sizeof(saved_mode), 200) == ESP_OK)
    {
        log_show("MODE", saved_mode, 0);
    }
    else
    {
        log_show("MODE", "NG", 0);
        return;  // 取得失敗 → ここで中断
    }

    /* -----------------------------------------------------
     * 2. 現在の出力取得
     * ----------------------------------------------------- */
    log_show("CAT", "GET POWER", 0);

    bulk_send_string("PC;");    // 出力問い合わせ

    /* 応答受信 */
    if (bulk_recv_once(saved_power, sizeof(saved_power), 200) == ESP_OK)
    {
        log_show("POWER", saved_power, 0);
    }
    else
    {
        log_show("POWER", "NG", 0);
        return;  // 取得失敗
    }

    /* -----------------------------------------------------
     * 3. CAT準備完了
     * ----------------------------------------------------- */
    catReady = true;

    log_show("CAT", "READY", 0);
}


extern "C" void yaesu_poll(void)
{
    usb_host_client_handle_events(
        s_drv.client_hdl,
        pdMS_TO_TICKS(10));
}

extern "C" esp_err_t yaesu_init(void)
{
    esp_err_t err;

    log_show("USB HOST", "START", 0);

    usb_host_config_t host_config = {};
    host_config.skip_phy_setup = false;
    host_config.intr_flags = ESP_INTR_FLAG_LEVEL1;

    err = usb_host_install(&host_config);
    if (err != ESP_OK) {
        show_usb_error("HOST INIT NG", err);
        return err;
    }

    usb_host_client_config_t client_config = {};
    client_config.is_synchronous = false;
    client_config.max_num_event_msg = 5;
    client_config.async.client_event_callback = client_event_cb;
    client_config.async.callback_arg = &s_drv;

    err = usb_host_client_register(&client_config, &s_drv.client_hdl);
    if (err != ESP_OK) {
        show_usb_error("CLIENT REG NG", err);
        return err;
    }

    log_show("CLIENT", "REGISTERED", 0);

    xTaskCreate(usb_daemon_task, "usb_daemon", 4096, NULL, 5, NULL);

    /* -----------------------------------------------------
     * Wait for USB device
     * USBデバイス待ち
     * ----------------------------------------------------- */
    log_show("WAIT", "DEVICE", 0);

    if (!wait_for_new_device(5000)) {
        log_show("NO DEVICE", "", 0);
        return ESP_ERR_TIMEOUT;
    }

    log_show("DEVICE", "FOUND", 0);

    /* -----------------------------------------------------
     * Open detected device
     * 検出デバイスを開く
     * ----------------------------------------------------- */
    err = usb_host_device_open(
            s_drv.client_hdl,
            s_drv.dev_addr,
            &s_drv.dev_hdl);

    if (err != ESP_OK) {
        show_usb_error("OPEN NG", err);
        return err;
    }

    log_show("OPEN", "OK", 0);

    /* -----------------------------------------------------
     * Scan CP2105 interface / endpoints
     * CP2105のIF/EPをスキャン
     * ----------------------------------------------------- */
    uint8_t iface  = 0;
    uint8_t ep_in  = 0;
    uint8_t ep_out = 0;

    err = cp2105_scan_interface(
            s_drv.dev_hdl,
            &iface,
            &ep_in,
            &ep_out);

    if (err != ESP_OK) {
        show_usb_error("SCAN FAIL", err);
        return err;
    }

    CP2105_IFACE  = iface;
    CP2105_EP_IN  = ep_in;
    CP2105_EP_OUT = ep_out;

    {
        char line[20];
        snprintf(line, sizeof(line),
                 "IF%u %02X/%02X",
                 iface,
                 ep_out,
                 ep_in);
        log_show("SCAN OK", line, 0);
    }

    /* -----------------------------------------------------
     * Claim interface
     * インターフェース claim
     * ----------------------------------------------------- */
    err = usb_host_interface_claim(
            s_drv.client_hdl,
            s_drv.dev_hdl,
            CP2105_IFACE,
            CP2105_ALT);

    if (err != ESP_OK) {
        show_usb_error("CLAIM NG", err);
        return err;
    }

    log_show("CLAIM", "OK", 0);

    /* -----------------------------------------------------
     * Allocate USB transfers
     * 転送バッファ確保
     * ----------------------------------------------------- */
    err = alloc_transfers();
    if (err != ESP_OK) {
        show_usb_error("XFER ALLOC NG", err);
        return err;
    }

    log_show("ALLOC", "OK", 0);

    /* -----------------------------------------------------
     * Initialize CP2105 UART
     * CP2105 UART初期化
     * ----------------------------------------------------- */
    err = cp2105_init_uart_38400_8n1();
    if (err != ESP_OK) {
        show_usb_error("UART INIT NG", err);
        return err;
    }

    log_show("UART", "READY", 0);

    /* -----------------------------------------------------
     * GPIO init
     * GPIO初期化
     * ----------------------------------------------------- */
//    gpio_init_all();

    log_show("READY", "", 0);
    return ESP_OK;
}

extern "C" bool yaesu_is_ready(void)
{
    return (s_drv.dev_hdl != NULL);
}
