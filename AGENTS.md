# Development guidance

- Treat measurements, hypotheses and verified facts separately. Preserve raw readings and dates in diagnostic records.
- Do not invent pinouts, ECU protocols, PIDs, board features, measured temperatures or electrical limits.
- Keep diagnostic communication read-only. No ECU writes, actuator commands or safety-system modifications.
- Start with exact vendor board documentation and a confirmed revision; avoid speculative PlatformIO configurations.
- Keep telemetry acquisition independent of rendering and logging; include a mock provider and explicit stale/missing state.
- Use explicit units, clear identifiers and testable interfaces. Record validation commands and results; never claim tests passed unless run.
- Preserve original motorcycle instruments and electronics. Use protected power, validated mounting and sealing.
- Keep personal identifiers, VINs, credentials and private information out of this public repository.
- The repository is Apache-2.0 (owner decision, 2026-12-03); attribution and third-party exceptions are in NOTICE. Keep NOTICE current when committing third-party files, and do not change the licence without owner approval.

## Session continuity

- At the start of each agent session, read [docs/PROJECT_STATE.md](docs/PROJECT_STATE.md) and [docs/HANDOFF.md](docs/HANDOFF.md). Reconcile the dated checkpoint against current main, open PRs, issues and the relevant specifications before acting.
- Preserve the current milestone unless the owner authorizes a change. There is no feature freeze (owner, 2026-12-16); older records that mention a hardware-validation freeze are historical, so do not cite one or ask for a freeze exception. Use feature branches and reviewed PRs for implementation. Do not merge implementation PRs without explicit owner approval.
- Getting logs off the board: to download all logs, use the maintenance page's one-tar download over Wi-Fi; fetch single stems one by one only when you know which log you need (owner, 2026-12-16; [docs/log-download.md](docs/log-download.md)).
- Firmware releases follow [docs/releases.md](docs/releases.md). Pushing a release tag, deleting one, and publishing or deleting a GitHub release are owner actions: a pushed tag starts a build whose release becomes public once published. Agents may prepare a release (check the commit, run `firmware/build.sh --version`, verify a draft's files) and report, but do not push tags or publish without the owner's explicit approval for that release.
- Update the checkpoint after merged milestones, material decisions or new blockers; record evidence in the authoritative diagnostic or verification documents. Keep the shared record technical and free of private chat history.

## Documentation ownership

- Keep the root README a stable public-facing project introduction: motivation, intended capabilities, high-level architecture, getting started and links to authoritative documentation. Do not add dated progress updates, current blockers, issue completion summaries, purchase/delivery status or individual test results. Change it only for substantive changes to project scope, architecture, supported usage or onboarding.
- Record current state in docs/PROJECT_STATE.md, next-session workflow in docs/HANDOFF.md, task progress in GitHub issues, milestone dependencies in docs/roadmap.md, engineering decisions in docs/adr/, and raw evidence in diagnostic/verification records. Hardware BOM and component specifications belong in hardware/README.md. Avoid repeating status across unrelated documents.
