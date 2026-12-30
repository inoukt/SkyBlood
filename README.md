# SkyBlood

A standalone Windows computer-agent brain + modern dark-mode native Win32 GUI built from scratch in **[Blood](https://github.com/anomalyco/blood)** (`v0.0.25`) with a minimal C11 Win32/UIA/SAPI/Winsock bridge (~1.02 MB single binary, ~14.7 MB idle RAM, zero Python/Electron runtime, zero screenshots sent to models).

Inspired by Freefall/Skydive/OpenSky.

## Highlights (v0.6.0)
- **Modern Dark Win32 GUI + Translucent Mini Capsule Mode** (`Ctrl+M`) — dedicated UI thread, syntax-colored `RICHEDIT50W` log, frameless draggable translucent Mini capsule with `Mic`, `Phone`, `Run`, always-visible crimson `Stop`, completion feedback (`✓ Done` badge, chime, optional TTS), and taskbar-pinnable silent launcher (`SkyBloodApp.exe`).
- **Global Emergency Stop** — `Ctrl+Shift+X`, `Esc`, always-visible `Stop` button, voice `"emergency stop"`, and Phone Remote red stop banner immediately halt actions and cancel pending safety prompts.
- **Real Local Voice Mode** (`native/win32_voice.c`) — native Windows SAPI 5.4 speech recognition (Push-to-Talk, Wake Word `"SkyBlood"`, Continuous) with confidence filtering + lazy async TTS (`Off` / `Brief` / `Full`), consuming 0 MB/0% CPU until toggled ON.
- **Opt-In Phone Remote Companion** (`native/win32_remote.c`) — pure C `winsock2` + `bcrypt` 128-bit pairing token on port `7878` (OFF by default, toggleable in Full & Mini modes with auto-copied pairing URL), mobile dark UI with pinned Emergency Stop, remote Approve/Deny safety cards, brute-force lockout, Mic input, and on-demand `Peek Screen`.
- **Consecutive Multi-Turn Context + Smart Window Focus** — remembers target window and recent spatial coordinates across turns (`Recent:`), automatically restores target focus before input (`ensure_target_focused()`), supports up to 4 `observe` hops per turn, `#1..#128` UIA element targeting (`click #N`, `scroll #N`), clipboard-safe `paste`, and English/French locale awareness.
- **Ghost Desktop + Live PiP Portal** (`native/win32_ghost.c`) — runs real Windows apps and an isolated browser in parallel on a native Windows `CreateDesktopW("SkyBloodGhost")` desktop (zero VM/Docker/Admin) while your real mouse and keyboard stay 100% free, with a live floating Picture-in-Picture Portal.
- **0-Token Offline OCR, Screen Watcher, Window Lock & Teach-by-Demo Recorder** (`native/win32_ocr.c`, `native/win32_record.c`) — automatic Windows `Windows.Media.Ocr` fallback on opaque/web canvases, `watch until <text|change|idle> [then <action>]`, hard target-window lock (`Lock Target` / `/lock`), and `● Record` / `/record` workflow capture into `app-hints.json`.
- **Safety Gate + 0 ms Plan Verifier + Organic Auto-Learning** — `SAFE` / `CONFIRM` / `DENY` classification (including resolved `#N` labels in English & French), 0 ms pre-execution plan verification (`verify_plan`), warm persistent `agy` `stream-json` worker (~2–4 s turns), and persistent per-app hints (`app-hints.json`) + preferences (`skyblood-prefs.json`).

## Ghost Desktop Manual

Toggle **Ghost Mode** using the `Ghost` button in the GUI, `/ghost on` in chat, or test it at 0 tokens with `skyblood.exe ghost-demo`.

### Live PiP Portal Controls
- **Click inside preview:** Jump into full-screen Ghost Desktop to inspect or interact directly. Press **F12** (or click the top return bar) to jump back to your main desktop immediately.
- **`[S]` / `[M]` / `[L]`:** Cycle Portal size presets, or drag the **bottom-right corner** to resize freely.
- **`[100%]` or mouse wheel:** Adjust Portal transparency (`100%`, `82%`, `60%`, `38%`, or `10%` scroll steps).
- **`[–]`:** Collapse into a compact right-edge floating tab (`● GHOST ⤢ ×`); click the tab to expand.
- **Drag header:** Reposition the Portal anywhere on screen.

### Ghost Browser Profile vs. `No-Login` Toggle
- **Why Chrome/Edge opens not signed in inside Ghost Mode:** Chrome on Windows enforces a single-instance lock per user profile — if Ghost tried to share your main Chrome profile while Chrome is open on your main desktop, Chrome would open a tab on your main desktop instead of inside Ghost Desktop. To keep Ghost truly isolated (and keep your personal sessions safe), Ghost launches Chrome/Edge with its own dedicated profile folder: `.ghost-browser` (next to `skyblood.exe`).
- **Does turning `No-Login` off log Chrome in?** **No.** The `No-Login` toggle only tells the AI planner to prefer free websites/tools that don't require an account (such as Excalidraw or Photopea). It does not change browser profiles:
  - **Ghost Mode ON:** Always uses the isolated `.ghost-browser` profile.
  - **Ghost Mode OFF (main desktop):** Uses your regular browser and normal logged-in profile.
- **Optional persistent Ghost login:** Because `.ghost-browser` is stored on disk, if you want SkyBlood to stay signed into specific sites inside Ghost Mode, click the PiP preview to enter Ghost Desktop, sign in once, and press **F12** to return. Those logins persist for future Ghost sessions without touching your main browser.

## Project Layout

| File | Purpose |
| --- | --- |
| `package.blood` | Blood manifest + C11 Win32/UIA/DWM/UxTheme/SAPI/Winsock/BCrypt link config |
| `commands.blood` | Action grammar (`Cmd`), parser (`#1..#128`), `instant_match`, and `extract_safe_preopen` |
| `safety.blood` | Capability-aware safety gate (`dry-run` / `confirm` / `live`; `SAFE` / `CONFIRM` / `DENY`, EN+FR) |
| `verifier.blood` | 0 ms Plan Verifier (`verify_plan`), `resolve_element_label`, `extract_app_key`, and `app-hints.json` |
| `win32.blood` | `extern service Win32Bridge` capability boundary |
| `native/win32_bridge.c` | `ShellExecuteW`, smart window focus/list/snap, `SendInput`, clipboard-safe paste, UIA snapshot (`#1..#84`), `Content:` rect & visual hash |
| `native/win32_gui.c` | Dedicated-thread dark Win32 GUI, Mini Capsule mode, Voice & Phone controls, Emergency Stop, taskbar AppID |
| `native/win32_voice.c` | Lazy Windows SAPI 5.4 in-proc mic STT + async TTS |
| `native/win32_remote.c` | Opt-in LAN HTTP companion server (`winsock2` + `bcrypt` token + embedded mobile UI) |
| `native/win32_ghost.c` | Native parallel Ghost Desktop (`CreateDesktopW`), isolated `.ghost-browser` launcher, and live PiP Portal |
| `native/win32_ocr.c` | Warm 0-token offline Windows OCR worker (`Windows.Media.Ocr`) for opaque & web-canvas UIs |
| `native/win32_record.c` | Teach-by-Demo low-level recorder (`● Record` / `/record`) with password/typing redaction |
| `native/launcher.c` | Silent taskbar-pinnable Windows launcher (`SkyBloodApp.exe`, single-instance, zero console flash) |
| `exec.blood` | Dual executor (`Sim` default, `Native` via `--native`), always blocked in `dry-run` |
| `backends.blood` | Warm `AgyWorker` (`stream-json`) + closed-stdin adapters for `codex`, `claude` (`clause`), and offline `demo` |
| `brain.blood` | Core loop: `instant_match` -> pre-open / observe -> auto-learn -> plan -> verify/repair -> safety-gated execute |
| `main.blood` | Text CLI/chat (`chat`, `ask`, `demo`, `ghost-demo`, `doctor`, `setup`, `ocr`, `watch`, `windows`, `inspect`, `hints`, `learn`, `capture`) + `gui` |
| `skyblood_tests.blood` | 31 native unit & integration tests |

## Quick Start

```powershell
# Launch via taskbar-pinnable silent desktop launcher
i:\skyblood\SkyBloodApp.exe

# Or from CLI
i:\skyblood\skyblood.cmd gui
i:\skyblood\skyblood.cmd chat
i:\skyblood\skyblood.cmd doctor
```

## Build & Test

```powershell
$env:BLOOD_CC = "D:\DevTools\llvm\bin\clang.exe"
$env:PATH = "D:\DevTools\llvm\bin;$env:PATH"
$env:TMP = "D:\DevTools\blood\tmp"
$env:TEMP = "D:\DevTools\blood\tmp"
$blood = "D:\DevTools\blood\v0.0.25\bin\blood.exe"
cd i:\skyblood
& $blood check --all-errors
& $blood test
& $blood build --release -o i:\skyblood\skyblood.exe
```
