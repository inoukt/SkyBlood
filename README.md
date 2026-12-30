# SkyBlood

A standalone Windows computer-agent brain + modern dark-mode native Win32 GUI built from scratch in **[Blood](https://github.com/anomalyco/blood)** (`v0.0.25`) with a minimal C11 Win32/UIA/SAPI/Winsock bridge (~1.02 MB single binary, ~14.7 MB idle RAM, zero Python/Electron runtime, zero screenshots sent to models).

Inspired by Freefall/Skydive/OpenSky.

## Highlights (v0.6.0)
- **Modern Dark Win32 GUI + Translucent Mini Capsule Mode** (`Ctrl+M`) — dedicated UI thread, syntax-colored `RICHEDIT50W` log, frameless draggable translucent Mini capsule with `Mic`, `Phone`, `Run`, always-visible crimson `Stop`, completion feedback (`✓ Done` badge, chime, optional TTS), and taskbar-pinnable silent launcher (`SkyBloodApp.exe`).
- **Global Emergency Stop** — `Ctrl+Shift+X`, `Esc`, always-visible `Stop` button, voice `"emergency stop"`, and Phone Remote red stop banner immediately halt actions and cancel pending safety prompts.
- **Real Local Voice Mode** (`native/win32_voice.c`) — native Windows SAPI 5.4 speech recognition (Push-to-Talk, Wake Word `"SkyBlood"`, Continuous) with confidence filtering + lazy async TTS (`Off` / `Brief` / `Full`), consuming 0 MB/0% CPU until toggled ON.
- **Opt-In Phone Remote Companion** (`native/win32_remote.c`) — pure C `winsock2` + `bcrypt` 128-bit pairing token on port `7878` (OFF by default, toggleable in Full & Mini modes with auto-copied pairing URL), mobile dark UI with pinned Emergency Stop, remote Approve/Deny safety cards, brute-force lockout, Mic input, and on-demand `Peek Screen`.
- **Consecutive Multi-Turn Context + Smart Window Focus** — remembers target window and recent spatial coordinates across turns (`Recent:`), automatically restores target focus before input (`ensure_target_focused()`), supports up to 4 `observe` hops per turn, `#1..#128` UIA element targeting (`click #N`, `scroll #N`), clipboard-safe `paste`, and English/French locale awareness.
- **Safety Gate + 0 ms Plan Verifier + Organic Auto-Learning** — `SAFE` / `CONFIRM` / `DENY` classification (including resolved `#N` labels in English & French), 0 ms pre-execution plan verification (`verify_plan`), warm persistent `agy` `stream-json` worker (~2–4 s turns), and persistent per-app hints (`app-hints.json`) + preferences (`skyblood-prefs.json`).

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
| `native/launcher.c` | Silent taskbar-pinnable Windows launcher (`SkyBloodApp.exe`, single-instance, zero console flash) |
| `exec.blood` | Dual executor (`Sim` default, `Native` via `--native`), always blocked in `dry-run` |
| `backends.blood` | Warm `AgyWorker` (`stream-json`) + closed-stdin adapters for `codex`, `claude` (`clause`), and offline `demo` |
| `brain.blood` | Core loop: `instant_match` -> pre-open / observe -> auto-learn -> plan -> verify/repair -> safety-gated execute |
| `main.blood` | Text CLI/chat (`chat`, `ask`, `demo`, `doctor`, `windows`, `inspect`, `hints`, `learn`, `capture`) + `gui` |
| `skyblood_tests.blood` | 18 native unit & integration tests |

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

### Dependencies
- **Runtime:**
  - Windows 10/11 x64 (`VCRUNTIME140.dll` and standard Windows system DLLs)
  - Optional AI CLI backend: `agy` (`irm https://antigravity.google/cli/install.ps1 | iex`), `codex`, or `claude` (or use built-in offline `demo` mode)
- **Build from source:**
  - **Blood compiler:** [anomalyco/blood](https://github.com/anomalyco/blood) (e.g., `%LOCALAPPDATA%\blood\bin\blood.exe`)
  - **LLVM/Clang:** `winget install --id LLVM.LLVM -e` (with `BLOOD_CC` pointing to `clang.exe`)
  - **Windows 10/11 SDK:** `C:\Program Files (x86)\Windows Kits\10`

```powershell
$env:BLOOD_CC = "C:\Program Files\LLVM\bin\clang.exe"
$env:PATH = "C:\Program Files\LLVM\bin;$env:PATH"
$blood = "$env:LOCALAPPDATA\blood\bin\blood.exe"
& $blood check --all-errors
& $blood test
& $blood build --release -o .\skyblood.exe
```
