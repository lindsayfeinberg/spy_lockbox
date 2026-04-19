#include "codeword.h"

#include "esp_log.h"
#include "esp_random.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "codeword";

/* Single-word A–Z only (matches morse_play_string). Short, clear for speech/STT. */
static const char *const s_bank[] = {
    "VIPER",
    "AGENT",
    "SHADOW",
    "CIPHER",
    "VECTOR",
    "RAVEN",
    "GHOST",
    "COVERT",
    "INTEL",
    "SPY",
    "NIGHT",
    "FIELD",
    "RADIO",
    "WATCH",
};

#define BANK_N (sizeof(s_bank) / sizeof(s_bank[0]))

static char s_current[20];

void codeword_init(void)
{
    uint32_t r = esp_random();
    unsigned idx = (unsigned)(r % BANK_N);
    strncpy(s_current, s_bank[idx], sizeof(s_current) - 1);
    s_current[sizeof(s_current) - 1] = '\0';
    ESP_LOGI(TAG, "Session codeword: %s", s_current);
}

const char *codeword_current(void)
{
    return s_current;
}

void codeword_copy(char *out, size_t out_len)
{
    if (!out || out_len == 0) {
        return;
    }
    snprintf(out, out_len, "%s", s_current);
}

static void normalize_upper_inplace(char *s)
{
    if (!s) {
        return;
    }
    for (; *s; s++) {
        *s = (char)toupper((unsigned char)*s);
    }
}

/**
 * Extra substrings to accept when the session codeword is `canon` (exact Morse word).
 * Covers common Whisper/STT spellings, I/Y swaps, doubled letters, and phonetic-ish typos.
 */
static const struct {
    const char *canon;
    const char *alt;
} s_stt_alt_spellings[] = {
    { "VIPER", "VYPER" },
    { "VIPER", "VIPRE" },
    { "AGENT", "AGANT" },
    { "AGENT", "AJENT" },
    { "SHADOW", "SHADDOW" },
    { "SHADOW", "SHADOH" },
    { "CIPHER", "CYPHER" },
    { "VECTOR", "VECTER" },
    { "VECTOR", "VEKTOR" },
    { "VECTOR", "VETCOR" },
    { "RAVEN", "RAYVEN" },
    { "RAVEN", "RAVIN" },
    { "GHOST", "GOAST" },
    { "GHOST", "GHOTS" },
    { "COVERT", "COVART" },
    { "COVERT", "COUVERT" },
    { "INTEL", "INTELL" },
    { "SPY", "SPIE" },
    { "SPY", "SPYE" },
    { "NIGHT", "NITE" },
    { "NIGHT", "NYTE" },
    { "FIELD", "FEILD" },
    { "FIELD", "FEELD" },
    { "RADIO", "RADEO" },
    { "RADIO", "RAIDO" },
    { "WATCH", "WHATCH" },
    { "WATCH", "WACH" },
};

bool codeword_transcript_matches(const char *transcript)
{
    if (!transcript) {
        return false;
    }

    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", transcript);
    normalize_upper_inplace(tmp);

    char word[32];
    snprintf(word, sizeof(word), "%s", s_current);
    normalize_upper_inplace(word);

    if (strstr(tmp, word) != NULL) {
        return true;
    }

    for (size_t i = 0; i < sizeof(s_stt_alt_spellings) / sizeof(s_stt_alt_spellings[0]); i++) {
        if (strcmp(word, s_stt_alt_spellings[i].canon) != 0) {
            continue;
        }
        if (strstr(tmp, s_stt_alt_spellings[i].alt) != NULL) {
            return true;
        }
    }

    return false;
}
