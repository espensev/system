# Review - Latest Windows Privileged Shells work

**Date:** 2026-09-20
**Surface:** Latest commit `4b1550c..e2ab2348a157c2b43c0d887f799d3f58593a0190`, followed by the requested source repairs.
**Spec source:** README command/security contracts and user confirmation to review and fix the System workspace.
**Standards sources:** Session AGENTS.md instructions and repository conventions; no repository AGENTS.md, CLAUDE.md, or GEMINI.md found.
**Verdict:** PASS WITH NOTES - both findings repaired; privileged runtime acceptance remains untested.

## Findings and resolution

- **P1 [axis: regression] Batch arguments executed unintended commands - resolved.** Baseline `src/LauncherCommon.cpp:324-327` applied native executable quoting to CMD syntax. The harmless `left&ver` reproduction passed only `left` and executed `ver`. `BuildCmdScriptCommandLine` now quotes every literal with CMD rules, preserves backslashes, disables delayed expansion, and rejects double quotes, percent signs, CR, and LF in batch paths/arguments before token acquisition. README and usage text document this restriction and the deliberate `--cmd /c` alternative.
- **P2 [axis: spec/regression] TI lost caller command search - resolved.** Baseline `ti.cmd:13` forwarded unresolved targets into the SYSTEM environment. The wrapper now requests caller-side resolution from SystemShell. The final plan, including script-host selection, is built before SYSTEM token acquisition. `src/TrustedInstallerRelay.cpp` carries the complete plan as native arguments and validates absolute paths, payload shape, and both command-length limits. TrustedInstallerShell consumes the original command text without rebuilding it or searching PATH. The outer hop collects TI startup errors while preserving the final child's wait and working-directory settings.

No remaining blocking findings in the repair diff. Independent patch audit: ACCEPT.

## Verification

- Baseline x64 Release build and original parser test passed; the ordinary-token batch reproduction exposed P1. Its output remains under ignored `out/review-20260920/repro/observed-output.txt`.
- Regression first: the new batch suite failed 45 assertions before the fix, then passed 46 actual ordinary-token launches after it.
- Integrated build: `cmake -S . -B out/fix-20260920 -A x64 -DBUILD_TESTING=ON -DCMAKE_TOOLCHAIN_FILE=`, followed by Release build and CTest, passed 3/3 suites.
- Independent QA built fresh **x64 and Win32 Release** trees with Visual Studio 18 2026 / MSVC 19.51.36257.0. Both passed `PrivilegedShellCommandLineTests`, `PrivilegedShellBatchLaunchTests`, and `PrivilegedShellRelayTests` (3/3 each).
- QA logs: `out/qa-fix-20260920/Testing/Temporary/LastTest.log` and `out/qa-fix-20260920-win32/Testing/Temporary/LastTest.log`.
- Batch tests compare captured UTF-16 arguments for shell operators, spaces, empty strings, Unicode, and trailing backslashes across `.cmd` and metacharacter-containing `.bat` paths. They check for injected redirection files and unsupported-input rejection.
- Relay tests remove PATH after selection, verify caller-selected executables and Terminal/PowerShell/script hosts, preserve opaque batch syntax, and exercise two ordinary-token processes. They check observed arguments, cwd, exit code 37, both wait states, malformed requests, and oversized outer serialization.
- An initial relay-test cleanup failure was fixed by closing its observation stream before deleting the fixture directory. Final suites pass on both architectures.
- `git diff --cached --check` passed. The independent audit reran both changed-area suites and confirmed the original tests were not weakened.

## Coverage and limits

- Original review: all retained/new product files were deeply reviewed (attributes, ignores, build files, README, header, resources, sources, wrappers, and tests). Both deleted C++ entry points were read for comparison. Retired Visual Studio metadata and its build script were sampled, not rebuilt.
- Repair review: batch encoder, TI entry points/wrapper, relay module/header, new tests/fixture, CMake registration, README, usage text, and this report.
- Source and local build/test artifacts changed. Installed executables, tasks, registry, and remotes were not changed. Privileged entry points were compiled but never executed; SYSTEM/TI token acquisition and service operations remain untested.
- TI's encoded intermediate request also has a 1024-character limit and can exceed it when the final command alone fits. This is documented and rejected before token acquisition.
- Batch scripts remain responsible for safely consuming received arguments; the launcher cannot control later interpretation inside a script.

## Next gate

- Deployment and an actual SYSTEM-to-TrustedInstaller smoke check remain a separate runtime acceptance step. Deploy the matched launchers and wrapper together.
- RunW relocation is outside this repair scope; its separate record is `D:/Development/System/docs/runw-source-relocation.md`.
