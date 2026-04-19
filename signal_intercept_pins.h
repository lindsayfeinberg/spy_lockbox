#pragma once

/** Room 2 — Signal Intercept (buzzer = digit beeps, LED = operator flashes). */
#define SIGNAL_INTERCEPT_BUZZER_PIN   21
#define SIGNAL_INTERCEPT_LED_PIN      10

/*
 * Digit buttons: one wire to GPIO, one to GND (2-terminal switch). Active low.
 * install_buttons(): internal pull-up; firmware polls inputs (no GPIO interrupts).
 */
#define SIGNAL_INTERCEPT_BTN_HUNDREDS 14
#define SIGNAL_INTERCEPT_BTN_TENS     12
#define SIGNAL_INTERCEPT_BTN_ONES     11
