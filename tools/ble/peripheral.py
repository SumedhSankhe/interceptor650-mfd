"""Qualify the board as a BLE peripheral against a Windows GATT client stand-in."""
import argparse
import asyncio
import time

import frames
from board import BleBoard
from checks import (new_passkey, require_clean, require_tracker, session_uuids, timing_text,
                    tracker_text)
from windows_peer import GattClient, now_us

DWELL = 68
ENDURANCE = 655


class Bench:
    def __init__(self, board, smoke):
        self.board, self.smoke = board, smoke
        self.uuids = session_uuids()
        self.client = GattClient(self.uuids, board.note)
        self.info_size = 20

    async def cmd(self, text, success=True, timeout=20):
        return await self.board.run(self.board.cmd, text, success, timeout)

    async def batch(self, text, expect=True):
        return await self.board.run(self.board.batch, text, expect)

    async def status(self):
        return await self.board.run(self.board.result, "status", "status")

    async def dwell(self, seconds=DWELL):
        await asyncio.sleep(3 if self.smoke else seconds)

    def phase(self, name):
        self.board.phase = name

    async def link(self, fresh, pin_for_board=None):
        """Find the advertiser, pair when asked, connect, and require an authenticated link."""
        seconds, rssi = await self.client.find()
        self.board.note("host_found=1 host_scan_ms=%d rssi=%d" % (seconds * 1000, rssi))
        if fresh:
            pin = new_passkey()
            await self.cmd("key " + (pin_for_board or pin))
            status = await self.client.pair(pin)
            if pin_for_board:
                return status
            if status != "PAIRED":
                raise RuntimeError("Windows did not complete authenticated pairing")
        seconds = await self.client.connect()
        self.board.note("host_connected=1 host_connect_ms=%d host_mtu=%d" % (
            seconds * 1000, self.client.client.mtu_size))
        await self.client.subscribe()
        # A protected read makes Windows restore encryption from the bond before the check.
        await self.client.read()
        secured = await self.status()
        if (secured["enc"], secured["auth"]) != ("1", "1"):
            raise RuntimeError("link is not authenticated")
        return "PAIRED"

    async def unlink(self):
        """Client departure; the board must resume advertising without a command."""
        self.board.drain()
        begin = time.monotonic()
        await self.client.disconnect()
        restarted = await self.board.run(self.board.expect, "advertising", 20)
        if (restarted["advertising"], restarted["autonomous"]) != ("1", "1"):
            raise RuntimeError("advertising did not resume")
        self.board.note("host_departed=1 host_release_ms=%d" % ((time.monotonic() - begin) * 1000))

    def host_received(self, kind=None, count=None):
        trackers = self.client.take()
        for name, tracker in sorted(trackers.items()):
            self.board.note(tracker_text(name, tracker))
        if kind:
            require_tracker(trackers, kind, count)
        return trackers

    async def board_received(self, kind, count=None):
        await asyncio.sleep(0.5)
        return require_clean(await self.board.run(self.board.stats), kind, count)

    async def drained(self, kind, count):
        """Wait, bounded, until the board has received `count` frames or delivery stalls."""
        seen, idle = -1, 0
        while idle < 10:
            await asyncio.sleep(0.5)
            entry = (await self.board.run(self.board.stats)).get(kind, {"count": 0})
            idle = idle + 1 if entry["count"] == seen else 0
            seen = entry["count"]
            if seen >= count:
                break
        return seen

    async def timed(self, op, kind, size, total, period, action):
        """Run `action` once per period and log host round trips. Returns completed count."""
        durations, begin = [], time.monotonic()
        for index in range(total):
            elapsed = await action()
            if elapsed is not None:
                durations.append(elapsed)
            if period >= 0.02 or total <= 16:
                self.board.note("host_op=%s kind=%s size=%d ok=%d rtt_us=%d" % (
                    op, kind, size, elapsed is not None, elapsed or 0))
            if period:
                await asyncio.sleep(max(0, begin + (index + 1) * period - time.monotonic()))
        self.board.note(timing_text(op, kind, size, total, durations,
                                    (time.monotonic() - begin) * 1e6))
        return len(durations)

    async def read_once(self):
        elapsed, data = await self.client.read()
        parsed = frames.check(data)
        return elapsed if parsed and parsed[0] == "R" and len(data) == self.info_size else None

    async def reads(self, size, total, period=0.1):
        self.info_size = size
        await self.cmd("rsize %d" % size)
        if await self.timed("r", "R", size, total, period, self.read_once) != total:
            raise RuntimeError("read failed or returned unexpected bytes")

    async def writes(self, kind, size, total, period, response=True):
        if await self.timed("w" if response else "n", kind, size, total, period,
                            lambda: self.client.write(kind, size, response)) != total:
            raise RuntimeError("write failed")

    async def echoes(self, size, total, period):
        if await self.timed("c", "C", size, total, period, lambda: self.client.echo(size)) != total:
            raise RuntimeError("echo lost")

    async def preflight(self):
        self.phase("disabled")
        await self.dwell()
        self.phase("initialized")
        await self.cmd("on " + self.uuids["service"].hex)
        await self.dwell()
        self.phase("advertising")
        await self.cmd("adv")
        await self.dwell()
        self.phase("cycles")
        for cycle in range(2 if self.smoke else 10):
            await self.link(fresh=cycle == 0)
            await self.echoes(20, 1, 0)
            await self.unlink()
        await self.link(fresh=False)
        self.phase("idle")
        await self.dwell()

    async def workload(self):
        self.phase("workload")
        count = 3 if self.smoke else 20
        await self.cmd("clear")
        self.host_received()
        if self.client.layout() != {"rx": ["write", "write-without-response"], "tx": ["notify"],
                                    "info": ["read"], "nosub": ["read"]}:
            raise RuntimeError("unexpected diagnostic service layout")
        for size in (20, 244, 246, 300, 512):  # 246 is one less than the negotiated MTU.
            await self.reads(size, count)
        for size in (20, 244, 245, 512):  # 245 no longer fits a single write request.
            await self.writes("W", size, count, 0.1)
        await self.board_received("W", 4 * count)
        for hertz in (1, 5, 10):
            seconds = 3 if self.smoke else 30
            total, period = hertz * seconds, 1 / hertz
            await self.echoes(20, total, period)
            await self.writes("N", 20, total, period, response=True)
            await self.board_received("N")
            self.host_received()
            await self.batch("tx t B 12 %d %d" % (total, 1000 // hertz))
            await asyncio.sleep(0.5)
            self.host_received("B", total)
        await self.echoes(244, 5 * count, 0.1)
        await self.writes("K", 5, 3 if self.smoke else 10, 1.0, response=False)
        await self.board_received("K")
        await self.batch("tx t K 5 %d 1000" % (3 if self.smoke else 10))
        await asyncio.sleep(0.5)
        self.host_received("K")

    async def endurance(self):
        self.phase("endurance")
        seconds = 5 if self.smoke else ENDURANCE
        self.info_size = 20
        await self.cmd("rsize 20")
        await self.cmd("clear")
        self.host_received()
        stop, sent = asyncio.Event(), {"N": 0, "K": 0, "C": 0, "R": 0}

        async def traffic():
            # Navigation writes, keepalives, an echo and a periodic read: one round per second.
            begin, rounds = time.monotonic(), 0
            while not stop.is_set():
                elapsed = await self.client.write("N", 20, True)
                self.board.note("host_op=w kind=N size=20 ok=1 rtt_us=%d" % elapsed)
                sent["N"] += 1
                await self.client.write("K", 5, False)
                sent["K"] += 1
                elapsed = await self.client.echo(20)
                self.board.note("host_op=c kind=C size=20 ok=%d rtt_us=%d" % (
                    elapsed is not None, elapsed or 0))
                sent["C"] += elapsed is not None
                if rounds % 5 == 0:
                    elapsed = await self.read_once()
                    self.board.note("host_op=r kind=R size=20 ok=%d rtt_us=%d" % (
                        elapsed is not None, elapsed or 0))
                    sent["R"] += elapsed is not None
                rounds += 1
                await asyncio.sleep(max(0, begin + rounds - time.monotonic()))
            return rounds

        task = asyncio.ensure_future(traffic())
        begin, notified = time.monotonic(), 0
        try:
            while time.monotonic() - begin < seconds:
                # The board streams synthetic voltage and temperature at 1 Hz.
                chunk = 5 if self.smoke else 60
                await self.batch("tx t B 12 %d 1000" % chunk)
                notified += chunk
        finally:
            stop.set()
            rounds = await task
        await asyncio.sleep(0.5)
        self.host_received("B", notified)
        await self.board_received("N", sent["N"])
        await self.board_received("K", sent["K"])
        if sent["C"] != rounds or sent["R"] != (rounds + 4) // 5:
            raise RuntimeError("echo or read failed during endurance")
        self.board.note("host_endurance=1 rounds=%d notified=%d" % (rounds, notified))

    async def stress(self):
        self.phase("stress")
        end = time.monotonic() + (5 if self.smoke else DWELL)
        rounds = 0
        while time.monotonic() < end:
            if rounds == 1:
                # Ask the client for a 15 ms interval; what it grants is recorded by the board.
                await self.cmd("params 12 12 0 400")
                await asyncio.sleep(1)
            rounds += 1
            self.host_received()
            await self.batch("tx t S 244 %d 0" % (100 if self.smoke else 400))
            await asyncio.sleep(0.5)
            self.host_received()  # Delivery is reported from what Windows actually received.
            await self.cmd("clear")
            begin, total = time.monotonic(), 50 if self.smoke else 400
            for _ in range(total):
                await self.client.write("S", 244, False)
            elapsed = time.monotonic() - begin
            # Windows queues faster than the link carries; delivery is the board's count.
            delivered = await self.drained("S", total)
            self.board.note("host_flood=S bytes=244 sent=%d accepted=%d delivered=%d queue_us=%d" % (
                total, total, delivered, elapsed * 1e6))
            await self.echoes(244, 50, 0.02)
            await self.writes("W", 512, 10, 0)
            await self.reads(512, 10, 0)

    async def faults(self):
        self.phase("faults")
        board, client = self.board, self.client
        # Unavailable service: the client finds nothing under an unrelated identifier.
        other = str(session_uuids()["service"])
        if client.client.services.get_service(other) is not None:
            raise RuntimeError("unexpected service")
        board.note("host_service_absent=1")
        # Subscription failure: no notification support on this characteristic.
        try:
            await client.subscribe("nosub")
        except Exception:  # noqa: BLE001  Windows and bleak report this differently by version.
            board.note("host_subscribe_failed=1")
        else:
            raise RuntimeError("subscription unexpectedly succeeded")
        # Without a subscriber the board refuses to notify and says so.
        await client.client.stop_notify(str(self.uuids["tx"]))
        await asyncio.sleep(0.5)
        await self.cmd("tx t B 12 1 0", success=False)
        await client.subscribe()
        await asyncio.sleep(0.5)
        await self.batch("tx t B 12 3 0")
        # Interrupted operation: the client vanishes during a long notification batch.
        self.host_received()
        board.drain()
        flood = asyncio.ensure_future(self.batch("tx t S 244 200000 0", expect=None))
        await asyncio.sleep(1.5)
        await client.disconnect()
        summary = await flood
        if summary["ok"] == summary["attempts"] == "200000":
            raise RuntimeError("batch was not interrupted")
        restarted = await board.run(board.expect, "advertising", 20)
        if restarted["autonomous"] != "1":
            raise RuntimeError("advertising did not resume after the interruption")
        # Peer return: reconnect with the retained bond.
        self.phase("recovery")
        await self.link(fresh=False)
        await self.echoes(20, 3, 0)
        # An unauthenticated client is evicted after the authentication deadline.
        self.phase("rejected")
        await self.unlink()
        if not await client.pairing.forget():
            raise RuntimeError("Windows kept the temporary bond")
        await client.find()
        await client.connect()  # No pairing and no protected access.
        board.drain()
        evicted = await board.run(board.expect, "auth_timeout", 45)
        if evicted["auth_timeout"] != "1":
            raise RuntimeError("unauthenticated link was kept")
        await board.run(board.expect, "advertising", 20)
        await client.disconnect()
        # A wrong passkey must not produce a usable link.
        status = await self.link(fresh=True, pin_for_board=new_passkey())
        board.note("host_wrong_passkey=%s" % status)
        await client.disconnect()
        await asyncio.sleep(2)
        if status == "PAIRED" or (await self.status())["link"] != "0":
            raise RuntimeError("wrong passkey produced a link")
        await client.pairing.forget()
        # Radio shutdown and reinitialization, then a fresh authenticated pairing.
        self.phase("reinit")
        await self.cmd("off")
        await self.cmd("on " + self.uuids["service"].hex)
        await self.cmd("adv")
        self.phase("recovery")
        await self.link(fresh=True)
        await self.echoes(20, 3, 0)
        await self.batch("tx t B 12 3 0")

    async def close(self):
        self.phase("shutdown")
        try:
            await self.client.disconnect()
            await self.cmd("off", timeout=8)
        finally:
            if not await self.client.pairing.forget():
                print("WARNING: a temporary Windows bond remains", flush=True)


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("output")
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--section", choices=["all", "preflight", "connected", "faults"], default="all")
    args = parser.parse_args()
    bench = Bench(BleBoard(args.port, args.output), args.smoke)
    try:
        await bench.cmd("ping")
        if args.section in ("all", "preflight"):
            await bench.preflight()
            await bench.workload()
        else:
            await bench.cmd("on " + bench.uuids["service"].hex)
            await bench.cmd("adv")
            await bench.link(fresh=True)
        if args.section in ("all", "connected"):
            await bench.endurance()
            await bench.stress()
        if args.section in ("all", "faults"):
            await bench.faults()
        print("peripheral qualification completed: " + args.section, flush=True)
    finally:
        try:
            await bench.close()
        finally:
            bench.board.close()


if __name__ == "__main__":
    asyncio.run(main())
