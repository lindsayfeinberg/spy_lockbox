#pragma once

// ── Pin definitions ───────────────────────────────────────────────────────
#define MORSE_BUZZER_PIN    21
#define MORSE_LED_PIN       38

// ── Public API ────────────────────────────────────────────────────────────

// Call once at startup to configure GPIO and LEDC
void morse_init(void);

// Play Morse code for a single character (A-Z, space)
// Blocks until the character is fully played
void morse_play_char(char c);

// Play Morse code for an entire string
// Blocks until the full string is played
// Example: morse_play_string("AGENT")
void morse_play_string(const char *s);
