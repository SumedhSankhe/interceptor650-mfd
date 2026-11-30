"""Qualify the board as a BLE central against a Windows GATT server stand-in."""
import argparse
import asyncio
import gc
import time

from board import BleBoard
from checks import (new_passkey, require_clean, require_tracker, session_uuids,
                    tracker_text)
from windows_peer import GattServer

DWELL = 68
ENDURANCE = 655


class Bench:
    def __init__(self, board, smoke):
        self.board, self.smoke = board, smoke
        self.uuids = session_uuids()
        self.server = None
        self.pairings = []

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

    async def serve(self):
        self.server = GattServer(self.uuids, self.board.note)
        self.pairings.append(self.server.pairing)
        await self.server.start()

    def withdraw(self):
        """The peer application goes away: service removed and advertising stopped."""
        self.server.stop()
        self.server = None
        gc.collect()

    async def pair(self, board_pin=None):
        """Fresh authenticated pairing. A differing board passkey must make it fail."""
        pin = new_passkey()
        self.server.next_pin, self.server.pair_result = pin, None
        await self.cmd("key " + (board_pin or pin))
        try:
            await self.cmd("pair", success=board_pin is None, timeout=45)
        finally:
            for _ in range(200):
                if not self.server.pair_task:
                    break
                await asyncio.sleep(0.1)
            self.server.next_pin = None
        if board_pin is None and (self.server.pair_result or ("", 0))[0] != "PAIRED":
            raise RuntimeError("Windows did not complete authenticated pairing")

    async def link(self, fresh):
        await self.cmd("scan")
        await self.cmd("connect")
        if fresh:
            await self.cmd("discover")
            await self.pair()
        else:
            await self.cmd("pair init")
            await self.cmd("discover")
        await self.cmd("sub tx")
        await self.cmd("sub elm")
        secured = (await self.status())
        if (secured["enc"], secured["auth"]) != ("1", "1"):
            raise RuntimeError("link is not authenticated")

    def host_received(self, kind=None, count=None):
        """Log the Windows-side receive trackers; optionally require one clean stream."""
        trackers = self.server.take()
        for name, tracker in sorted(trackers.items()):
            self.board.note(tracker_text(name, tracker))
        if kind:
            require_tracker(trackers, kind, count)
        return trackers

    async def board_received(self, kind, count=None):
        await asyncio.sleep(0.5)  # Let the final connection events deliver.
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

    async def preflight(self):
        self.phase("disabled")
        await self.dwell()
        self.phase("initialized")
        await self.cmd("on " + self.uuids["service"].hex)
        await self.dwell()
        # No authorized advertiser exists yet: every scan must end empty-handed.
        self.phase("scanning")
        for _ in range(1 if self.smoke else 13):
            await self.cmd("scan", success=False)
        await self.serve()
        self.phase("cycles")
        for cycle in range(2 if self.smoke else 10):
            await self.link(fresh=cycle == 0)
            await self.batch("tx c C 20 1 0")
            await self.cmd("leave")
        self.host_received("C")
        await self.link(fresh=False)
        self.phase("idle")
        await self.dwell()

    async def workload(self):
        self.phase("workload")
        server, count = self.server, 3 if self.smoke else 20
        self.host_received()
        for size in (20, 244, 246, 300, 512):  # 246 is one less than the negotiated MTU.
            server.info_size, server.generation = size, server.generation + 1
            await self.batch("tx r R %d %d 100" % (size, count))
        for size in (20, 244, 245, 512):  # 245 no longer fits a single write request.
            server.long_size = size if size > 244 else 0
            await self.batch("tx w W %d %d 100" % (size, count))
        server.long_size = 0
        self.host_received("W", 4 * count)
        for hertz in (1, 5, 10):
            seconds = 3 if self.smoke else 30
            total, period = hertz * seconds, 1000 // hertz
            await self.batch("tx c C 20 %d %d" % (total, period))
            await self.batch("tx e E 8 %d %d" % (total, period))
            await self.batch("tx n N 20 %d %d" % (total, period))
            await asyncio.sleep(0.5)
            self.host_received("N", total)
            await self.cmd("clear")
            sent, accepted = await server.stream("B", 12, hertz, seconds)
            self.board.note("host_stream=B hertz=%d sent=%d accepted=%d" % (hertz, sent, accepted))
            await self.board_received("B", sent)
        await self.batch("tx c C 244 %d 100" % (5 * count))
        await self.batch("tx e E 64 %d 100" % (5 * count))
        await self.batch("tx n K 5 %d 1000" % (3 if self.smoke else 10))
        self.host_received("K")

    async def endurance(self):
        self.phase("endurance")
        server, seconds = self.server, 5 if self.smoke else ENDURANCE
        server.info_size, server.generation = 20, server.generation + 1
        self.host_received()
        await self.cmd("clear")
        stop = asyncio.Event()
        streams = [asyncio.ensure_future(server.stream(kind, size, 1, seconds + 60, stop))
                   for kind, size in (("B", 12), ("K", 5))]
        begin, rounds, missed = time.monotonic(), 0, 0
        while time.monotonic() - begin < seconds:
            start = time.monotonic()
            try:
                await self.batch("tx e E 8 1 0")
                await self.batch("tx n N 20 1 0")
                await self.batch(("tx c C 20 1 0", "tx w W 20 1 0", "tx r R 20 1 0")[rounds % 3])
            except TimeoutError:
                # Keep a failed control attempt in the evidence; never replay a payload.
                missed += 1
                self.board.note("control_timeout=1")
                if missed > 3:
                    raise
            rounds += 1
            await asyncio.sleep(max(0, 1 - (time.monotonic() - start)))
        stop.set()
        for (kind, _), (sent, accepted) in zip((("B", 12), ("K", 5)), await asyncio.gather(*streams)):
            self.board.note("host_stream=%s hertz=1 sent=%d accepted=%d" % (kind, sent, accepted))
            await self.board_received(kind, sent)
        trackers = self.host_received("N")
        if missed == 0 and trackers["N"].count != rounds:
            raise RuntimeError("navigation writes were lost")

    async def stress(self):
        self.phase("stress")
        server = self.server
        end = time.monotonic() + (5 if self.smoke else DWELL)
        while time.monotonic() < end:
            self.host_received()
            await self.batch("tx n S 244 %d 0" % (100 if self.smoke else 400))
            await asyncio.sleep(0.5)
            self.host_received()  # Delivery is reported, not assumed: writes carry no response.
            await self.cmd("clear")
            total = 50 if self.smoke else 400
            accepted, elapsed = await server.flood("S", 244, total)
            delivered = await self.drained("S", total)
            self.board.note("host_flood=S bytes=244 sent=%d accepted=%d delivered=%d queue_us=%d" % (
                total, accepted, delivered, elapsed * 1e6))
            await self.batch("tx c C 244 50 20")
            server.long_size = 512
            await self.batch("tx w W 512 10 0")
            server.long_size = 0
            server.info_size, server.generation = 512, server.generation + 1
            await self.batch("tx r R 512 10 0")
            await self.batch("tx e E 64 20 0")

    async def faults(self):
        self.phase("faults")
        board, server = self.board, self.server
        # Unavailable service: a bounded, reported failure that leaves the link usable.
        await self.cmd("discover " + session_uuids()["service"].hex, success=False)
        await self.cmd("discover")
        await self.cmd("sub tx")
        await self.cmd("sub elm")
        # Subscription failure: the characteristic has no configuration descriptor.
        await self.cmd("sub nosub", success=False)
        # The peer accepts a request but never answers with a prompt.
        server.mute_text = True
        await self.batch("tx e E 8 2 0", expect=False)
        server.mute_text = False
        await self.batch("tx e E 8 2 0")
        # Interrupted operation: an unanswered read ends the link after the deadline.
        server.stall_reads = True
        board.drain()
        await self.batch("tx r R 20 1 0", expect=False)
        server.stall_reads = False
        if (await self.status())["link"] != "0":
            raise RuntimeError("stalled request did not end the link")
        self.phase("recovery")
        await asyncio.sleep(9)  # Windows finishes the abandoned request.
        await self.link(fresh=False)  # Host-commanded recovery with the retained key.
        await self.batch("tx c C 20 3 0")
        # The peer forgets the bond: the retained key is refused, discarded and replaced.
        self.phase("stale_bond")
        if not await server.pairing.forget():
            raise RuntimeError("Windows kept the temporary bond")
        await asyncio.sleep(3)
        if (await self.status())["link"] == "1":
            await self.cmd("leave")
        await self.cmd("scan")
        await self.cmd("connect")
        await self.cmd("pair init", success=False)
        await self.link(fresh=True)
        await self.batch("tx c C 20 3 0")
        # Radio shutdown and reinitialization discard every key on the board.
        self.phase("reinit")
        await self.cmd("leave")
        await self.cmd("off")
        await server.pairing.forget()
        await self.cmd("on " + self.uuids["service"].hex)
        # Connection rejection: a wrong passkey must not produce a usable link.
        self.phase("rejected")
        await self.cmd("scan")
        await self.cmd("connect")
        await self.cmd("discover")
        await self.pair(board_pin=new_passkey())
        if (await self.status())["link"] != "0":
            raise RuntimeError("unauthenticated link was kept")
        await server.pairing.forget()
        self.phase("recovery")
        await self.link(fresh=True)
        await self.batch("tx c C 20 3 0")
        # Peer shutdown and return with autonomous, bounded firmware recovery.
        self.phase("autonomous")
        stop = asyncio.Event()
        keepalive = asyncio.ensure_future(server.stream("K", 5, 1, 600, stop))
        await self.cmd("watch 3000")
        await self.cmd("auto 5")
        await asyncio.sleep(5)
        board.drain()
        stop.set()
        await keepalive
        self.withdraw()
        await asyncio.sleep(1 if self.smoke else 8)
        await self.serve()
        stop = asyncio.Event()
        keepalive = asyncio.ensure_future(self.server.stream("K", 5, 1, 600, stop))
        recovered = await board.run(board.expect, "recovered", 90)
        if recovered["recovered"] != "1":
            raise RuntimeError("firmware did not recover the link by itself")
        await self.batch("tx c C 20 3 0")
        await self.cmd("auto 0")
        await self.cmd("watch 0")
        stop.set()
        await keepalive
        # Peer absent: bounded scan and connect failures, then a clean stop.
        self.phase("absent")
        await self.cmd("leave")
        self.withdraw()
        await asyncio.sleep(1)
        await self.cmd("scan", success=False)
        await self.cmd("connect", success=False)

    async def close(self):
        self.phase("shutdown")
        try:
            await self.cmd("off", timeout=8)
        finally:
            if self.server:
                self.server.stop()
            for pairing in self.pairings:
                if not await pairing.forget():
                    print("WARNING: a temporary Windows bond remains", flush=True)


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("output")
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--section", choices=["all", "preflight", "workload", "connected", "faults"],
                        default="all")
    args = parser.parse_args()
    bench = Bench(BleBoard(args.port, args.output), args.smoke)
    try:
        await bench.cmd("ping")
        if args.section in ("all", "preflight"):
            await bench.preflight()
            await bench.workload()
        else:
            await bench.cmd("on " + bench.uuids["service"].hex)
            await bench.serve()
            await bench.link(fresh=True)
            if args.section == "workload":
                await bench.workload()
        if args.section in ("all", "connected"):
            await bench.endurance()
            await bench.stress()
        if args.section in ("all", "faults"):
            await bench.faults()
        print("central qualification completed: " + args.section, flush=True)
    finally:
        try:
            await bench.close()
        finally:
            bench.board.close()


if __name__ == "__main__":
    asyncio.run(main())
