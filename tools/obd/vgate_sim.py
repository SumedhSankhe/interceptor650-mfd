"""Bench stand-in for the Vgate iCar Pro BLE adapter (service 0x18F0), for the Waveshare board's live image.

The board (firmware/waveshare, live image) finds the adapter by its advertised service 0x18F0, subscribes to
0x2AF0 (notify) and writes CR-terminated ELM327-style commands to 0x2AF1. This script is the other side of
that link on a Windows PC, so the board can run OBD acquisition at the desk without the motorcycle.

Replies copy the bench record (docs/verification/obd/vgate-bench.md) and the ride log's reply format
(tools/obd/reconstructed-64.tsv): the echo (until ATE0), then the reply, then the "\\r\\r>" prompt, with
headers (7E8 ...) after ATH1. Only the commands in firmware/include/mfd/obd.hpp (wire_requests) are answered, plus
"?" for anything else. Forbidden writes (ATZ, ATSP, ATWS, ATCV, ATPP, Mode 04) always get "?".

Mode 09 (issue #127): 0900, 0904 (calibration ID) and 0906 (CVN) are answered in the SAE J1979 layout with
made-up values (SYNTHETIC: no Mode 09 reply from the bike had been captured when this was written, so the real
ECU's format is unknown). The CALID is multi-frame, as the adapter prints it with headers on; 0902 (VIN) and every
other Mode 09 PID get "?". With --no-mode09 the three get "NO DATA", which is what the firmware had seen of 0900
on the bike's adapter before it ever asked.

Values are not real measurements from this adapter. Each polled PID is a normally distributed sample
around a mean and standard deviation derived from the committed 2026-12-03 ride log (see --derive). Each
second one new sample is drawn, smoothed into the previous value, so readings change slowly. Nothing here
models an ECU, a fault, a bus error or a protocol search.

Windows only: winrt advertises the service and serves the GATT characteristics, as tools/ble/coex_adapter.py
does. Windows cannot set the advertised name, so the board matches the service UUID. No pairing is used.

    python tools/obd/vgate_sim.py [--log LOG] [--seed N]    run until Ctrl+C (LOG must not exist)
    python tools/obd/vgate_sim.py --stats                   print the parameter table and exit
    python tools/obd/vgate_sim.py --derive LOG_OR_GZ        print the table derived from a ride log and exit
    python tools/obd/vgate_sim.py --uds-test-data           also answer service 0x22 with SYNTHETIC test data

Bike status scenarios (SYNTHETIC; the bike has never reported a trouble code, and nothing here models an ECU):
    --stored P0133,P0171      Mode 03 lists these codes and 0101 counts them; --pending and --permanent for 07 and 0A
    --mil-on                  0101 reports the warning light on (with --mil-after S: only from S seconds after start,
                              and the stored codes appear at the same moment, to exercise the firmware's re-read)
    --no-data 0101,0A         these commands answer NO DATA (the bike's permanent-code reply on 2026-12-03 was NO DATA)
    --fuel-status 2100        the 0103 payload; 2100 is the bike's own reply at the start of the 2026-12-10 ride
Without them the replies are as before: light off, no codes in any service, 0103 = 0200.

    --fixed 0D=0,0C=1100      hold these PIDs (hex) at fixed values instead of the drawn samples, e.g. a stopped bike
                              at idle for the stopped-only gestures (maintenance entry, phone pairing, #123); SYNTHETIC

--uds-test-data is for the #130 identifier scanner (docs/research/did-scanner.md). The identifiers and values it
serves (SYNTHETIC_DIDS) are made up for tests. They are NOT identifiers or values from the motorcycle, and nothing in
them was learned from any ECU. Without the flag service 0x22 gets "?", as before.

Every request and reply goes to stdout and to --log with host UTC timestamps.
"""
import argparse
import asyncio
import datetime
import gzip
import math
import random
import re
import statistics
import sys
import uuid
from collections import Counter, namedtuple
from pathlib import Path

SERVICE = uuid.UUID("000018f0-0000-1000-8000-00805f9b34fb")
RX = uuid.UUID("00002af0-0000-1000-8000-00805f9b34fb")  # adapter to board: notify
TX = uuid.UUID("00002af1-0000-1000-8000-00805f9b34fb")  # board to adapter: write
ECU = "7E8"  # the single responder seen on the bike (bench record, 2026-12-02)
CR = "\r"
PROMPT = "\r\r>"
REPLY_DELAY_S = 0.04  # the bench adapter answered 34-46 ms after the write
ALPHA = 0.8  # AR(1) smoothing per one-second sample; the stationary sd stays at the table's sd
MAX_LOG_CHARS = 2000

Param = namedtuple("Param", "name unit mean sd lo hi")

# Derived with `python tools/obd/vgate_sim.py --derive <ride log>` from the 2026-12-03 ride (valid readings only).
# mean, sd, lo, hi are in `unit`; lo and hi are the observed minimum and maximum, used as clamps.
PARAMS = {  # Mode 01 PID -> Param
    0x0C: Param("engine_rpm", "rpm", 2116.24, 923.96, 0.00, 5073.50),  # n=716
    0x0D: Param("vehicle_speed", "km/h", 20.05, 20.59, 0.00, 102.00),  # n=716
    0x5C: Param("engine_oil_temperature", "degC", 91.14, 23.23, 17.00, 122.00),  # n=716
    0x0F: Param("intake_air_temperature", "degC", 24.34, 3.57, 18.00, 30.00),  # n=716
    0x0B: Param("intake_manifold_pressure", "kPa", 60.20, 14.83, 32.00, 101.00),  # n=716
    0x11: Param("throttle_position", "%", 18.98, 5.04, 15.69, 44.31),  # n=716
    0x04: Param("engine_load", "%", 21.97, 9.88, 0.00, 63.14),  # n=715
    0x0E: Param("timing_advance", "deg", 21.76, 10.36, 0.00, 42.50),  # n=716
    0x06: Param("short_term_fuel_trim_b1", "%", -1.29, 2.41, -10.16, 5.47),  # n=715
    0x07: Param("long_term_fuel_trim_b1", "%", 0.78, 0.00, 0.78, 0.78),  # n=715
    0x08: Param("short_term_fuel_trim_b2", "%", -0.38, 3.17, -10.94, 8.59),  # n=715
    0x09: Param("long_term_fuel_trim_b2", "%", -2.34, 0.00, -2.34, -2.34),  # n=716
}
# The adapter's battery reading (ATRV, raw: no correction). Unit V, one decimal on the wire.
ADAPTER_VOLTAGE = Param("adapter_voltage", "V", 13.03, 0.25, 10.70, 13.60)  # n=716

# Support bitmaps, copied from tools/obd/reconstructed-64.tsv (the same on all three bike reads).
BITMAPS = {0x00: "B7BEC011", 0x20: "80000001", 0x40: "00000010"}

# Mode 01 payloads for PIDs the firmware polls but whose values are status words, not measurements. Each is the
# most common valid payload in the 2026-12-03 ride log (--derive prints the counts).
STATIC = {0x01: "00446C00", 0x03: "0200", 0x12: "00", 0x1C: "24", 0x21: "0000"}

# The firmware's wire_requests (firmware/include/mfd/obd.hpp), without the trailing CR. The test checks this list.
WIRE_REQUESTS = [
    "ATI", "AT@1", "ATRV", "ATE0", "ATL0", "ATS1", "ATH1", "ATDP", "ATDPN",
    "0100", "0120", "0140", "0160", "0180", "01A0", "01C0", "010C", "015C", "010F", "0142", "0105", "010B",
    "0111", "010D", "0104", "010E", "0106", "0107", "012F", "011F", "0900",
    "0101", "0103", "0108", "0109", "0112", "011C", "0121", "03", "07", "0A", "0904", "0906",
]
AT_TEXT = {"ATI": "ELM327 v2.3", "AT@1": "OBDII to RS232 Interpreter",
           "ATDP": "AUTO, ISO 15765-4 (CAN 11/500)", "ATDPN": "A6"}
AT_SETUP = ("ATE0", "ATL0", "ATS1", "ATH1")
FORBIDDEN_PREFIXES = ("ATZ", "ATSP", "ATTP", "ATWS", "ATCV", "ATPP", "04")
DTC_REPLY = {"03": 0x43, "07": 0x47, "0A": 0x4A}

# Mode 09, SYNTHETIC (see the module docstring). 0900 advertises 0904 and 0906 only (bits 04 and 06). The CALID is
# one 16-byte item after the number-of-data-items byte, so the message is 19 bytes and goes out as a first frame and two
# consecutive frames. The CVN is one 4-byte item. Neither value is a real calibration.
MODE09_COMMANDS = ("0900", "0904", "0906")
MODE09_BITMAP = bytes.fromhex("14000000")
MODE09_CALID = b"SIMULATED-CAL-00"
MODE09_CVN = bytes.fromhex("53494D30")

# SYNTHETIC service 0x22 test data for the identifier scanner (--uds-test-data). Made up: none of these identifiers is
# known to exist on the motorcycle and none of the values was read from an ECU. 0x0102 is a "switch" the test can flip
# (Simulator.switch), 0x1005 a slow counter, the others are constants (one long enough for a multi-frame reply).
SYNTHETIC_DIDS = {
    0xF187: bytes.fromhex("5359 4E54 4845 5449 43"),  # ASCII "SYNTHETIC"
    0xF1A0: bytes(range(0x10, 0x1E)),                  # 14 bytes: needs first and consecutive frames
    0x0102: None,                                      # one byte, 00 or 01, from Simulator.switch
    0x1005: None,                                      # two bytes, a counter from Simulator.counter
}
# Identifiers that would identify a bike (the scanner never asks; a request for one is refused here too).
IDENTIFYING_DIDS = (0xF18B, 0xF18C, 0xF190, 0xF198, 0xF199, 0xF19D)
NRC_OUT_OF_RANGE = 0x31
# SYNTHETIC answers for the other read-only services the scanner tries (--uds-test-data), also made up: service 0x21
# (one local identifier, 0x5A), Mode 06 (test id 0x00 only) and Mode 09 items 02 and 0A. The "VIN" is not a VIN.
SYNTHETIC_LOCAL = {0x5A: bytes([0x11, 0x22, 0x33])}
SYNTHETIC_VIN = b"SYNTHETIC0000001X"        # 17 characters, not a real VIN
SYNTHETIC_ECU_NAME = b"SYNTHETIC-ECU".ljust(20, bytes([0]))

# SAE J1979 encodings: pid -> (bytes, physical -> raw, raw -> physical). Same formulas as obd.hpp decode().
CODEC = {
    0x0C: (2, lambda v: v * 4, lambda r: r / 4),
    0x0D: (1, lambda v: v, lambda r: r),
    0x5C: (1, lambda v: v + 40, lambda r: r - 40),
    0x0F: (1, lambda v: v + 40, lambda r: r - 40),
    0x0B: (1, lambda v: v, lambda r: r),
    0x11: (1, lambda v: v * 255 / 100, lambda r: r * 100 / 255),
    0x04: (1, lambda v: v * 255 / 100, lambda r: r * 100 / 255),
    0x0E: (1, lambda v: (v + 64) * 2, lambda r: r / 2 - 64),
    0x06: (1, lambda v: v * 128 / 100 + 128, lambda r: (r - 128) * 100 / 128),
    0x07: (1, lambda v: v * 128 / 100 + 128, lambda r: (r - 128) * 100 / 128),
    0x08: (1, lambda v: v * 128 / 100 + 128, lambda r: (r - 128) * 100 / 128),
    0x09: (1, lambda v: v * 128 / 100 + 128, lambda r: (r - 128) * 100 / 128),
}


def encode(pid, value):
    """Physical value -> payload bytes (after the 41 and PID bytes), clamped to the field's range."""
    size, to_raw, _ = CODEC[pid]
    raw = min(max(round(to_raw(value)), 0), 256 ** size - 1)
    return raw.to_bytes(size, "big")


def decode(pid, payload):
    """Payload bytes -> physical value, using the same formula as the firmware."""
    _, _, from_raw = CODEC[pid]
    return from_raw(int.from_bytes(payload, "big"))


def supported_pids():
    """PIDs whose bit is set in the support bitmaps."""
    found = set()
    for base, hexbits in BITMAPS.items():
        bits = int(hexbits, 16)
        for i in range(32):
            if (bits >> (31 - i)) & 1:
                found.add(base + i + 1)
    return found


def _ar1(rng, x, p):
    """One smoothed sample: pulls toward the mean, keeps the stationary sd, clamped to the observed range."""
    noise = rng.gauss(0.0, 1.0)
    y = p.mean + ALPHA * (x - p.mean) + math.sqrt(1 - ALPHA ** 2) * p.sd * noise
    return min(max(y, p.lo), p.hi)


def encode_dtc(code):
    """'P0133' -> the two SAE J2012 bytes (P/C/B/U in bits 7-6, first digit 0-3 in bits 5-4, three hex digits)."""
    if not re.fullmatch("[PCBU][0-3][0-9A-F]{3}", code):
        raise ValueError("not a trouble code: %r" % code)
    a = ("PCBU".index(code[0]) << 6) | (int(code[1]) << 4) | int(code[2], 16)
    return [a, int(code[3:], 16)]


class Status:
    """SYNTHETIC bike status for the bench (see the module docstring). Codes per service, the warning light, the
    moment both appear, commands that answer NO DATA and the 0103 payload."""

    def __init__(self, stored=(), pending=(), permanent=(), mil=False, after_s=0, no_data=(), fuel="0200"):
        for code in (*stored, *pending, *permanent):
            encode_dtc(code)
        if len(stored) > 0x7F:
            raise ValueError("0101 counts at most 127 codes")
        bytes.fromhex(fuel)
        if len(fuel) != 4:
            raise ValueError("0103 carries two bytes")
        self.codes = {"03": list(stored), "07": list(pending), "0A": list(permanent)}
        self.mil, self.after_s, self.no_data, self.fuel = mil, after_s, {c.upper() for c in no_data}, fuel.upper()


class Simulator:
    """The adapter's reply logic. No BLE here, so tests can drive it directly."""

    def __init__(self, seed, mode09=True, uds=False, status=None, fixed=None):
        self.seed = seed
        self.fixed = dict(fixed or {})  # pid -> value held instead of the drawn samples (--fixed)
        self.mode09 = mode09
        self.uds = uds            # answer service 0x22 with SYNTHETIC_DIDS
        self.uds_awake = True     # False: the ECU is silent (ignition off) for 0x22 and Mode 01
        self.switch = 0           # SYNTHETIC identifier 0x0102
        self.counter = 0          # SYNTHETIC identifier 0x1005, advanced by step()
        self.rng = random.Random(seed)
        self.values = {pid: p.mean for pid, p in PARAMS.items()}
        self.values.update(self.fixed)
        self.volts = ADAPTER_VOLTAGE.mean
        self.echo = True
        self.headers = False
        self.answerable = supported_pids()
        self.status = status or Status()
        self.elapsed_s = 0        # seconds of step(): the --mil-after clock

    def step(self):
        """Draw the next one-second sample for every value (call once per second)."""
        self.counter = (self.counter + 1) & 0xFFFF
        self.elapsed_s += 1
        for pid, p in PARAMS.items():
            self.values[pid] = _ar1(self.rng, self.values[pid], p)
        self.values.update(self.fixed)  # drawn above anyway, so the other values' sequence is the same as without
        self.volts = _ar1(self.rng, self.volts, ADAPTER_VOLTAGE)

    def respond(self, line):
        """Chunks the adapter notifies for one command line (without its CR): echo if on, then reply and prompt."""
        cmd = "".join(line.split()).upper()
        chunks = [line + CR] if self.echo else []
        chunks.append(self._reply(cmd) + PROMPT)
        return chunks

    def _reply(self, cmd):
        if cmd.startswith(FORBIDDEN_PREFIXES):
            return "?"
        if cmd.startswith("AT"):
            return self._at(cmd)
        if self.uds and re.fullmatch("22[0-9A-F]{4}", cmd):
            return self._uds(int(cmd[2:], 16))
        if self.uds and (re.fullmatch("(21|06)[0-9A-F]{2}", cmd) or cmd in ("0902", "090A")):
            return self._other(cmd)
        if self.uds and not self.uds_awake and cmd in WIRE_REQUESTS:
            return "NO DATA"
        if cmd not in WIRE_REQUESTS:
            return "?"
        if cmd in self.status.no_data:
            return "NO DATA"
        if cmd in MODE09_COMMANDS:
            return self._mode09(cmd)
        if cmd in DTC_REPLY:
            codes = self._codes(cmd)
            data = [DTC_REPLY[cmd], len(codes)]
            for code in codes:
                data += encode_dtc(code)
            return self._frame(data)
        if cmd == "0101" and 0x01 in self.answerable:
            first = (0x80 if self.status.mil and self._fault_now() else 0) | len(self._codes("03"))
            return self._frame([0x41, 0x01, first] + list(bytes.fromhex(STATIC[0x01][2:])))
        if cmd == "0103" and 0x03 in self.answerable:
            return self._frame([0x41, 0x03] + list(bytes.fromhex(self.status.fuel)))
        if cmd in ("0100", "0120", "0140"):
            base = int(cmd[2:], 16)
            return self._frame([0x41, base] + list(bytes.fromhex(BITMAPS[base])))
        if re.fullmatch("01[0-9A-F]{2}", cmd):
            pid = int(cmd[2:], 16)
            if pid in self.answerable:
                if pid in PARAMS:
                    return self._frame([0x41, pid] + list(encode(pid, self.values[pid])))
                if pid in STATIC:
                    return self._frame([0x41, pid] + list(bytes.fromhex(STATIC[pid])))
        return "NO DATA"  # on the list, but this adapter has no reply for it on the bike

    def _fault_now(self):
        return self.elapsed_s >= self.status.after_s

    def _codes(self, cmd):
        """The codes a service lists now. With --mil-after the stored codes appear with the light."""
        if cmd == "03" and not self._fault_now():
            return []
        return self.status.codes[cmd]

    def _mode09(self, cmd):
        """SYNTHETIC J1979 reply. The headers-off numbered-line format is not modelled (the firmware sets ATH1 first)."""
        if not self.mode09 or not self.headers:
            return "NO DATA"
        if cmd == "0900":
            return self._isotp([0x49, 0x00] + list(MODE09_BITMAP))
        if cmd == "0904":
            return self._isotp([0x49, 0x04, 0x01] + list(MODE09_CALID))
        return self._isotp([0x49, 0x06, 0x01] + list(MODE09_CVN))

    def _isotp(self, msg):
        """One ISO 15765-2 message as the adapter prints it with headers on: a single frame, or a first frame and
        consecutive frames padded with zero bytes. The flow-control frame is the adapter's own and is not printed."""
        if len(msg) <= 7:
            return "%s %02X %s" % (ECU, len(msg), " ".join("%02X" % b for b in msg))
        lines = ["%s 1%X %02X %s" % (ECU, len(msg) >> 8, len(msg) & 0xFF, " ".join("%02X" % b for b in msg[:6]))]
        sn = 1
        for i in range(6, len(msg), 7):
            chunk = msg[i:i + 7]
            chunk = chunk + [0] * (7 - len(chunk))
            lines.append("%s 2%X %s" % (ECU, sn, " ".join("%02X" % b for b in chunk)))
            sn = (sn + 1) & 15
        return CR.join(lines)

    def _other(self, cmd):
        """SYNTHETIC answers for 0x21, Mode 06 and Mode 09 items 02 and 0A; silence when the ECU is asleep."""
        if not self.uds_awake or not self.headers:
            return "NO DATA"
        if cmd == "0902":
            return self._isotp([0x49, 0x02, 0x01] + list(SYNTHETIC_VIN))
        if cmd == "090A":
            return self._isotp([0x49, 0x0A, 0x01] + list(SYNTHETIC_ECU_NAME))
        ident = int(cmd[2:], 16)
        if cmd.startswith("21"):
            if ident in SYNTHETIC_LOCAL:
                return self._isotp([0x61, ident] + list(SYNTHETIC_LOCAL[ident]))
            return self._isotp([0x7F, 0x21, 0x11])
        if ident == 0x00:
            return self._isotp([0x46, 0x00, 0xC0, 0x00, 0x00, 0x00])
        return "NO DATA"

    def _uds(self, did):
        """Service 0x22 with SYNTHETIC data: positive for SYNTHETIC_DIDS, 7F 22 31 for the rest, silence when asleep."""
        if did in IDENTIFYING_DIDS:
            return "?"  # the scanner never sends these; neither does this simulator answer them
        if not self.uds_awake:
            return "NO DATA"
        if did == 0x0102:
            return self._frame([0x62, did >> 8, did & 255, self.switch])
        if did == 0x1005:
            return self._frame([0x62, did >> 8, did & 255, self.counter >> 8, self.counter & 255])
        if did in SYNTHETIC_DIDS:
            return self._frame([0x62, did >> 8, did & 255] + list(SYNTHETIC_DIDS[did]))
        return self._frame([0x7F, 0x22, NRC_OUT_OF_RANGE])

    def _at(self, cmd):
        if self.uds and cmd in ("ATSH7E0", "ATSH7DF"):
            return "OK"
        if cmd == "ATRV":
            return "%.1fV" % self.volts
        if cmd in AT_TEXT:
            return AT_TEXT[cmd]
        if cmd in AT_SETUP:
            if cmd == "ATE0":
                self.echo = False
            elif cmd == "ATH1":
                self.headers = True
            return "OK"  # ATL0 and ATS1 are accepted; line feeds and spaces stay as the bench record shows
        return "?"

    def _frame(self, data):
        if len(data) > 7 and self.headers:  # ISO 15765-2 first frame and consecutive frames, as the adapter prints them
            lines = ["%s %02X %02X %s" % (ECU, 0x10 | len(data) >> 8, len(data) & 255,
                                         " ".join("%02X" % b for b in data[:6]))]
            for n, at in enumerate(range(6, len(data), 7), 1):
                chunk = data[at:at + 7]
                chunk = chunk + [0] * (7 - len(chunk))
                lines.append("%s %02X %s" % (ECU, 0x20 | n & 15, " ".join("%02X" % b for b in chunk)))
            return "\r".join(lines)
        body = " ".join("%02X" % b for b in data)
        if self.headers:
            return "%s %02X %s" % (ECU, len(data), body)
        return body


def _winrt():
    """Import the winrt bindings only when the BLE server starts (tests run without them)."""
    from winrt.windows.devices.bluetooth import BluetoothError
    from winrt.windows.devices.bluetooth.genericattributeprofile import (
        GattCharacteristicProperties as Properties, GattLocalCharacteristicParameters,
        GattProtectionLevel, GattServiceProvider, GattServiceProviderAdvertisingParameters,
        GattWriteOption)
    from winrt.windows.storage.streams import DataReader, DataWriter
    return dict(BluetoothError=BluetoothError, Properties=Properties, Parameters=GattLocalCharacteristicParameters,
                Protection=GattProtectionLevel, Provider=GattServiceProvider,
                AdvParameters=GattServiceProviderAdvertisingParameters, WriteOption=GattWriteOption,
                DataReader=DataReader, DataWriter=DataWriter)


class Adapter:
    """GATT server: 0x2AF1 takes commands, 0x2AF0 notifies replies. Modelled on tools/ble/coex_adapter.py."""

    def __init__(self, sim, log):
        self.sim, self.log = sim, log
        self.loop = asyncio.get_running_loop()
        self.w = _winrt()
        self.provider = None
        self.chars = {}
        self.tokens = []
        self.pending = ""
        self.peer_id = None
        self.subscribers = 0
        self.advertising = False

    async def start(self, advertise=True):
        w = self.w
        created = await w["Provider"].create_async(SERVICE)
        if created.error != w["BluetoothError"].SUCCESS:
            raise RuntimeError("Windows could not create the adapter stand-in service")
        self.provider = created.service_provider
        plain = w["Protection"].PLAIN
        layout = (("rx", RX, w["Properties"].NOTIFY),
                  ("tx", TX, w["Properties"].WRITE | w["Properties"].WRITE_WITHOUT_RESPONSE))
        for name, ident, properties in layout:
            parameters = w["Parameters"]()
            parameters.characteristic_properties = properties
            parameters.read_protection_level = plain
            parameters.write_protection_level = plain
            made = await self.provider.service.create_characteristic_async(ident, parameters)
            if made.error != w["BluetoothError"].SUCCESS:
                raise RuntimeError("Windows could not create characteristic " + name)
            self.chars[name] = made.characteristic
        tx = self.chars["tx"]
        self.tokens.append((tx.remove_write_requested, tx.add_write_requested(self._on_write)))
        rx = self.chars["rx"]
        self.tokens.append((rx.remove_subscribed_clients_changed,
                            rx.add_subscribed_clients_changed(self._on_subscribers)))
        self.log("adapter event=service_ready")
        if advertise:
            self.advertise()

    def advertise(self):
        parameters = self.w["AdvParameters"]()
        parameters.is_connectable = True
        parameters.is_discoverable = True
        if not self.advertising:
            self.provider.start_advertising_with_parameters(parameters)
            self.advertising = True
        self.log("adapter event=advertising service=%s" % SERVICE)

    def quiet(self):
        if self.advertising:  # Windows refuses StopAdvertising on a service that is not advertising
            self.provider.stop_advertising()
            self.advertising = False
        self.log("adapter event=advertising_stopped")

    def stop(self):
        if self.provider:
            self.quiet()
            for remove, token in self.tokens:
                remove(token)
        self.provider, self.tokens = None, []

    def _on_subscribers(self, sender, args):
        count = len(sender.subscribed_clients)
        self.loop.call_soon_threadsafe(self._subscribers_changed, count)

    def _subscribers_changed(self, count):
        previous, self.subscribers = self.subscribers, count
        if count > previous:
            self.log("adapter event=subscribed subscribers=%d" % count)
        elif count < previous:
            self.log("adapter event=unsubscribed subscribers=%d" % count)

    def _on_write(self, sender, args):
        deferral = args.get_deferral()

        async def run():
            try:
                await self._write(args)
            finally:
                deferral.complete()
        asyncio.run_coroutine_threadsafe(run(), self.loop)

    async def _write(self, args):
        request = await args.get_request_async()
        if request is None:
            return
        self.peer_id = args.session.device_id.id
        data = self._from_buffer(request.value)
        if request.option == self.w["WriteOption"].WRITE_WITH_RESPONSE:
            request.respond()
        text = self.pending + data.decode("ascii", "replace")
        *lines, self.pending = text.split(CR)
        for line in lines:
            if not line.strip():
                continue
            self.log("board request=%s" % line.strip()[:MAX_LOG_CHARS])
            chunks = self.sim.respond(line.strip())
            await asyncio.sleep(REPLY_DELAY_S)
            for chunk in chunks:
                self.log("adapter reply=%s" % repr(chunk)[1:-1][:MAX_LOG_CHARS])
                if not await self.notify(chunk):
                    self.log("adapter event=notify_refused")
                    break

    async def notify(self, text):
        item = self.chars.get("rx")
        clients = list(item.subscribed_clients) if item else []
        if not clients:
            return False
        # Windows can keep a departed subscriber with the same device id; address the newest client of the peer.
        current = [c for c in clients if c.session.device_id.id == self.peer_id] or clients
        result = await item.notify_value_for_subscribed_client_async(self._to_buffer(text.encode("ascii")),
                                                                     current[-1])
        return result.status == 0

    def _to_buffer(self, data):
        writer = self.w["DataWriter"]()
        writer.write_bytes(data)
        return writer.detach_buffer()

    def _from_buffer(self, buffer):
        reader = self.w["DataReader"].from_buffer(buffer)
        data = bytearray(reader.unconsumed_buffer_length)
        if data:
            reader.read_bytes(data)
        return bytes(data)


def print_table(stream=sys.stdout):
    print("%-6s %-26s %-6s %10s %10s %10s %10s" % ("pid", "name", "unit", "mean", "sd", "lo", "hi"), file=stream)
    for pid, p in PARAMS.items():
        print("0x%02X   %-26s %-6s %10.2f %10.2f %10.2f %10.2f" % (pid, p.name, p.unit, p.mean, p.sd, p.lo, p.hi),
              file=stream)
    p = ADAPTER_VOLTAGE
    print("ATRV   %-26s %-6s %10.2f %10.2f %10.2f %10.2f" % (p.name, p.unit, p.mean, p.sd, p.lo, p.hi), file=stream)


SUM_RE = re.compile(r"OBD sum pid=01([0-9A-F]{2}) name=\S+ q=valid .*? raw=([0-9A-F]+)(?=\s|$)")
VOLT_RE = re.compile(r"OBD reading m=voltage_raw q=valid src=adapter v=([0-9.]+)")


def _sd(xs):
    return statistics.stdev(xs) if len(xs) > 1 else 0.0


def derive(path):
    """Print the parameter table from a ride log (plain or .gz): valid OBD sums and adapter voltage readings."""
    opener = gzip.open if str(path).endswith(".gz") else open
    values = {pid: [] for pid in PARAMS}
    statics = {pid: Counter() for pid in STATIC}
    volts = []
    with opener(path, "rt", encoding="utf-8", errors="replace") as log:
        for line in log:
            m = SUM_RE.search(line)
            if m:
                pid = int(m.group(1), 16)
                payload = bytes.fromhex(m.group(2).replace(" ", ""))
                if pid in PARAMS:
                    values[pid].append(decode(pid, payload[: CODEC[pid][0]]))
                elif pid in STATIC:
                    statics[pid][m.group(2)] += 1
                continue
            m = VOLT_RE.search(line)
            if m:
                volts.append(float(m.group(1)))
    print("# derived from %s" % Path(path).name)
    for pid, p in PARAMS.items():
        xs = values[pid]
        if not xs:
            print("# no valid samples for 01%02X: keep the table's values" % pid)
            continue
        print("    0x%02X: Param(\"%s\", \"%s\", %.2f, %.2f, %.2f, %.2f),  # n=%d" % (
            pid, p.name, p.unit, statistics.fmean(xs), _sd(xs), min(xs), max(xs), len(xs)))
    print("ADAPTER_VOLTAGE = Param(\"adapter_voltage\", \"V\", %.2f, %.2f, %.2f, %.2f)  # n=%d" % (
        statistics.fmean(volts), _sd(volts), min(volts), max(volts), len(volts)))
    for pid, counts in statics.items():
        print("# static 01%02X: %s" % (pid, ", ".join("%s x%d" % kv for kv in counts.most_common(3))))


def stamp():
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")


async def ticker(sim):
    while True:
        await asyncio.sleep(1.0)
        sim.step()


def parse_fixed(text):
    """--fixed "0D=0,0C=1100" -> {0x0D: 0.0, 0x0C: 1100.0}; only PIDs the simulator draws."""
    fixed = {}
    for item in (text or "").split(","):
        if not item.strip():
            continue
        pid_text, _, value = item.partition("=")
        pid = int(pid_text.strip(), 16)
        if pid not in PARAMS:
            raise ValueError("--fixed: PID %02X is not a drawn value" % pid)
        fixed[pid] = float(value)
    return fixed


async def main(args):
    out = open(args.log, "x", encoding="utf-8", newline="\n") if args.log else None

    def log(text):
        line = "%s %s" % (stamp(), text)
        print(line, flush=True)
        if out:
            out.write(line + "\n")
            out.flush()

    seed = args.seed if args.seed is not None else random.SystemRandom().randrange(2 ** 32)
    split = lambda text: [c.strip().upper() for c in text.split(",") if c.strip()] if text else []
    status = Status(stored=split(args.stored), pending=split(args.pending), permanent=split(args.permanent),
                    mil=args.mil_on, after_s=args.mil_after, no_data=split(args.no_data), fuel=args.fuel_status)
    sim = Simulator(seed, mode09=not args.no_mode09, uds=args.uds_test_data, status=status,
                    fixed=parse_fixed(args.fixed))
    log("sim start seed=%d argv=%s" % (seed, sys.argv[1:]))
    adapter = Adapter(sim, log)
    tick = asyncio.create_task(ticker(sim))
    try:
        await adapter.start(advertise=not args.advertise_on_stdin)
        if args.advertise_on_stdin:
            # The GATT service is built once; stdin lines "adv" and "stop" switch its advertising, so one process
            # serves a whole bench run (tools/ble/order_bench.py, #126). Windows held the service creation back
            # while it had a link of its own to the board, and kept a killed process's service registered, so
            # restarting the simulator per boot did not work. End of input ends the simulator.
            loop = asyncio.get_running_loop()
            while True:
                line = await loop.run_in_executor(None, sys.stdin.readline)
                if not line:
                    break
                if line.strip() == "adv":
                    adapter.advertise()
                elif line.strip() == "stop":
                    adapter.quiet()
        else:
            await asyncio.Event().wait()  # loop until Ctrl+C
    finally:
        tick.cancel()
        adapter.stop()
        log("sim stop")
        if out:
            out.close()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--log", help="new log file (must not exist)")
    p.add_argument("--seed", type=int, help="random seed (default: chosen and logged at start)")
    p.add_argument("--no-mode09", action="store_true", help="answer 0900, 0904 and 0906 with NO DATA")
    p.add_argument("--advertise-on-stdin", action="store_true",
                   help="build the service, then advertise on stdin \"adv\" and stop on \"stop\" (tools/ble/order_bench.py)")

    p.add_argument("--uds-test-data", action="store_true",
                   help="answer service 0x22 with SYNTHETIC test data (not the bike's identifiers)")
    p.add_argument("--stored", help="SYNTHETIC stored codes for Mode 03 and the 0101 count, e.g. P0133,P0171")
    p.add_argument("--pending", help="SYNTHETIC pending codes for Mode 07")
    p.add_argument("--permanent", help="SYNTHETIC permanent codes for Mode 0A")
    p.add_argument("--mil-on", action="store_true", help="0101 reports the warning light on")
    p.add_argument("--mil-after", type=int, default=0, metavar="S",
                   help="the light and the stored codes appear S seconds after start (default 0: from the start)")
    p.add_argument("--no-data", help="commands that answer NO DATA, e.g. 0101,0A")
    p.add_argument("--fuel-status", default="0200", metavar="HEX",
                   help="the 0103 payload, two bytes (default 0200; 2100 is the bike's 2026-12-10 reply)")
    p.add_argument("--fixed", metavar="PID=V,...", help="hold these PIDs (hex) at fixed values, e.g. 0D=0,0C=1100")
    p.add_argument("--stats", action="store_true", help="print the parameter table and exit")
    p.add_argument("--derive", metavar="LOG", help="print the parameter table derived from a ride log and exit")
    args = p.parse_args()
    if args.stats:
        print_table()
        sys.exit(0)
    if args.derive:
        derive(args.derive)
        sys.exit(0)
    try:
        asyncio.run(main(args))
    except KeyboardInterrupt:
        pass
