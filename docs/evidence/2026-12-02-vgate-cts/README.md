# Vgate and iPhone time bench: parsed evidence (2026-12-02 UTC)

Record: [verification/obd/vgate-cts-bench.md](../../verification/obd/vgate-cts-bench.md).

- `runs.json` holds per-run figures parsed from the private raw board logs, one directory per run, with `judge.py` (copied here as used; it reads only the private logs). It contains no addresses, device names or passkeys.
- Each run is judged over a window in host UTC log stamps. Several windows run past the end of the case, to the start of the next capture, so their counts are larger than the figures quoted in the record, which were taken when each case ended.

| Run | Window (UTC) | Notes |
|---|---|---|
| P0-01 | 06:19:41–06:20:06 | Capture start to the phone link being secured |
| B1-01 | 06:20:06–06:25:40 | Same capture as P0-01 |
| S1-01 | 06:28:37–06:35:20 | Includes idle time after the case. **One 2,010 ms interval at about 06:34:24 is a lost log line, not a lost reading:** the status counters advance by exactly 5 readings per 5 s through it (`v_seq` 225→230, `sent`/`ok` 227→232, 0 timeouts), and the tile shows the live value. The 1 reset counted is the planned reset at capture start |
| S2-01 | 06:35:44–06:39:58 | From the power-on boot. The 894.5 ms interval is the first-reply artifact accepted by the owner |
| A1-01 | 06:39:58–06:43:57 | 1 timeout and 2 adapter-drop lines (the disconnect and the idle state) at the planned power loss. The outage gap is excluded from the interval figures |
| F1-01 | 06:43:57–06:47:50 | 1 phone link drop: iOS ended the half-open link when Bluetooth came back on |
| R1-01 | 06:52:10–06:54:40 | From the power-on boot |
| E1-01 | 06:54:44–07:25:10 | Endurance window |

Field meanings in `runs.json` (`parsed`):

| Field | Meaning |
|---|---|
| `atrv` | Logged `ATRV` readings |
| `frames` / `frames_eq` | Dashboard frames that showed a voltage value / frames equal to the latest logged reading at one decimal |
| `frames_stale` | Frames that showed stale after a reading |
| `gap_ms` | Reply-to-reply intervals while linked |
| `jump_ms` | Checkpoint comparisons of the RTC against phone time |
| `int_free_min` / `dma_largest_min` | Lowest periodic `VGATE mem` samples |
| `bench_free_min` | Lowest free heap on the dashboard ticks |
| Other counters | Counts of the named log events |
