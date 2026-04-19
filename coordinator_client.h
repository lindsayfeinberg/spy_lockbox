#pragma once

#include <stdbool.h>

/** True if reporting to coordinator is enabled in menuconfig. */
bool coordinator_is_enabled(void);

/** True when a valid coordinator session (player + run id) has been pulled. */
bool coordinator_has_session(void);

/**
 * After WiFi has an IP, pull pending session (name + run id) from coordinator.
 * Call once before starting the puzzle flow (e.g. from puzzle1_wifi_start), and
 * you can call it again while waiting for START from the coordinator.
 */
void coordinator_pull_session_after_wifi(void);

/**
 * Call once after all four puzzles are finished (full agency run).
 * POSTs room + player + runId when a session was pulled; coordinator records one full-run time.
 */
void coordinator_report_agency_complete(void);
