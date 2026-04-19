## Whisper proxy (local)

This is a tiny local server that holds your OpenAI API key and exposes a browser-friendly endpoint:

- `POST /transcribe` (multipart form-data, field name: `audio`) → `{ "transcript": "..." }`
- On failure: `{ "error": "transcription_failed", "detail": "..." }`

**Puzzle 4 (Final decryption)** — same `OPENAI_API_KEY`, Chat Completions JSON riddle + secret word:

- `POST /puzzle4/new` (JSON body optional) → `{ "sessionId", "riddle" }`
- `POST /puzzle4/guess` with `{ "sessionId", "guess" }` → `{ "ok": true }` on correct word; `{ "ok": false, "attemptsLeft": n }` on wrong; `{ "ok": false, "locked": true }` after **3** wrong guesses. The answer is never returned unless the player is correct.
- `POST /puzzle4/hint` with `{ "sessionId" }` → up to **3** hints per session: `{ "hint", "hintNumber", "remaining" }`; then `{ "exhausted": true }`. Hints do not count as wrong guesses. Locked sessions return **403**.
- Optional: `PUZZLE4_MODEL` (default `gpt-4o-mini`).

**Security note:** This is for local demos. Anyone who can reach the proxy can mint riddles or brute-force sessions if they know `sessionId`.

The field HTML page calls **`POST http://<ESP_IP>/puzzle4/complete`** (no auth) so the lockbox LCD can show “escape” — fine on a trusted LAN only.

The server uses an **IPv4-only HTTPS agent** (`family: 4`, `keepAlive: false`) to reduce `ECONNRESET` issues on some home/school networks.

### Run

```bash
cd spy_lockbox/tools/whisper_proxy
npm install
unset HTTP_PROXY HTTPS_PROXY http_proxy https_proxy ALL_PROXY all_proxy
export OPENAI_API_KEY='sk-...'
npm start
```

Optional:

```bash
export NODE_OPTIONS=--dns-result-order=ipv4first
```

Default port is `8081` (override with `PORT=...`).

### If you still see `ECONNRESET` / empty transcripts

- Try your **phone hotspot** for the laptop (some ISPs reset long uploads to `api.openai.com`).
- Turn **VPN off** for a test.
- Verify a real upload from the same machine:

```bash
curl -v https://api.openai.com/v1/audio/transcriptions \
  -H "Authorization: Bearer $OPENAI_API_KEY" \
  -F model=whisper-1 \
  -F file=@/full/path/to/small.webm
```

