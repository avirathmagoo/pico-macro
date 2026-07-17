#ifndef SSD1306_H_
#define SSD1306_H_

#include <stdint.h>
#include <stdbool.h>
#include "hardware/i2c.h"

#define SSD1306_WIDTH   128
#define SSD1306_HEIGHT  64
#define SSD1306_PAGES   (SSD1306_HEIGHT / 8)

typedef struct {
    i2c_inst_t *i2c;
    uint8_t addr;
    uint8_t buffer[SSD1306_WIDTH * SSD1306_PAGES];
} ssd1306_t;

void ssd1306_init(ssd1306_t *disp, i2c_inst_t *i2c, uint8_t addr);
void ssd1306_clear(ssd1306_t *disp);
void ssd1306_show(ssd1306_t *disp);
void ssd1306_set_power(ssd1306_t *disp, bool on);
void ssd1306_set_pixel(ssd1306_t *disp, int x, int y, bool on);
void ssd1306_fill_rect(ssd1306_t *disp, int x, int y, int w, int h, bool on);
void ssd1306_draw_rect(ssd1306_t *disp, int x, int y, int w, int h, bool on);
void ssd1306_draw_char(ssd1306_t *disp, int x, int y, char c);
void ssd1306_draw_string(ssd1306_t *disp, int x, int y, const char *str);

#endif
