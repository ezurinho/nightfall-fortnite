nightfall 1.3

- Real auto update: `nightfall --update-check` asks GitHub for the latest release; `nightfall --update` downloads nightfall.exe + SHA256SUMS.txt over HTTPS (WinHTTP), verifies SHA-256 with BCrypt, swaps the exe in place (nightfall.exe.old kept) and refreshes offsets.json when the release ships a checksum-verified copy.
- 3280 test checks, 0 failures (adds self-update helpers: release feed parse, version compare, checksum line, plus the 1.2 quick toggle keys and offsets age line).
- Docs: docs/RESEARCH-NOTES.md (external reference survey and roadmap).
