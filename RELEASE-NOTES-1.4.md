nightfall 1.4

- Foreground gate: aim and trigger only act while the Fortnite window is focused; the worker loop also stops reading game memory while the panic key is active (panic = 200 ms sleep, unfocused/idle = 40 ms, active = 6 ms +-1 ms jitter).
- Aim keeps fractional pixels between ticks (PixelAccumulator) instead of rounding them away.
- ESP parity: feet-based boxes (falls back to pelvis), box styles Full / Corners / Filled, BOT / KNOCKED badges.
- Radar 2.0: circular clamp, targets beyond range sit on the rim.
- Camera rotation layout selectable in offsets.json (contiguous old default, spread with RotationB/RotationC).
- 3722 test checks, 0 failures.
