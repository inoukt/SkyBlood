# SkyBlood — Built Recap & Out-of-the-Box Roadmap

> **Current Build:** `v0.6.0` (`skyblood.exe` **1.58 MB**, `~15 MB` idle RAM, pure **Blood `v0.0.25` + 13 C11 modules**, zero Python/Electron/Node/GPU runtime, `31/31` tests passing, `0` C warnings, pushed to `inoukt/SkyBlood` @ `ef471a8`).

---

## Recap: What SkyBlood Already Has & Does Today

### 1. Core Native Engine & Safety
- **Hardware-grade Win32 control:** Scan-code `SendInput`, extended keys (`F1–F24`, `NumEnter`, `Pause`), legacy COBOL/DMS/RDP sparse-UIA adaptation, UIPI/Admin & hung-window guards, focus-free UIA `Invoke`/`Toggle`/`Select`.
- **Canvas & misclick hardening:** `16 px` inward right/bottom canvas safe-zone in Verifier + C bridge + SVG + Painter (prevents MS Paint resize-handle grabs), mid-stroke foreground-drift abort releasing `LEFTUP`, and **Window Lock (`Lock Target`)** clamping every click/drag strictly inside one locked window.
- **Smart Auto-Pause:** Yields politely on intentional user clicks, typing, or window switches (ignores mouse hover, never locks your PC, never steals focus back) — resume with **`Space`**, soft-stop **`Q`**, hard-kill **`K`**, **`Esc`**, or **`Ctrl+Shift+X`**.
- **Human-in-the-loop safety gates:** `SAFE` / `CONFIRM` / `DENY` (EN+FR), sensitive window masking (banking/passwords), PowerShell/script obfuscation blocker, `ask-human`, and 10s auto-default `ask-choice`.

### 2. Zero-Token Superpowers (Runs Locally, 0 LLM Tokens)
- **Built-in Offline Windows OCR (`Windows.Media.Ocr`):** Auto-activates on opaque/zero-UIA windows (RDP, Citrix, COBOL/DMS, video players, games, canvases) to inject clickable `#N [OCR]` elements and fallback label clicks (`Tools → OCR` / `skyblood ocr`).
- **Teach-by-Demonstration (`● Record`):** Record your workflow once off-hook (0 ms mouse lag), automatically resolves UIA labels / relative percentages and redacts typed text into `<input>`, and saves an adaptive recipe straight into `app-hints.json`.
- **0-Token Screen Watcher (`watch until ...`):** Polls UIA text, offline OCR, or `visual_hash()` (for `change` / `idle`) at 0 tokens, then notifies or chains straight into a `then <action>` follow-up.
- **Amortized Local Learning & Curated Seed DB:** `39` curated apps/websites in `seed-hints.json`, per-app `app-hints.json` with token telemetry, BM25-lite hint matching, and **No-Login Favoritism** (ON by default).
- **Local DSP & Media:** 0-token WAV audio analyzer (`audio-stats`), native MIDI writer (`midi-write`), SVG vector `<text>` + stroke engine, live pixel-palette image painter, and moodboard stitcher.

### 3. UX, Voice, Vision & Multi-Device
- **De-cramped Full GUI (`1060×720`) + Floating Mini Capsule (`760×68`):** `Tools ▾` dropdown, `Lock Target`, `● Record`, `Vision ▾`, `∞ Persist`, `No-Login`, `Phone`, clean footer shortcuts, and auto-mini during live runs.
- **Multi-State Colored Cursor Aura:** Sky-Blue/Indigo (Waiting for model) · Radiant Gold (Thinking/Reasoning) · Emerald/Cyan (Acting + click ripple) · Crimson flash (`1.6s` on error).
- **First-Run Health Check & CLI Setup Wizard:** Verifies CLIs, `seed-hints.json`, folder writability, and offers official PowerShell installers (`agy`, `codex`, `claude`) on fresh PCs (`skyblood setup` / `doctor`).
- **Local SAPI 5.4 Voice + Phone Remote Companion:** Push-to-talk / wake word / urgent `"STOP!"` barge-in, plus LAN `winsock2` + `bcrypt` QR-paired mobile control & `Peek Screen`.
- **Token-Efficient Planning:** Two-tier Blueprint (`Hydrogen-Medium` only on complex unlearned tasks), auto-bumped Art SVG tier, warm `agy` `stream-json` worker, and live `pass / total` token telemetry.

---

## Out-of-the-Box Ideas Roadmap (Beyond Normal Automation)

### Tier 1 — True Category-Defining Superpowers
1. **Ghost Desktop (Parallel Background GUI via `CreateDesktopW`)**
   - Spawn Chrome, Excel, Paint, or legacy apps on an invisible native Windows desktop (no VM/Docker overhead) so SkyBlood clicks and types while you keep using your real desktop uninterrupted — with a live PiP mini-preview window.
2. **AR Coach Mode (Click-Through Live Annotations Over Any App)**
   - Instead of clicking on risky or complex apps (ECU tuning, banking, Blender, FL Studio, dealership DMS), draw glowing step-by-step arrows, numbered circles, and callouts directly over the real UI guiding *your* hand.
3. **Point-and-Speak / Lasso Co-Pilot (*"Fix this"*, *"Watch this"*)**
   - Hover or drag a quick rectangle on screen + say/type *"what's wrong here?"*, *"fix this part"*, or *"alert me if this number turns red / crosses 105"*. Captures only the tight crop + UIA/OCR node → ~10× fewer tokens, zero ambiguity.
4. **Multi-PC Mesh ("Hive Mode" Over LAN / Tailscale)**
   - Pair your Windows PCs once using SkyBlood's existing `winsock2` + `bcrypt` server (`win32_remote.c`). Dispatch tasks across machines from one prompt or your phone (`@otherpc render & upload to Drive`).

### Tier 2 — Self-Evolving & Sensory Intelligence
5. **0-Token Local "Rewind" Memory Ring Buffer**
   - Whenever `visual_hash()` changes, append a tiny local OCR + window-title entry to a private rolling 24h file (a few hundred KB, 100% offline). Ask *"what was that error that flashed 10 minutes ago?"* or *"pull the part numbers from the quote I saw at 2 PM"*.
6. **WASAPI System-Audio Loopback Awareness**
   - Give SkyBlood ears for live PC audio (0-token local RMS/silence/clipping detector + on-demand LLM listen): *"watch until audio goes silent for 3s then stop recording & export"*, or flag audio clipping/glitches automatically in a DAW or video editor.
7. **Zero-Token Semantic Macro Compiler (Promote Proven Recipes)**
   - Once a learned or demonstrated recipe succeeds cleanly 3× in an app, compile it into a deterministic local 0-token playbook that executes at native C speed and **only wakes the LLM** if an unexpected popup or screen layout appears.
8. **Interactive Phone Remote ("Tap-to-Steer" Live Screen)**
   - Make `Peek Screen` on Phone Remote tappable: tap any spot on your phone screen + speak *"click here and export"* from anywhere in the house.
9. **Proactive Clipboard / Error Micro-Interceptor**
   - Opt-in 0-token clipboard watcher: copy a messy table, JSON blob, stack trace, or invoice text → subtle corner pill offers 1-click *"Clean to Excel"*, *"Explain error"*, or *"Draft reply"*.
10. **Visual Diff + One-Click Undo Time-Capsule**
    - Snapshot pre-turn file copies and canvas crop; show an instant subtle green/red diff flash of what changed and offer one-click **`Undo Last Run`** (`Ctrl+Alt+Z`) for fearless experimentation.
11. **Hardware / Sensor Trigger Bridge (Serial / MIDI / Audio Gear)**
    - Tiny native listener for MIDI notes, COM/serial log lines, or audio thresholds so real-world hardware events (e.g. an ECU log fault code or studio footswitch) can trigger SkyBlood workflows or phone alerts.
12. **1-Click Trusted HTTPS for Phone Remote (`cloudflared` Quick Tunnel)**
    - Optional auto-spawned `cloudflared tunnel --url http://127.0.0.1:7878` (no Cloudflare account/login needed, auto-installable via `winget`) giving Phone Remote a real trusted `https://....trycloudflare.com` padlock URL — zero self-signed cert warning on iOS/Android, instant phone mic permission, and works over 5G away from home while still protected by the 128-bit pairing token.
