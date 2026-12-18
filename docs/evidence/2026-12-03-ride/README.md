# Raw ride log, 2026-12-03 (owner decision: kept raw in the repository)

The first ride with the unified `live` image: the Vgate OBD client plus the Royal Enfield app's Tripper pod link. This is the board's serial console, captured on a MacBook with `tools/bike/session.sh`; every line is prefixed with the host's UTC time.

| File | Content |
|---|---|
| `20261203T203131Z-bike.log.gz` | gzip of the unmodified log: 10,363,342 B uncompressed, SHA-256 of the uncompressed file `d7243e0b446f10b60d45a58669590119174c8ab6f993a92af3375870a5f4bb88` |

- **Span:** 20:31:32–21:35:29 UTC. The engine ran 20:32:44–21:31:46.
- **Board image:** `e07a1906…`, `live` with the day/night fix and before the PR #93 reconnect fix.
- **Contents:**
  - OBD telemetry at about 1/s, plus 21 other PIDs and trouble-code reads (none found);
  - 1,510 Royal Enfield app pod frames: turns, roundabout exit 1, two reroutes, and the remaining-distance, next-turn and proximity fields;
  - 10 phone-link connections;
  - heap and stack lines;
  - four typed notes (`HOST note …`): battery readings and the ride's start.
- **Analysis:** [verification/phone/tripper-pod.md, "First ride with the unified image"](../../verification/phone/tripper-pod.md#first-ride-with-the-unified-image-2026-12-03).

Read it without unpacking: `gzip -dc docs/evidence/2026-12-03-ride/20261203T203131Z-bike.log.gz | less`.

Report: `gzip -dc docs/evidence/2026-12-03-ride/20261203T203131Z-bike.log.gz > /tmp/ride.log && python3 tools/bike/summarize.py /tmp/ride.log`

The log has no device addresses, VIN or credentials (checked). The owner chose to publish it as is, including a destination name in one note and the ride's timing and route distances.
