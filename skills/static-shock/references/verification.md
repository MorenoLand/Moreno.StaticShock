# Verification

State every claim as observed, inferred or unknown.

| Claim | Evidence required |
|---|---|
| Builds | Compiler exit status and the output file's size and time |
| Starts | A window screenshot or frame from this build |
| Renders correctly | Frame compared with the original at the same input |
| Behaves correctly | Scripted input with recorded hashes or traces, compared with the original |
| Sound works | Logged mixer calls with non-zero volume, or a report from the person listening |
| Lift is correct | `verify`, differential tests in `tests/`, per-function status in `progress` |

Report what was not exercised: later levels, menus, saves, network, long runs.
