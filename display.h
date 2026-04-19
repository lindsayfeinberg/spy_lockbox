#pragma once

#include "lvgl.h"

// Call once after gui_setup() to pass the display handle
void display_init(lv_disp_t *disp_handle);

// Show which Morse letter is currently playing
void lcd_show_morse_playing(char current_letter);

// Show listening screen after Morse finishes
void lcd_show_listening(void);

// Show wrong answer feedback
void lcd_show_wrong(void);

// Show success screen
void lcd_show_success(void);

// Room 1: field laptop submits transcript to this node over WiFi
void lcd_puzzle1_room1_begin(const char *ip_str);
void lcd_puzzle1_room1_error(const char *reason);

// Room 2 — Signal Intercept: build screen and live 3-digit readout
void lcd_signal_intercept_begin(void);
void lcd_signal_intercept_set_digits(int hundreds, int tens, int ones);
void lcd_show_room2_complete(void);

// Room 3 — Simon-style memory (2 LEDs + 2 touch pads)
void lcd_room3_begin(int sequence_len);
void lcd_room3_progress(int current_round, int total_rounds);
void lcd_room3_fail(void);
void lcd_room3_complete(void);

// Puzzle 4 — Final decryption (laptop riddle + HTTP unlock)
void lcd_puzzle4_begin(void);
void lcd_show_puzzle4_escape(void);