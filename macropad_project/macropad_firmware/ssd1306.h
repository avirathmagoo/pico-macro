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

// Init the display at the given I2C instance / address (typically 0x3C).
// Assumes i2c_init() and gpio_set_function()/gpio_pull_up() for SDA/SCL
// have already been called by the caller.
void ssd1306_init(ssd1306_t *disp, i2c_inst_t *i2c, uint8_t addr);

// Clear the in-memory framebuffer (does not push to the display until
// ssd1306_show() is called).
void ssd1306_clear(ssd1306_t *disp);

// Push the framebuffer to the physical display over I2C.
void ssd1306_show(ssd1306_t *disp);

// Turn the panel on/off (display-off command) without losing framebuffer
// contents - useful for an idle-timeout / anti-burn-in feature.
void ssd1306_set_power(ssd1306_t *disp, bool on);

// Set/clear a single pixel in the framebuffer.
void ssd1306_set_pixel(ssd1306_t *disp, int x, int y, bool on);

// Draw a filled rectangle (used for the mini progress/utilization bars).
void ssd1306_fill_rect(ssd1306_t *disp, int x, int y, int w, int h, bool on);

// Draw a rectangle outline.
void ssd1306_draw_rect(ssd1306_t *disp, int x, int y, int w, int h, bool on);

// Draw a single 5x7 font character at (x,y) (top-left of the glyph cell).
void ssd1306_draw_char(ssd1306_t *disp, int x, int y, char c);

// Draw a null-terminated string starting at (x,y), 6px advance per char.
void ssd1306_draw_string(ssd1306_t *disp, int x, int y, const char *str);

#endif /* SSD1306_H_ */
