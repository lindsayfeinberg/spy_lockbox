#include "morse.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "morse";
/* Keep LED active-high as in the original working behavior. */
#define MORSE_LED_ACTIVE_LEVEL 1
#define MORSE_LED_INACTIVE_LEVEL (!MORSE_LED_ACTIVE_LEVEL)

// ── Timing (ms) — longer LED on-times, wider letter spacing, long pause after word ──
#define DOT_MS          450
#define DASH_MS         1350
#define SYMBOL_GAP_MS   450
#define LETTER_GAP_MS   1700
#define WORD_GAP_MS     3600
#define WORD_END_GAP_MS 5000

// ── Morse lookup table A-Z ────────────────────────────────────────────────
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

// ── Internal: LED on/off (buzzer disabled) ────────────────────────────────
static void signal_on(void) {
    gpio_set_level(MORSE_LED_PIN, MORSE_LED_ACTIVE_LEVEL);
}

static void signal_off(void) {
    gpio_set_level(MORSE_LED_PIN, MORSE_LED_INACTIVE_LEVEL);
}

// ── morse_init ────────────────────────────────────────────────────────────
void morse_init(void) {
    // Configure LED GPIO
    gpio_config_t led_conf = {
        .pin_bit_mask = 1ULL << MORSE_LED_PIN,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&led_conf));
    signal_off();

    // Quick visual self-test blink so we know LED path is alive.
    for (int i = 0; i < 3; i++) {
        signal_on();
        vTaskDelay(pdMS_TO_TICKS(250));
        signal_off();
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    ESP_LOGI(TAG, "Morse init complete — LED GPIO%d (buzzer disabled)",
             MORSE_LED_PIN);
}

// ── play_dot / play_dash ──────────────────────────────────────────────────
static void play_dot(void) {
    signal_on();
    vTaskDelay(pdMS_TO_TICKS(DOT_MS));
    signal_off();
    vTaskDelay(pdMS_TO_TICKS(SYMBOL_GAP_MS));
}

static void play_dash(void) {
    signal_on();
    vTaskDelay(pdMS_TO_TICKS(DASH_MS));
    signal_off();
    vTaskDelay(pdMS_TO_TICKS(SYMBOL_GAP_MS));
}

// ── morse_play_char ───────────────────────────────────────────────────────
void morse_play_char(char c) {
    if (c >= 'a' && c <= 'z') c -= 32;

    if (c == ' ') {
        vTaskDelay(pdMS_TO_TICKS(WORD_GAP_MS));
        return;
    }

    if (c < 'A' || c > 'Z') {
        ESP_LOGW(TAG, "Skipping unsupported char: %c", c);
        return;
    }

    const char *pattern = morse_table[c - 'A'];
    ESP_LOGI(TAG, "Playing '%c': %s", c, pattern);

    for (int i = 0; pattern[i] != '\0'; i++) {
        if (pattern[i] == '.') {
            play_dot();
        } else if (pattern[i] == '-') {
            play_dash();
        }
    }

    // inter-letter gap
    vTaskDelay(pdMS_TO_TICKS(LETTER_GAP_MS - SYMBOL_GAP_MS));
}

// ── morse_play_string ─────────────────────────────────────────────────────
void morse_play_string(const char *s) {
    ESP_LOGI(TAG, "Playing Morse for: %s", s);
    for (int i = 0; s[i] != '\0'; i++) {
        morse_play_char(s[i]);
    }
    signal_off();
    vTaskDelay(pdMS_TO_TICKS(WORD_END_GAP_MS));
    ESP_LOGI(TAG, "Morse playback complete");
}
