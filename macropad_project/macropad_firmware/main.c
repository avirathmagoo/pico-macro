// Smart Macropad firmware - RP2040 + SSD1306 OLED
//
// Single composite USB device: HID (keyboard + consumer control) and CDC
// (virtual COM port carrying PC system stats). All INPUT logic lives here
// and works with zero dependency on the PC-side Python service. Only the
// two OLED dashboards depend on stats arriving over CDC.
//
// Main loop is non-blocking throughout - no meaningful sleep_ms() calls -
// so tud_task() is always serviced promptly and USB never stalls.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "hardware/gpio.h"

#include "tusb.h"
#include "usb_descriptors.h"
#include "ssd1306.h"

// ===========================================================================
// Pin map (see project pin-map table)
// ===========================================================================
#define PIN_ENC_CLK     2
#define PIN_ENC_DT      3
#define PIN_OLED_SDA    4
#define PIN_OLED_SCL    5
#define PIN_ENC_SW      6
#define PIN_SW1         7
#define PIN_SW2         8
#define PIN_SW3         9
#define PIN_SW4         10   // Mic mute - layer independent
#define PIN_SW5         11
#define PIN_SW6         12

#define NUM_SWITCHES    6
static const uint SWITCH_PINS[NUM_SWITCHES] = {
    PIN_SW1, PIN_SW2, PIN_SW3, PIN_SW4, PIN_SW5, PIN_SW6
};
#define SW4_INDEX 3   // index of the always-mic-mute switch within SWITCH_PINS

// ===========================================================================
// Timing constants
// ===========================================================================
#define SWITCH_DEBOUNCE_US      15000     // 15ms - generic tactile switches
#define ENCODER_DEBOUNCE_US     1000      // 1ms  - shared window for CLK+DT
#define ENCODER_SW_DEBOUNCE_US  15000
#define LONG_PRESS_THRESHOLD_MS 600
#define DISPLAY_REFRESH_MS      500       // redraw at least this often
#define OVERLAY_DURATION_MS     900       // "Layer changed" / mute confirmation
#define MACRO_STEP_DELAY_MS     25
#define MACRO_POST_RUN_DELAY_MS 400       // wait for Win+R dialog to open

// ===========================================================================
// Shared state, written from ISRs, read from main loop
// ===========================================================================
static volatile bool switch_event[NUM_SWITCHES];
static volatile absolute_time_t last_switch_time[NUM_SWITCHES];

static volatile int32_t encoder_accum = 0;       // raw quadrature ticks
static volatile absolute_time_t last_encoder_edge;
static uint8_t encoder_last_ab = 0;               // ISR-only, no race (single core touches it)

static volatile bool encoder_sw_down = false;
static volatile absolute_time_t encoder_sw_press_time;
static volatile bool encoder_short_press_flag = false;
static volatile bool encoder_long_press_flag = false;
static volatile absolute_time_t last_encoder_sw_time;

// current_layer: 0 = media/default, 1 = productivity
static volatile uint8_t current_layer = 0;
// current_screen: 0 = System dashboard, 1 = Music dashboard
static volatile uint8_t current_screen = 0;

// ===========================================================================
// Latest stats received from the PC over CDC
// ===========================================================================
typedef struct {
    float cpu_pct;
    float gpu_pct;
    float ram_pct;
    float disk_pct;
    int   volume_pct;
    int   muted;              // system speaker mute
    char  track[32];
    char  artist[32];
    int   progress_sec;
    int   duration_sec;
    int   playing;
    bool  valid;               // true once at least one good line has been parsed
    absolute_time_t last_update;
} system_stats_t;

static system_stats_t stats = {0};

// ===========================================================================
// On-screen transient overlay (e.g. "LAYER 1", "MIC MUTED")
// ===========================================================================
static char overlay_text[24] = {0};
static absolute_time_t overlay_expiry;
static bool overlay_active = false;

static void show_overlay(const char *text) {
    strncpy(overlay_text, text, sizeof(overlay_text) - 1);
    overlay_text[sizeof(overlay_text) - 1] = '\0';
    overlay_expiry = make_timeout_time_ms(OVERLAY_DURATION_MS);
    overlay_active = true;
}

// ===========================================================================
// Mic-mute local (device-side) latched state, purely for the OLED indicator.
// The Python service is the source of truth once connected (see CDC parser
// extension below); this local flag keeps the icon responsive even before
// the PC service attaches.
// ===========================================================================
static volatile bool mic_muted_local = false;

// ===========================================================================
// GPIO interrupt handling
// ===========================================================================
static void gpio_callback(uint gpio, uint32_t events) {
    absolute_time_t now = get_absolute_time();

    // ---- Rotary encoder quadrature (CLK / DT) ----------------------------
    if (gpio == PIN_ENC_CLK || gpio == PIN_ENC_DT) {
        if (absolute_time_diff_us(last_encoder_edge, now) < ENCODER_DEBOUNCE_US) {
            return; // shared debounce window for BOTH pins (critical fix)
        }
        last_encoder_edge = now;

        uint8_t a = gpio_get(PIN_ENC_CLK);
        uint8_t b = gpio_get(PIN_ENC_DT);
        uint8_t new_ab = (a << 1) | b;

        // 4-state transition table: index = (prev_ab << 2) | new_ab
        static const int8_t transition_table[16] = {
             0, -1,  1,  0,
             1,  0,  0, -1,
            -1,  0,  0,  1,
             0,  1, -1,  0
        };
        uint8_t idx = (encoder_last_ab << 2) | new_ab;
        encoder_accum += transition_table[idx & 0x0F];
        encoder_last_ab = new_ab;
        return;
    }

    // ---- Encoder push button (layer / screen switch) ----------------------
    if (gpio == PIN_ENC_SW) {
        if (absolute_time_diff_us(last_encoder_sw_time, now) < ENCODER_SW_DEBOUNCE_US) {
            return;
        }
        last_encoder_sw_time = now;

        bool pressed_now = (gpio_get(PIN_ENC_SW) == 0); // active low
        if (pressed_now && !encoder_sw_down) {
            encoder_sw_down = true;
            encoder_sw_press_time = now;
        } else if (!pressed_now && encoder_sw_down) {
            encoder_sw_down = false;
            int64_t held_ms = absolute_time_diff_us(encoder_sw_press_time, now) / 1000;
            if (held_ms >= LONG_PRESS_THRESHOLD_MS) {
                encoder_long_press_flag = true;
            } else {
                encoder_short_press_flag = true;
            }
        }
        return;
    }

    // ---- The 6 macropad switches -------------------------------------------
    for (int i = 0; i < NUM_SWITCHES; i++) {
        if (gpio == SWITCH_PINS[i]) {
            if (absolute_time_diff_us(last_switch_time[i], now) < SWITCH_DEBOUNCE_US) {
                return;
            }
            last_switch_time[i] = now;
            // Only fire on the press (falling edge on an active-low input)
            if (gpio_get(SWITCH_PINS[i]) == 0) {
                switch_event[i] = true;
            }
            return;
        }
    }
}

static void gpio_irq_setup(void) {
    gpio_init(PIN_ENC_CLK);  gpio_set_dir(PIN_ENC_CLK, GPIO_IN);  gpio_pull_up(PIN_ENC_CLK);
    gpio_init(PIN_ENC_DT);   gpio_set_dir(PIN_ENC_DT, GPIO_IN);   gpio_pull_up(PIN_ENC_DT);
    gpio_init(PIN_ENC_SW);   gpio_set_dir(PIN_ENC_SW, GPIO_IN);   gpio_pull_up(PIN_ENC_SW);

    for (int i = 0; i < NUM_SWITCHES; i++) {
        gpio_init(SWITCH_PINS[i]);
        gpio_set_dir(SWITCH_PINS[i], GPIO_IN);
        gpio_pull_up(SWITCH_PINS[i]);
    }

    encoder_last_ab = (gpio_get(PIN_ENC_CLK) << 1) | gpio_get(PIN_ENC_DT);

    gpio_set_irq_enabled_with_callback(PIN_ENC_CLK, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true, &gpio_callback);
    gpio_set_irq_enabled(PIN_ENC_DT, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);
    gpio_set_irq_enabled(PIN_ENC_SW, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);

    for (int i = 0; i < NUM_SWITCHES; i++) {
        gpio_set_irq_enabled(SWITCH_PINS[i], GPIO_IRQ_EDGE_FALL, true);
    }
}

// ===========================================================================
// HID report senders
// ===========================================================================
static void send_consumer(uint16_t usage) {
    if (!tud_hid_ready()) return;
    tud_hid_report(REPORT_ID_CONSUMER, &usage, sizeof(usage));
}

static void send_consumer_release(void) {
    if (!tud_hid_ready()) return;
    uint16_t zero = 0;
    tud_hid_report(REPORT_ID_CONSUMER, &zero, sizeof(zero));
}

static void send_keyboard(uint8_t modifier, uint8_t keycode) {
    if (!tud_hid_ready()) return;
    uint8_t keycodes[6] = {0};
    keycodes[0] = keycode;
    tud_hid_keyboard_report(REPORT_ID_KEYBOARD, modifier, keycodes);
}

static void send_keyboard_release(void) {
    if (!tud_hid_ready()) return;
    uint8_t keycodes[6] = {0};
    tud_hid_keyboard_report(REPORT_ID_KEYBOARD, 0, keycodes);
}

// A "tap" is a press report followed by a release report. Sending both
// back-to-back in the same function call risks the second report being
// silently dropped if the HID IN endpoint hasn't finished the first
// transfer yet (tud_hid_ready() can still be false a few loop iterations
// later). Instead we send the press immediately and schedule the release
// to go out on a later main-loop pass, once real time has actually
// elapsed - see hid_release_task().
#define HID_RELEASE_DELAY_MS 20

static volatile bool consumer_release_pending = false;
static absolute_time_t consumer_release_due;
static volatile bool keyboard_release_pending = false;
static absolute_time_t keyboard_release_due;

static void tap_consumer(uint16_t usage) {
    send_consumer(usage);
    consumer_release_pending = true;
    consumer_release_due = make_timeout_time_ms(HID_RELEASE_DELAY_MS);
}

static void tap_keyboard(uint8_t modifier, uint8_t keycode) {
    send_keyboard(modifier, keycode);
    keyboard_release_pending = true;
    keyboard_release_due = make_timeout_time_ms(HID_RELEASE_DELAY_MS);
}

// Called every main-loop iteration; sends any due release report once
// tud_hid_ready() confirms the endpoint is actually free.
static void hid_release_task(void) {
    if (consumer_release_pending && time_reached(consumer_release_due) && tud_hid_ready()) {
        send_consumer_release();
        consumer_release_pending = false;
    }
    if (keyboard_release_pending && time_reached(keyboard_release_due) && tud_hid_ready()) {
        send_keyboard_release();
        keyboard_release_pending = false;
    }
}

// ===========================================================================
// Multi-step macros (e.g. Win+R -> type "code" -> Enter)
// Implemented as a small non-blocking state machine driven from the main
// loop so it never introduces a blocking sleep_ms().
// ===========================================================================
typedef struct {
    uint8_t modifier;
    uint8_t keycode;     // 0x00 = "release all" step
    uint16_t delay_ms;   // wait this long after sending before the NEXT step
} macro_step_t;

#define GUI_MOD KEYBOARD_MODIFIER_LEFTGUI
#define CTRL_MOD KEYBOARD_MODIFIER_LEFTCTRL
#define SHIFT_MOD KEYBOARD_MODIFIER_LEFTSHIFT

static const macro_step_t macro_launch_vscode[] = {
    {GUI_MOD, HID_KEY_R, MACRO_STEP_DELAY_MS},
    {0, 0, MACRO_POST_RUN_DELAY_MS},
    {0, HID_KEY_C, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_O, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_D, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_E, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_ENTER, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
};

static const macro_step_t macro_launch_spotify[] = {
    {GUI_MOD, HID_KEY_R, MACRO_STEP_DELAY_MS},
    {0, 0, MACRO_POST_RUN_DELAY_MS},
    {0, HID_KEY_S, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_P, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_O, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_T, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_I, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_F, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_Y, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
    {0, HID_KEY_ENTER, MACRO_STEP_DELAY_MS}, {0, 0, MACRO_STEP_DELAY_MS},
};

static const macro_step_t *active_macro = NULL;
static int active_macro_len = 0;
static int active_macro_index = 0;
static absolute_time_t macro_next_due;

static void start_macro(const macro_step_t *macro, int len) {
    active_macro = macro;
    active_macro_len = len;
    active_macro_index = 0;
    macro_next_due = get_absolute_time();
}

static void macro_task(void) {
    if (!active_macro) return;
    if (!time_reached(macro_next_due)) return;

    const macro_step_t *step = &active_macro[active_macro_index];
    if (step->keycode == 0 && step->modifier == 0) {
        send_keyboard_release();
    } else {
        send_keyboard(step->modifier, step->keycode);
    }
    macro_next_due = make_timeout_time_ms(step->delay_ms);

    active_macro_index++;
    if (active_macro_index >= active_macro_len) {
        active_macro = NULL;
    }
}

#define START_MACRO(arr) start_macro((arr), sizeof(arr) / sizeof((arr)[0]))

// ===========================================================================
// Layer dispatch tables
// ===========================================================================
static void action_mic_mute(void) {
    mic_muted_local = !mic_muted_local;
    // Best-effort universal HID path: Consumer Control usage 0x04
    // ("Microphone") is the usage modern Windows 10/11 recognizes as a
    // hardware mic-mute key on laptops that have one. Not every app
    // listens for it, which is why the CDC command below is the primary,
    // reliable path.
    tap_consumer(0x0004);
    // Reliable path: ask the PC service to toggle the real capture-device
    // mute via pycaw. This is sent as a plain text command line over the
    // same CDC connection the stats arrive on. If the PC service isn't
    // running yet, this line is simply never read - the HID path above is
    // still attempted so the action is never silently dropped.
    if (tud_cdc_connected()) {
        tud_cdc_write_str("CMD,MICMUTE\n");
        tud_cdc_write_flush();
    }
    show_overlay(mic_muted_local ? "MIC MUTED" : "MIC LIVE");
}

static void layer0_action(int idx) {
    switch (idx) {
        case 0: tap_consumer(HID_USAGE_CONSUMER_PLAY_PAUSE); break;
        case 1: tap_consumer(HID_USAGE_CONSUMER_SCAN_PREVIOUS); break;
        case 2: tap_consumer(HID_USAGE_CONSUMER_SCAN_NEXT); break;
        case 3: action_mic_mute(); break;
        case 4: tap_consumer(HID_USAGE_CONSUMER_MUTE); show_overlay("SYS MUTE"); break;
        case 5: START_MACRO(macro_launch_spotify); show_overlay("SPOTIFY..."); break;
    }
}

static void layer1_action(int idx) {
    switch (idx) {
        case 0: tap_consumer(HID_USAGE_CONSUMER_AL_CALCULATOR); break;
        case 1: tap_consumer(HID_USAGE_CONSUMER_AL_LOCAL_BROWSER); break;
        case 2: tap_keyboard(CTRL_MOD | SHIFT_MOD, HID_KEY_ESCAPE); break; // Task Manager
        case 3: action_mic_mute(); break;
        case 4: tap_keyboard(GUI_MOD, HID_KEY_D); break; // Show desktop
        case 5: START_MACRO(macro_launch_vscode); show_overlay("VS CODE..."); break;
    }
}

static void handle_switch_events(void) {
    for (int i = 0; i < NUM_SWITCHES; i++) {
        if (switch_event[i]) {
            switch_event[i] = false;
            if (current_layer == 0) {
                layer0_action(i);
            } else {
                layer1_action(i);
            }
        }
    }
}

static void handle_encoder_events(void) {
    // Volume: fire once per full detent (4 raw quadrature transitions on
    // most KY-040-style encoders).
    int32_t accum = encoder_accum;
    while (accum >= 4) {
        tap_consumer(HID_USAGE_CONSUMER_VOLUME_INCREMENT);
        encoder_accum -= 4;
        accum -= 4;
    }
    while (accum <= -4) {
        tap_consumer(HID_USAGE_CONSUMER_VOLUME_DECREMENT);
        encoder_accum += 4;
        accum += 4;
    }

    if (encoder_short_press_flag) {
        encoder_short_press_flag = false;
        current_layer = current_layer ? 0 : 1;
        show_overlay(current_layer == 0 ? "MUSIC" : "SYSTEM");
    }

    if (encoder_long_press_flag) {
        encoder_long_press_flag = false;
        current_screen = current_screen ? 0 : 1;
    }
}

// ===========================================================================
// CDC line parser: STATS,<cpu>,<gpu>,<ram>,<disk>,<volume>,<muted>,<track>,
//                  <artist>,<progress_sec>,<duration_sec>,<playing>\n
// ===========================================================================
static char cdc_line_buf[256];
static int cdc_line_len = 0;

static void parse_stats_line(const char *line) {
    if (strncmp(line, "STATS,", 6) != 0) return;

    system_stats_t tmp = {0};
    int n = sscanf(line + 6, "%f,%f,%f,%f,%d,%d,%31[^,],%31[^,],%d,%d,%d",
                   &tmp.cpu_pct, &tmp.gpu_pct, &tmp.ram_pct, &tmp.disk_pct,
                   &tmp.volume_pct, &tmp.muted, tmp.track, tmp.artist,
                   &tmp.progress_sec, &tmp.duration_sec, &tmp.playing);

    if (n != 11) {
        return; // malformed/partial line - discard, never crash the parser
    }

    tmp.valid = true;
    tmp.last_update = get_absolute_time();
    stats = tmp;
}

static void cdc_task(void) {
    if (!tud_cdc_connected()) return;

    while (tud_cdc_available()) {
        char c;
        uint32_t n = tud_cdc_read(&c, 1);
        if (n == 0) break;

        if (c == '\n' || c == '\r') {
            if (cdc_line_len > 0) {
                cdc_line_buf[cdc_line_len] = '\0';
                parse_stats_line(cdc_line_buf);
                cdc_line_len = 0;
            }
        } else if (cdc_line_len < (int) sizeof(cdc_line_buf) - 1) {
            cdc_line_buf[cdc_line_len++] = c;
        } else {
            cdc_line_len = 0; // overflow guard - drop the oversized line
        }
    }
}

// ===========================================================================
// Display
// ===========================================================================
static ssd1306_t disp;
static absolute_time_t next_display_refresh;
static system_stats_t last_drawn_stats;
static uint8_t last_drawn_layer = 0xFF;
static uint8_t last_drawn_screen = 0xFF;

static void draw_bar(int x, int y, int w, int h, float pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    ssd1306_draw_rect(&disp, x, y, w, h, true);
    int fill_w = (int) ((w - 2) * (pct / 100.0f));
    if (fill_w > 0) {
        ssd1306_fill_rect(&disp, x + 1, y + 1, fill_w, h - 2, true);
    }
}

static void draw_system_dashboard(void) {
    char buf[24];
    snprintf(buf, sizeof(buf), current_layer == 0 ? "MUSIC" : "SYSTEM");
    ssd1306_draw_string(&disp, 74, 0, buf);

    ssd1306_draw_string(&disp, 0, 0, "HW STATS");

    snprintf(buf, sizeof(buf), "CPU"); ssd1306_draw_string(&disp, 0, 14, buf);
    draw_bar(30, 14, 90, 8, stats.cpu_pct);

    snprintf(buf, sizeof(buf), "GPU"); ssd1306_draw_string(&disp, 0, 26, buf);
    draw_bar(30, 26, 90, 8, stats.gpu_pct);

    snprintf(buf, sizeof(buf), "RAM"); ssd1306_draw_string(&disp, 0, 38, buf);
    draw_bar(30, 38, 90, 8, stats.ram_pct);

    snprintf(buf, sizeof(buf), "DSK"); ssd1306_draw_string(&disp, 0, 50, buf);
    draw_bar(30, 50, 90, 8, stats.disk_pct);
}

static void draw_music_dashboard(void) {
    ssd1306_draw_string(&disp, 0, 0, "MUSIC");

    const char *track = stats.valid && stats.track[0] ? stats.track : "-- nothing playing --";
    const char *artist = stats.valid ? stats.artist : "";

    ssd1306_draw_string(&disp, 0, 14, track);
    ssd1306_draw_string(&disp, 0, 24, artist);

    ssd1306_draw_string(&disp, 0, 36, stats.playing ? "> PLAYING" : "|| PAUSED");

    if (stats.duration_sec > 0) {
        float pct = 100.0f * (float) stats.progress_sec / (float) stats.duration_sec;
        draw_bar(0, 46, 128, 6, pct);
        char t[24];
        snprintf(t, sizeof(t), "%d:%02d / %d:%02d",
                 stats.progress_sec / 60, stats.progress_sec % 60,
                 stats.duration_sec / 60, stats.duration_sec % 60);
        ssd1306_draw_string(&disp, 0, 54, t);
    }

    char vbuf[16];
    snprintf(vbuf, sizeof(vbuf), "VOL %d%%%s", stats.volume_pct, stats.muted ? " (M)" : "");
    ssd1306_draw_string(&disp, 70, 0, vbuf);
}

static void draw_waiting_for_pc(void) {
    ssd1306_draw_string(&disp, 20, 24, "Waiting for PC");
    ssd1306_draw_string(&disp, 30, 36, "service...");
}

static bool stats_changed(void) {
    return memcmp(&stats, &last_drawn_stats, sizeof(system_stats_t)) != 0;
}

static void update_display(void) {
    bool overlay_expired = overlay_active && time_reached(overlay_expiry);
    if (overlay_expired) overlay_active = false;

    bool need_redraw = overlay_active || overlay_expired
                        || current_layer != last_drawn_layer
                        || current_screen != last_drawn_screen
                        || stats_changed()
                        || time_reached(next_display_refresh);

    if (!need_redraw) return;

    ssd1306_clear(&disp);

    if (!stats.valid) {
        draw_waiting_for_pc();
    } else if (current_screen == 0) {
        draw_system_dashboard();
    } else {
        draw_music_dashboard();
    }

    if (overlay_active) {
        // Small banner across the middle of the screen
        ssd1306_fill_rect(&disp, 8, 24, 112, 16, false);
        ssd1306_draw_rect(&disp, 8, 24, 112, 16, true);
        ssd1306_draw_string(&disp, 14, 28, overlay_text);
    }

    ssd1306_show(&disp);

    last_drawn_stats = stats;
    last_drawn_layer = current_layer;
    last_drawn_screen = current_screen;
    next_display_refresh = make_timeout_time_ms(DISPLAY_REFRESH_MS);
}

// ===========================================================================
// TinyUSB HID callbacks (required even if unused)
// ===========================================================================
uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                                hid_report_type_t report_type, uint8_t *buffer,
                                uint16_t reqlen) {
    (void) instance; (void) report_id; (void) report_type;
    (void) buffer; (void) reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                            hid_report_type_t report_type, uint8_t const *buffer,
                            uint16_t bufsize) {
    (void) instance; (void) report_id; (void) report_type;
    (void) buffer; (void) bufsize;
}

// ===========================================================================
// main
// ===========================================================================
int main(void) {
    stdio_init_all(); // routed to UART per tusb_config.h note - USB is fully
                       // consumed by the composite CDC+HID descriptor

    tusb_init();

    i2c_init(i2c0, 400 * 1000);
    gpio_set_function(PIN_OLED_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_OLED_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PIN_OLED_SDA);
    gpio_pull_up(PIN_OLED_SCL);

    ssd1306_init(&disp, i2c0, 0x3C);
    ssd1306_clear(&disp);
    ssd1306_draw_string(&disp, 10, 28, "Macropad booting");
    ssd1306_show(&disp);

    gpio_irq_setup();

    last_encoder_edge = get_absolute_time();
    last_encoder_sw_time = get_absolute_time();
    next_display_refresh = get_absolute_time();

    while (true) {
        tud_task();
        cdc_task();

        handle_switch_events();
        handle_encoder_events();
        macro_task();
        hid_release_task();

        update_display();
    }

    return 0;
}
