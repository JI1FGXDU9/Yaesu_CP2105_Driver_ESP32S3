#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void lcd_init();
void lcd_clear();
void lcd_set_cursor(uint8_t col, uint8_t row);
void lcd_print(const char *s);
void lcd_show_if_changed(const char *line1, const char *line2);
void lcd_state(const char *line1, const char *line2);
void i2c_init(void);

#ifdef __cplusplus
}
#endif
