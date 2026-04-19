#include "signal_intercept.h"
#include "signal_intercept_pins.h"
#include "display.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>

static const char *TAG = "signal_intercept";

/* Digit in signal: N beeps for N, only 1–9 (no 0 / no ten-beeps). */
#define BEEP_ON_MS       180
#define BEEP_GAP_MS      180
#define AFTER_DIGIT_MS   400 /* pause before LED operator flashes */

/* Operator: LED flashes (1=+ 2=- 3=* 4=/) */
#define FLASH_ON_MS      250
#define FLASH_GAP_MS     250
#define AFTER_OP_MS      500

/* Buttons: polled (no GPIO ISR). Short streaks reject noise; re-arm after clean release. */
#define BTN_POLL_MS       2
#define BTN_LOW_STABLE    3
#define BTN_HIGH_STABLE   3

/* Quiet time between full signal repeats (ms); chunked so solve stops playback quickly. */
#define PUZZLE2_REPEAT_GAP_MS   10000
#define PUZZLE2_GAP_POLL_MS      100

/* Steady GPIO drive (active buzzer or similar). Invert if your hardware is active-low. */
#define BUZZER_ON_LEVEL  1
#define BUZZER_OFF_LEVEL 0

#define LED_ON_LEVEL  1
#define LED_OFF_LEVEL 0

static const int s_btn_gpio[3] = {
    SIGNAL_INTERCEPT_BTN_HUNDREDS,
    SIGNAL_INTERCEPT_BTN_TENS,
    SIGNAL_INTERCEPT_BTN_ONES,
};

static QueueHandle_t s_solve_q;
static TaskHandle_t s_btn_poll_task;
static int s_room2_tgt_h;
static int s_room2_tgt_t;
static int s_room2_tgt_o;
static int s_digits[3];

static volatile bool s_room2_solved;
static int s_play_d0, s_play_d1, s_play_d2, s_play_d3, s_play_op0, s_play_op1, s_play_op2;

/** Notify main when entry matches target; safe to call often (e.g. if a prior queue send failed). */
static void room2_try_emit_solved(void)
{
    if (!s_solve_q || s_room2_solved) {
        return;
    }
    if (s_digits[0] != s_room2_tgt_h || s_digits[1] != s_room2_tgt_t ||
        s_digits[2] != s_room2_tgt_o) {
        return;
    }
    /* Latch solved immediately; queue notification is best-effort wakeup only. */
    s_room2_solved = true;
    const uint8_t one = 1;
    /* Must stay non-blocking: this runs in the button poll task (~2 ms cadence). Blocking
     * here stalls debounce sampling. Missed sends are retried at end of each poll loop. */
    (void)xQueueSend(s_solve_q, &one, 0);
}

static void buzzer_init(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << SIGNAL_INTERCEPT_BUZZER_PIN,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    gpio_set_level(SIGNAL_INTERCEPT_BUZZER_PIN, BUZZER_OFF_LEVEL);
}

static void buzzer_off(void)
{
    gpio_set_level(SIGNAL_INTERCEPT_BUZZER_PIN, BUZZER_OFF_LEVEL);
}

static void buzzer_on(void)
{
    gpio_set_level(SIGNAL_INTERCEPT_BUZZER_PIN, BUZZER_ON_LEVEL);
}

static void led_init(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << SIGNAL_INTERCEPT_LED_PIN,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    gpio_set_level(SIGNAL_INTERCEPT_LED_PIN, LED_OFF_LEVEL);
}

static void led_off(void)
{
    gpio_set_level(SIGNAL_INTERCEPT_LED_PIN, LED_OFF_LEVEL);
}

static void led_on(void)
{
    gpio_set_level(SIGNAL_INTERCEPT_LED_PIN, LED_ON_LEVEL);
}

static void play_digit(int d)
{
    if (d < 1 || d > 9 || s_room2_solved) {
        return;
    }
    led_off();
    const int count = d;
    for (int i = 0; i < count; i++) {
        if (s_room2_solved) {
            buzzer_off();
            led_off();
            return;
        }
        buzzer_on();
        vTaskDelay(pdMS_TO_TICKS(BEEP_ON_MS));
        buzzer_off();
        vTaskDelay(pdMS_TO_TICKS(BEEP_GAP_MS));
    }
    if (!s_room2_solved) {
        vTaskDelay(pdMS_TO_TICKS(AFTER_DIGIT_MS));
    }
}

static void play_op(int op_idx)
{
    if (op_idx < 0 || op_idx > 3 || s_room2_solved) {
        return;
    }
    buzzer_off();
    const int flashes = op_idx + 1;
    for (int i = 0; i < flashes; i++) {
        if (s_room2_solved) {
            buzzer_off();
            led_off();
            return;
        }
        led_on();
        vTaskDelay(pdMS_TO_TICKS(FLASH_ON_MS));
        led_off();
        vTaskDelay(pdMS_TO_TICKS(FLASH_GAP_MS));
    }
    if (!s_room2_solved) {
        vTaskDelay(pdMS_TO_TICKS(AFTER_OP_MS));
    }
}

static void room2_playback_task(void *arg)
{
    (void)arg;
    while (!s_room2_solved) {
        play_digit(s_play_d0);
        if (s_room2_solved) {
            break;
        }
        play_op(s_play_op0);
        if (s_room2_solved) {
            break;
        }
        play_digit(s_play_d1);
        if (s_room2_solved) {
            break;
        }
        play_op(s_play_op1);
        if (s_room2_solved) {
            break;
        }
        play_digit(s_play_d2);
        if (s_room2_solved) {
            break;
        }
        play_op(s_play_op2);
        if (s_room2_solved) {
            break;
        }
        play_digit(s_play_d3);

        buzzer_off();
        led_off();
        if (s_room2_solved) {
            break;
        }

        for (uint32_t elapsed = 0;
             elapsed < (uint32_t)PUZZLE2_REPEAT_GAP_MS && !s_room2_solved;
             elapsed += (uint32_t)PUZZLE2_GAP_POLL_MS) {
            vTaskDelay(pdMS_TO_TICKS(PUZZLE2_GAP_POLL_MS));
        }
    }
    buzzer_off();
    led_off();
    vTaskDelete(NULL);
}

/* + - * / */
static int apply_binary(int lhs, int op_idx, int rhs)
{
    switch (op_idx) {
        case 0:
            return lhs + rhs;
        case 1:
            return lhs - rhs;
        case 2:
            return lhs * rhs;
        case 3:
            if (rhs == 0) {
                return INT32_MIN;
            }
            return lhs / rhs; /* truncates toward zero in C99 */
        default:
            return INT32_MIN;
    }
}

/**
 * Evaluate "a op0 b op1 c op2 d" with standard precedence (* and / before + and -),
 * left-to-right among operators of the same precedence.
 */
static bool eval_four(int a, int o0, int b, int o1, int c, int o2, int d, int *out)
{
    int v[4] = {a, b, c, d};
    int op[3] = {o0, o1, o2};
    int n = 4;

    while (n > 1) {
        int idx = -1;
        for (int i = 0; i < n - 1; i++) {
            if (op[i] >= 2) {
                idx = i;
                break;
            }
        }
        if (idx >= 0) {
            int res = apply_binary(v[idx], op[idx], v[idx + 1]);
            if (res == INT32_MIN) {
                return false;
            }
            v[idx] = res;
            for (int k = idx + 1; k < n - 1; k++) {
                v[k] = v[k + 1];
            }
            for (int k = idx; k < n - 2; k++) {
                op[k] = op[k + 1];
            }
            n--;
            continue;
        }
        int res = apply_binary(v[0], op[0], v[1]);
        if (res == INT32_MIN) {
            return false;
        }
        v[0] = res;
        for (int k = 1; k < n - 1; k++) {
            v[k] = v[k + 1];
        }
        for (int k = 0; k < n - 2; k++) {
            op[k] = op[k + 1];
        }
        n--;
    }
    *out = v[0];
    return true;
}

static bool generate_puzzle(int *d0, int *d1, int *d2, int *d3, int *op0, int *op1, int *op2,
                            int *eh, int *et, int *eo)
{
    for (int attempt = 0; attempt < 8000; attempt++) {
        int a = 1 + (int)(esp_random() % 9);
        int b = 1 + (int)(esp_random() % 9);
        int c = 1 + (int)(esp_random() % 9);
        int dd = 1 + (int)(esp_random() % 9);
        int o0 = (int)(esp_random() % 4);
        int o1 = (int)(esp_random() % 4);
        int o2 = (int)(esp_random() % 4);

        /* Skip only the dull all-identical case (e.g. * * *); allow e.g. * + + so 9*8+7+6 => 114. */
        if (o0 == o1 && o1 == o2) {
            continue;
        }

        int val = 0;
        if (!eval_four(a, o0, b, o1, c, o2, dd, &val)) {
            continue;
        }
        /* 100–999 only: three-digit unlock code. */
        if (val < 100 || val > 999) {
            continue;
        }

        *d0 = a;
        *d1 = b;
        *d2 = c;
        *d3 = dd;
        *op0 = o0;
        *op1 = o1;
        *op2 = o2;
        *eh = val / 100;
        *et = (val / 10) % 10;
        *eo = val % 10;
        return true;
    }
    return false;
}

static void room2_btn_poll_task(void *arg)
{
    (void)arg;
    uint8_t low_run[3] = {0};
    uint8_t high_run[3] = {0};
    bool armed[3] = {true, true, true};

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(BTN_POLL_MS));
        for (int i = 0; i < 3; i++) {
            const int pin = s_btn_gpio[i];
            if (gpio_get_level(pin) == 0) {
                high_run[i] = 0;
                if (!armed[i]) {
                    low_run[i] = 0;
                    continue;
                }
                if (low_run[i] < 255) {
                    low_run[i]++;
                }
                if (low_run[i] >= BTN_LOW_STABLE) {
                    armed[i] = false;
                    low_run[i] = 0;

                    s_digits[i] = (s_digits[i] + 1) % 10;
                    lcd_signal_intercept_set_digits(s_digits[0], s_digits[1], s_digits[2]);
                    room2_try_emit_solved();
                }
            } else {
                low_run[i] = 0;
                if (!armed[i]) {
                    if (high_run[i] < 255) {
                        high_run[i]++;
                    }
                    if (high_run[i] >= BTN_HIGH_STABLE) {
                        armed[i] = true;
                        high_run[i] = 0;
                    }
                } else {
                    high_run[i] = 0;
                }
            }
        }
        /* If counters already match the code but a prior notify failed, retry every poll. */
        room2_try_emit_solved();
    }
}

static bool install_buttons(void)
{
    /* Internal pull-up: 2-wire tactile switches tie GPIO to GND when pressed. Polled, no ISR. */
    for (int i = 0; i < 3; i++) {
        const int pin = s_btn_gpio[i];
        const gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << pin,
            .mode         = GPIO_MODE_INPUT,
            .pull_up_en   = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type    = GPIO_INTR_DISABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&cfg));
    }

    s_btn_poll_task = NULL;
    if (xTaskCreate(room2_btn_poll_task, "room2_btn", 4096, NULL, 6, &s_btn_poll_task) != pdPASS) {
        ESP_LOGE(TAG, "Button poll task create failed");
        return false;
    }
    return true;
}

static void remove_buttons(void)
{
    if (s_btn_poll_task) {
        vTaskDelete(s_btn_poll_task);
        s_btn_poll_task = NULL;
    }
}

void signal_intercept_run(void)
{
    int d0 = 0, d1 = 0, d2 = 0, d3 = 0, op0 = 0, op1 = 0, op2 = 0;
    int eh = 0, et = 0, eo = 0;

    buzzer_init();
    buzzer_off();
    led_init();
    led_off();

    if (!generate_puzzle(&d0, &d1, &d2, &d3, &op0, &op1, &op2, &eh, &et, &eo)) {
        ESP_LOGE(TAG, "Failed to generate puzzle; fallback 9*8+7*6 => 114");
        d0 = 9;
        d1 = 8;
        d2 = 7;
        d3 = 6;
        op0 = 2; /* * */
        op1 = 0; /* + */
        op2 = 2; /* * */
        eh = 1;
        et = 1;
        eo = 4;
    }

    static const char opch[] = {'+', '-', '*', '/'};
    ESP_LOGI(TAG, "Room2 puzzle (four digits, three ops; */ before +-): %d %c %d %c %d %c %d => %d%d%d",
             d0, opch[op0], d1, opch[op1], d2, opch[op2], d3, eh, et, eo);

    lcd_signal_intercept_begin();
    s_digits[0] = s_digits[1] = s_digits[2] = 0;
    lcd_signal_intercept_set_digits(0, 0, 0);

    s_room2_tgt_h = eh;
    s_room2_tgt_t = et;
    s_room2_tgt_o = eo;

    s_solve_q = xQueueCreate(1, sizeof(uint8_t));
    if (!s_solve_q) {
        ESP_LOGE(TAG, "Solve queue create failed");
        return;
    }

    if (!install_buttons()) {
        vQueueDelete(s_solve_q);
        s_solve_q = NULL;
        ESP_LOGE(TAG, "Button setup failed");
        return;
    }

    s_play_d0 = d0;
    s_play_d1 = d1;
    s_play_d2 = d2;
    s_play_d3 = d3;
    s_play_op0 = op0;
    s_play_op1 = op1;
    s_play_op2 = op2;
    s_room2_solved = false;

    if (xTaskCreate(room2_playback_task, "room2_play", 4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Playback task create failed");
        remove_buttons();
        vQueueDelete(s_solve_q);
        s_solve_q = NULL;
        return;
    }

    for (;;) {
        if (s_room2_solved) {
            break;
        }
        uint8_t ign = 0;
        if (xQueueReceive(s_solve_q, &ign, pdMS_TO_TICKS(50)) != pdTRUE) {
            continue;
        }
        (void)ign;
    }
    ESP_LOGI(TAG, "Room2 solved");
    buzzer_off();
    led_off();
    remove_buttons();
    vQueueDelete(s_solve_q);
    s_solve_q = NULL;
    lcd_show_room2_complete();
    return;
}
