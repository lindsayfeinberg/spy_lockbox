#pragma once

/** Drive Room 3 LED GPIOs (9, 39) as outputs, both off — call early so pins do not float before Room 3. */
void room3_leds_idle_init(void);

/** Room 3: progressive Simon game (2 LEDs, 2 TTP223 inputs). Blocks until cleared. */
void room3_memory_run(void);
