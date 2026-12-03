# On-bike logging with a MacBook

The board stores no logs: everything it records goes out as text on its USB serial port. Whatever powers the board over USB must also save that text. On the bike, until the power harness exists (#14, #5), that is a MacBook running `session.sh`.

- `session.sh`: one-command capture. It finds the board's `/dev/cu.usbmodem*` port itself, sets up `~/.venvs/mfd-ble` with pyserial 3.5 on first use, writes a new private log under `~/mfd-private/live/`, keeps the Mac awake on power, and never resets the board. If the cable comes loose, logging resumes when it reconnects.
- `summarize.py`: the report afterwards.
  - Boots and errors.
  - The OBD link and its counters.
  - Telemetry by metric.
  - Trouble codes.
  - The ADR-016 battery check (±0.2 V) against the meter readings you noted.
  - The Royal Enfield app link: navigation frames and the clock.

Keep logs, reports and any screen recordings private. They contain routes and device identifiers, and never go in the repository.

## What the log contains

- **Navigation (Royal Enfield app, Tripper pod link):**
  - `POD rx`: every raw 20-byte frame.
  - `POD nav`: the decoded fields, and what the face showed (active, rerouting, arrived, unavailable).
  - `POD state`: connect, disconnect, PIN and clock events.
- **Telemetry (Vgate):**
  - `OBD ev`: oil, intake, voltage and RPM as acquired, with quality.
  - `OBD param`: the slower parameters (speed, throttle, load, timing, fuel trims, status).
  - `OBD dtc`: trouble-code reads.
  - `OBD status`: link health every 5 s (timeouts, reconnects, drops, OBD task stack).
- **Board:** `mfd` lines with heap headroom; boot and error lines.
- **Notes:** `HOST note …`, the lines you type during the session, stamped with the Mac's UTC time.

## Stationary session (lid open)

```sh
git pull
bash tools/bike/session.sh
```

Follow the printed checklist, typing each step as a note:
1. `note key on`
2. `note battery <meter volts> V`, with the key on and the engine off.
3. `note engine start`, then idle about 2 minutes.
4. `note battery <meter volts> V`, with the engine idling.
5. Start a short navigation in the RE app, and swipe through the board's screens.
6. `note engine stop`, then `note key off`.
7. `quit`

Keep the Mac on power with the lid open.

## Riding with the MacBook closed in a bag

On battery, a MacBook sleeps when its lid closes, even with `caffeinate`. Sleep cuts USB power to the board and ends the capture. So switch lid-closed sleep off for the ride, and back on afterwards.

**Before the ride**
1. Plug the board into the Mac and start the capture:

   ```sh
   bash tools/bike/session.sh
   ```

2. Type the opening notes: `note key on`, `note battery <meter volts> V`, and the route plan, for example `note ride: about 20 min, several turns, one roundabout, one deliberate wrong turn`.
3. In a **second Terminal window**, stop the Mac sleeping with the lid closed (it asks for your password):

   ```sh
   sudo pmset -a disablesleep 1
   ```

4. Start the RE app's navigation on the phone, close the lid, and pack the Mac and the board. Both only need to be within Bluetooth range of the Vgate and the phone, which they are anywhere on the bike.

**During the ride**
- Don't look at the board or touch the Mac or phone while riding.
- The board logs every navigation frame and telemetry value on its own.

**After the ride**
1. Open the lid and type the closing notes: what happened, any reroute, `note key off`.
2. Type `quit` in the capture window.
3. **Switch normal sleep back on**:

   ```sh
   sudo pmset -a disablesleep 0
   ```

4. Make the report, using the log path the script printed at the start:

   ```sh
   python3 tools/bike/summarize.py ~/mfd-private/live/<log>.log
   ```

**Check the sleep setting at any time**

```sh
pmset -g | grep -i sleepdisabled
```

- `SleepDisabled 1`: lid-closed sleep is **off**. The Mac stays awake with the lid shut, as needed for the ride.
- `SleepDisabled 0`, or no line at all: normal sleep is **on**. Closing the lid on battery puts the Mac to sleep.

**If you forgot to switch sleep off before the ride:** the Mac slept when the lid closed, which cut the board's power, so the log stops at that moment. Nothing is damaged. When you open the lid, the board powers up again and logging resumes in the same file, with a gap.
- Note it, for example `note lid closed without disablesleep; log gap during ride`.
- Then switch sleep off as in step 3 of "Before the ride" if you are riding again.

**Reset to the original setting** (after the ride, or any time you find `SleepDisabled 1`). The Mac's original state is lid-closed sleep on, `SleepDisabled 0`. This one command puts it back, and changes nothing else:

```sh
sudo pmset -a disablesleep 0
```

Then confirm with `pmset -g | grep -i sleepdisabled`: it should show `SleepDisabled 0`, or no line. A restart does **not** undo `disablesleep 1`; only this command does.

`sudo pmset restoredefaults` also resets it, but it resets **every** power setting (display sleep, battery options and so on) to Apple's defaults, including any you changed yourself. Use it only if you want all of that.

**Cautions**
- **Heat:** a closed Mac that is awake gets warm in a bag. Short rides are fine; avoid insulated bags and hot days, and check the Mac afterwards.
- **Battery:** the Mac powers the board for the whole ride; start with a good charge.
- **Forgetting step 3 of "After the ride"** leaves the Mac unable to sleep with its lid closed until you run it.

## Optional: decoding help

The raw frames are enough to work with, but a note of the route afterwards helps match frames to real maneuvers: where you turned, roundabouts and their exits, any reroute. A screen recording of the RE app gives exact ground truth, but it needs the phone on and mounted, which defeats the point of the Tripper link. Use it only for a one-off decoding ride.
