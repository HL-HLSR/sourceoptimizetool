# Native numeric caches and restore draw policy

## Live group switch (2026-10-31)

`gh_optimize_all 0/1` saves/disables and restores exact optimization requests;
load logging (`gh_optimize_profile`) and trace are independent. The restore
memory callsite now targets a bootstrap-installed, pinned forwarding gate.
After bootstrap only its aligned atomic mode changes: disabled selects the
original cleanup, enabled selects full cleanup. Its register/flags/FP state
is preserved and the callsite bytes remain identical during live toggles.
Background, pause and stop select the original route. Resident installation
is reported separately from enabled routing. See ../restore_memory_gate.*,
../../tests/native/restore_memory_gate_tests.cpp and ../../docs/LIVE_PROFILE_RU.md.
The existing ambient/lightmap installation restrictions below still apply.

## Background scope (2026-10-31)

Optimization effects bypass all menu/background loads using the actual typed
server LevelInit background argument, including arbitrary map_background names.
Invalid map/save commands cannot reopen game scope. Requested settings survive
for ordinary game maps. Background-only callbacks remain pass-through.
The optional pre-first-tick hold and its SetPaused detour have been removed.

This directory ports authored experiments into the module's single owner and
configuration lifecycle. It uses public Source SDK interface headers and the
user's own exact PE bytes. No engine source was read for this port. Engine,
server, client, BSP, and other game binaries are not deliverables of this code.

`native_runtime.h` is the facade. The caller supplies borrowed SDK interfaces
once at plugin bootstrap, requests the existing setting IDs, forwards level
lifecycle events, and calls `Stop` before disconnecting those interfaces.
`ServerActivate` receives an explicit `restored_game` boolean read from public
`CGlobalVars::eLoadType` after entity restore. `LevelInit` is too early for that
load-type test. `Observe` returns actual eligibility and ownership, and
`GetStats` exposes actual original/reuse counts for QA.

All three settings default off in the parent configuration. Ambient and CPU
lightmap value 1 requests verified reuse after two original confirmations; the
research-only 1=shadow/2=reuse command convention is not part of this facade.
Ambient and CPU
lightmap caches install only when explicitly requested in the fresh menu,
before the first `LevelInit`, while disconnected, not in game, and with a null
world. Enabling them later reports a paused status and requires a new process.
Their installed inactive thunks always call the original. Requests do not read
control files, write logs, change map resources, or call client commands.

The only accepted engine SHA-256 is
`8b926f2832555354ea40a73aa607762605323b119c27453e80ed1b865920de46`.
Both native contexts join the central complete-context mutation registry. Every
executable byte is still checked against the relocated baseline, with only
complete registered contexts and the four existing core contexts recognized.
The registry is added before installation; an unsuccessful installation removes
it only when no target mutation occurred. A partial install keeps the manifest,
module, and trampoline resident and leaves that feature in original bypass.

Hook installation uses a fixed-capacity stack thread list, suspends existing
threads outside the whole decoded prologue, and rejects newly visible threads
in a second snapshot. All allocation, file identity, hashing, SDK operations,
trampoline preparation, and registry operations occur outside that frozen
scope. This is a controlled fresh-menu profile technique. It does not establish
a general hotpatch protocol or eliminate the theoretical thread-creation race
after the second snapshot. The loader must not offer arbitrary mid-game hook
installation.

`Stop` deactivates both hooks before clearing caches or borrowed pointers. It
removes the removable material/console/cvar observers and releases held file
handles. It does not hot-unpatch running engine code. The module is pinned and
the original trampolines and complete manifest entries remain until process
exit. A late worker call therefore reaches a resident original trampoline.
The mode-change callback is treated as permanent and does nothing after Stop.
Reset disables reuse and draw intervention; restart removes the resident hooks.

The supported map is a loose `maps/d1_canals_01.bsp` resolved by the provided
`IFileSystem`, with exact SHA-256
`017ebf89fd1eca701099e9eff6d3cc06e9c874c82a154481c62bd3b3e4413f40`.
The guard hashes the retained read handle once, denies normal writes/deletes,
then rechecks file ID, volume, size, and timestamps against the current resolved
path on each level initialization. Packed/remote paths fail closed. Changing
maps or releasing/reacquiring the identity invalidates numeric entries. This
does not claim to revoke an already-existing writable mapping or privileged
disk writer.

Ambient replay is restricted to the authored static-prop caller, the owner
thread, single player, no demo, radiosity 4, 1..162 exact samples, six ambient
directions, no debug trace state, a valid world, and an available render device.
The key retains all point float bits; context retains exact lightstyles,
material/config/direction generations, BSP identity, SSE state and x87 control
and status. It rejects nonfinite coordinates/outputs. Two real matching original
calculations are required before replay. Replay copies all 18 RGB float values
and restores the exact observed SSE post-status. An original that changes x87
status stays non-reusable. Any exact result/post-status conflict latches the
runtime feature off until restart. Capacity is bounded at 4096 points.

CPU lightmap replay ports the final v4 kernel experiment. It retains the
authored three callers, exact source RGBExp32 bytes, style IDs/values, power
table, canonical scratch input, dimensions/flags, and full FP input state.
Two real matching original executions must confirm every output layer and
SSE post-state. A conflict latches the cache off. The result payload limit is
64 MiB plus fixed entry metadata. All GPU uploads and surrounding dynamic-light
bookkeeping continue through original engine code. This is not a GPU cache.

The draw policy changes only the exact supported integer deadline with a
compare-exchange after a verified save restore. Single player, no demo,
supported map/read identity, original setter context, simulation-ready client,
measured 50..200 Hz interval, and the original short deadline range are all
required. One simulation tick of settling remains. The guard is integer-only,
including float interval validation and division, so it preserves FP flags.
It does not skip entity, physics, material, render, upload, or Present work.

## Offline verification

Run `src/native/build_native.cmd` from any directory. `SGT_SDK` and `SGT_VCVARS`
can override the public SDK and VS2013 compiler. Objects and executables are
written only to `out/native`. The normal addon build links
`src/native/native_runtime.cpp` and the existing central patch/guard sources.

Set `SGT_NATIVE_ENGINE` to a private exact engine file to additionally run the
real PE composition tests. They load it with `DONT_RESOLVE_DLL_REFERENCES`, never
execute its game functions, and restore all local test mutations before exit.
They cover all four core contexts plus both native contexts together, unknown
bytes, active registry removal rejection, and complete rollback. The synthetic
detour test executes both decoded prologue forms, checks trampoline publication,
and proves that a worker EIP in the last prologue instruction refuses a write.

`tests/native/verify_native_baseline.py` independently checks the file SHA,
prologues, caller-return targets, draw setter, writable data sections, and an
unsupported-build rejection. The ambient fixture contains recorded numeric
inputs/outputs rather than game code or assets: 1694 samples, 968 exact hits,
726 misses, zero wrong output bytes in the offline replay.

Current offline evidence is in `out/native-build.log` and
`out/native/baseline-verification.json`. These tests establish the numeric,
guard, trampoline, and composition contracts. They do not establish combined
in-game speed, current-map visual equivalence, the 100-load lifecycle, or demo
coverage. Parent integration QA must record reuse counters, status, exact DLL
hashes, images, and original/experimental timings before making those claims.

Authored references: `audit/save-load-residual-v3-2026-10-27/` final
`ambient-fast-identity`, `cache-core`, and `lightmap-static/lightstyle_probe.cpp`
(v4), plus `audit/gh-optimize-plugin-2026-10-27/present_probe.cpp`. The port adds
the common mutation manifest, public facade, SDK path resolution, controlled
bootstrap restriction, resident stop behavior, extra ambient FP confirmations,
integer-only deadline guard, and direct runtime evidence counters.
