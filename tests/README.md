# Tests

Correctness is measured, not assumed. Put tests here that can run without the original binary
committed:

- unit tests for the runtime (FPU rounding, flag helpers, string ops)
- differential cases with recorded inputs and expected outputs
- replay files for a lifted function, with the original bytes referenced by hash, not stored
- smoke tests for the build and the data image

`python tests/lift_conformance.py` checks the lifter instruction by instruction and needs no original
binary. Each snippet in `lift_cases.py` is assembled, lifted, compiled with `runtime/rt.c` and compared
with Unicorn on random inputs: registers, defined flags, DF, x87 stack depth, XMM registers and memory.
x87 helpers that Unicorn computes inexactly are compared with the processor itself (`hw_fpu.c`). It needs
`pip install capstone unicorn` and the 32-bit MinGW. `--filter`, `--iterations`, `--seed` and
`--verbose` narrow a failure down. Add a case with every lifter change.

Do not commit the original executable, its assets or recorded proprietary content. A test that
needs the original may generate its inputs from a path supplied by `SS_EXE` and skip when it is
absent.

`python tests/flash_determinism.py --swf <file.swf> --input "<tick:type:a:b,...>"` runs a SWF twice in
`bin/flashrun.exe` with the same scripted input and requires the same frame hash and identical PNG bytes. It
skips when no SWF is given.

`python tests/run_wasm_test.py` builds the wasm host and `tests/wasm/host_test.c` with Emscripten and
runs it under Node. It needs emcc (`[wasm].emcc`, `SS_EMCC` or `build/emsdk`) and Node.

`python tests/difftest_cli.py --original <exe> --host <host> --fixtures <dir> --cases <json>`
compares exit code, stdout, stderr and every output file for fixed CLI cases. `tests/diff_corpus.py`
does the same for a folder of inputs. Both run each side in a fresh folder.
