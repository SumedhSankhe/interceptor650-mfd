"""Qualify concurrent BLE central and peripheral operation on one NimBLE host.

The board is central toward a Windows GATT server (adapter stand-in) and, at the same time,
peripheral toward a Windows GATT client (phone stand-in), with GATT client reads of a Windows
time service over the phone link. One Windows PC and radio provide both peers.
"""
import argparse
import asyncio
import gc
import secrets
import time
import uuid

from checks import new_passkey, tracker_text
from dual_board import DualBoard
from windows_peer import GattClient, GattServer, TimeServer

NAMES = ("service", "rx", "tx", "info", "hello", "nosub", "elm_rx", "elm_tx",
         "ph_service", "ph_rx", "ph_tx", "ph_info", "ph_nosub", "time_service", "time_value")


def dual_uuids():
    """A random service identifier for this run; the low 16 bits of the first group select the attribute."""
    base = secrets.randbits(128) & ~(0xFFFF << 96)
    return {name: uuid.UUID(int=base | index << 96) for index, name in enumerate(NAMES)}


class Bench:
    def __init__(self, board, smoke=False, iddist=None, theirdist=None):
        self.board, self.smoke, self.iddist, self.theirdist = board, smoke, iddist, theirdist
        self.uuids = dual_uuids()
        obd = {k: self.uuids[k] for k in NAMES[:8]}
        phone = {k[3:]: self.uuids[k] for k in NAMES[8:13]}
        self.server = None
        self.time_server = None
        self.client = GattClient(phone, board.note)
        self.obd_uuids = obd
        self.pairings = [self.client.pairing]

    # ---- helpers ----
    async def cmd(self, text, success=True, timeout=20):
        return await self.board.run(self.board.cmd, text, success, timeout)

    async def batch(self, link, text, expect=True, timeout=90):
        return await self.board.run(self.board.batch, link, text, expect, timeout)

    async def status(self):
        return await self.board.run(self.board.status)

    def phase(self, name):
        self.board.phase = name

    async def serve(self):
        self.server = GattServer(self.obd_uuids, self.board.note)
        self.pairings.append(self.server.pairing)
        await self.server.start()
        if not self.time_server:
            self.time_server = TimeServer(self.uuids["time_service"], self.uuids["time_value"], self.board.note)
            await self.time_server.start()

    def withdraw(self):
        """The adapter application goes away: service removed and advertising stopped."""
        self.server.stop()
        self.server = None
        gc.collect()

    async def radio_on(self):
        await self.cmd("on " + self.uuids["service"].hex)

    async def obd_pair(self, board_pin=None):
        """Fresh authenticated pairing on the adapter link. A differing board passkey must make it fail."""
        pin = new_passkey()
        self.server.next_pin, self.server.pair_result = pin, None
        await self.cmd("key obd " + (board_pin or pin))
        try:
            await self.cmd("obd pair", success=board_pin is None, timeout=45)
        finally:
            for _ in range(200):
                if not self.server.pair_task:
                    break
                await asyncio.sleep(0.1)
            self.server.next_pin = None
        if board_pin is None and (self.server.pair_result or ("", 0))[0] != "PAIRED":
            raise RuntimeError("Windows did not complete authenticated pairing on the adapter link")

    async def obd_link(self, fresh):
        await self.cmd("obd scan")
        await self.cmd("obd connect")
        if fresh:
            await self.cmd("obd discover")
            await self.obd_pair()
        else:
            await self.cmd("obd pair init")
            await self.cmd("obd discover")
        await self.cmd("obd sub tx")
        await self.cmd("obd sub elm")
        state = (await self.status())["obd"]
        if (state["link"], state["enc"], state["auth"]) != ("1", "1", "1"):
            raise RuntimeError("adapter link is not authenticated")

    async def phone_link(self, fresh, pin_for_board=None):
        seconds, rssi = await self.client.find()
        self.board.note("host_found=1 host_scan_ms=%d rssi=%d" % (seconds * 1000, rssi))
        if fresh:
            pin = new_passkey()
            await self.cmd("key phone " + (pin_for_board or pin))
            status = await self.client.pair(pin)
            if pin_for_board:
                return status
            if status != "PAIRED":
                raise RuntimeError("Windows did not complete authenticated pairing on the phone link")
        seconds = await self.client.connect()
        self.board.note("host_connected=1 host_connect_ms=%d host_mtu=%d" % (
            seconds * 1000, self.client.client.mtu_size))
        await self.client.subscribe()
        await self.client.read()  # A protected read makes Windows restore encryption from the bond.
        state = (await self.status())["phone"]
        if (state["link"], state["enc"], state["auth"]) != ("1", "1", "1"):
            raise RuntimeError("phone link is not authenticated")
        await self.cmd("phone discover")  # The phone's time service, as a GATT client.
        return "PAIRED"

    async def report(self, label):
        """Log both links' state and the two-link evidence flags (no addresses)."""
        state = await self.status()
        g = state["global"]
        same_device = bool(self.server and self.server.device and self.client.device and
                           self.server.device.device_id == self.client.device.device_id)
        self.board.note("host_links=%s obd=%s phone=%s both=%s distinct_handles=%s opposite_roles=%s "
                        "peer_ota_equal=%s our_ota_equal=%s windows_same_device=%d" % (
                            label, state["obd"]["link"], state["phone"]["link"], g["both"],
                            g["distinct_handles"], g["opposite_roles"], g["peer_ota_equal"],
                            g["our_ota_equal"], same_device))
        return state

    async def attempt(self, label, coroutine):
        """Run one probe step; record success or the failure class without raising."""
        begin = time.monotonic()
        try:
            await coroutine
            ok, error = 1, "none"
        except Exception as caught:  # noqa: BLE001  The probe records every outcome.
            ok, error = 0, type(caught).__name__
        self.board.note("host_probe=%s ok=%d error=%s elapsed_ms=%d" % (
            label, ok, error, (time.monotonic() - begin) * 1000))
        return ok

    async def teardown_links(self):
        await self.client.disconnect()
        await asyncio.sleep(1)
        state = await self.status()
        if state["obd"]["link"] == "1":
            await self.cmd("obd leave", success=None)
        for pairing in self.pairings:
            await pairing.forget()
        await asyncio.sleep(4)

    # ---- feasibility probe: does one Windows PC hold both links, and in which order? ----
    async def probe(self):
        self.phase("probe")
        await self.serve()
        for order in ("obd_first", "phone_first"):
            self.phase("probe_" + order)
            await self.radio_on()  # New board addresses for each order.
            if self.iddist is not None:
                await self.cmd("iddist %d" % self.iddist)
            if self.theirdist is not None:
                await self.cmd("theirdist %d" % self.theirdist)
            await self.cmd("phone adv")
            steps = (("obd", self.obd_link(True)), ("phone", self.phone_link(True)))
            if order == "phone_first":
                steps = steps[::-1]
            for name, step in steps:
                await self.attempt("%s_%s" % (order, name), step)
                await self.report("%s_after_%s" % (order, name))
            await asyncio.sleep(5)
            await self.report("%s_settled" % order)
            await self.teardown_links()
            await self.cmd("off", timeout=15)

    async def close(self):
        self.phase("shutdown")
        try:
            await self.client.disconnect()
            await self.cmd("off", timeout=15)
        finally:
            if self.server:
                self.server.stop()
            if self.time_server:
                self.time_server.stop()
            for pairing in self.pairings:
                if not await pairing.forget():
                    print("WARNING: a temporary Windows bond remains", flush=True)


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("output")
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--iddist", type=int, choices=[0, 1], help="board identity-key distribution")
    parser.add_argument("--theirdist", type=int, choices=[0, 1], help="peer identity-key distribution")
    parser.add_argument("--section", choices=["probe"], default="probe")
    args = parser.parse_args()
    board = await asyncio.to_thread(DualBoard, args.port, args.output)
    bench = Bench(board, args.smoke, args.iddist, args.theirdist)
    try:
        await bench.cmd("ping")
        if args.section == "probe":
            await bench.probe()
        print("dual qualification section completed: " + args.section, flush=True)
    finally:
        try:
            await bench.close()
        finally:
            board.close()


if __name__ == "__main__":
    asyncio.run(main())
