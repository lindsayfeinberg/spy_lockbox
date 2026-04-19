
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_ili9341.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "esp32s3_box_lcd_config.h"
#include "morse.h"
#include "display.h"
#include "signal_intercept.h"
#include "codeword.h"
#include "puzzle1_wifi.h"
#include "puzzle4_http.h"
#include "room3_memory.h"
#include "coordinator_client.h"
#include <inttypes.h>
static const char *TAG = "spy_lockbox";

static void morse_task(void *arg)
{
    (void)arg;
    while (!puzzle1_wifi_is_complete()) {
        ESP_LOGI(TAG, "Playing codeword in Morse: %s", codeword_current());
        morse_play_string(codeword_current());
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ESP_LOGI(TAG, "Morse task done");
    vTaskDelete(NULL);
}

static lv_disp_t *gui_setup(void) {
    ESP_LOGI(TAG, "Turn off LCD backlight");
    gpio_config_t bk_gpio_config = {
        .mode         = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << EXAMPLE_PIN_NUM_BK_LIGHT,
    };
    ESP_ERROR_CHECK(gpio_config(&bk_gpio_config));

    ESP_LOGI(TAG, "Initialize SPI bus");
    spi_bus_config_t bus_config = {
        .sclk_io_num     = EXAMPLE_PIN_NUM_SCLK,
        .mosi_io_num     = EXAMPLE_PIN_NUM_MOSI,
        .miso_io_num     = EXAMPLE_PIN_NUM_MISO,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = EXAMPLE_LCD_H_RES * 80 * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus_config, SPI_DMA_CH_AUTO));

    ESP_LOGI(TAG, "Install panel IO");
    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num       = EXAMPLE_PIN_NUM_LCD_DC,
        .cs_gpio_num       = EXAMPLE_PIN_NUM_LCD_CS,
        .pclk_hz           = EXAMPLE_LCD_PIXEL_CLOCK_HZ,
        .lcd_cmd_bits      = EXAMPLE_LCD_CMD_BITS,
        .lcd_param_bits    = EXAMPLE_LCD_PARAM_BITS,
        .spi_mode          = 0,
        .trans_queue_depth = 10,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(
        (esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io_handle));

    ESP_LOGI(TAG, "Install ILI9341 panel driver");
    esp_lcd_panel_handle_t panel_handle = NULL;
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num          = EXAMPLE_PIN_NUM_LCD_RST,
        .flags.reset_active_high = 1,
        .rgb_ele_order           = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel          = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(io_handle, &panel_config, &panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));

    ESP_LOGI(TAG, "Turn on LCD backlight");
    gpio_set_level(EXAMPLE_PIN_NUM_BK_LIGHT, EXAMPLE_LCD_BK_LIGHT_ON_LEVEL);

    ESP_LOGI(TAG, "Initialize LVGL library");
    const lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_port_init(&lvgl_cfg);

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle     = io_handle,
        .panel_handle  = panel_handle,
        .buffer_size   = EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_DRAW_BUF_LINES,
        .double_buffer = true,
        .hres          = EXAMPLE_LCD_H_RES,
        .vres          = EXAMPLE_LCD_V_RES,
        .monochrome    = false,
        .flags         = {.swap_bytes = true},
        .rotation      = {
            .swap_xy  = false,
            .mirror_x = false,
            .mirror_y = false,
        },
    };
    lv_disp_t *disp = lvgl_port_add_disp(&disp_cfg);
    lv_disp_set_rotation(disp, LV_DISP_ROTATION_180); // normalize coordinate system
    return disp;
}

void app_main(void) {
    // NVS init is handled inside puzzle1_wifi_start() as well, but keep it here for parity.
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Room 3 shares GPIO 9/39 with external LEDs; configure outputs low early so
     * LED B (e.g. green) does not float on before room3_memory_run(). */
    room3_leds_idle_init();

    codeword_init();

    // #region agent log
    ESP_LOGI("agent_18e002",
             "AGENT_NDJSON {\"sessionId\":\"18e002\",\"runId\":\"post-fix10\",\"hypothesisId\":\"H13\","
             "\"location\":\"main.c:app_main\",\"message\":\"after_nvs_init\",\"data\":{\"v1\":1,\"v2\":0,\"v3\":0},\"timestamp\":%lld}",
             (long long)(esp_timer_get_time() / 1000));
    // #endregion

    morse_init();
    lv_disp_t *disp = gui_setup();
    // #region agent log
    ESP_LOGI("agent_18e002",
             "AGENT_NDJSON {\"sessionId\":\"18e002\",\"runId\":\"post-fix10\",\"hypothesisId\":\"H13\","
             "\"location\":\"main.c:app_main\",\"message\":\"after_gui_setup\",\"data\":{\"v1\":%ld,\"v2\":0,\"v3\":0},\"timestamp\":%lld}",
             (long) (disp ? 1 : 0), (long long)(esp_timer_get_time() / 1000));
    // #endregion
    display_init(disp);

    lcd_puzzle1_room1_begin("(connecting...)");
    if (!puzzle1_wifi_start()) {
        ESP_LOGE(TAG, "Puzzle1 WiFi/HTTP start failed");
        lcd_puzzle1_room1_error("WiFi / HTTP channel down");
        while (1) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    lcd_puzzle1_room1_begin(puzzle1_wifi_get_ip_str());

    // #region agent log
    ESP_LOGI(TAG, "dbg H6 coordinator_enabled=%d", coordinator_is_enabled() ? 1 : 0);
    // #endregion

    const char *ip = puzzle1_wifi_get_ip_str();

    bool agency_multi_run = coordinator_is_enabled();

    for (;;) {
        if (agency_multi_run) {
            ESP_LOGI(TAG, "Waiting for START session (web UI or restored NVS)");
            uint32_t wait_tries = 0;
            while (!coordinator_has_session()) {
                wait_tries++;
                coordinator_pull_session_after_wifi();
                // #region agent log
                if (wait_tries <= 5 || (wait_tries % 10) == 0) {
                    ESP_LOGI(TAG, "dbg H6 waiting_for_session tries=%" PRIu32 " has_session=%d", wait_tries,
                             coordinator_has_session() ? 1 : 0);
                }
                // #endregion
                vTaskDelay(pdMS_TO_TICKS(500));
            }
            ESP_LOGI(TAG, "Session armed; starting puzzle flow");
        } else {
            // #region agent log
            ESP_LOGW(TAG, "dbg H6 coordinator disabled -> single agency run then idle");
            // #endregion
        }

        lcd_puzzle1_room1_begin(ip);
        if (agency_multi_run) {
            ESP_LOGI(TAG, "5s pause before Morse / puzzle 1 (after Start)");
            vTaskDelay(pdMS_TO_TICKS(5000));
        }

        xTaskCreatePinnedToCore(morse_task, "morse_task", 4096, NULL, 5, NULL, 1);

        for (;;) {
            if (puzzle1_wifi_is_complete()) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(250));
        }

        lcd_show_success();
        ESP_LOGI(TAG, "Puzzle 1 complete (%s)", codeword_current());

        vTaskDelay(pdMS_TO_TICKS(5000));

        ESP_LOGI(TAG, "Puzzle 2: signal intercept");
        signal_intercept_run();

        vTaskDelay(pdMS_TO_TICKS(10000));

        ESP_LOGI(TAG, "Puzzle 3: memory sync");
        room3_memory_run();

        vTaskDelay(pdMS_TO_TICKS(3000));

        lcd_puzzle4_begin();
        ESP_LOGI(TAG, "Puzzle 4: waiting for /puzzle4/complete from field terminal");
        puzzle4_wait_complete();
        lcd_show_puzzle4_escape();
        ESP_LOGI(TAG, "Puzzle 4 complete — escape screen shown");

        coordinator_report_agency_complete();

        vTaskDelay(pdMS_TO_TICKS(5000));

        puzzle1_wifi_reset_for_next_agency_run();
        puzzle4_clear_completion();
        codeword_init();

        lcd_puzzle1_room1_begin(ip);
        ESP_LOGI(TAG, "Agency run finished — next player: use web Start when ready");

        if (!agency_multi_run) {
            while (1) {
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        }
    }
}
