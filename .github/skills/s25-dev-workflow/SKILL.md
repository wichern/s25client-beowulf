---
name: s25-dev-workflow
description: Build, test, format and statically validate C++ changes in this repo (s25client / Return To The Roots) the same way CI does. Use whenever code under extras/, libs/, tests/ or external/lib* changes, before considering such a change done, or when asked to format, build, run tests, or run static checks.
user-invocable: true
---

# s25client dev workflow

Recurring engineering tasks for this repo, matching what `.github/workflows/static-analysis.yml`
and `.github/workflows/*.yml` (build+test) enforce in CI. Prefer these over ad-hoc commands so
local results match CI.

## Build

Two build dirs typically exist:
- `build/` — `CMAKE_BUILD_TYPE` empty (NOT Release) → `RTTR_Assert` is **active**. Prefer this for
  development; it catches bugs (asserts) that Release silently ignores.
- `build_Debug/` — `CMAKE_BUILD_TYPE=Debug`.

Incremental build of a single target (fast, only rebuilds what's needed):

```bash
cd build && cmake --build . --target s25Main -j$(nproc)
```

Useful targets: `s25Main` (core lib), `Test_integration` (all integration/unit tests, there is no
separate `Test_simple`), `ai-battle`, `beowulf-battle`, `replay-data-extraction`, `s25client`.

Always rebuild `s25Main` before `Test_integration`/`ai-battle`/`beowulf-battle`/`replay-data-extraction` since
they link against it (a plain `cmake --build . --target <that tool>` already does this).

## Running tests

```bash
cd build/bin && ./Test_integration --run_test=<SuiteName> --log_level=all
```

Run the full suite (no `--run_test`) to check for regressions after touching shared code (e.g.
`GameWorld.cpp`, notification headers) — many suites are skipped automatically ("Test suite X is
skipped because disabled"), that's expected/normal, not a failure.

## Formatting (clang-format v10)

CI's `StyleAndFormatting` job enforces clang-format **v10** on
`extras libs tests external/libendian external/liblobby external/libsiedler2 external/libutil external/mygettext external/s25edit external/s25update`.
Plain `clang-format`/`clang-format-10` is often missing or the wrong version in dev sandboxes, so
use the wrappers below instead of calling clang-format directly:

```bash
tools/dev/format-changed.sh          # format all changed/untracked files in the CI-checked scope
tools/dev/format-changed.sh --check  # like CI: exit 1 and list files that need formatting, no changes
tools/dev/clang-format.sh -i path/to/file.cpp   # format specific file(s) explicitly
```

`tools/dev/clang-format.sh` transparently resolves a real clang-format v10 binary (PATH, then
`~/.local/bin`, then `pip install --user clang-format==10.0.1` as a portable fallback that needs no
root/apt) — never hardcode a path to some unrelated toolchain's clang-format binary.

Run `tools/dev/format-changed.sh` before considering any C/C++ change in this repo finished.

## Static analysis / CI expectations

- Include guards: `find . ... -name '*.h' -print0 | xargs -0 -n1 tools/ci/checkIncludeGuards.sh`
  (headers must start with `#pragma once`, only preceded by comments).
- `tools/ci/staticValidation.sh "$(git rev-parse --show-toplevel)"` also fails on UTF-8 violations
  and buggy `boost::filesystem::canonical(` usage (use `using bfs::canonical; canonical(...)`
  instead on non-Windows).
- SPDX license header required at top of every source file:
  `// SPDX-License-Identifier: GPL-2.0-or-later`.

## When not to use it

- Documentation-only or Python-only changes (`extras/beowulf/**/*.py`) don't need
  clang-format/include-guard checks, just run whatever Python tooling that subproject defines.
