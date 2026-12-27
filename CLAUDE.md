# For Claude

Read [docs/README.md](docs/README.md) (which document is for what), then [docs/WORKFLOW.md](docs/WORKFLOW.md) before changing anything and [docs/TODO.md](docs/TODO.md) for what is pending.

- Commit on `robustboot-mainline-7.4`, never on `main`. Release, tag and publish only when the owner says so.
- A mistake can destroy a phone: WORKFLOW.md, "What must never happen on a phone". Always name the phone with `-s <serial>`; ask before restarting it.
- `tools/check-devices.sh` must say ALL OK. Generic code names no phone; every button does the real thing.
- Say what was tried and what was not. Correct a document in the same change that makes it untrue.
- Public repository: no serial numbers, addresses, Wi-Fi names, keys, logs, firmware.
