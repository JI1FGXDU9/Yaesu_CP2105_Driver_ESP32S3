/* =========================================================
 * LCD1602 I2C Driver (UI layer)
 * LCD1602 I2C ドライバー（UI層）
 * =========================================================
 *
 * EN:
 * LCD driver via I2C (PCF8574).
 * Used for standalone operation display.
 *
 * JP:
 * I2C（PCF8574）経由のLCD制御。
 * 単体運用時の表示に使用。
 * =========================================================
 */

#include "driver/i2c_master.h"
#include "driver/i2c.h"
#include <string.h>

#define LCD_ADDR 0x27               // EN: I2C address
                                    // JP: I2Cアドレス

#define I2C_SDA 8                  // EN: SDA pin
                                    // JP: SDAピン

#define I2C_SCL 9                  // EN: SCL pin
                                    // JP: SCLピン

#define I2C_PORT I2C_NUM_0         // EN: I2C port
                                    // JP: I2Cポート



// ---------------------------------------------------------
// LCD control bits / LCD制御ビット
// ---------------------------------------------------------
#define LCD_BACKLIGHT 0x08         // EN: Backlight ON
                                    // JP: バックライトON

#define LCD_ENABLE    0x04         // EN: Enable signal
                                    // JP: Enable信号

#define LCD_RW        0x02         // EN: Read/Write flag
                                    // JP: 読み書きフラグ

#define LCD_RS        0x01         // EN: Register select
                                    // JP: レジスタ選択


// ---------------------------------------------------------
// LCD state variables / LCD状態管理
// ---------------------------------------------------------
static uint8_t lcd_backlight_state = LCD_BACKLIGHT;

// EN: Last displayed lines (to avoid unnecessary redraw)
// JP: 前回表示内容（再描画抑制用）
static char last_line1[17] = "";
static char last_line2[17] = "";



// =========================================================
// Low-level I2C write
// 低レベルI2C書き込み
// =========================================================
static esp_err_t lcd_i2c_write_byte(uint8_t data)
{
    return i2c_master_write_to_device(
        I2C_PORT,
        LCD_ADDR,
        &data,
        1,
        pdMS_TO_TICKS(100));
}



// ---------------------------------------------------------
// LCD expander write
// LCDエキスパンダ書き込み
// ---------------------------------------------------------
static void lcd_expander_write(uint8_t data)
{
    lcd_i2c_write_byte(data | lcd_backlight_state);
}



// ---------------------------------------------------------
// Enable pulse
// Enableパルス生成
// ---------------------------------------------------------
static void lcd_pulse_enable(uint8_t data)
{
    lcd_expander_write(data | LCD_ENABLE);
    esp_rom_delay_us(1);
    lcd_expander_write(data & ~LCD_ENABLE);
    esp_rom_delay_us(50);
}



// ---------------------------------------------------------
// Write 4-bit data
// 4ビット送信
// ---------------------------------------------------------
static void lcd_write4bits(uint8_t value)
{
    lcd_expander_write(value);
    lcd_pulse_enable(value);
}



// ---------------------------------------------------------
// Send byte (command/data)
// データ送信（コマンド/データ）
// ---------------------------------------------------------
static void lcd_send(uint8_t value, uint8_t mode)
{
    uint8_t high = (value & 0xF0) | mode;
    uint8_t low  = ((value << 4) & 0xF0) | mode;

    lcd_write4bits(high);
    lcd_write4bits(low);
}



// ---------------------------------------------------------
// Command
// コマンド送信
// ---------------------------------------------------------
static void lcd_cmd(uint8_t cmd)
{
    lcd_send(cmd, 0);
}



// ---------------------------------------------------------
// Data
// データ送信
// ---------------------------------------------------------
static void lcd_data(uint8_t data)
{
    lcd_send(data, LCD_RS);
}



// ---------------------------------------------------------
// Clear display
// 表示クリア
// ---------------------------------------------------------
void lcd_clear()
{
    lcd_cmd(0x01);
    vTaskDelay(pdMS_TO_TICKS(3));
}



// ---------------------------------------------------------
// Set cursor
// カーソル設定
// ---------------------------------------------------------
void lcd_set_cursor(uint8_t col, uint8_t row)
{
    static const uint8_t row_offsets[] = {0x00, 0x40, 0x14, 0x54};
    lcd_cmd(0x80 | (col + row_offsets[row]));
}



// ---------------------------------------------------------
// Print string
// 文字列表示
// ---------------------------------------------------------
void lcd_print(const char *s)
{
    while (*s) {
        lcd_data((uint8_t)*s++);
    }
}



// ---------------------------------------------------------
// Format to 16 characters
// 16文字固定フォーマット
// ---------------------------------------------------------
static void make_16char(char *dst, const char *src)
{
    size_t len = strlen(src);
    if (len > 16) len = 16;

    memset(dst, ' ', 16);
    memcpy(dst, src, len);

    dst[16] = '\0';
}



// ---------------------------------------------------------
// Show only if changed
// 内容が変わった場合のみ表示更新
// ---------------------------------------------------------
void lcd_show_if_changed(const char *line1, const char *line2)
{
    char buf1[17], buf2[17];

    make_16char(buf1, line1 ? line1 : "");
    make_16char(buf2, line2 ? line2 : "");

    // EN: Skip if no change
    // JP: 内容が同じなら更新しない
    if (strcmp(buf1, last_line1) == 0 &&
        strcmp(buf2, last_line2) == 0) {
        return;
    }

    lcd_set_cursor(0, 0);
    lcd_print(buf1);
    vTaskDelay(pdMS_TO_TICKS(2));

    lcd_set_cursor(0, 1);
    lcd_print(buf2);
    vTaskDelay(pdMS_TO_TICKS(2));

    strcpy(last_line1, buf1);
    strcpy(last_line2, buf2);
}


/* =========================================================
 * LCD state display
 * LCD状態表示専用
 *
 * EN:
 * Show only simple status text on LCD.
 * This is separated from log_show() so that debug logs are
 * kept on the serial monitor, while the LCD shows only
 * user-facing status such as READY / TUNE / ERROR.
 *
 * JP:
 * LCDには状態表示だけを出す専用関数。
 * log_show() とは分離し、デバッグログはシリアルへ、
 * LCDには READY / TUNE / ERROR などの状態だけを表示する。
 * ========================================================= */
void lcd_state(const char *line1, const char *line2)
{
    lcd_show_if_changed(line1, line2);
}


// =========================================================
// I2C initialization
// I2C初期化
// =========================================================
//
// EN:
// Initialize I2C master for LCD communication.
// Uses pull-up resistors and sets clock speed.
//
// JP:
// LCD通信用のI2Cマスターを初期化する。
// プルアップ有効、クロック速度を設定。
//
void i2c_init()
{
    i2c_config_t conf = {};

    // EN: Set I2C mode to master
    // JP: I2Cをマスターモードに設定
    conf.mode = I2C_MODE_MASTER;

    // EN: Assign SDA/SCL pins
    // JP: SDA/SCLピン割り当て
    conf.sda_io_num = (gpio_num_t)I2C_SDA;
    conf.scl_io_num = (gpio_num_t)I2C_SCL;

    // EN: Enable internal pull-up resistors
    // JP: 内部プルアップ有効
    conf.sda_pullup_en = GPIO_PULLUP_ENABLE;
    conf.scl_pullup_en = GPIO_PULLUP_ENABLE;

    // EN: I2C clock speed (10kHz, stable for LCD)
    // JP: クロック速度（10kHz、LCD用に安定重視）
    conf.master.clk_speed = 10000;

    ESP_ERROR_CHECK(i2c_param_config(I2C_PORT, &conf));
    ESP_ERROR_CHECK(i2c_driver_install(I2C_PORT, conf.mode, 0, 0, 0));
}



// =========================================================
// LCD initialization (HD44780 compatible, 4-bit mode)
// LCD初期化（HD44780互換、4ビットモード）
// =========================================================
//
// EN:
// Initializes LCD1602 using standard HD44780 4-bit sequence.
// Required for proper startup after power-on.
//
// JP:
// HD44780互換LCDの標準初期化シーケンス。
// 電源投入後に必須の手順。
//
void lcd_init()
{
    // EN: Wait for LCD power stabilization
    // JP: 電源安定待ち
    vTaskDelay(pdMS_TO_TICKS(50));

    // EN: Turn on backlight
    // JP: バックライトON
    lcd_expander_write(lcd_backlight_state);
    vTaskDelay(pdMS_TO_TICKS(50));

    // -----------------------------------------------------
    // Initialization sequence (8bit → 4bit mode)
    // 初期化シーケンス（8bit → 4bitモード移行）
    // -----------------------------------------------------

    lcd_write4bits(0x30);
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_write4bits(0x30);
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_write4bits(0x30);
    vTaskDelay(pdMS_TO_TICKS(5));

    // EN: Switch to 4-bit mode
    // JP: 4ビットモードへ移行
    lcd_write4bits(0x20);
    vTaskDelay(pdMS_TO_TICKS(5));


    // -----------------------------------------------------
    // Function set
    // 機能設定
    // -----------------------------------------------------
    lcd_cmd(0x28);   // EN: 4-bit, 2 lines, 5x8 font
                     // JP: 4ビット、2行、5x8フォント
    vTaskDelay(pdMS_TO_TICKS(2));


    // -----------------------------------------------------
    // Display OFF
    // 表示OFF
    // -----------------------------------------------------
    lcd_cmd(0x08);
    vTaskDelay(pdMS_TO_TICKS(2));


    // -----------------------------------------------------
    // Clear display
    // 画面クリア
    // -----------------------------------------------------
    lcd_clear();


    // -----------------------------------------------------
    // Entry mode set
    // カーソル移動設定
    // -----------------------------------------------------
    lcd_cmd(0x06);   // EN: Increment cursor, no shift
                     // JP: カーソル右移動、シフトなし
    vTaskDelay(pdMS_TO_TICKS(2));


    // -----------------------------------------------------
    // Display ON
    // 表示ON
    // -----------------------------------------------------
    lcd_cmd(0x0C);   // EN: Display ON, cursor OFF
                     // JP: 表示ON、カーソル非表示
    vTaskDelay(pdMS_TO_TICKS(2));
}

