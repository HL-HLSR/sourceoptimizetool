# Experimental shader resize repair

Source freeze candidate, 2026-10-28. This component is default OFF. No game was
launched for its development or tests. It has no HDR image-quality result.

Later combined-root integration QA observed actual HDR Enabled, serial mode 0,
FRAME_START outside the material frame, one completed deferred cleanup after
resize, and a subsequent successful restore/quit. This extends the component's
earlier offline-only evidence; it does not establish an HDR image-quality fix.
See the final combined `docs/RESULT_RU.md`. The default remains OFF.

The only repair candidate is the public
`IMaterialSystem::UncacheUnusedMaterials(true)`. No reload fallback is installed.
The VS2013 x86 listing in `out/shader_reset/shader_reset.asm` shows its typed SDK
dispatch as `call DWORD PTR [eax+264]`, matching the original mapped call slot
`+0x108`. This validates the compiled dispatch position, not the target method's
private behavior. The argument requests recomputation of state snapshots.

## Integration contract

Include `shader_reset/shader_reset.h` and compile `shader_reset.cpp`,
`scheduler.cpp` and `boundary_guard.cpp` into the combined DLL; link
`advapi32.lib`. Do not define `SGT_SHADER_RESET_TEST` or compile any test source
or the generated `out/shader_reset/red_scheduler.cpp` into the product.

Initialize on the main client owner thread with the borrowed real
`IVEngineClient` and `VMaterialSystem080` pointers. Set the canonical experimental
request with `SetEnabled`; its initial value is false. Call `FrameStart` with the
authoritative observed material-patch state before the real client's original
`FrameStageNotify(FRAME_START)` implementation. Forward both level-init and
level-shutdown events, including save/load transitions, to rebaseline the
component. Call `Stop` while both SDK interfaces remain valid, before host detach.
All facade methods, including observation, have owner-thread affinity.

The later public `IsInFrame()` SDK method now has a separate exact-target guard
based on independent public-SDK compile and shipped-binary evidence. Before
every call, the guard requires the already loaded `materialsystem.dll`, its held
whole-file SHA256 identity
`433445982e3cfeb260d3fcbc0268707399684a70e673f9340ca6271370abf526`, PE32/x86
target header, primary singleton at loaded-base + `0x10e6f8`, primary vptr at
loaded-base + `0xa9ff4`, public slot 117 / `+0x1d4` pointing to loaded-base +
`0x49370`, and all seven getter bytes `8a 81 83 2a 00 00 c3`. It uses the actual
loaded path; it does not require the evidence-copy pathname. A module reference
and a read-only file handle remain held until owner-thread Stop, which closes
both explicitly. The production guard's process-lifetime storage has no
registered static destructor: abrupt process shutdown leaves remaining refs for
the OS, without SDK or FreeLibrary work from DllMain/static destruction.
Guard changes latch unknown
until reinitialization. A failed guard never dispatches the public tail slot.

The independent evidence is
`audit/sourceghostingtool-night-2026-10-28/offline-results/material-boundary-rea/material-static-observations.json`,
SHA256 `43fe0eba5ec7c460f408c478f26b8653df7d78026a4865aa294d81e5b6a6063a`.
The isolated compiler listing also confirms the observer dispatch at `+468`
(`0x1d4`). No mode-change registration or removal is used.

The host boundary contract still requires all of:

- the actual client `FRAME_START` owner thread, after any reset callback stack
  returned, with a successfully guarded `IsInFrame()` result of false and no
  held render context;
- the public material mode `MATERIAL_SINGLE_THREADED`; queued modes defer;
- no load/transition, a connected in-game client, no loading image, and no public
  config resizing flag;
- stable device-event stamp, backbuffer size and named config fields across
  three frame starts, another frame-start return after confirmation, and a final
  matching public sample immediately before cleanup.

The exact native flag is set near the end of BeginFrame and cleared before
EndFrame finally returns. False is not proof of the entire native call interval,
queued work completion or a GPU fence. The combined host/runtime audit must
observe this flag at the actual client boundary before treating the experiment
as safe. The observer runs with the repair disabled. This implementation does
not infer GPU completion or force material queue settings. Any observed callback
on a different thread permanently disqualifies repair until reinitialization.

Both callbacks publish atomic events only. Callback removals have no documented
cross-thread rundown contract in this SDK, so the module pins its callback code
before registration. `Stop` removes the two removable registrations and makes
callbacks inert, including copied pointers invoked afterward. `RequiresResidence`
remains true; this component does not promise DLL unloading.

## Scheduling and evidence

Initial connection and every level transition establish a baseline without
cleanup. Release/restore without a dimension change never schedules repair.
An enabled request plus an actually applied material patch schedules one attempt
for each confirmed stable resolution change. Disabling or unapplying the patch
cancels pending work, and a later enable does not replay disabled changes.
Transient dimension changes are coalesced before confirmation. Work is consumed
before the public call; recursion, a device event during the call, or failure
cannot repeat that resize's attempt. Failure latches future attempts inactive.

`GetStats` reports dimensions, named config fields, material thread mode, owner
and callback thread IDs, device flags/stamp, release/restore counts and flags,
resize/pending/attempted generations, attempts/returns/failures, cancellations,
deferrals and reentry observations. Added `frame_inside`, `frame_outside`, and
`boundary_guard_failures` count guarded sample outcomes, including the final
pre-cleanup recheck; `frame_outside` can therefore exceed `frame_starts`.
`frame_state_known`, `in_frame` and `boundary_reason` describe the latest sampled
flag. `boundary_qualified` records the caller's host-stage qualification, not
target guard success. `completed` means the public call returned.
It does not mean rendering was repaired. `Observe` exposes availability and the
reason while deliberately withholding `SGT_FEATURE_APPLIED` and effective 1 for
this unproven experiment; use the explicit `Stats::enabled` request observation.

## Isolated validation

From the repository root:

```powershell
cmd /c sourceghostingtool\src\shader_reset\build_shader_reset.cmd red
# Expected exit 1: deliberate immediate-cleanup mutation is rejected.
cmd /c sourceghostingtool\src\shader_reset\build_shader_reset.cmd
# Expected exit 0: scheduler 48/48, facade 20/20 and file guard 7/7 checks.
```

Only component sources are edited. Build output stays in
`sourceghostingtool/out/shader_reset`; no global build, API, plugin/core, native
optimization or mod source is changed by this component task. The policy and
fake backend have no Windows or SDK dependency. The facade fixture constructs
only the public prefix slots actually needed, ending at cleanup slot 66; its
later `IsInFrame` slot is absent. A test-only explicit `BoundaryReader` supplies
authored known/unknown and inside/outside observations. Its injection setter is
absent from product builds. The file-guard test checks the whole-file digest,
ordinary write/delete denial while held, one-byte digest mismatch and a real
guard rejection without dispatch. Passing an optional material DLL filepath to
`guard_tests.exe` also checks the exact shipped whole-file digest without loading
or executing that DLL. These are compile/dispatch/lifecycle/identity tests, not a
live target boundary or image-quality result.

The owning integration agent must run the preserved HDR resize main/replicate,
same-arm noise controls, following load recovery, resize-back/repeated cycles,
material reload/specular and flashlight-across-resize cases on final combined
binaries. If cleanup does not remove the measured glass excess, report that
result before selecting a public reload diagnostic. Keep the experimental
request default OFF until the runtime result supports a narrower conclusion.
