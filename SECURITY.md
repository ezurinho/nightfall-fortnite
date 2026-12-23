# Security policy

## Supported versions

Only the latest release, `v1.79` and newer, gets fixes. Older releases are
snapshots with no support.

## Reporting a vulnerability

Use the **Report a vulnerability** button under the repository's Security tab.
That opens a private advisory; do not file a public issue for a security
problem.

Include the output of `nightfall.exe --version`, the Windows version, the GPU
and driver version, the steps that reproduce the problem and the expected
result. Remove player names, match traces and account names.

## What nightfall touches

- Opens `FortniteClient-Win64-Shipping.exe` with
  `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE)`
  and reads memory with `ReadProcessMemory`. No debug privilege is requested.
  `enableWrite()` and `WriteProcessMemory` exist in `src/memory.hpp` but no
  code path in this build calls them; the live path never holds a writable
  handle.
- Does not inject a DLL, create a remote thread, install a hook or load a
  driver. No code runs inside the game process.
- Draws its own topmost layered window (`WS_EX_LAYERED | WS_EX_TRANSPARENT`,
  random class and title per run, `SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)`).
  Aim moves the pointer with relative mouse `SendInput`; triggerbot sends
  left-button down/up `SendInput`. No keyboard input is synthesized and neither
  feature reads or injects into another process's input queue.
- Reads and writes `offsets.json` beside the exe, writes `offsets.json.bak`
  during an offsets refresh, and reads or writes `nightfall-profile.txt` for
  profile share. "Copy profile" uses the clipboard; "Paste profile" reads it.
- Network: `api.github.com` for the release lookup, `github.com` for the
  releases/latest fallback redirect and release asset URLs (asset downloads may
  redirect to `*.githubusercontent.com`), all over HTTPS only, and
  `raw.githubusercontent.com` with a `cdn.jsdelivr.net` fallback for the public
  `itsunderscores/Fortnite-Offsets` dump (`--update-offsets`, `--check-offsets`,
  startup refresh). No telemetry, no analytics, no account data sent anywhere.
- Updates: the release feed is checked over HTTPS. The app checks the ECDSA
  P-256 signature of `SHA256SUMS.txt` with a public key built into the exe,
  then the SHA-256 line, the GitHub asset digest, the asset size, the MZ header
  and the staged file on disk before the swap. A missing or bad piece stops the
  update. The highest verified version is stored in `nightfall.exe.state` next
  to the exe and older releases are refused. Stale `nightfall.exe.new`,
  `.old`, `.new.tmp` and `.state.tmp` files are removed at startup.

A report that shows the build reaching any other host, writing outside its own
files, loading a module into the game or touching a process it was not pointed
at is the most useful kind.

## Known gaps

- `nightfall.exe` is an unsigned Windows build. Windows SmartScreen or Defender
  may warn because no code-signing certificate is configured; that is expected,
  not a vulnerability.
- Offsets depend on the game build. After a Fortnite patch the chain can stop
  resolving until `--update-offsets` refreshes `offsets.json`; stale offsets are
  a bug, not a vulnerability.
- The design is an external read-only overlay, and that is all it hides. A
  layered topmost window owned by an unsigned process is visible to an
  anti-cheat's window census (random names only remove fixed strings). The
  `OpenProcess` handle and the read pattern are visible to kernel callbacks,
  ETW and a kernel driver. Humanized aim and trigger timing only change how
  input looks in a capture or a replay; they do not remove the reads and do not
  defeat server-side statistics. Nothing here promises "undetected".

## Scope

Out of scope: Fortnite, Easy Anti-Cheat, Windows, GPU drivers, and reports that
only say the tool was detected or an account was banned. Only the latest release
is supported.

This project has no bug bounty.
