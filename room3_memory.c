#include "room3_memory.h"
#include "room3_pins.h"
#include "display.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "room3";

/** TTP223 default: HIGH while finger on pad (pads A/B open). */
#define ROOM3_TOUCH_ACTIVE_HIGH 1

/** New random 0/1 pattern each time `room3_memory_run()` runs. */
#define ROOM3_SEQ_LEN 7

#define LED_ON  1
#define LED_OFF 0

#define FLASH_ON_MS   320
#define FLASH_GAP_MS  220
#define BETWEEN_MS    150
#define ERR_BLINK_MS  100
/** Pause after a correct round before showing the longer pattern (classic Simon). */
#define BETWEEN_ROUNDS_MS 2000

static inline int touch_pressed(int gpio_num)
{
    int v = gpio_get_level(gpio_num);
#if ROOM3_TOUCH_ACTIVE_HIGH
    return v != 0;
#else
    return v == 0;
#endif
}

static void led_both_off(void)
{
    gpio_set_level(ROOM3_LED_A, LED_OFF);
    gpio_set_level(ROOM3_LED_B, LED_OFF);
}

static void configure_led_gpios(void)
{
    for (int i = 0; i < 2; i++) {
        const int pin = (i == 0) ? ROOM3_LED_A : ROOM3_LED_B;
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << pin,
            .mode         = GPIO_MODE_OUTPUT,
            .pull_up_en   = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type    = GPIO_INTR_DISABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&io));
    }
    led_both_off();
}

void room3_leds_idle_init(void)
{
    configure_led_gpios();
}

static void leds_init(void)
{
    configure_led_gpios();
}

static void touch_init(void)
{
    const int pins[2] = {ROOM3_TOUCH_A, ROOM3_TOUCH_B};
    for (int i = 0; i < 2; i++) {
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << pins[i],
            .mode         = GPIO_MODE_INPUT,
            .pull_up_en   = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type    = GPIO_INTR_DISABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&io));
    }
}

static void flash_led_for_symbol(int sym)
{
    const int pin = sym ? ROOM3_LED_B : ROOM3_LED_A;
    gpio_set_level(pin, LED_ON);
    vTaskDelay(pdMS_TO_TICKS(FLASH_ON_MS));
    gpio_set_level(pin, LED_OFF);
    vTaskDelay(pdMS_TO_TICKS(FLASH_GAP_MS));
}

static void play_prefix(const uint8_t *seq, int len)
{
    for (int i = 0; i < len; i++) {
        flash_led_for_symbol(seq[i]);
        vTaskDelay(pdMS_TO_TICKS(BETWEEN_MS));
    }
}

static void error_blink(void)
{
    for (int k = 0; k < 6; k++) {
        gpio_set_level(ROOM3_LED_A, LED_ON);
        gpio_set_level(ROOM3_LED_B, LED_ON);
        vTaskDelay(pdMS_TO_TICKS(ERR_BLINK_MS));
        led_both_off();
        vTaskDelay(pdMS_TO_TICKS(ERR_BLINK_MS));
    }
}

/** Wait until neither pad is pressed (avoids carry-over into the next phase). */
static void wait_touch_released(void)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10));
        if (!touch_pressed(ROOM3_TOUCH_A) && !touch_pressed(ROOM3_TOUCH_B)) {
            return;
        }
    }
}

/**
 * Wait for one touch (0 = pad A, 1 = pad B). Ignores idle; debounces ~15 ms stable.
 * If both pressed, waits until only one is active.
 */
static int wait_one_touch(void)
{
    int stable = -1;
    int count = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5));
        const int a = touch_pressed(ROOM3_TOUCH_A);
        const int b = touch_pressed(ROOM3_TOUCH_B);
        if (a && b) {
            count = 0;
            stable = -1;
            continue;
        }
        if (!a && !b) {
            count = 0;
            stable = -1;
            continue;
        }
        const int choice = a ? 0 : 1;
        if (choice == stable) {
            if (++count >= 3) {
                return choice;
            }
        } else {
            stable = choice;
            count = 1;
        }
    }
}

static void generate_sequence(uint8_t *seq, int len)
{
    for (int i = 0; i < len; i++) {
        seq[i] = (uint8_t)(esp_random() & 1U);
    }
}

void room3_memory_run(void)
{
    leds_init();
    touch_init();

    uint8_t seq[ROOM3_SEQ_LEN];
    const int N = ROOM3_SEQ_LEN;

    generate_sequence(seq, N);
    ESP_LOGI(TAG, "Room3 sequence length %d (random 0/1)", N);

    lcd_room3_begin(N);

    int level = 1;
    while (level <= N) {
        lcd_room3_progress(level, N);

        /* Classic memory game: show full pattern for this round, then user repeats it. */
        play_prefix(seq, level);
        led_both_off();

        bool ok = true;
        for (int i = 0; i < level && ok; i++) {
            const int got_touch = wait_one_touch();
            wait_touch_released();
            if (got_touch != (int)seq[i]) {
                ok = false;
            }
        }

        if (!ok) {
            error_blink();
            lcd_room3_fail();
            vTaskDelay(pdMS_TO_TICKS(900));
            level = 1;
            continue;
        }

        if (level < N) {
            vTaskDelay(pdMS_TO_TICKS(BETWEEN_ROUNDS_MS));
        }
        level++;
    }

    led_both_off();
    lcd_room3_complete();
}
