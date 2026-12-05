"""Read-only OBD-II Mode 01 discovery over an ELM327 byte transport (no BLE dependency).

This module holds everything `vgate_probe.py pids` needs except the radio: the command allowlist,
notification reassembly, ELM reply parsing, supported-PID bitmap and value decoding, and the
serialized discovery sequence. The transport is injected as an async `write(bytes)` callable plus
`Elm.on_notify` / `Elm.lost`, so the whole sequence runs offline against a scripted fake adapter.

Read-only by construction: `require_allowed` admits only the exact strings in `ADAPTER_COMMANDS`
and `ECU_COMMANDS`, and `Elm.transact` calls it before anything is written. Nothing stores adapter
settings (no ATSP/ATTP/ATZ/ATWS/ATCV/ATPP). Besides Mode 01 the allowlist holds the optional Mode 09
supported-PID bitmap `0900`, the Mode 09 calibration ID `0904` and CVN `0906`, and the read-only trouble-code
services 03, 07 and 0A. Only the firmware table uses the last three groups except `0900` (`discover` sends only that,
and only with --mode09-bitmap). VIN (`0902`), every other Mode 09 PID, DTC clear (04), freeze frame (02xx), Mode 08,
2F, 31, 3B and every write, routine or actuator service are refused.

Decoding formulas are the standard SAE J1979 Mode 01 definitions (as summarised in
docs/research/phase-2-ecu.md and the public "OBD-II PIDs" tables); A, B are the payload bytes after
the service and PID bytes.
"""
import asyncio
import re

# --- allowlist ------------------------------------------------------------------------------------

ADAPTER_COMMANDS = ("ATI", "AT@1", "ATRV", "ATE0", "ATL0", "ATS1", "ATH1", "ATDP", "ATDPN")
BITMAP_BASES = (0x00, 0x20, 0x40, 0x60, 0x80, 0xA0, 0xC0)


def _celsius(p):
    return p[0] - 40


def _percent(p):
    return round(p[0] * 100 / 255, 1)


def _trim(p):
    return round((p[0] - 128) * 100 / 128, 1)


# pid: (name, unit, accepted payload lengths, decode(payload bytes) -> number). Order = request order.
PRIORITY = {
    0x0C: ("engine_rpm", "rpm", (2,), lambda p: (256 * p[0] + p[1]) / 4),
    0x5C: ("engine_oil_temperature", "degC", (1,), _celsius),
    0x0F: ("intake_air_temperature", "degC", (1,), _celsius),
    0x42: ("control_module_voltage", "V", (2,), lambda p: (256 * p[0] + p[1]) / 1000),
    0x05: ("engine_coolant_temperature", "degC", (1,), _celsius),
    0x0B: ("intake_manifold_absolute_pressure", "kPa", (1,), lambda p: p[0]),
    0x11: ("throttle_position", "%", (1,), _percent),
    0x0D: ("vehicle_speed", "km/h", (1,), lambda p: p[0]),
    0x04: ("calculated_engine_load", "%", (1,), _percent),
    0x0E: ("timing_advance", "deg before TDC", (1,), lambda p: p[0] / 2 - 64),
    0x06: ("short_term_fuel_trim_bank1", "%", (1, 2), _trim),  # B (bank 3) not decoded
    0x07: ("long_term_fuel_trim_bank1", "%", (1, 2), _trim),
    0x2F: ("fuel_tank_level", "%", (1,), _percent),
    0x1F: ("run_time_since_engine_start", "s", (2,), lambda p: 256 * p[0] + p[1]),
}

# Further Mode 01 PIDs the firmware can poll (firmware/include/mfd/obd_parameters.hpp). They are allowlisted so the
# C++ and Python tables stay the same set, but `discover` never requests them: its request sequence is `PRIORITY`
# only. Numeric ones are decoded here with the same formulas as the firmware (shared vectors in tools/obd/values.tsv).
# 0101, 0103, 0112 and 011C are bitfield or enumerated PIDs. Only the firmware decodes those.
EXTENDED = {
    0x08: ("short_term_fuel_trim_bank2", "%", (1, 2), _trim),  # B (bank 4) not decoded
    0x09: ("long_term_fuel_trim_bank2", "%", (1, 2), _trim),
    0x21: ("distance_traveled_with_mil_on", "km", (2,), lambda p: 256 * p[0] + p[1]),
}
UNDECODED_PIDS = (0x01, 0x03, 0x12, 0x1C)

# Read-only trouble-code services: stored (03), pending (07) and permanent (0A). Allowlisted for the firmware table
# only. `discover` never sends them and this module cannot parse their multi-frame replies. Never 04 (clear) or 02.
DTC_COMMANDS = ("03", "07", "0A")

MODE09_BITMAP = "0900"
# Calibration ID and CVN (issue #127): allowlisted for the firmware table only. Never 0902 (VIN).
MODE09_INFO = ("0904", "0906")
ECU_COMMANDS = tuple(["01%02X" % b for b in BITMAP_BASES] + ["01%02X" % p for p in PRIORITY] + [MODE09_BITMAP] +
                     list(MODE09_INFO) +
                     ["01%02X" % p for p in tuple(EXTENDED) + UNDECODED_PIDS] + list(DTC_COMMANDS))
_ALLOWED = frozenset(ADAPTER_COMMANDS + ECU_COMMANDS)


class Refused(ValueError):
    """A command outside the read-only allowlist was requested; nothing was sent."""


def require_allowed(command):
    """Return `command` unchanged if it is exactly an allowlisted string, else raise Refused."""
    if not isinstance(command, str) or command not in _ALLOWED:
        raise Refused("refused (not in the read-only allowlist): %r" % (command,))
    return command


# --- reassembly and parsing -----------------------------------------------------------------------

class Assembler:
    """Accumulate arbitrary notification chunks until the ELM `>` prompt, in a bounded buffer."""

    LIMIT = 4096

    def __init__(self):
        self.buf = bytearray()
        self.prompt = False
        self.overflow = False

    def feed(self, chunk):
        if self.prompt:
            return True  # bytes after the prompt belong to nothing; the caller logs raw rx anyway
        room = self.LIMIT - len(self.buf)
        if len(chunk) > room:
            self.overflow = True
        self.buf.extend(chunk[:room])
        if b">" in chunk:
            self.prompt = True
        return self.prompt

    def text(self):
        return bytes(self.buf).decode("ascii", "replace").split(">", 1)[0]


STATUS_PREFIXES = ("SEARCHING", "BUS INIT")
ERRORS = ("NO DATA", "?", "CAN ERROR", "BUS ERROR", "BUS BUSY", "DATA ERROR", "FB ERROR", "LV RESET",
          "STOPPED", "UNABLE TO CONNECT", "BUFFER FULL", "ACT ALERT", "<RX ERROR", "<DATA ERROR")
_HEX_LINE = re.compile(r"^[0-9A-F]{2,3}( [0-9A-F]{2})+$")


def _is_error(line):
    return line in ERRORS or re.match(r"^ERR\d\d", line) is not None or (
        line.startswith("BUS INIT") and "ERROR" in line)


def parse_frame(line, service, pid, headers=True):
    """Split one ELM hex line into responder header and payload, validated against the request."""
    tokens = line.split()
    frame = {"raw": line, "header": None}
    try:
        if not headers:
            data = tokens
        elif len(tokens[0]) == 3 or (len(tokens) >= 6 and tokens[0] == "18" and tokens[1] in ("DA", "DB")):
            # ISO 15765-4 CAN: 11-bit "7E8 06 41 00 ..." or 29-bit "18 DA F1 10 06 41 00 ..."
            split = 1 if len(tokens[0]) == 3 else 4
            frame["header"] = "".join(tokens[:split])
            pci = int(tokens[split], 16)
            if pci >> 4 != 0:
                return dict(frame, status="malformed", reason="not a CAN single frame (PCI %02X)" % pci)
            data = tokens[split + 1:split + 1 + (pci & 0x0F)]
            if len(data) != pci & 0x0F:
                return dict(frame, status="malformed", reason="frame shorter than its PCI length")
        else:
            # J1850 / ISO 9141-2 / ISO 14230-4: three header bytes, data, one check byte (not verified)
            if len(tokens) < 5:
                return dict(frame, status="malformed", reason="too short for header + data + check byte")
            frame["header"] = "".join(tokens[:3])
            frame["check_byte"] = tokens[-1]
            data = tokens[3:-1]
        data = [int(t, 16) for t in data]
    except (IndexError, ValueError):
        return dict(frame, status="malformed", reason="unparseable")
    # A negative response names the rejected service. It answers this request only if that is the requested one;
    # otherwise it falls through to "does not answer" below.
    if len(data) >= 3 and data[0] == 0x7F and data[1] == service:
        return dict(frame, status="negative", reason="negative response to service %02X, code %02X" % (
            data[1], data[2]))
    if len(data) < 2 or data[0] != service + 0x40 or data[1] != pid:
        return dict(frame, status="malformed", reason="does not answer service %02X PID %02X" % (service, pid))
    return dict(frame, status="ok", payload=bytes(data[2:]).hex().upper())


def parse_reply(command, text, headers=True):
    """Classify every line of one reply (text before the prompt)."""
    reply = {"command": command, "lines": [], "echo": False, "status_lines": [], "errors": [], "answer": [],
             "frames": [], "unrecognized": []}
    ecu = not command.startswith("AT")
    for line in (l.strip() for l in re.split(r"[\r\n]+", text)):
        if not line:
            continue
        reply["lines"].append(line)
        if line.replace(" ", "") == command:
            reply["echo"] = True
        elif _is_error(line):
            reply["errors"].append(line)
        elif line.startswith(STATUS_PREFIXES):
            reply["status_lines"].append(line)
        elif not ecu:
            reply["answer"].append(line)
        elif _HEX_LINE.match(line):
            reply["frames"].append(parse_frame(line, int(command[:2], 16), int(command[2:4], 16), headers))
        else:
            reply["unrecognized"].append(line)
    return reply


def decode_bitmap(base, payload_hex):
    """Supported PIDs from a 4-byte bitmap (MSB = base+1). Returns (pids, next_range_supported)."""
    payload = bytes.fromhex(payload_hex)
    if len(payload) != 4:
        raise ValueError("bitmap payload must be 4 bytes, got %d" % len(payload))
    bits = int.from_bytes(payload, "big")
    pids = [base + i + 1 for i in range(32) if bits & (1 << (31 - i))]
    return pids, (base + 0x20) in pids


def decode_value(pid, payload_hex):
    """Decode a priority PID payload; returns dict(value, unit) or raises ValueError if malformed."""
    name, unit, lengths, fn = {**PRIORITY, **EXTENDED}[pid]
    payload = bytes.fromhex(payload_hex)
    if len(payload) not in lengths:
        raise ValueError("%s expects %s payload bytes, got %d" % (name, "/".join(map(str, lengths)), len(payload)))
    return {"value": fn(payload), "unit": unit}


# --- serialized transactions ----------------------------------------------------------------------

class LinkLost(Exception):
    pass


class TransportError(Exception):
    """The BLE write itself failed (GATT error, adapter gone) without a reported disconnect."""


class Desync(Exception):
    """No prompt even after the grace period; further requests would be unsafe to interpret."""


class Elm:
    def __init__(self, write, log, grace=2.0):
        self.write = write  # async callable taking bytes
        self.log = log  # callable(**record)
        self.grace = grace
        self.headers = False
        self.link_lost = False
        self._asm = None
        self._prompt = asyncio.Event()

    def on_notify(self, data):
        self.log(event="rx", hex=bytes(data).hex())
        if self._asm is not None and self._asm.feed(bytes(data)):
            self._prompt.set()

    def lost(self):
        self.link_lost = True
        self.log(event="link_lost")
        self._prompt.set()

    async def transact(self, command, deadline):
        require_allowed(command)  # before any byte is written
        if self.link_lost:
            raise LinkLost()
        loop = asyncio.get_running_loop()
        asm = self._asm = Assembler()
        self._prompt.clear()
        self.log(event="tx", text=command, deadline_s=deadline)
        t0 = loop.time()
        try:
            await self.write((command + "\r").encode("ascii"))
        except Exception as e:  # bleak and the OS raise their own types here
            self._asm = None
            self.log(event="write_failed", command=command, error=repr(e))
            if self.link_lost:
                raise LinkLost()
            raise TransportError("write of %s failed: %r" % (command, e))
        timed_out = desync = False
        try:
            await asyncio.wait_for(self._prompt.wait(), deadline)
        except asyncio.TimeoutError:
            timed_out = True
            try:  # invalidate, and wait (without sending) for a bounded return to the prompt
                await asyncio.wait_for(self._prompt.wait(), self.grace)
            except asyncio.TimeoutError:
                desync = True
        ms = round((loop.time() - t0) * 1000)
        self._asm = None
        if self.link_lost:
            raise LinkLost()
        reply = parse_reply(command, asm.text(), self.headers)
        reply.update(timed_out=timed_out, prompt=asm.prompt, overflow=asm.overflow,
                     ms_to_prompt=ms if asm.prompt else None)
        reply["valid"] = valid(reply)
        self.log(event="reply", **reply)
        if desync:
            raise Desync(command)
        return reply


def valid(reply):
    """Only a reply that reached its prompt within the deadline, without overflow, is evidence."""
    return bool(reply["prompt"] and not reply["timed_out"] and not reply["overflow"])


def outcome(reply):
    """One word for a whole reply: ok, timeout, no_data, error, malformed or empty."""
    if reply["timed_out"] or reply["overflow"]:
        return "timeout" if reply["timed_out"] else "malformed"
    if any(f["status"] == "ok" for f in reply["frames"]) or (reply["answer"] and not reply["errors"]):
        return "ok"
    if "NO DATA" in reply["errors"]:
        return "no_data"
    if reply["errors"]:
        return "error"
    if reply["frames"] or reply["unrecognized"]:
        return "malformed"
    return "empty"


# --- discovery sequence ---------------------------------------------------------------------------

SETUP_COMMANDS = ("ATE0", "ATL0", "ATS1", "ATH1")  # all required, so responders can be told apart


async def discover(elm, first_deadline=8.0, deadline=2.0, mode09=False, show=print):
    """Run the read-only discovery once and return a summary dict (also logged as event=summary)."""
    s = {"adapter": {}, "setup": {}, "protocol": {}, "bitmaps": {}, "responders": {}, "priority": {},
         "mode09": None, "stopped": None, "last_command": None}

    async def ask(cmd, wait):
        s["last_command"] = cmd
        r = await elm.transact(cmd, wait)
        show("%-6s %-9s %s%s" % (cmd, outcome(r), " | ".join(r["lines"]) or "-",
                                  "  (%d ms)" % r["ms_to_prompt"] if r["ms_to_prompt"] is not None else ""))
        return r

    try:
        for cmd in ("ATI", "AT@1"):
            s["adapter"][cmd] = _answer(await ask(cmd, deadline))
        s["adapter"]["ATRV_adapter_input_start"] = _answer(await ask("ATRV", deadline))
        for cmd in SETUP_COMMANDS:
            r = await ask(cmd, deadline)
            ok = valid(r) and "OK" in r["answer"]
            s["setup"][cmd] = {"ok": ok, "outcome": outcome(r), "lines": r["lines"]}
            if not ok:
                s["stopped"] = ("%s not acknowledged (%s: %s); response formatting and headers are unconfirmed, "
                                "so responders could not be told apart. No ECU request was sent."
                                % (cmd, outcome(r), " | ".join(r["lines"]) or "no lines"))
                return _finish(elm, s, show)
        elm.headers = True

        r = await ask("0100", first_deadline)
        s["bitmaps"]["0100"] = rec = _record_bitmap(s, 0x00, r)
        ecu_valid = rec["accepted"] > 0  # at least one correctly decoded four-byte bitmap
        for cmd in ("ATDP", "ATDPN"):
            s["protocol"][cmd] = _answer(await ask(cmd, deadline))
        s["protocol"]["after_valid_ecu_reply"] = ecu_valid
        if not ecu_valid:
            s["stopped"] = "no correctly decoded 0100 bitmap (%s)" % rec["outcome"]
            return _finish(elm, s, show)

        for base in BITMAP_BASES[1:]:
            if not any(base in v["supported"] for v in s["responders"].values()):
                break
            cmd = "01%02X" % base
            r = await ask(cmd, deadline)
            s["bitmaps"][cmd] = rec = _record_bitmap(s, base, r)
            if rec["accepted"] == 0:
                break

        for pid in PRIORITY:
            s["priority"]["01%02X" % pid] = await _read_priority(s, pid, ask, deadline)

        if mode09:
            s["mode09"] = _mode09(await ask(MODE09_BITMAP, deadline))

        s["adapter"]["ATRV_adapter_input_end"] = _answer(await ask("ATRV", deadline))
    except LinkLost:
        s["stopped"] = "BLE link lost during %s" % s["last_command"]
    except TransportError as e:
        s["stopped"] = "BLE transport error: %s" % e
    except Desync as e:
        s["stopped"] = "no prompt after %s; adapter not resynchronised" % e
    except Exception as e:  # anything unexpected still ends with a summary record
        s["stopped"] = "unexpected error during %s: %r" % (s["last_command"], e)
    return _finish(elm, s, show)


def _answer(reply):
    """Adapter answer lines, or why they were invalidated (a late answer is never reported as fresh)."""
    if valid(reply):
        return reply["answer"]
    return {"invalidated": outcome(reply), "raw_lines": reply["lines"]}


def _record_bitmap(s, base, reply):
    rec = {"outcome": outcome(reply), "accepted": 0, "by_responder": {}}
    if not valid(reply):
        # Kept for diagnosis only: never adds supported PIDs or steers later requests.
        rec.update(invalidated=True, raw_lines=reply["lines"])
        return rec
    for f in reply["frames"]:
        header = f["header"] or "-"
        if f["status"] != "ok":
            rec["by_responder"][header] = {"status": f["status"], "reason": f.get("reason"), "raw": f["raw"]}
            continue
        try:
            pids, _ = decode_bitmap(base, f["payload"])
        except ValueError as e:
            rec["by_responder"][header] = {"status": "malformed", "reason": str(e), "raw": f["raw"]}
            continue
        rec["by_responder"][header] = {"status": "ok", "bitmap": f["payload"]}
        rec["accepted"] += 1
        resp = s["responders"].setdefault(header, {"supported": [], "bitmaps_read": []})
        resp["supported"] = sorted(set(resp["supported"]) | set(pids))
        resp["bitmaps_read"].append("01%02X" % base)
    if rec["accepted"] == 0 and rec["outcome"] == "ok":
        rec["outcome"] = "malformed"  # frames answered the PID but none carried a decodable bitmap
    return rec


def _mode09(reply):
    rec = {"outcome": outcome(reply), "supported_by_responder": {}}
    if not valid(reply):
        rec.update(invalidated=True, raw_lines=reply["lines"])
        return rec
    for f in reply["frames"]:
        if f["status"] != "ok":
            continue
        try:
            pids, _ = decode_bitmap(0, f["payload"])
        except ValueError:
            continue
        rec["supported_by_responder"][f["header"] or "-"] = ["09%02X" % p for p in pids]
    return rec


async def _read_priority(s, pid, ask, deadline):
    name, unit, _, _ = PRIORITY[pid]
    base = "01%02X" % ((pid - 1) // 32 * 32)
    advertised = [h for h, v in s["responders"].items() if pid in v["supported"]]
    rec = {"name": name, "unit": unit, "advertised_by": advertised}
    if not advertised:
        read = any(base in v["bitmaps_read"] for v in s["responders"].values())
        rec["status"] = "unsupported" if read else "range_not_read"
        return rec
    r = await ask("01%02X" % pid, deadline)
    rec["status"] = outcome(r)
    if r["errors"]:
        rec["errors"] = r["errors"]
    if not valid(r):
        rec.update(invalidated=True, raw_lines=r["lines"])  # no value accepted from this reply
        return rec
    rec["values"] = {}
    for f in r["frames"]:
        header = f["header"] or "-"
        if f["status"] != "ok":
            rec["values"][header] = {"status": f["status"], "reason": f.get("reason"), "raw": f["raw"]}
            continue
        try:
            rec["values"][header] = dict(status="ok", payload=f["payload"], **decode_value(pid, f["payload"]))
        except ValueError as e:
            rec["values"][header] = {"status": "malformed", "reason": str(e), "raw": f["raw"]}
    if rec["status"] == "ok" and not any(v["status"] == "ok" for v in rec["values"].values()):
        rec["status"] = "malformed"
    return rec


def _finish(elm, s, show):
    s["responders"] = {h: {"supported": ["01%02X" % p for p in v["supported"]], "bitmaps_read": v["bitmaps_read"]}
                       for h, v in s["responders"].items()}
    elm.log(event="summary", **s)
    show("")
    for h, v in s["responders"].items():
        show("responder %s supports %s" % (h, " ".join(v["supported"])))
    for cmd, rec in s["priority"].items():
        vals = ", ".join("%s=%s %s" % (h, v.get("value", v["status"]), v.get("unit", ""))
                         for h, v in rec.get("values", {}).items())
        show("%s %-34s %-14s %s" % (cmd, rec["name"], rec["status"], vals))
    show("ATRV (adapter input, not ECU): %s -> %s" % (
        s["adapter"].get("ATRV_adapter_input_start"), s["adapter"].get("ATRV_adapter_input_end")))
    if s["stopped"]:
        show("stopped: %s" % s["stopped"])
    return s
