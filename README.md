# SaveVault v1.0.0

**Native Papyrus-gated safe autosaver, binary `.ess`/`.skse` integrity watchdog, and per-plugin co-save bloat forensics engine for Skyrim SE / AE / VR.**

- **License:** `GPL-3.0-or-later` (see [`LICENSE`](LICENSE))
- **Plugin format:** Pure SKSE64 DLL — **no `.esp`/`.esl`/`.esm` plugin**, **no Papyrus scripts**, **0 trampoline bytes**, **0 vtable hooks**
- **Runtimes:** Skyrim SE (`1.5.97`), Skyrim AE (`1.6.x`), Skyrim VR (`1.4.15`) via CommonLibSSE-NG Address Library

## Why SaveVault?

Most autosave mods either run on Papyrus scripts (adding script load when you want less of it) or only check basic combat flags — and none of them inspect the **saved `.ess` and `.skse` files on disk** afterwards to catch silent corruption or pinpoint which SKSE plugin just bloated your co-save.

**SaveVault** combines five capabilities into one tiny zero-hook C++23 DLL:

1. **Papyrus-VM-Gated Safe Full Autosaves:** Checks `VirtualMachine::overstressed`, `allRunningStacks.size()`, `uiWaitingFunctionMessages`, `BGSSaveLoadManager` busy flag, frame-time spike EMA, combat, midair, swimming, ragdoll, stagger, bleedout, attack/draw state, and menu state before calling `BGSSaveLoadManager::Save(...)`. Triggers blocked by combat or a Papyrus burst are **deferred automatically** and saved the moment the engine settles.
2. **Smart Triggers & Readable Naming:** Timer, post-combat settle, location-change (with cooldown), level-up protected `_MILESTONE` saves, and `F8` manual safe save — named `SaveVault_<Character>_<Location>_Lv<N>_<Timestamp>[_MILESTONE]`.
3. **Off-Thread Binary `.ess` + `.skse` Integrity Watchdog:** Parses every saved `.ess` (`TESV_SAVEGAME` header, RGBA screenshot size, and SSE/AE compressed body bounds) and `.skse` co-save (plugin block headers and chunk lengths) on a background worker thread — **zero main-thread disk I/O**.
4. **Live Per-Plugin `.skse` Bloat Forensics:** Tracks size deltas across consecutive healthy saves, resolves 20+ well-known SKSE tags (`SKEE` RaceMenu, `JCON` JContainers, `PPUT` PapyrusUtil, `MCMH` MCM Helper, `OSIM` OStim, `SPID`, `OBDY`, etc.), alerts immediately on sudden jumps, and writes `SKSE\Plugins\SaveVault\SaveVault_Report.md` + `save_history.json`.
5. **Corruption-Proof Ring-Buffer Rotation:** Keeps the newest `uMaxRotatingSaves` rotating `SaveVault_*.ess` + `.skse` pairs and cleans orphaned `SaveVault_*.skse` files. **Never** touches manual saves, vanilla autosaves/quicksaves, or `_MILESTONE` saves — and **refuses to delete any older save** if the newest save failed integrity verification.

## Hotkeys

| Hotkey | Action |
| --- | --- |
| `F8` | Queue a safe Papyrus-gated full save |
| `Shift+F8` | Force an immediate full save (still blocks menu / busy / saving-disabled) |
| `Ctrl+F8` | Show latest save health & top `.skse` plugin summary + export `SaveVault_Report.md` |

## Installation (Mod Organizer 2 / Manual)

Install `SaveVault-1.0.0.zip` in MO2 or extract to your Skyrim `Data\` folder:

- `SKSE\Plugins\SaveVault.dll`
- `SKSE\Plugins\SaveVault.pdb`
- `SKSE\Plugins\SaveVault.ini`
- `README.md`
- `LICENSE`

Logs are written to `SaveVault.log` in your SKSE log directory. Forensics reports are written to `SKSE\Plugins\SaveVault\SaveVault_Report.md`.

## Verification Status

- **Offline verified:** Clean-room C++23 Release build (MSVC x64 + Ninja + CommonLibSSE-NG + `nlohmann_json`), Catch2 tests covering binary `.ess`/`.skse` parsing (valid & truncated/corrupt), safety gating & deferred saving, bloat forensics with per-plugin delta attribution, JSON/Markdown persistence, and corruption-proof rotation, plus `dumpbin /EXPORTS` triad (`SKSEPlugin_Load`, `SKSEPlugin_Query`, `SKSEPlugin_Version`) and `dumpbin /DEPENDENTS` release-CRT verification.
- **Not yet verified in-game:** Live Skyrim SE / AE / VR runtime loading, real save file parsing against your modlist's `.ess`/`.skse` files, and live `sLocalSavePath` resolution under MO2 USVFS must be confirmed in-game.

## Building from Source

```powershell
.\tools\build.ps1
.\tools\package-release.ps1
```

## License

SaveVault is free software licensed under the **GNU General Public License v3.0 or later** (`GPL-3.0-or-later`). Every source file is clean-room original code.
