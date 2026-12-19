# Notes for contributors and AI assistants

Read in this order: `README.md` (or `README.zh-TW.md` / `README.en.md`), then `docs/<lang>/architecture.md`, `docs/<lang>/install.md`, `docs/<lang>/benchmarks.md`, and `CONTRIBUTING.md`.

Rules:
1. Never write firmware partitions; never change BootOrder (use one-shot `BootNext`); keep the Windows and Linux fallback entries. Back up the ESP and GPT before touching them.
2. Never commit `config/machine.env`, serial numbers, UUIDs, passwords, keys, private IPs or personal paths.
3. Clean room: Linux / Windows drivers and ACPI tables are specifications only; keep MIT/BSD/APSL headers; GPL stays in separate components; never commit Apple or vendor files.
4. Mark claims as measured / upstream docs / inferred. Every PR carries before/after benchmarks measured as in `docs/<lang>/benchmarks.md`.
5. Docs come in three languages (zh-CN, zh-TW, en); keep them in sync.

## Acer SFA14-11

Maintain `acer/sfa14-11` independently for daily use on the Acer. See [hardware acceptance goals](docs/en/acer-sfa14-11.md). Select upstream changes for specific Acer needs and verify them on this hardware. Neither continuous synchronization nor submitting every change upstream is required.
