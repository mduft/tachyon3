---
applyTo: "src/**"
---
- Build is `-Werror -Wall -Wextra`; keep `make lint` clean.
- Read `docs/guardrails.md` first (early memory, inline asm, test hooks).
- Document new or changed header declarations and types using the surrounding
  Doxygen style. Describe relevant parameters, results, errors, ownership,
  lifetimes, synchronization requirements, and important invariants; update
  the documentation whenever the contract changes.
- Fix bugs with a host test in `tests/host.c` if the code is hardware independent.
- Finish with `make check`.
