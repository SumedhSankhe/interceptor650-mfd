# Fill-up trip counter: host verification

**2027-01-01 · `live` image · no new OBD request · nothing flashed; nothing tested on the board or on the motorcycle**

Design and record format: [research/fill-up-counter.md](../../research/fill-up-counter.md).

## Commands and results

All run on 2027-01-01 on the branch's code commit `813e607`, in Docker (`mfd-idf:dev` for the host tests).

**Counter tests.**

```
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include -Ifirmware/test firmware/test/fillup_test.cpp -o /tmp/t && /tmp/t
```

`fillup_test passed`. It covers integration, gaps and rejected samples; the save rules and the loss bound at a cut; failed reads and writes; confirming, including a cut between the record and the zeroed totals; capacity, the exact bytes of a version 2 record and damaged forms; the riding averages with stale gaps, saved and recorded; the longest tank; the hold, the wheel, the two-step entry with Skip, Cancel and timeout; the text; and the rotation freeze. The `gen3`, `gen3_independent`, `gen3_route`, `gen3_face_independent` and `gen3_nav_independent` tests passed with the same flags.

**CI's C++ step.** The "Build and test C++17 and SVG renderer" step of `.github/workflows/host.yml`, extracted to a script and run in the same image: exit 0.

**Off-board touch check and renders.**

```
tools/render/render.sh OUT_DIR
```

`fillup-touch failures=0`, 15 checks: the hold on another page, a hold lifted early, the page held while a wheel is open, drag and taps on both wheels, Next, Save, Skip, Cancel and the 60 s timeout at each wheel, a press that slides off a button, and a finger that leaves the centre. It drives `fillup_panel.cpp` through LVGL's input path with a scripted pointer and a stand-in for the store; it is not the panel's touch controller. The Tuning and entry scenes report `layout_conflicts=0`.

**Build.**

```
firmware/build.sh live
```

Built. App `v0.3.2-4-g813e60714947-dirty` (the firmware sources are commit `813e607`; only uncommitted documentation made the tree dirty), 2,640,272 bytes in the 3 MiB slot, 16 % free; SHA-256 `06b78b1a16eece7f6dc9f946f72e35bba1669d0e67cbc3dfbb46498ef55af10b`. No warning from the fill-up sources.

## Not verified

- Anything on the board: the hold and wheels under a finger or a glove, how the screen reads, the `obd` task's stack headroom, NVS free space and write time.
- A power cut during a ride or a write. The tests model it with a store that keeps or refuses whole blobs.
- Distance against the bike's trip meter, and the averages against a ride log.
- Flash wear and the rating of the board's flash part: computed in the design record, not measured.
