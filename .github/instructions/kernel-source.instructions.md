---
applyTo: "src/**"
---
- Build is `-Werror -Wall -Wextra`; keep `make lint` clean.
- Read `docs/guardrails.md` first (early memory, inline asm, test hooks).
- Fix bugs with a host test in `tests/host.c` if the code is hardware independent.
- Finish with `make check`.
