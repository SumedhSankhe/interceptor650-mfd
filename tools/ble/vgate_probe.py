"""Read-only bench probe for the Vgate iCar Pro BLE 4.0 adapter (advertised as IOS-Vlink).

Four subcommands, each appending JSON lines with host UTC timestamps to a private log:

    python tools/ble/vgate_probe.py scan LOG [--seconds 12]
    python tools/ble/vgate_probe.py gatt LOG [--name IOS-Vlink]
    python tools/ble/vgate_probe.py identity LOG [--name IOS-Vlink]
    python tools/ble/vgate_probe.py pids LOG [--name IOS-Vlink] [--mode09-bitmap]

`scan` only listens to advertisements. `gatt` connects, records services, characteristics and
properties, and reads only the Device Information model, firmware, hardware, software and
manufacturer strings (never the serial number). `identity` subscribes to 0x2AF0 and writes only the
adapter-identity commands ATI, AT@1 and ATRV to 0x2AF1. Nothing here sends a reset, a protocol
setting, a calibration or any OBD request; with no ECU attached nothing can reach a vehicle anyway.

`pids` is the one subcommand that talks to an ECU. It sends only the strict allowlist in
`obd_discovery.py` (adapter ATI, AT@1, ATRV, ATE0, ATL0, ATS1, ATH1, ATDP, ATDPN; ECU Mode 01
supported-PID bitmaps and one read of each advertised priority PID; optionally the Mode 09 bitmap
0900), serialized, one request per `>` prompt, and stops on link loss. It never requests the VIN,
reads or clears trouble codes, or changes adapter settings that persist.

Logs contain device addresses: keep them outside the repository. Console output shows only a short
hash of each address.
"""
import argparse
import asyncio
import datetime
import hashlib
import json
import sys

from bleak import BleakClient, BleakScanner

import obd_discovery

SERVICE = "000018f0-0000-1000-8000-00805f9b34fb"
RX = "00002af0-0000-1000-8000-00805f9b34fb"  # adapter to client: notify, indicate
TX = "00002af1-0000-1000-8000-00805f9b34fb"  # client to adapter: write, write without response
IDENTITY = ("ATI", "AT@1", "ATRV")  # answered by the adapter itself
DIS_READ = {"00002a24": "model", "00002a26": "firmware", "00002a27": "hardware", "00002a28": "software",
            "00002a29": "manufacturer"}  # 0x2A25 (serial number) is deliberately excluded


def utc():
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")


def tag(address):
    return hashlib.sha256(address.encode()).hexdigest()[:6]


class Log:
    def __init__(self, path):
        self.f = open(path, "a", encoding="utf-8", newline="\n")

    def __call__(self, **record):
        self.f.write(json.dumps({"utc": utc(), **record}) + "\n")
        self.f.flush()


FIND_TIMEOUT_S = 15


async def find(name, log):
    """Return the named advertiser, or log `not_found` and exit, so an empty search is evidence too."""
    dev = await BleakScanner.find_device_by_name(name, timeout=FIND_TIMEOUT_S)
    if dev is None:
        log(event="not_found", name=name, timeout_s=FIND_TIMEOUT_S)
        sys.exit("%s not found within %d s (is the adapter powered?)" % (name, FIND_TIMEOUT_S))
    return dev


async def scan(a, log):
    seen = {}

    def on_adv(dev, adv):
        seen[dev.address] = dict(name=adv.local_name or dev.name, rssi=adv.rssi, services=sorted(adv.service_uuids),
                                 manufacturer_ids=sorted(adv.manufacturer_data))

    async with BleakScanner(on_adv):
        await asyncio.sleep(a.seconds)
    for address, info in sorted(seen.items(), key=lambda kv: -kv[1]["rssi"]):
        log(event="advertiser", address=address, **info)
        print("%s rssi=%4d name=%r services=%s" % (tag(address), info["rssi"], info["name"], info["services"]))


async def gatt(a, log):
    dev = await find(a.name, log)
    async with BleakClient(dev, timeout=20) as c:
        log(event="connected", address=dev.address, mtu=c.mtu_size)
        print("connected; mtu", c.mtu_size)
        for s in c.services:
            print("service", s.uuid, "-", s.description)
            for ch in s.characteristics:
                log(event="characteristic", service=s.uuid, uuid=ch.uuid, properties=ch.properties,
                    descriptors=[d.uuid for d in ch.descriptors])
                print("   char", ch.uuid, ch.properties)
                field = DIS_READ.get(ch.uuid[:8])
                if field and "read" in ch.properties:
                    value = (await c.read_gatt_char(ch)).decode("utf-8", "replace").strip("\x00")
                    log(event="device_information", field=field, value=value)
                    print("      %s: %s" % (field, value))


async def identity(a, log):
    dev = await find(a.name, log)
    buf, prompt = bytearray(), asyncio.Event()

    def on_rx(_, data):
        log(event="rx", hex=data.hex())
        buf.extend(data)
        if b">" in data:
            prompt.set()

    async with BleakClient(dev, timeout=20) as c:
        log(event="connected", address=dev.address, mtu=c.mtu_size)
        await c.start_notify(RX, on_rx)
        loop = asyncio.get_running_loop()
        for cmd in IDENTITY:
            buf.clear()
            prompt.clear()
            log(event="tx", text=cmd)
            t0 = loop.time()
            await c.write_gatt_char(TX, (cmd + "\r").encode("ascii"), response=True)
            try:
                await asyncio.wait_for(prompt.wait(), 3)
                ms = round((loop.time() - t0) * 1000)
            except asyncio.TimeoutError:
                ms = None
            log(event="reply", command=cmd, text=bytes(buf).decode("ascii", "replace"), ms_to_prompt=ms)
            print("%-6s -> %r (%s)" % (cmd, bytes(buf), "%d ms" % ms if ms is not None else "no prompt in 3 s"))
        await c.stop_notify(RX)


async def pids(a, log):
    dev = await find(a.name, log)
    elm = None

    def on_disconnect(_):
        if elm is not None:
            elm.lost()

    stage = "connect"
    summary = None
    try:
        async with BleakClient(dev, timeout=20, disconnected_callback=on_disconnect) as c:
            log(event="connected", address=dev.address, mtu=c.mtu_size)
            print("connected to %s (address hash %s); mtu %s" % (a.name, tag(dev.address), c.mtu_size))

            async def write(data):
                await c.write_gatt_char(TX, data, response=True)

            elm = obd_discovery.Elm(write, log, grace=a.deadline)
            stage = "subscribe"
            await c.start_notify(RX, lambda _, data: elm.on_notify(data))
            stage = "discovery"
            summary = await obd_discovery.discover(elm, first_deadline=a.first_deadline, deadline=a.deadline,
                                                   mode09=a.mode09_bitmap)
            stage = "unsubscribe/disconnect"
            if not elm.link_lost:
                await c.stop_notify(RX)
    except Exception as e:  # discovery itself always logs its summary; this covers the BLE steps around it
        log(event="ble_error", stage=stage, error=repr(e), summary_logged=summary is not None)
        print("BLE error during %s: %r%s" % (stage, e, "" if summary is not None else " (no summary record)"))
        sys.exit(1)


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("scan")
    s.add_argument("log")
    s.add_argument("--seconds", type=float, default=12.0)
    for name in ("gatt", "identity"):
        s = sub.add_parser(name)
        s.add_argument("log")
        s.add_argument("--name", default="IOS-Vlink")
    s = sub.add_parser("pids", help="read-only Mode 01 supported-PID discovery (ECU attached)")
    s.add_argument("log")
    s.add_argument("--name", default="IOS-Vlink")
    s.add_argument("--first-deadline", type=float, default=8.0, help="seconds to prompt for 0100 (protocol search)")
    s.add_argument("--deadline", type=float, default=2.0, help="seconds to prompt for every other request")
    s.add_argument("--mode09-bitmap", action="store_true", help="also send 0900 (Mode 09 support bitmap only)")
    a = p.parse_args()
    log = Log(a.log)
    log(event="start", command=a.cmd, argv=sys.argv[1:])
    asyncio.run({"scan": scan, "gatt": gatt, "identity": identity, "pids": pids}[a.cmd](a, log))


if __name__ == "__main__":
    main()
