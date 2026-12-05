# Flash

Needs a 64-bit MinGW `gcc` (`SS_CC` overrides).

1. Headless first: `python static_shock.py flash movie.swf 300 --png frame.png`. Compare the image with the original.
2. Drive input with `FLASH_INPUT="tick:kind:a:b,..."`: kind 0 key (code, down), 1 move, 2 press, 3 release.
3. Trace with `FLASH_DIAG`, `FLASH_TRACE_FROM`, `FLASH_TRACE_N`, `FLASH_TRACE_ALL`.
4. Build: `python static_shock.py native movie.swf --title "Name" --dir <workspace>`. The exe lands in `<workspace>/bin`.

The native build lifts AVM1 scripts to C, snapshots the parsed movie and embeds it compressed. AVM2 movies run in the headless player; do not assume native lifting covers them.

Frame hashes printed by the headless player are the regression reference: record them before a runtime change and compare after it with the same input.

Define `SND_NULL` for silent automated runs.
