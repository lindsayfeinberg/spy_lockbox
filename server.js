import cors from "cors";
import crypto from "node:crypto";
import dotenv from "dotenv";
import express from "express";
import multer from "multer";
import os from "os";
import fs from "fs";
import path from "path";
import https from "node:https";
import OpenAI, { toFile } from "openai";

dotenv.config();

const app = express();
app.use(cors());
app.use(express.json({ limit: "64kb" }));

const upload = multer({ dest: path.join(os.tmpdir(), "spy-lockbox-whisper") });

const MIN_AUDIO_BYTES = 64;

/**
 * OpenAI infers format from bytes + filename. A common failure mode is the browser
 * sending MP4/M4A (Safari) while the client names the file ".webm".
 */
function audioFileForOpenAI(buf, originalname, mimetype) {
  if (!buf || buf.length < MIN_AUDIO_BYTES) {
    return { error: "audio_too_small_or_empty" };
  }
  // EBML / WebM / Matroska
  if (buf[0] === 0x1a && buf[1] === 0x45 && buf[2] === 0xdf && buf[3] === 0xa3) {
    return { name: "speech.webm", type: "audio/webm" };
  }
  // WAV
  if (
    buf.slice(0, 4).toString("ascii") === "RIFF" &&
    buf.slice(8, 12).toString("ascii") === "WAVE"
  ) {
    return { name: "speech.wav", type: "audio/wav" };
  }
  // Ogg
  if (buf.slice(0, 4).toString("ascii") === "OggS") {
    return { name: "speech.ogg", type: "audio/ogg" };
  }
  // ISO BMFF (mp4 / m4a / AAC in mp4)
  if (buf.length > 12 && buf.slice(4, 8).toString("ascii") === "ftyp") {
    return { name: "speech.m4a", type: "audio/mp4" };
  }
  // ID3 / MP3 frame sync
  if (
    (buf[0] === 0xff && (buf[1] & 0xe0) === 0xe0) ||
    buf.slice(0, 3).toString("ascii") === "ID3"
  ) {
    return { name: "speech.mp3", type: "audio/mpeg" };
  }

  const ext = path.extname(originalname || "").toLowerCase();
  const map = {
    ".webm": { name: "speech.webm", type: "audio/webm" },
    ".wav": { name: "speech.wav", type: "audio/wav" },
    ".mp3": { name: "speech.mp3", type: "audio/mpeg" },
    ".mp4": { name: "speech.mp4", type: "video/mp4" },
    ".m4a": { name: "speech.m4a", type: "audio/mp4" },
    ".ogg": { name: "speech.ogg", type: "audio/ogg" },
    ".oga": { name: "speech.oga", type: "audio/ogg" },
    ".flac": { name: "speech.flac", type: "audio/flac" },
  };
  if (ext && map[ext]) {
    return map[ext];
  }

  return { error: "unknown_audio_container" };
}

const apiKey = process.env.OPENAI_API_KEY;
if (!apiKey) {
  console.error("Missing OPENAI_API_KEY in environment.");
  process.exit(1);
}

/** Prefer IPv4; avoid long-lived broken TLS paths some ISPs/proxies trigger. */
const httpAgent = new https.Agent({ keepAlive: false, family: 4 });

const client = new OpenAI({ apiKey, httpAgent });

// ---- Puzzle 4: ChatGPT riddle sessions (in-memory) ---------------------

const puzzle4Sessions = new Map();
const PUZZLE4_MAX_WRONG = 3;
const puzzle4Model = process.env.PUZZLE4_MODEL || "gpt-4o-mini";

const PUZZLE4_SYSTEM = `You generate puzzles for a spy-themed escape room. Reply with ONLY valid JSON (no markdown fences), one object with exactly:
{ "riddle": string, "answer": string, "hint1": string, "hint2": string, "hint3": string }
Rules:
- "riddle": 2-5 short lines, English, spy/cipher vibe, solvable by logic or wordplay; family-friendly. Use plain newlines between lines only — never end a line with a backslash (no LaTeX-style line continuations).
- "answer": exactly ONE English word: lowercase, letters a-z only, no spaces/hyphens/numbers, a common noun or verb (not a proper name).
- "hint1", "hint2", "hint3": each one short English sentence; progressively more helpful (hint1 subtle, hint3 stronger). Do NOT spell the answer word or give acrostics that reveal it letter-for-letter; no blatant spoilers.`;

function stripJsonFences(s) {
  if (!s) return s;
  let t = String(s).trim();
  if (t.startsWith("```")) {
    t = t.replace(/^```(?:json)?\s*/i, "").replace(/\s*```\s*$/, "");
  }
  return t.trim();
}

/**
 * Chat models often emit LaTeX-style line continuations: a literal backslash before newline.
 * In JSON that survives as visible "\\" at line ends in the browser. Strip those artifacts.
 */
function sanitizeMultilineModelText(s) {
  if (!s || typeof s !== "string") return "";
  let t = s.replace(/\r\n/g, "\n");
  t = t.replace(/\\\r?\n/g, "\n");
  t = t.replace(/\\+\s*$/gm, "");
  return t.trim();
}

function normalizeGuessWord(s) {
  if (!s || typeof s !== "string") return "";
  const t = s.trim().toLowerCase();
  const token = t.split(/\s+/).filter(Boolean)[0] || "";
  return token.replace(/[^a-z]/g, "");
}

function validateAnswerToken(word) {
  if (!word || typeof word !== "string") return null;
  const w = word.trim().toLowerCase();
  if (!/^[a-z]+$/u.test(w) || w.length < 2 || w.length > 32) return null;
  return w;
}

function validateThreeHints(parsed) {
  const out = [];
  for (let i = 1; i <= 3; i++) {
    const key = `hint${i}`;
    const v = parsed[key];
    if (typeof v !== "string") {
      return null;
    }
    const cleaned = sanitizeMultilineModelText(v);
    if (cleaned.length < 4) {
      return null;
    }
    out.push(cleaned);
  }
  return out;
}

async function createPuzzle4Session() {
  const completion = await client.chat.completions.create({
    model: puzzle4Model,
    response_format: { type: "json_object" },
    messages: [
      { role: "system", content: PUZZLE4_SYSTEM },
      {
        role: "user",
        content:
          "Generate one new riddle, its one-word answer, and three progressive hints (hint1..hint3).",
      },
    ],
    temperature: 0.9,
  });

  const raw = completion?.choices?.[0]?.message?.content;
  let parsed;
  try {
    parsed = JSON.parse(stripJsonFences(raw));
  } catch (_) {
    throw new Error("model_returned_invalid_json");
  }

  const riddle =
    parsed && typeof parsed.riddle === "string"
      ? sanitizeMultilineModelText(parsed.riddle)
      : "";
  const answerNorm = validateAnswerToken(parsed?.answer);
  const hints = validateThreeHints(parsed);
  if (!riddle || riddle.length < 10 || !answerNorm || !hints) {
    throw new Error("model_invalid_riddle_answer_or_hints");
  }

  const sessionId = crypto.randomUUID();
  puzzle4Sessions.set(sessionId, {
    answerNorm,
    wrongCount: 0,
    locked: false,
    hints,
    nextHintIndex: 0,
  });
  return { sessionId, riddle };
}

app.post("/puzzle4/new", async (_req, res) => {
  try {
    const { sessionId, riddle } = await createPuzzle4Session();
    res.json({ sessionId, riddle });
  } catch (e) {
    const detail = e?.message || String(e);
    console.error(e);
    res.status(500).json({ error: "puzzle4_new_failed", detail });
  }
});

app.post("/puzzle4/guess", (req, res) => {
  const sessionId = req.body?.sessionId;
  const guessRaw = req.body?.guess;

  if (!sessionId || typeof sessionId !== "string") {
    res.status(400).json({ error: "missing_sessionId" });
    return;
  }
  if (guessRaw == null || typeof guessRaw !== "string") {
    res.status(400).json({ error: "missing_guess" });
    return;
  }

  const rec = puzzle4Sessions.get(sessionId);
  if (!rec) {
    res.status(404).json({ error: "unknown_session" });
    return;
  }

  if (rec.locked) {
    res.json({ ok: false, locked: true, attemptsLeft: 0 });
    return;
  }

  const g = normalizeGuessWord(guessRaw);
  if (!g) {
    rec.wrongCount += 1;
    if (rec.wrongCount >= PUZZLE4_MAX_WRONG) {
      rec.locked = true;
      res.json({ ok: false, locked: true, attemptsLeft: 0 });
      return;
    }
    res.json({
      ok: false,
      attemptsLeft: PUZZLE4_MAX_WRONG - rec.wrongCount,
    });
    return;
  }

  if (g === rec.answerNorm) {
    res.json({ ok: true });
    return;
  }

  rec.wrongCount += 1;
  if (rec.wrongCount >= PUZZLE4_MAX_WRONG) {
    rec.locked = true;
    res.json({ ok: false, locked: true, attemptsLeft: 0 });
    return;
  }

  res.json({
    ok: false,
    attemptsLeft: PUZZLE4_MAX_WRONG - rec.wrongCount,
  });
});

app.post("/puzzle4/hint", (req, res) => {
  const sessionId = req.body?.sessionId;
  if (!sessionId || typeof sessionId !== "string") {
    res.status(400).json({ error: "missing_sessionId" });
    return;
  }

  const rec = puzzle4Sessions.get(sessionId);
  if (!rec) {
    res.status(404).json({ error: "unknown_session" });
    return;
  }

  if (rec.locked) {
    res.status(403).json({ error: "session_locked" });
    return;
  }

  const idx = rec.nextHintIndex ?? 0;
  if (!rec.hints || idx >= rec.hints.length) {
    res.json({ exhausted: true, message: "No hints remaining." });
    return;
  }

  const hint = rec.hints[idx];
  rec.nextHintIndex = idx + 1;
  const remaining = rec.hints.length - rec.nextHintIndex;

  res.json({
    hint,
    hintNumber: idx + 1,
    remaining,
  });
});

app.get("/health", (_req, res) => {
  res.json({ ok: true });
});

app.post("/transcribe", upload.single("audio"), async (req, res) => {
  const filePath = req.file?.path;
  try {
    if (!req.file) {
      res.status(400).json({ error: "missing audio file field 'audio'" });
      return;
    }

    const buf = fs.readFileSync(filePath);
    const inferred = audioFileForOpenAI(
      buf,
      req.file.originalname,
      req.file.mimetype
    );
    if (inferred.error) {
      res.status(400).json({
        error: inferred.error,
        detail:
          inferred.error === "audio_too_small_or_empty"
            ? "Recording was empty or too short; try again."
            : "Could not detect a supported audio format (webm, wav, mp4, ogg, mp3).",
      });
      return;
    }
    const file = await toFile(buf, inferred.name, { type: inferred.type });

    const result = await client.audio.transcriptions.create({
      file,
      model: "whisper-1"
    });

    const transcript = result && result.text ? String(result.text) : "";
    res.json({ transcript });
  } catch (e) {
    const cause = e?.cause;
    const detail =
      (cause && cause.message) ||
      (typeof cause === "string" ? cause : null) ||
      e?.message ||
      String(e);
    console.error(e);
    res.status(500).json({ error: "transcription_failed", detail });
  } finally {
    if (filePath) {
      fs.unlink(filePath, () => {});
    }
  }
});

const port = Number(process.env.PORT || 8081);
app.listen(port, "0.0.0.0", () => {
  console.log(
    `Spy lockbox proxy listening on http://0.0.0.0:${port} (Whisper + Puzzle4)`
  );
});
