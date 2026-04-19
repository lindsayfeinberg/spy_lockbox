#pragma once

#include <stdbool.h>
#include <stddef.h>

/** Pick a random word from the bank (call once per boot before Morse / puzzle1 checks). */
void codeword_init(void);

/** Current codeword for this session (uppercase A–Z, no spaces). */
const char *codeword_current(void);

/** Copy current codeword into `out` (NUL-terminated, truncated if needed). */
void codeword_copy(char *out, size_t out_len);

/** True if transcript (any case) contains the codeword or a known STT alternate (e.g. CYPHER for CIPHER). */
bool codeword_transcript_matches(const char *transcript);
