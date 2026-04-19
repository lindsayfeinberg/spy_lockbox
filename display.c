#include "display.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>

static const char *TAG = "display";
static lv_disp_t *disp = NULL;
static lv_obj_t *s_signal_value_label = NULL;
static lv_obj_t *s_room3_prog_label = NULL;

/** Puzzle 1 is rotated 90°/270°: logical width is the short axis (~240). Constrain labels so text wraps. */
static lv_coord_t puzzle1_text_width(lv_obj_t *scr)
{
    lv_coord_t w = lv_obj_get_width(scr);
    if (w < 80) {
        w = 240; /* ILI9341 short side when portrait */
    }
    return w - 16;
}

static void puzzle1_label_wrap(lv_obj_t *label, lv_obj_t *scr, lv_text_align_t align)
{
    lv_obj_set_width(label, puzzle1_text_width(scr));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(label, align, 0);
}

// ── display_init ──────────────────────────────────────────────────────────
void display_init(lv_disp_t *disp_handle) {
    disp = disp_handle;
    ESP_LOGI(TAG, "Display initialized");
}

// ── lcd_show_morse_playing ────────────────────────────────────────────────
// Shows which letter is currently being played in Morse
void lcd_show_morse_playing(char current_letter) {
    if (!disp) return;
    ESP_LOGI(TAG, "lcd_show_morse_playing(%c)", current_letter);
    if (!lvgl_port_lock(10)) {
        ESP_LOGW(TAG, "Skip morse UI update: LVGL busy");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_270);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    // Dark background
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x1A1A2E), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    // Title
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "INTERCEPTING\nSIGNAL...");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x00FF88), 0);
    puzzle1_label_wrap(title, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 6);

    // Current letter — large
    lv_obj_t *letter_label = lv_label_create(scr);
    char letter_str[4];
    snprintf(letter_str, sizeof(letter_str), "%c", current_letter);
    lv_label_set_text(letter_label, letter_str);
    lv_obj_set_style_text_font(letter_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(letter_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(letter_label, LV_ALIGN_CENTER, 0, -20);

    // Morse pattern label
    lv_obj_t *morse_label = lv_label_create(scr);
    // Show dots and dashes for the current letter
    static const char *morse_table[] = {
        ".-",   // A
        "-...", // B
        "-.-.", // C
        "-..",  // D
        ".",    // E
        "..-.", // F
        "--.",  // G
        "....", // H
        "..",   // I
        ".---", // J
        "-.-",  // K
        ".-..", // L
        "--",   // M
        "-.",   // N
        "---",  // O
        ".--.", // P
        "--.-", // Q
        ".-.",  // R
        "...",  // S
        "-",    // T
        "..-",  // U
        "...-", // V
        ".--",  // W
        "-..-", // X
        "-.--", // Y
        "--..", // Z
    };
    char upper = current_letter;
    if (upper >= 'a' && upper <= 'z') upper -= 32;
    if (upper >= 'A' && upper <= 'Z') {
        lv_label_set_text(morse_label, morse_table[upper - 'A']);
    } else {
        lv_label_set_text(morse_label, "");
    }
    lv_obj_set_style_text_font(morse_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(morse_label, lv_color_hex(0xFFAA00), 0);
    puzzle1_label_wrap(morse_label, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(morse_label, LV_ALIGN_CENTER, 0, 10);

    // Subtitle
    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Decode the message");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x888888), 0);
    puzzle1_label_wrap(sub, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(sub, LV_ALIGN_BOTTOM_MID, 0, -8);

    lvgl_port_unlock();
}

// ── lcd_show_listening ────────────────────────────────────────────────────
// Shows listening screen after Morse finishes
void lcd_show_listening(void) {
    if (!disp) return;
    ESP_LOGI(TAG, "lcd_show_listening() [static puzzle screen]");
    bool locked = false;
    for (int i = 0; i < 20; i++) {
        if (lvgl_port_lock(50)) {
            locked = true;
            break;
        }
    }
    if (!locked) {
        ESP_LOGW(TAG, "Skip listening UI update: LVGL lock timeout");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_270);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    // Dark blue background
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0D1B2A), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    // Title
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "SPY LOCKBOX");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x00CCFF), 0);
    puzzle1_label_wrap(title, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    // Instructions (static until success)
    lv_obj_t *line1 = lv_label_create(scr);
    lv_label_set_text(line1, "Watch Morse LED\nflashes.");
    lv_obj_set_style_text_font(line1, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line1, lv_color_hex(0xFFFFFF), 0);
    puzzle1_label_wrap(line1, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(line1, LV_ALIGN_CENTER, 0, -28);

    lv_obj_t *line2 = lv_label_create(scr);
    lv_label_set_text(line2, "Speak the decoded\nword.");
    lv_obj_set_style_text_font(line2, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line2, lv_color_hex(0xFFFFFF), 0);
    puzzle1_label_wrap(line2, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(line2, LV_ALIGN_CENTER, 0, 8);

    // Subtitle
    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Screen changes only\non success");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x888888), 0);
    puzzle1_label_wrap(sub, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(sub, LV_ALIGN_BOTTOM_MID, 0, -8);

    lvgl_port_unlock();
}

// ── lcd_show_wrong ────────────────────────────────────────────────────────
void lcd_show_wrong(void) {
    if (!disp) return;
    ESP_LOGI(TAG, "lcd_show_wrong()");
    if (!lvgl_port_lock(10)) {
        ESP_LOGW(TAG, "Skip wrong UI update: LVGL busy");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_270);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    // Red tinted background
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x2A0000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "INCORRECT");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFF3333), 0);
    puzzle1_label_wrap(title, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -22);

    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Listen again...");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x888888), 0);
    puzzle1_label_wrap(sub, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 18);

    lvgl_port_unlock();
}

// ── lcd_show_success ──────────────────────────────────────────────────────
void lcd_show_success(void) {
    if (!disp) return;
    ESP_LOGI(TAG, "lcd_show_success()");
    bool locked = false;
    for (int i = 0; i < 20; i++) {
        if (lvgl_port_lock(50)) {
            locked = true;
            break;
        }
    }
    if (!locked) {
        ESP_LOGW(TAG, "Skip success UI update: LVGL lock timeout");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_270);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    // Green tinted background
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x002A00), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "CODE ACCEPTED");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x00FF44), 0);
    puzzle1_label_wrap(title, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -22);

    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Access granted");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xAAAAAA), 0);
    puzzle1_label_wrap(sub, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 18);

    lvgl_port_unlock();
}

// ── Room 1: briefing-style screen for laptop-side voice submit ──────────
void lcd_puzzle1_room1_begin(const char *ip_str)
{
    if (!disp) return;
    if (!lvgl_port_lock(50)) {
        ESP_LOGW(TAG, "puzzle1_room1_begin: LVGL lock timeout");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_270);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0A1628), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *line1 = lv_label_create(scr);
    lv_label_set_text(line1, "SPY AGENCY");
    lv_obj_set_style_text_font(line1, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line1, lv_color_hex(0xE8C547), 0);
    puzzle1_label_wrap(line1, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 4);

    lv_obj_t *line2 = lv_label_create(scr);
    lv_label_set_text(line2, "LOCKBOX");
    lv_obj_set_style_text_font(line2, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line2, lv_color_hex(0x00D4AA), 0);
    puzzle1_label_wrap(line2, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 22);

    lv_obj_t *banner = lv_label_create(scr);
    lv_label_set_text(banner, "-- PUZZLE 1 /\nVOICE AUTH --");
    lv_obj_set_style_text_font(banner, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(banner, lv_color_hex(0x5A7A8A), 0);
    puzzle1_label_wrap(banner, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(banner, LV_ALIGN_TOP_MID, 0, 42);

    lv_obj_t *node = lv_label_create(scr);
    char ipbuf[72];
    snprintf(ipbuf, sizeof(ipbuf), "ESP ADDR: %s",
             (ip_str && ip_str[0]) ? ip_str : "(acquiring...)");
    lv_label_set_text(node, ipbuf);
    lv_obj_set_style_text_font(node, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(node, lv_color_hex(0xB8D4E8), 0);
    puzzle1_label_wrap(node, scr, LV_TEXT_ALIGN_LEFT);
    lv_obj_align(node, LV_ALIGN_TOP_LEFT, 8, 88);

    lv_obj_t *hint = lv_label_create(scr);
    lv_label_set_text(
        hint,
        "Field terminal: laptop.\n"
        "Record codeword, submit\n"
        "from field terminal.");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0xC8D0D8), 0);
    puzzle1_label_wrap(hint, scr, LV_TEXT_ALIGN_LEFT);
    lv_obj_align(hint, LV_ALIGN_TOP_LEFT, 8, 118);

    lv_obj_t *footer = lv_label_create(scr);
    lv_label_set_text(footer, "AGENT EYES ONLY");
    lv_obj_set_style_text_font(footer, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(footer, lv_color_hex(0x6A5A4A), 0);
    puzzle1_label_wrap(footer, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -6);

    lvgl_port_unlock();
}

void lcd_puzzle1_room1_error(const char *reason)
{
    if (!disp) return;
    bool locked = false;
    for (int i = 0; i < 20; i++) {
        if (lvgl_port_lock(50)) {
            locked = true;
            break;
        }
    }
    if (!locked) {
        ESP_LOGW(TAG, "puzzle1_room1_error: LVGL lock timeout");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_270);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x1A0A0A), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "UPLINK FAILED");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFF4444), 0);
    puzzle1_label_wrap(title, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 16);

    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, reason && reason[0] ? reason : "Check WiFi / HTTP server");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xCCAAAA), 0);
    puzzle1_label_wrap(sub, scr, LV_TEXT_ALIGN_CENTER);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 12);

    lvgl_port_unlock();
}

// ── Room 2: Signal Intercept (0° — opposite Puzzle 4’s 180°) ─────────────────
void lcd_signal_intercept_begin(void) {
    if (!disp) {
        return;
    }
    if (!lvgl_port_lock(50)) {
        ESP_LOGW(TAG, "signal_intercept_begin: LVGL lock timeout");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_0);

    s_signal_value_label = NULL;

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0A1628), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *line1 = lv_label_create(scr);
    lv_label_set_text(line1, "SPY AGENCY");
    lv_obj_set_style_text_font(line1, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line1, lv_color_hex(0xE8C547), 0);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 6);

    lv_obj_t *line2 = lv_label_create(scr);
    lv_label_set_text(line2, "LOCKBOX");
    lv_obj_set_style_text_font(line2, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line2, lv_color_hex(0x00D4AA), 0);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 24);

    lv_obj_t *banner = lv_label_create(scr);
    lv_label_set_text(banner, "-- PUZZLE 2 / SIGNAL INTERCEPT --");
    lv_obj_set_style_text_font(banner, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(banner, lv_color_hex(0x5A7A8A), 0);
    lv_obj_align(banner, LV_ALIGN_TOP_MID, 0, 46);

    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Current entry");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x888888), 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, -36);

    s_signal_value_label = lv_label_create(scr);
    lv_label_set_text(s_signal_value_label, "000");
    lv_obj_set_style_text_font(s_signal_value_label, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_signal_value_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(s_signal_value_label, LV_ALIGN_CENTER, 0, 8);

    lv_obj_t *footer = lv_label_create(scr);
    lv_label_set_text(footer, "AGENT EYES ONLY");
    lv_obj_set_style_text_font(footer, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(footer, lv_color_hex(0x6A5A4A), 0);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -8);

    lvgl_port_unlock();
}

void lcd_signal_intercept_set_digits(int hundreds, int tens, int ones) {
    if (!disp || !s_signal_value_label) {
        return;
    }
    if (hundreds < 0 || hundreds > 9 || tens < 0 || tens > 9 || ones < 0 || ones > 9) {
        return;
    }
    /* Keep this cheap: called from the button poll task. Long lock waits here stall debounce. */
    bool locked = false;
    for (int i = 0; i < 5; i++) {
        if (lvgl_port_lock(15)) {
            locked = true;
            break;
        }
        vTaskDelay(1);
    }
    if (!locked) {
        ESP_LOGW(TAG, "signal_intercept_set_digits: LVGL lock timeout");
        return;
    }
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%d%d", hundreds, tens, ones);
    lv_label_set_text(s_signal_value_label, buf);
    lvgl_port_unlock();
}

void lcd_show_room2_complete(void) {
    if (!disp) {
        return;
    }
    if (!lvgl_port_lock(50)) {
        ESP_LOGW(TAG, "room2_complete: LVGL lock timeout");
        return;
    }

    s_signal_value_label = NULL;

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_0);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x001A14), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "ROOM 2 CLEAR");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x00FF88), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -12);

    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Signal decoded");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xAAAAAA), 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 14);

    lvgl_port_unlock();
}

void lcd_room3_begin(int sequence_len)
{
    if (!disp) {
        return;
    }
    if (!lvgl_port_lock(50)) {
        ESP_LOGW(TAG, "room3_begin: LVGL lock timeout");
        return;
    }

    s_room3_prog_label = NULL;

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_90);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0A1628), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *line1 = lv_label_create(scr);
    lv_label_set_text(line1, "SPY AGENCY");
    lv_obj_set_style_text_font(line1, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line1, lv_color_hex(0xE8C547), 0);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 6);

    lv_obj_t *line2 = lv_label_create(scr);
    lv_label_set_text(line2, "LOCKBOX");
    lv_obj_set_style_text_font(line2, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line2, lv_color_hex(0x00D4AA), 0);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 24);

    lv_obj_t *banner = lv_label_create(scr);
    lv_label_set_text(banner, "-- PUZZLE 3 / MEMORY SYNC --");
    lv_obj_set_style_text_font(banner, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(banner, lv_color_hex(0x5A7A8A), 0);
    lv_obj_align(banner, LV_ALIGN_TOP_MID, 0, 46);

    lv_obj_t *hint = lv_label_create(scr);
    lv_label_set_text(hint,
                       "Watch the LED pattern,\n"
                       "then repeat it. Left=A,\n"
                       "right=B. 7 rounds.");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0xC8D0D8), 0);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 76);

    s_room3_prog_label = lv_label_create(scr);
    char pb[48];
    snprintf(pb, sizeof(pb), "Round 1 / %d", sequence_len);
    lv_label_set_text(s_room3_prog_label, pb);
    lv_obj_set_style_text_font(s_room3_prog_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_room3_prog_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(s_room3_prog_label, LV_ALIGN_CENTER, 0, 10);

    lv_obj_t *footer = lv_label_create(scr);
    lv_label_set_text(footer, "AGENT EYES ONLY");
    lv_obj_set_style_text_font(footer, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(footer, lv_color_hex(0x6A5A4A), 0);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -8);

    lvgl_port_unlock();
}

void lcd_room3_progress(int current_round, int total_rounds)
{
    if (!disp || !s_room3_prog_label) {
        return;
    }
    if (!lvgl_port_lock(50)) {
        return;
    }
    char pb[48];
    snprintf(pb, sizeof(pb), "Round %d / %d", current_round, total_rounds);
    lv_label_set_text(s_room3_prog_label, pb);
    lvgl_port_unlock();
}

void lcd_room3_fail(void)
{
    if (!disp || !s_room3_prog_label) {
        return;
    }
    if (!lvgl_port_lock(50)) {
        return;
    }
    lv_label_set_text(s_room3_prog_label, "Mismatch — try again");
    lvgl_port_unlock();
}

void lcd_room3_complete(void)
{
    if (!disp) {
        return;
    }
    if (!lvgl_port_lock(50)) {
        ESP_LOGW(TAG, "room3_complete: LVGL lock timeout");
        return;
    }

    s_room3_prog_label = NULL;

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_90);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x001A14), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "ROOM 3 CLEAR");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x00FF88), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -12);

    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Memory pattern accepted");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xAAAAAA), 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 14);

    lvgl_port_unlock();
}

void lcd_puzzle4_begin(void)
{
    if (!disp) return;
    if (!lvgl_port_lock(50)) {
        ESP_LOGW(TAG, "puzzle4_begin: LVGL lock timeout");
        return;
    }

    lv_disp_set_rotation(disp, LV_DISP_ROTATION_180);

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0A1628), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *line1 = lv_label_create(scr);
    lv_label_set_text(line1, "SPY AGENCY");
    lv_obj_set_style_text_font(line1, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line1, lv_color_hex(0xE8C547), 0);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 6);

    lv_obj_t *line2 = lv_label_create(scr);
    lv_label_set_text(line2, "LOCKBOX");
    lv_obj_set_style_text_font(line2, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(line2, lv_color_hex(0x00D4AA), 0);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 24);

    lv_obj_t *banner = lv_label_create(scr);
    lv_label_set_text(banner, "-- PUZZLE 4 / FINAL DECRYPT --");
    lv_obj_set_style_text_font(banner, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(banner, lv_color_hex(0x5A7A8A), 0);
    lv_obj_align(banner, LV_ALIGN_TOP_MID, 0, 46);

    lv_obj_t *hint = lv_label_create(scr);
    lv_label_set_text(
        hint,
        "Field terminal (laptop):\n"
        "Load intel, solve riddle,\n"
        "submit ONE word.\n"
        "Device unlocks on success.");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0xC8D0D8), 0);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_align(hint, LV_ALIGN_TOP_LEFT, 8, 72);

    lv_obj_t *footer = lv_label_create(scr);
    lv_label_set_text(footer, "AGENT EYES ONLY");
    lv_obj_set_style_text_font(footer, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(footer, lv_color_hex(0x6A5A4A), 0);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -8);

    lvgl_port_unlock();
}

void lcd_show_puzzle4_escape(void)
{
    if (!disp) return;
    bool locked = false;
    for (int i = 0; i < 20; i++) {
        if (lvgl_port_lock(50)) {
            locked = true;
            break;
        }
    }
    if (!locked) {
        ESP_LOGW(TAG, "puzzle4_escape: LVGL lock timeout");
        return;
    }

    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_clean(scr);

    lv_obj_set_style_bg_color(scr, lv_color_hex(0x002A18), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "ACCESS GRANTED");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x00FF88), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -18);

    lv_obj_t *sub = lv_label_create(scr);
    lv_label_set_text(sub, "Final decryption clear.\nMission complete.");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xAAAAAA), 0);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 18);

    lvgl_port_unlock();
}