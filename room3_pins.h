#pragma once

/*
 * Room 3 — Simon-style memory (2 LEDs + 2 TTP223 capacitive modules).
 *
 * TTP223: VCC → 3.3 V, GND → GND, I/O → GPIO below. Pads A/B open = active-HIGH
 * while touched, momentary (do not bridge B for toggle). If you bridge A for
 * active-LOW, set ROOM3_TOUCH_ACTIVE_HIGH to 0 in room3_memory.c.
 */

#define ROOM3_LED_A   9
#define ROOM3_LED_B   39
#define ROOM3_TOUCH_A 41
#define ROOM3_TOUCH_B 40
