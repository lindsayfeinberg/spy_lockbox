#pragma once

#include <stdbool.h>
#include <stddef.h>

/**
 * Room 1 (new): Phone-driven speech via WiFi.
 *
 * Flow:
 * - Connect STA to configured WiFi
 * - Start HTTP server and wait for phone to POST transcript
 * - Mark puzzle complete when transcript matches target keyword
 */

/** Initialize WiFi STA (wait for IP) and start HTTP server. */
bool puzzle1_wifi_start(void);

/** Block until the correct phrase has been submitted. */
void puzzle1_wifi_wait_complete(void);

/** Returns true once solved. */
bool puzzle1_wifi_is_complete(void);

/**
 * Clear puzzle-1 completion latch and last transcript so another full agency run can start
 * (next player after /api/run/start, etc.).
 */
void puzzle1_wifi_reset_for_next_agency_run(void);

/** Get current STA IPv4 address as string (e.g. "192.168.1.123"). */
const char *puzzle1_wifi_get_ip_str(void);

/** Copy last received transcript (possibly empty). */
void puzzle1_wifi_get_last_transcript(char *out, size_t out_len);

