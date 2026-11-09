# ShellUI injection contract

This document defines the active ShellUI injection path, its synchronization
rules, and its failure behavior.

## Runtime flow

```text
daemon: cmd_enable_toolbox()          [daemon/source/daemon_inject.cpp]
  |- get_shellui_pid()                find SceShellUI
  `- Inject_Toolbox(pid, shellui.elf) [libNineS/src/main.c]
       `- inject_elf(proc, elf)       [libNineS/src/injector.c]
            |- set_ucred_to_ptrace() once for the inject window
            |- pt_attach(SceShellUI)
            |- init_remote_function_pointers()
            |- elfldr_load()
            |- elfldr_payload_args()
            |- map and copy the bootstrap stager
            |- map and copy the SCEFunctions block
            |- pt_call2(bootstrap) -> remote pthread_create(elf_main)
            `- pt_detach() and restore the caller authid
```

The remote stager terminates with `int3`. `pt_call2` waits for that stop before
restoring the interrupted ShellUI registers. A different stop that comes first
(a signal for another ShellUI thread) is passed back to its thread (SIGSTOP and
foreign SIGTRAPs are dropped) and `pt_call2` waits again; only the stager's own
`int3` (rip just past it, inside the stager) is the point where the hijacked
thread is the one stopped and its registers can be written back.

`inject_elf` reports how far it got (`onion_inject_stage`, `onion/inject_stage.h`):
attach, ELF load, bootstrap, thread start, done. The daemon retries a failure
only before the thread-start stage (up to 3 attempts, 2 s apart). From the
moment the stager is handed to ShellUI the module's thread may run, possibly
seconds later on a busy ShellUI, so the daemon never injects again and waits
for the ready marker with the normal 45 s timeout. Log lines:
`toolbox injection attempt N failed at <stage>, retrying` and
`toolbox injection attempt N failed at thread start; the module may be
starting, waiting for it instead of injecting again`.

## Readiness identity

After every required hook is ready, `shellui.elf` writes its PID to:

```text
/system_tmp/onionhen/ready/toolbox
```

The daemon waits up to 45 seconds for the expected PID. The marker is an
instance identity, not a boolean flag:

- matching PID means the current ShellUI instance is initialized;
- missing or different PID requires injection into the current process;
- a PID change during the handshake invalidates the acknowledgement.

The first thing `shellui.elf` does is write its PID to
`/system_tmp/onionhen/ready/toolbox_loading`. A matching PID means a copy
already runs in that ShellUI: the daemon waits for it and never injects a
second one, also when an injection attempt reported a failure after the
module thread started.

The module claims its ShellUI before anything else by creating
`/system_tmp/onionhen/ready/toolbox_claim_<pid>` with `O_CREAT|O_EXCL`
(`onion_ready_claim`): of two copies starting together only one can create it.
The daemon removes that file when SceSysCore reports a new ShellUI image for
the pid (`NOTE_EXEC`). As a second line the module also sets
`ANIKETOSHEN_SHELLUI_MODULE=1` in ShellUI's own environment (looked up in
`libSceLibcInternal.sprx`), which also stops a copy from an older build. A copy
that loses either check logs `another AniketosHEN ShellUI module already runs
in this ShellUI (pid N; <reason>): this copy does nothing` and returns before
any hook; the winner logs `claimed ShellUI pid N for this module copy`. A
failure before the module changes ShellUI clears the marks and the claim file
so a later request can try again.

While a Big App (game or app) runs, the daemon holds the injection back and
shows `notify.toolbox.waiting_for_app` until it closes (cold start, rest
resume and util requests alike).

`ToolboxInject` serializes the identity check, injection, and readiness wait.
Cold start and util reinjection therefore cannot ptrace the same ShellUI
process concurrently.

After Rest Mode, daemon observes the new `NPXS40087` process through SceSysCore
`NOTE_EXEC`, waits for `libSceNpTrophy.sprx` and `libSceNpTrophy2.sprx`, applies
`rest_mode.resume_reinject_delay_seconds`, and then runs the same serialized
injection flow. The extra delay is rest-resume only; cold start and retries
skip it.

## Injection invariants

| Area | Contract |
|------|----------|
| Authid | `inject_elf` enters one `PTRACE_AUTHID` window and restores the caller's authid on every exit path |
| ptrace | Calls execute inside that credential window without per-call authid changes |
| Remote calls | `pt_call`, `pt_call2`, and `pt_syscall` use an ABI-aligned private stack below the interrupted frame and outside the 128-byte red zone |
| Register restore | `pt_call2` waits for the stager stop before restoring saved registers |
| Mapping | Null, `MAP_FAILED`, mprotect, and copyin failures abort injection |
| Attach state | A successful detach clears the attached state; cleanup detaches whenever an attach completed |
| Return value | Any failed stage returns failure to the daemon and cannot publish Toolbox readiness |

Single-step return detection compares against the private entry stack pointer.
The invariant is `rsp % 16 == 8` at the remote call boundary.

## Hook installation safety

ShellUI remains active while the payload thread installs hooks. Two mechanisms
keep callbacks coherent during that window:

- `TrampolineArena` uses non-fixed mmap hints and page-sized bump allocation.
  Every trampoline has a unique, non-overlapping address within rel32 reach of
  its target. Allocation fails closed when no valid mapping is available.
- Hook callbacks remain pass-through while lifecycle state is `Installing`.
  The payload publishes `Ready` only after all detours and shared dependencies
  are initialized.

Controller, navigation, render, registry, capture, and resource hooks call
their original functions until the lifecycle barrier reaches `Ready`.

## Home and Control Center reloads after injection

After the hooks are published the module reloads Home (`NPXS40002`) and
Control Center (`NPXS40003`, requested for 6 s after publish so it never lands
on Home's tick) so their scripts get in. Neither is reloaded
before it has been up 4 s (`kRnAppSettleMs`): its start is the last time our
`RunScript` hook saw its bundle start, or, when that was never seen (we came
into a ShellUI that was still starting and the bundle already ran), the moment
the hooks were published. Reloading Home a second into its start hung ShellUI.
A held reload is retried every UI tick. Expected log order on a fresh inject:
`queued NPXS40002 home reload for next UI tick`, then about 4 s later
`applying NPXS40002 home reload on UI thread`, about 2 s after that
`applying NPXS40003 Control Center reload (presence dot, clock)`, each followed
by `[HOMEJS] RunScript in '...rnps-home...'` / `'...rnps-control-center...'`.

## Failure behavior

An injection failure has these observable results:

1. The daemon receives a failed injection result.
2. The target is detached when attachment succeeded.
3. The daemon authid is restored.
4. The expected PID is not published as ready.
5. A later serialized request may retry the current ShellUI instance.

The injector does not kill or respawn ShellUI as part of this operation.

The module writes its `toolbox` marker before it drops the elevated authid,
and while it lives it checks every 2 s that the marker (and its
`toolbox_claim_<pid>`) still names its own pid, writing them again if not; a
failed write is logged with its errno (28: `/system_tmp` is full). A new ShellUI is a new process without
the old module, so nothing stale is ever restored.

When a start crashes ShellUI and the daemon's own retries run out, the daemon
stays up with no Toolbox in the new ShellUI. Sending `AniketosHEN.elf` again
then recovers instead of refusing (`unload_stale_stack` in
`source/bootstrapper/source/main.cpp`): if the daemon runs, ShellUI is found,
the `toolbox` marker does not hold the current ShellUI pid, no module copy has
claimed that pid (`toolbox_claim_<pid>`: a full `/system_tmp` can leave a
running copy without its ready marker) and no game or app is open (a copy still starting there first gets 45 s to come up), the
bootstrapper sends the old stack the shutdown command on :9048 (the same frame
as `scripts/shutdown_aniketoshen.py`). That stops util and the daemon and
restarts ShellUI, leaving kstuff. It waits up to 15 s for the daemon to exit
(never killing it itself), then 65 s so the new injection lands about 75 s
after the ShellUI restart, clears the restarted ShellUI pid's one-copy claim
and starts normally. Otherwise it refuses as before.

## Source map

| Responsibility | Source |
|----------------|--------|
| Request serialization and PID readiness | `source/daemon/source/daemon_inject.cpp` |
| Injection orchestration | `source/libNineS/src/main.c` |
| ELF mapping and stager launch | `source/libNineS/src/injector.c` |
| Remote ptrace calls | `source/libonion_elfldr/source/pt.c` |
| Trampoline allocation | `source/libonion_detour/source/trampoline_arena.cpp` |
| Hook lifecycle barrier | `source/shellui/src/hook_lifecycle.cpp` |
