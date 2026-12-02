"""Windows adapter stand-in for the combined-radio diagnostic image (MFD_COEX_BENCH).

Windows is the GATT server the board connects to as central, with the GATT layout of the virtual
VOBD-SIM peer (firmware/virtual/coex_peers.py, class Obd): service uuid(1, 0x0B) with a 'B' data
characteristic (notify), a metric reply characteristic (notify) and a request characteristic
(write, write without response). Windows cannot set the advertised name, so the board matches the
service UUID instead. Payloads are synthetic (tools/ble/frames.py); nothing here is an ELM327
command, an OBD-II PID or an ECU value, and no pairing is used.

Run on its own host: one Windows PC playing both BLE peers couples them (#32). Every line goes to stdout and to the log file, with host UTC timestamps.

    python tools/ble/coex_adapter.py LOG [--rate 5] [--burst 200 --burst-at 30]

The burst runs at most once per process, measured from the start of the subscription current at
that moment; for repeated bursts on fresh boots, start one process per repetition with a new log.

Accounting: the frame sequence restarts at every new subscription, as the board's tracker does at
every connection, and advances even when Windows refuses a notification, so the board's `missing`
count equals tx_fail + burst_fail + loss over the air (as with the virtual peer). The rate loop
never catches up after a stall; skipped slots are counted as `late`.

Stop with Ctrl+C (or Ctrl+Break) for the final summary. Windows cannot deliver SIGTERM to this
process, so a killed process leaves only the periodic `summary` lines.
"""
import argparse
import asyncio
import datetime
import json
import signal
import sys
import time
import uuid

from winrt.windows.devices.bluetooth import BluetoothError
from winrt.windows.devices.bluetooth.genericattributeprofile import (
    GattCharacteristicProperties as Properties, GattLocalCharacteristicParameters,
    GattProtectionLevel, GattServiceProvider, GattServiceProviderAdvertisingParameters,
    GattWriteOption)

import frames
from windows_peer import from_buffer, to_buffer

FRAME = 20  # One notification at the default ATT MTU, as the firmware expects.
MAX_BURST = 500


def coex_uuid(n, svc=0x0B):
    """Same identifiers as UUID(n, svc) in coex_bench.c and uuid() in coex_peers.py."""
    return uuid.UUID(f"0064666D-C05E-C05E-C05E-C05EC0{svc:02X}00{n:02X}")


SERVICE, DATA, RESP, CMD = (coex_uuid(n) for n in (1, 2, 3, 4))


class Adapter:
    def __init__(self, a, log):
        self.a, self.log = a, log
        self.loop = asyncio.get_running_loop()
        self.provider = None
        self.chars = {}
        self.tokens = []
        self.peer_id = None
        self.subscribers = 0  # data-characteristic subscriber count at the last change
        self.sub_tx = 0  # 'B' frames accepted in the current subscription
        self.seq = 0
        self.connected_at = None  # host monotonic time the current subscription began
        self.burst_done = False
        self.stats = dict(tx=0, tx_fail=0, req=0, bad_req=0, reply=0, reply_fail=0, burst=0, burst_fail=0,
                          late=0, subscriptions=0, unsubscriptions=0)

    async def start(self):
        created = await GattServiceProvider.create_async(SERVICE)
        if created.error != BluetoothError.SUCCESS:
            raise RuntimeError("Windows could not create the adapter stand-in service")
        self.provider = created.service_provider
        plain = GattProtectionLevel.PLAIN
        layout = (("data", DATA, Properties.NOTIFY), ("resp", RESP, Properties.NOTIFY),
                  ("cmd", CMD, Properties.WRITE | Properties.WRITE_WITHOUT_RESPONSE))
        for name, ident, properties in layout:
            parameters = GattLocalCharacteristicParameters()
            parameters.characteristic_properties = properties
            parameters.read_protection_level = plain
            parameters.write_protection_level = plain
            made = await self.provider.service.create_characteristic_async(ident, parameters)
            if made.error != BluetoothError.SUCCESS:
                raise RuntimeError("Windows could not create characteristic " + name)
            self.chars[name] = made.characteristic
        cmd = self.chars["cmd"]
        self.tokens.append((cmd.remove_write_requested, cmd.add_write_requested(self._on_write)))
        data = self.chars["data"]
        self.tokens.append((data.remove_subscribed_clients_changed,
                            data.add_subscribed_clients_changed(self._on_subscribers)))
        parameters = GattServiceProviderAdvertisingParameters()
        parameters.is_connectable = True
        parameters.is_discoverable = True
        self.provider.start_advertising_with_parameters(parameters)
        self.log("adapter event=advertising service=%s" % SERVICE)

    def stop(self):
        if self.provider:
            self.provider.stop_advertising()
            for remove, token in self.tokens:
                remove(token)
        self.provider, self.tokens = None, []

    def _on_subscribers(self, sender, args):
        count = len(sender.subscribed_clients)
        self.loop.call_soon_threadsafe(self._subscribers_changed, count)

    def _subscribers_changed(self, count):
        previous, self.subscribers = self.subscribers, count
        if count > previous:
            # A new subscription, including a board that rebooted and reconnected while Windows still
            # holds its old link (the count rises without passing through 0). Restart the sequence, as
            # the board resets its tracker per connection, and notify the newest subscriber.
            if self.connected_at is not None:
                self.log("adapter event=replaced tx=%d last_seq=%d" % (self.sub_tx, self.seq))
            self.connected_at = time.monotonic()
            self.seq = self.sub_tx = 0
            self.stats["subscriptions"] += 1
            self.log("adapter event=subscribed n=%d subscribers=%d" % (self.stats["subscriptions"], count))
        elif not count and self.connected_at is not None:
            self.connected_at = None
            self.stats["unsubscriptions"] += 1
            self.log("adapter event=unsubscribed n=%d tx=%d last_seq=%d" % (
                self.stats["unsubscriptions"], self.sub_tx, self.seq))
        elif count < previous:
            self.log("adapter event=subscriber_removed subscribers=%d" % count)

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
        data = from_buffer(request.value)
        if request.option == GattWriteOption.WRITE_WITH_RESPONSE:
            request.respond()
        self.stats["req"] += 1
        parsed = frames.metric_parse_request(data)
        if parsed is None:
            self.stats["bad_req"] += 1
            if self.stats["bad_req"] <= 10:
                self.log("adapter event=bad_request len=%d" % len(data))
            return
        for chunk in frames.chunks(frames.metric_response(*parsed), FRAME):
            if not await self.notify("resp", chunk):
                self.stats["reply_fail"] += 1
                return
        self.stats["reply"] += 1

    async def notify(self, name, value):
        item = self.chars.get(name)
        clients = list(item.subscribed_clients) if item else []
        if not clients:
            return False
        # Windows can keep a departed subscriber with the same device id as the live one; address the
        # newest client of the peer seen last (windows_peer.py uses the same filter).
        current = [c for c in clients if c.session.device_id.id == self.peer_id] or clients
        result = await item.notify_value_for_subscribed_client_async(to_buffer(value), current[-1])
        return result.status == 0

    async def send_data(self):
        self.seq += 1
        ok = await self.notify("data", frames.build("B", self.seq, FRAME))
        self.sub_tx += ok
        return ok

    async def run(self):
        period = 1.0 / self.a.rate
        next_at = time.monotonic()
        while True:
            next_at += period
            await asyncio.sleep(max(0.0, next_at - time.monotonic()))
            lag = time.monotonic() - next_at
            if lag > period:
                # Behind schedule (a slow notify under load): skip the missed slots, never catch up.
                skipped = int(lag / period)
                self.stats["late"] += skipped
                next_at += skipped * period
            if self.connected_at is None:
                next_at = time.monotonic()
                continue
            since = time.monotonic() - self.connected_at
            if self.a.burst and not self.burst_done and since >= self.a.burst_at:
                self.burst_done = True
                self.log("adapter fault=burst frames=%d since_subscribe_s=%.1f" % (self.a.burst, since))
                begin = time.monotonic()
                for _ in range(self.a.burst):
                    ok = await self.send_data()
                    self.stats["burst" if ok else "burst_fail"] += 1
                self.log("adapter fault=burst_done accepted=%d refused=%d queue_s=%.3f" % (
                    self.stats["burst"], self.stats["burst_fail"], time.monotonic() - begin))
                next_at = time.monotonic()
                continue
            ok = await self.send_data()
            self.stats["tx" if ok else "tx_fail"] += 1

    def summary(self, label):
        self.log("adapter %s %s" % (label, json.dumps(self.stats, sort_keys=True)))


async def main(a):
    out = open(a.log, "x", encoding="utf-8", newline="\n")

    def log(text):
        if out.closed:  # a WinRT callback that arrives during shutdown
            return
        stamp = datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")
        line = "%s %s" % (stamp, text)
        print(line, flush=True)
        out.write(line + "\n")
        out.flush()

    log("adapter start rate_hz=%s burst=%d burst_at_s=%s argv=%s" % (a.rate, a.burst, a.burst_at, sys.argv[1:]))
    adapter = Adapter(a, log)
    reporter = asyncio.create_task(report(adapter, a.report_every))
    try:
        await adapter.start()
        await adapter.run()
    finally:
        reporter.cancel()
        adapter.summary("summary final")
        adapter.stop()
        out.close()


async def report(adapter, every):
    while True:
        await asyncio.sleep(every)
        adapter.summary("summary")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("log", help="new log file (must not exist)")
    p.add_argument("--rate", type=float, default=5.0, help="'B' notifications per second while subscribed")
    p.add_argument("--burst", type=int, default=0, help="frames in one bounded burst (0: none)")
    p.add_argument("--burst-at", type=float, default=30.0, help="seconds after the start of the current subscription")
    p.add_argument("--report-every", type=float, default=10.0)
    args = p.parse_args()
    if not 0 <= args.burst <= MAX_BURST:
        p.error("bursts are bounded to %d frames" % MAX_BURST)
    if args.rate <= 0:
        p.error("--rate must be positive")
    signal.signal(signal.SIGBREAK, signal.default_int_handler)
    try:
        asyncio.run(main(args))
    except KeyboardInterrupt:
        pass
