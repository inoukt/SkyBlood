# SkyBlood development status

All items from the warm-worker, local-workflow, and performance pass (plus 2 refinement cycles) are complete and verified offline (38/38 tests passing, 0 provider inference tokens).

| Area | Latest result |
| --- | --- |
| Installed build | Verified release build (`skyblood.exe`) built from staged output and smoke-tested offline. |
| AGY | Overlapping request guards and EOF handling for unterminated JSON lines verified. |
| Codex | Persistent `app-server` worker (`codex_worker.blood`) with isolated temp cwd, monotonic JSON-RPC IDs, `thread/tokenUsage/updated` token extraction, `turn/completed` / fatal error handling, EOF flush, and offline fixture tests. |
| Claude | Persistent `stream-json` worker (`claude_worker.blood`) with EOF flush and offline parsing fixtures verified. |
| Shared runtime | Provider routing, streaming, cancellation, and selected-worker warmup hooks (`planner.blood`, `brain.blood`, `main.blood`) verified. |
| Local workflows | 3-run clean promotion (`LocalWorkflow` in `verifier.blood`) with strict pre-replay checks (non-sensitive window, exact app key, required UI controls present & enabled, all commands `Risk.Safe`) and automatic demotion on failure. |
| Performance | GUI input debounce (`TIMER_PREPARE` / `EVT_PREPARE` in `native/win32_gui.c`), cached hint preparation, and `/stats` + `/doctor` session performance reporting integrated. |
| Verification | `clang -fsyntax-only -Wall -Wextra native/win32_gui.c` (0 warnings), `blood check --all-errors` (`ok: check`), `blood test --timeout 15` (`38/38 passed`), and offline staged release smoke checks (`doctor`, `ask --backend demo`). |

## Build and recovery

Pre-pass backup snapshot: `D:\DevTools\blood\tmp\skyblood-workers-1574d60d44074c8fb7d2d9f3f1b63751`.

Use the Blood 0.0.25 setup in `README.md`. Always set `TMP`/`TEMP` to `D:\DevTools\blood\tmp` and run `blood check --all-errors`, `blood test --timeout 15`, and a staged release build before replacing `skyblood.exe`.
