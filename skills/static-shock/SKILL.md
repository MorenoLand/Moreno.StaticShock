---
name: static-shock
description: Statically recompile a 32-bit Windows PE or a Flash SWF into a native executable, with evidence-based verification. Use when asked to port, recompile, lift, rebuild or run an old game or program natively. Not for ordinary source repositories.
---

Toolkit: `{{TOOLKIT}}`. It is source only: never build, run or write output inside it. All work happens in a workspace.

## Start

1. `python "{{TOOLKIT}}/static_shock.py" inspect <target>` reports kind, route and next steps.
2. `python "{{TOOLKIT}}/static_shock.py" init <target> --dir <workspace>` copies the tools and the target and fills `project.toml`.
3. Run every later step from the workspace: `python static_shock.py <step>`.

With the MCP server registered (`python "{{TOOLKIT}}/static_shock.py" mcp`), the same actions are `inspect_target`, `init_workspace` and `run_step`.

## Route

| Route | Read |
|---|---|
| `flash` | [references/flash.md](references/flash.md) |
| `x86` | [references/x86.md](references/x86.md) |
| `unsupported` | Report the kind and architecture. x64, managed and other formats have no backend. |

Before claiming anything works, read [references/verification.md](references/verification.md).

## Rules

- Only software the user owns or may reverse engineer. Never commit the original, its assets or extracted data.
- Correctness first, per function. Never stub, shim or guess to get a build through; record the gap and fix the lifter or runtime.
- Generated files are regenerated, never hand-edited.
- Fixes to the toolkit are made in the toolkit, then copied into the workspace and built there.
- A successful build or an open window is not evidence of behaviour.
