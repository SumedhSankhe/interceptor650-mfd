"""Qualify concurrent BLE central and peripheral operation on one NimBLE host.

The board is central toward a Windows GATT server (adapter stand-in) and, at the same time,
peripheral toward a Windows GATT client (phone stand-in), with GATT client reads of a Windows
time service over the phone link. One Windows PC and radio provide both peers. Every check is
recorded as a host_check line; the summarizer, not this controller, decides PASS or FAIL.
"""
import argparse
import asyncio
import gc
import time

import frames
from checks import new_passkey, tracker_text
from dual_ids import NAMES, dual_uuids
from dual_board import DualBoard
from windows_peer import GattClient, GattServer, TimeServer

ENDURANCE = 1830  # Seconds of uninterrupted concurrent representative operation.
CHUNK = 10  # Seconds per board batch, so background loads stop promptly.


def perf_us():
    return time.perf_counter_ns() // 1000


class Bench:
    def __init__(self, board, smoke=False, iddist=0, theirdist=0):
        self.board, self.smoke, self.iddist, self.theirdist = board, smoke, iddist, theirdist
        self.uuids = dual_uuids()
        self.obd_uuids = {k: self.uuids[k] for k in NAMES[:8]}
        self.client = GattClient({k[3:]: self.uuids[k] for k in NAMES[8:13]}, board.note)
        self.server = self.time_server = None
        self.pairings = [self.client.pairing]

    # ---- plumbing ----
    async def cmd(self, text, success=True, timeout=20):
        return await self.board.run(self.board.cmd, text, success, timeout)

    async def batch(self, link, text, expect=True, timeout=90):
        return await self.board.run(self.board.batch, link, text, expect, timeout)

    async def status(self):
        return await self.board.run(self.board.status)

    async def stats(self):
        return await self.board.run(self.board.stats)

    def phase(self, name):
        self.board.phase = name

    def note(self, text):
        self.board.note(text)

    def check(self, name, passed, **detail):
        passed = bool(passed)
        self.note("host_check=%s pass=%d%s" % (name, bool(passed), "".join(" %s=%s" % kv for kv in detail.items())))
        return passed

    def seconds(self, value):
        return max(3, value // 20) if self.smoke else value

    async def serve(self):
        self.server = GattServer(self.obd_uuids, self.note)
        self.pairings.append(self.server.pairing)
        await self.server.start()
        if not self.time_server:
            self.time_server = TimeServer(self.uuids["time_service"], self.uuids["time_value"], self.note)
            await self.time_server.start()

    def withdraw(self):
        """The adapter application goes away: service removed and advertising stopped."""
        self.server.stop()
        self.server = None
        gc.collect()

    async def radio_on(self, advertise=True):
        await self.cmd("on " + self.uuids["service"].hex)
        # Bench configuration from the feasibility probes: no identity keys in either direction.
        await self.cmd("iddist %d" % self.iddist)
        await self.cmd("theirdist %d" % self.theirdist)
        if advertise:
            await self.cmd("phone adv")

    async def forget_all(self):
        for pairing in self.pairings:
            await pairing.forget()

    # ---- link establishment ----
    async def obd_pair(self, board_pin=None):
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

    async def forget_obd(self):
        """Remove every Windows bond made by an adapter stand-in, including recreated ones."""
        removed = True
        for pairing in self.pairings:
            if pairing is not self.client.pairing:
                removed &= await pairing.forget()
        return removed

    async def obd_link(self, fresh):
        begin = time.monotonic()
        if not fresh:
            try:
                await self.cmd("obd scan")
                await self.cmd("obd connect")
                await self.cmd("obd pair init")
            except RuntimeError:
                # Windows advertises from a rotating private address; without its IRK (bench
                # configuration) the board cannot match its bond, refuses the unauthenticated pairing
                # Windows then requests, and drops the link. The host pairs afresh; recorded, never silent.
                self.note("host_obd_repair=1 reason=retained_key_refused")
                if (await self.status())["obd"]["link"] == "1":
                    await self.cmd("obd leave", success=None)
                await self.forget_obd()
                await asyncio.sleep(2)
                return await self.obd_link(fresh=True)
            await self.cmd("obd discover")
        else:
            await self.cmd("obd scan")
            await self.cmd("obd connect")
            await self.cmd("obd discover")
            await self.obd_pair()
        await self.cmd("obd sub tx")
        await self.cmd("obd sub elm")
        state = (await self.status())["obd"]
        if (state["link"], state["enc"], state["auth"]) != ("1", "1", "1"):
            raise RuntimeError("adapter link is not authenticated")
        self.note("host_up=obd fresh=%d up_ms=%d" % (fresh, (time.monotonic() - begin) * 1000))

    async def phone_link(self, fresh, pin_for_board=None):
        begin = time.monotonic()
        seconds, rssi = await self.client.find(timeout=20)
        self.note("host_found=1 host_scan_ms=%d rssi=%d" % (seconds * 1000, rssi))
        if fresh:
            pin = new_passkey()
            await self.cmd("key phone " + (pin_for_board or pin))
            status = await self.client.pair(pin)
            if pin_for_board:
                return status
            if status != "PAIRED":
                raise RuntimeError("Windows did not complete authenticated pairing on the phone link")
        seconds = await self.client.connect()
        self.note("host_connected=1 host_connect_ms=%d host_mtu=%d" % (seconds * 1000, self.client.client.mtu_size))
        await self.client.subscribe()
        await self.client.read()  # A protected read makes Windows restore encryption from the bond.
        state = (await self.status())["phone"]
        if (state["link"], state["enc"], state["auth"]) != ("1", "1", "1"):
            raise RuntimeError("phone link is not authenticated")
        await self.cmd("ptime discover")  # The phone's time service, as a GATT client.
        self.note("host_up=phone fresh=%d up_ms=%d" % (fresh, (time.monotonic() - begin) * 1000))
        return "PAIRED"

    async def both_links(self, fresh=True, order="obd_first"):
        first, second = (self.obd_link, self.phone_link) if order == "obd_first" else (self.phone_link, self.obd_link)
        await first(fresh)
        await second(fresh)
        return await self.require_two_links("established_" + order)

    async def require_two_links(self, label):
        state = await self.status()
        g = state["global"]
        ok = all(g[k] == "1" for k in ("both", "distinct_handles", "opposite_roles"))
        same_device = bool(self.server and self.server.device and self.client.device and
                           self.server.device.device_id == self.client.device.device_id)
        self.check("two_links_" + label, ok and not same_device, windows_same_device=int(same_device),
                   obd_itvl_us=state["obd"]["itvl_us"], phone_itvl_us=state["phone"]["itvl_us"],
                   obd_phy=state["obd"]["txphy"], phone_phy=state["phone"]["txphy"],
                   obd_mtu=state["obd"]["mtu"], phone_mtu=state["phone"]["mtu"])
        return ok

    # ---- workloads ----
    async def board_batches(self, link, template, hz, seconds, stop=None, expect=True):
        """Run a board-timed workload in CHUNK-second batches. Returns (attempts, ok, corrupt)."""
        totals = [0, 0, 0]
        period = round(1000 / hz)
        remaining = round(hz * seconds)
        while remaining > 0 and not (stop and stop.is_set()):
            count = min(remaining, max(1, round(hz * CHUNK)))
            try:
                summary = await self.batch(link, template % (count, period), expect=None, timeout=CHUNK * 3 + 30)
            except (RuntimeError, TimeoutError) as error:
                self.note("host_batch_error=1 ln=%s error=%s" % (link, type(error).__name__))
                break
            totals[0] += int(summary["attempts"])
            totals[1] += int(summary["ok"])
            totals[2] += int(summary["corrupt"])
            remaining -= count
            if int(summary["ok"]) != int(summary["attempts"]) and expect:
                break
        return totals

    async def host_writes(self, kind, size, hz, seconds, response, stop=None):
        """Anchored host-timed phone writes. Logs schedule lateness per write. Returns (sent, ok)."""
        period_us = 1e6 / hz
        start = perf_us()
        sent = ok = 0
        while True:
            slot = start + sent * period_us
            if slot - start >= seconds * 1e6 or (stop and stop.is_set()):
                break
            delay = (slot - perf_us()) / 1e6
            if delay > 0:
                await asyncio.sleep(delay)
            began = perf_us()
            try:
                rtt = await asyncio.wait_for(self.client.write(kind, size, response), 3)
                good = 1
            except Exception:  # noqa: BLE001  A failed write is recorded, never retried.
                rtt, good = 0, 0
            sent += 1
            ok += good
            self.note("host_op=%s ln=phone kind=%s seq=%d size=%d ok=%d t_us=%d late_us=%d rtt_us=%d" % (
                "w" if response else "n", kind, self.client.seq.get(kind, 0), size, good, began - start,
                began - slot, rtt))
        return sent, ok

    async def obd_load(self, hz, seconds, stop=None, metric=0):
        """Adapter link: the board polls metrics at hz; Windows notifies telemetry at hz and keepalive at 1 Hz."""
        halt = stop or asyncio.Event()
        streams = [asyncio.ensure_future(self.server.stream("B", 12, hz, seconds + 0.5, halt)),
                   asyncio.ensure_future(self.server.stream("K", 5, 1, seconds + 0.5, halt))]
        polled = await self.board_batches("obd", "tx m M %d %%d %%d" % metric, hz, seconds, stop)
        halt.set()
        (b_sent, b_ok), (k_sent, k_ok) = await asyncio.gather(*streams)
        return dict(polled=polled, B=b_sent, K=k_sent, accepted=(b_ok, k_ok))

    async def phone_load(self, hz, seconds, stop=None, time_period=5.0):
        """Phone link: Windows writes navigation instructions (acknowledged) and distance updates at hz,
        a keepalive at 1 Hz and a state transition every 5 s; the board notifies status at hz and reads
        the phone's time every time_period seconds."""
        halt = stop or asyncio.Event()
        tasks = [asyncio.ensure_future(self.host_writes("N", 20, hz, seconds, True, halt)),
                 asyncio.ensure_future(self.host_writes("D", 8, hz, seconds, False, halt)),
                 asyncio.ensure_future(self.host_writes("P", 5, 1, seconds, False, halt)),
                 asyncio.ensure_future(self.host_writes("M", 6, 0.2, seconds, True, halt)),
                 asyncio.ensure_future(self.board_batches("ptime", "time %d %d", 1 / time_period, seconds, halt))]
        notified = await self.board_batches("phone", "tx t V 12 %d %d", hz, seconds, stop)
        halt.set()
        results = await asyncio.gather(*tasks)
        return dict(notified=notified, N=results[0], D=results[1], P=results[2], M=results[3], time=results[4])

    async def verify(self, label, obd=None, phone=None):
        """Receiver-verified delivery on both ends after a load; records checks, never raises."""
        await asyncio.sleep(1.0)  # Final connection events.
        stats = await self.stats()
        ok = True
        for name in ("obd", "phone"):
            iso = stats[name].get("isolation", {})
            # M5 contamination: a frame of the other link's kinds or an event on the wrong link handler.
            # wrong_link_access (peer attempts the board refused) and unexpected_notify (notifications
            # before the handles are rediscovered, on the right link) are reported, not contamination.
            ok &= self.check("%s_isolation_%s" % (label, name), not (iso.get("foreign") or iso.get("wrong_conn")),
                             **iso)
        if obd:
            attempts, good, corrupt = obd["polled"]
            ok &= self.check("%s_obd_poll" % label, attempts and attempts == good and not corrupt,
                             attempts=attempts, ok=good, corrupt=corrupt)
            for kind in ("B", "K"):
                entry = stats["obd"].get(kind, {})
                clean = entry and not any(entry[k] for k in ("missing", "duplicate", "reordered", "corrupt"))
                ok &= self.check("%s_obd_rx_%s" % (label, kind), clean and entry["count"] == obd[kind],
                                 sent=obd[kind], received=entry.get("count", 0))
        if phone:
            for kind in ("N", "D", "P", "M"):
                sent, good = phone[kind]
                entry = stats["phone"].get(kind, {})
                clean = entry and not any(entry[k] for k in ("missing", "duplicate", "reordered", "corrupt"))
                ok &= self.check("%s_phone_rx_%s" % (label, kind), sent == good and clean and entry["count"] == sent,
                                 sent=sent, ok=good, received=entry.get("count", 0))
            attempts, good, corrupt = phone["notified"]
            trackers = self.client.take()
            for kind, tracker in sorted(trackers.items()):
                self.note(tracker_text(kind, tracker) + " ln=phone")
            v = trackers.get("V")
            ok &= self.check("%s_phone_notify_V" % label, v is not None and v.clean() and v.count == attempts == good,
                             attempts=attempts, ok=good, received=v.count if v else 0)
            t_attempts, t_ok, t_corrupt = phone["time"]
            ok &= self.check("%s_phone_time" % label, t_attempts == t_ok and not t_corrupt,
                             attempts=t_attempts, ok=t_ok, corrupt=t_corrupt)
        await self.cmd("clear")
        return ok

    async def concurrent(self, label, hz, seconds, obd=True, phone=True, time_period=5.0):
        self.note("host_test=%s hz=%s seconds=%d obd=%d phone=%d begin=1" % (label, hz, seconds, obd, phone))
        await self.cmd("clear")
        self.client.take()
        jobs = []
        if obd:
            jobs.append(self.obd_load(hz, seconds))
        if phone:
            jobs.append(self.phone_load(hz, seconds, time_period=time_period))
        results = await asyncio.gather(*jobs)
        return await self.verify(label, obd=results[0] if obd else None, phone=results[-1] if phone else None)

    # ---- sections ----
    async def workload(self):
        """Representative cadences, solo and concurrent, plus adapter reply shapes."""
        self.phase("workload")
        seconds = self.seconds(60)
        for hz in (1, 5, 10):
            await self.concurrent("concurrent_%dhz" % hz, hz, seconds)
        for hz in (10,):
            await self.concurrent("obd_solo_%dhz" % hz, hz, self.seconds(30), phone=False)
            await self.concurrent("phone_solo_%dhz" % hz, hz, self.seconds(30), obd=False)
        # Metrics: each supported metric, the unsupported and the unavailable replies, at 1 Hz.
        for metric in range(1, 7):
            self.note("host_test=metric_%d begin=1" % metric)
            totals = await self.board_batches("obd", "tx m M %d %%d %%d" % metric, 1, self.seconds(20))
            self.check("metric_%d" % metric, totals[0] and totals[0] == totals[1] and not totals[2],
                       attempts=totals[0], ok=totals[1], corrupt=totals[2])
        # Fragmented and delayed replies with the phone link active.
        for label, shape in (("fragmented", dict(chunk_size=3, chunk_gap=0.02)),
                             ("delayed", dict(reply_delay=0.3))):
            for key, value in shape.items():
                setattr(self.server, key, value)
            stop = asyncio.Event()
            background = asyncio.ensure_future(self.phone_load(1, self.seconds(30) + 5, stop))
            self.note("host_test=%s begin=1" % label)
            totals = await self.board_batches("obd", "tx m M 0 %d %d", 1, self.seconds(30))
            stop.set()
            phone = await background
            self.check(label, totals[0] and totals[0] == totals[1] and not totals[2],
                       attempts=totals[0], ok=totals[1], corrupt=totals[2])
            self.server.chunk_size, self.server.chunk_gap, self.server.reply_delay = frames.CHUNK, 0.0, 0.0
            await self.verify(label + "_background", phone=phone)

    async def endurance(self):
        self.phase("endurance")
        seconds = self.seconds(ENDURANCE)
        await self.require_two_links("endurance_start")
        await self.concurrent("endurance", 5, seconds, time_period=10.0)
        await self.require_two_links("endurance_end")

    async def stress(self):
        self.phase("stress")
        for round_ in range(2):
            self.note("host_test=stress_%d begin=1" % round_)
            await self.cmd("clear")
            self.client.take()
            count = 50 if self.smoke else 400

            async def obd_side():
                uplink = await self.batch("obd", "tx n U 244 %d 0" % count, expect=None, timeout=120)
                accepted, queued = await self.server.flood("S", 244, count)
                text = await self.batch("obd", "tx e E 64 %d 0" % (count // 10), expect=None, timeout=120)
                return uplink, accepted, text

            async def phone_side():
                notified = await self.batch("phone", "tx t Y 244 %d 0" % count, expect=None, timeout=120)
                sent = 0
                for _ in range(count):
                    await self.client.write("T", 244, False)
                    sent += 1
                return notified, sent

            (uplink, accepted, text), (notified, sent) = await asyncio.gather(obd_side(), phone_side())
            await asyncio.sleep(3)
            stats = await self.stats()
            server_rx = self.server.take()
            for kind, tracker in sorted(server_rx.items()):
                self.note(tracker_text(kind, tracker) + " ln=obd")
            host_rx = self.client.take()
            for kind, tracker in sorted(host_rx.items()):
                self.note(tracker_text(kind, tracker) + " ln=phone")
            u = server_rx.get("U")
            self.check("stress_%d_obd_uplink" % round_, u is not None and u.clean() and u.count == int(uplink["ok"]) == count,
                       sent=uplink["ok"], received=u.count if u else 0)
            s = stats["obd"].get("S", {})
            self.check("stress_%d_obd_downlink" % round_, s.get("count") == count and not s.get("corrupt"),
                       sent=count, accepted=accepted, received=s.get("count", 0))
            self.check("stress_%d_obd_text" % round_, text["ok"] == text["attempts"] and text["corrupt"] == "0",
                       attempts=text["attempts"], ok=text["ok"])
            y = host_rx.get("Y")
            self.check("stress_%d_phone_notify" % round_, y is not None and y.clean() and y.count == int(notified["ok"]) == count,
                       sent=notified["ok"], received=y.count if y else 0)
            t = stats["phone"].get("T", {})
            self.check("stress_%d_phone_writes" % round_, t.get("count") == sent == count and not t.get("corrupt"),
                       sent=sent, received=t.get("count", 0))
            for name in ("obd", "phone"):
                iso = stats[name].get("isolation", {})
                self.check("stress_%d_isolation_%s" % (round_, name),
                           not (iso.get("foreign") or iso.get("wrong_conn")), **iso)
            await self.cmd("clear")
        # Concurrent 10 Hz on both links after stress.
        await self.concurrent("stress_after_10hz", 10, self.seconds(30))

    async def cycles(self, count=20):
        """Reconnect each link repeatedly while the other keeps its representative workload."""
        self.phase("cycles")
        count = 3 if self.smoke else count
        for link in ("obd", "phone"):
            other_hz = 1 if link == "obd" else 5
            stop = asyncio.Event()
            other = "phone" if link == "obd" else "obd"
            self.note("host_test=cycles_%s begin=1 other=%s other_hz=%d" % (link, other, other_hz))
            await self.cmd("clear")
            self.client.take()
            background = asyncio.ensure_future(
                self.phone_load(other_hz, 3600, stop) if other == "phone" else self.obd_load(other_hz, 3600, stop))
            for cycle in range(count):
                begin = time.monotonic()
                try:
                    if link == "obd":
                        await self.cmd("obd leave")
                        await self.obd_link(fresh=False)
                        await self.batch("obd", "tx m M 0 3 0")
                    else:
                        since = self.board.mark()
                        await self.client.disconnect()
                        await self.board.run(self.board.wait_line,
                                             lambda f: f.get("advertising") == "1" and f.get("autonomous") == "1",
                                             since, 20)
                        await self.phone_link(fresh=False)
                        await self.batch("phone", "tx t V 12 3 0")
                    ok = await self.require_two_links("cycle_%s_%d" % (link, cycle))
                except Exception as error:  # noqa: BLE001  Recorded; the next cycle starts clean.
                    ok = False
                    self.note("host_cycle_error=1 ln=%s error=%s" % (link, type(error).__name__))
                self.check("cycle_%s_%d" % (link, cycle), ok, recover_ms=int((time.monotonic() - begin) * 1000))
            stop.set()
            result = await background
            await self.verify("cycles_%s_other" % link, **{other: result})

    async def with_background(self, faulted, label, action):
        """Run a fault on one link while the other carries its 1 Hz workload; check the other link."""
        other = "phone" if faulted == "obd" else "obd"
        self.note("host_test=fault_%s_%s begin=1" % (faulted, label))
        await self.cmd("clear")
        self.client.take()
        stop = asyncio.Event()
        background = asyncio.ensure_future(
            self.phone_load(1, 3600, stop) if other == "phone" else self.obd_load(1, 3600, stop))
        await asyncio.sleep(2)
        begin = time.monotonic()
        try:
            await action()
            ok = True
            error = "none"
        except Exception as caught:  # noqa: BLE001
            ok, error = False, type(caught).__name__
        finally:
            if self.server:
                self.server.reset_faults()
            self.time_server.delay = 0.0
        self.check("fault_%s_%s" % (faulted, label), ok, error=error,
                   elapsed_ms=int((time.monotonic() - begin) * 1000))
        state = await self.status()
        if state["global"]["both"] != "1":
            # Host-commanded restoration so the next case starts with both links; recorded, not a pass.
            self.note("host_restore=1 after=fault_%s_%s" % (faulted, label))
            try:
                await self.restore_links()
            except Exception as caught:  # noqa: BLE001
                self.note("host_restore_failed=1 error=%s" % type(caught).__name__)
        await asyncio.sleep(2)
        stop.set()
        result = await background
        await self.verify("fault_%s_%s_other" % (faulted, label), **{other: result})
        state = await self.status()
        self.check("fault_%s_%s_both_up" % (faulted, label), state["global"]["both"] == "1")

    async def faults(self):
        self.phase("faults")
        board = self.board

        # -- adapter link faults, phone link carrying 1 Hz --
        async def obd_graceful():
            await self.cmd("obd leave")
            await self.obd_link(fresh=False)

        async def obd_shutdown_return():
            await self.cmd("obd watch 3000")
            await self.cmd("obd auto 5")
            stop = asyncio.Event()
            keepalive = asyncio.ensure_future(self.server.stream("K", 5, 1, 600, stop))
            await asyncio.sleep(4)
            since = board.mark()
            stop.set()
            await keepalive
            self.withdraw()
            await asyncio.sleep(8)
            await self.serve()
            stop = asyncio.Event()
            keepalive = asyncio.ensure_future(self.server.stream("K", 5, 1, 600, stop))
            try:
                recovered = await board.run(board.wait_line, lambda f: "recovered" in f and f.get("ln") == "obd", since, 90)
                if recovered["recovered"] != "1":
                    raise RuntimeError("no autonomous recovery")
                self.note("host_autonomous=obd since_loss_us=%s" % recovered["since_loss_us"])
                await self.batch("obd", "tx m M 0 3 0")
            finally:
                await self.cmd("obd auto 0")
                await self.cmd("obd watch 0")
                stop.set()
                await keepalive

        async def obd_auth_failure():
            await self.cmd("obd leave")
            if not await self.forget_obd():
                raise RuntimeError("Windows kept the adapter bond")
            await asyncio.sleep(3)
            await self.cmd("obd scan")
            await self.cmd("obd connect")
            await self.cmd("obd pair init", success=False)  # The adapter forgot the key: refused.
            await self.cmd("obd scan")
            await self.cmd("obd connect")
            await self.cmd("obd discover")
            await self.obd_pair(board_pin=new_passkey())  # Wrong passkey: refused.
            if (await self.status())["obd"]["link"] != "0":
                raise RuntimeError("unauthenticated adapter link was kept")
            await self.forget_obd()
            await asyncio.sleep(2)
            await self.obd_link(fresh=True)

        async def obd_delayed_incomplete():
            self.server.reply_delay = 2.5  # Beyond the board's 2 s reply deadline.
            await self.batch("obd", "tx m M 1 2 0", expect=False)
            self.server.reply_delay = 0.0
            self.server.truncate = True  # The prompt never arrives.
            await self.batch("obd", "tx m M 2 2 0", expect=False)
            self.server.truncate = False
            await asyncio.sleep(3)
            await self.batch("obd", "tx m M 0 4 0")

        async def obd_malformed():
            self.server.malformed = True
            summary = await self.batch("obd", "tx m M 1 2 0", expect=False)
            self.server.malformed = False
            if summary["corrupt"] != "2":
                raise RuntimeError("malformed replies were not detected")
            await self.cmd("clear obd")
            bad = bytearray(frames.build("B", 1, 12))
            bad[7] ^= 0x01
            await self.server.notify("tx", bytes(bad))  # Damaged telemetry frame.
            await self.server.notify("tx", frames.build("N", 1, 20))  # A phone-link kind injected on the adapter link.
            await asyncio.sleep(1)
            stats = await self.stats()
            if stats["obd"].get("B", {}).get("corrupt") != 1 or stats["obd"]["isolation"]["foreign"] != 1:
                raise RuntimeError("damaged or foreign frame not detected on the adapter link")
            if any(stats["phone"]["isolation"].values()):
                raise RuntimeError("adapter-link injection reached the phone link")
            self.note("host_detector=obd_corrupt_and_foreign fired=1")
            await self.cmd("clear obd")
            await self.batch("obd", "tx m M 0 4 0")

        async def obd_interrupted():
            self.server.stall_reads = True
            await self.batch("obd", "tx r R 20 1 0", expect=False)
            self.server.stall_reads = False
            if (await self.status())["obd"]["link"] != "0":
                raise RuntimeError("stalled request did not end the adapter link")
            await asyncio.sleep(9)  # Windows finishes the abandoned request.
            await self.obd_link(fresh=False)

        async def obd_rapid():
            for _ in range(5):
                await self.cmd("obd leave")
                await self.obd_link(fresh=False)

        async def obd_rediscovery():
            for _ in range(10):
                await self.cmd("obd discover")
            await self.cmd("obd sub tx")
            await self.cmd("obd sub elm")
            await self.batch("obd", "tx m M 0 4 0")

        async def obd_hang_return():
            await obd_pause_return(advertising=True)

        async def obd_pause_return(advertising=False):
            # The adapter stops answering and notifying (and advertising, unless `advertising`), then returns.
            await self.cmd("obd watch 3000")
            await self.cmd("obd auto 5")
            stop = asyncio.Event()
            keepalive = asyncio.ensure_future(self.server.stream("K", 5, 1, 600, stop))
            await asyncio.sleep(4)
            since = board.mark()
            stop.set()
            await keepalive
            self.server.pause(advertising)
            await asyncio.sleep(8)
            self.server.resume(advertising)
            stop = asyncio.Event()
            keepalive = asyncio.ensure_future(self.server.stream("K", 5, 1, 600, stop))
            try:
                recovered = await board.run(board.wait_line, lambda f: "recovered" in f and f.get("ln") == "obd", since, 90)
                if recovered["recovered"] != "1":
                    raise RuntimeError("no autonomous recovery")
                self.note("host_autonomous=obd since_loss_us=%s" % recovered["since_loss_us"])
                await self.batch("obd", "tx m M 0 3 0")
            finally:
                await self.cmd("obd auto 0")
                await self.cmd("obd watch 0")
                stop.set()
                await keepalive

        async def obd_recreated_return():
            # The adapter service is torn down and created again. Windows then advertises from a new
            # private address that the board, without the adapter's IRK in this bench configuration,
            # cannot match to its bond. Autonomous recovery is attempted and recorded; then the host
            # pairs again so the remaining tests start from a usable link.
            try:
                await obd_shutdown_return()
            finally:
                if (await self.status())["obd"]["link"] != "1":
                    await self.forget_obd()
                    await asyncio.sleep(2)
                    await self.obd_link(fresh=True)

        for label, action in (("graceful", obd_graceful), ("hang_return", obd_hang_return),
                              ("readvertise_return", obd_pause_return),
                              ("recreated_return", obd_recreated_return),
                              ("auth_failure", obd_auth_failure), ("delayed_incomplete", obd_delayed_incomplete),
                              ("malformed", obd_malformed), ("interrupted", obd_interrupted),
                              ("rapid_reconnect", obd_rapid), ("rediscovery", obd_rediscovery)):
            self.phase("faults_obd")
            await self.with_background("obd", label, action)

        # -- phone link faults, adapter link carrying 1 Hz --
        async def wait_advertising(since):
            await board.run(board.wait_line,
                            lambda f: f.get("advertising") == "1" and f.get("autonomous") == "1", since, 20)

        async def phone_graceful():
            since = board.mark()
            await self.client.disconnect()
            await wait_advertising(since)
            await self.phone_link(fresh=False)

        async def phone_shutdown_return():
            # The phone stops sending keepalives; the board drops the silent link and advertises again.
            await self.cmd("phone watch 3000")
            since = board.mark()
            try:
                silent = await board.run(board.wait_line, lambda f: "peer_silent" in f and f.get("ln") == "phone", since, 15)
                self.note("host_silent=phone silent_us=%s" % silent["silent_us"])
                await wait_advertising(since)
            finally:
                await self.cmd("phone watch 0")
            await self.client.disconnect()
            await asyncio.sleep(2)
            await self.phone_link(fresh=False)

        async def phone_auth_failure():
            since = board.mark()
            await self.client.disconnect()
            await wait_advertising(since)
            if not await self.client.pairing.forget():
                raise RuntimeError("Windows kept the phone bond")
            status = await self.phone_link(fresh=True, pin_for_board=new_passkey())
            self.note("host_wrong_passkey=%s" % status)
            await self.client.disconnect()
            await asyncio.sleep(2)
            if status == "PAIRED" or (await self.status())["phone"]["link"] != "0":
                raise RuntimeError("wrong passkey produced a phone link")
            await self.client.pairing.forget()
            await self.phone_link(fresh=True)

        async def phone_delayed():
            # The phone answers a time read late (within, then beyond, the board's 3 s deadline).
            self.time_server.delay = 1.5
            await self.batch("ptime", "time 2 0")
            self.time_server.delay = 5.0
            since = board.mark()
            await self.batch("ptime", "time 1 0", expect=False)
            self.time_server.delay = 0.0
            await wait_advertising(since)  # The board drops the link with the unanswered request.
            await self.client.disconnect()
            await asyncio.sleep(6)
            await self.phone_link(fresh=False)

        async def phone_malformed():
            await self.cmd("clear phone")
            bad = bytearray(frames.build("N", 1, 20))
            bad[9] ^= 0x01
            await self.client.client.write_gatt_char(str(self.uuids["ph_rx"]), bytes(bad), response=True)
            await self.client.client.write_gatt_char(str(self.uuids["ph_rx"]), b"N\x00\x00", response=True)
            await self.client.client.write_gatt_char(str(self.uuids["ph_rx"]), frames.build("B", 1, 12), response=True)
            await asyncio.sleep(1)
            stats = await self.stats()
            if stats["phone"].get("N", {}).get("corrupt") != 2 or stats["phone"]["isolation"]["foreign"] != 1:
                raise RuntimeError("damaged, short or foreign frame not detected on the phone link")
            if any(stats["obd"]["isolation"].values()):
                raise RuntimeError("phone-link injection reached the adapter link")
            self.note("host_detector=phone_corrupt_and_foreign fired=1")
            await self.cmd("clear phone")

        async def phone_interrupted():
            since = board.mark()
            flood = asyncio.ensure_future(self.batch("phone", "tx t Y 244 200000 0", expect=None, timeout=120))
            await asyncio.sleep(1.5)
            await self.client.disconnect()
            summary = await flood
            if summary["ok"] == summary["attempts"] == "200000":
                raise RuntimeError("batch was not interrupted")
            await wait_advertising(since)
            self.client.take()
            await self.phone_link(fresh=False)

        async def phone_rapid():
            for _ in range(5):
                since = board.mark()
                await self.client.disconnect()
                await wait_advertising(since)
                await self.phone_link(fresh=False)

        async def phone_rediscovery():
            for _ in range(10):
                await self.cmd("ptime discover")
            await self.batch("ptime", "time 2 0")

        for label, action in (("graceful", phone_graceful), ("shutdown_return", phone_shutdown_return),
                              ("auth_failure", phone_auth_failure), ("delayed", phone_delayed),
                              ("malformed", phone_malformed), ("interrupted", phone_interrupted),
                              ("rapid_reconnect", phone_rapid), ("rediscovery", phone_rediscovery)):
            self.phase("faults_phone")
            await self.with_background("phone", label, action)

        # -- both links --
        self.phase("faults_both")
        self.note("host_test=both_down_up begin=1")
        begin = time.monotonic()
        try:
            since = board.mark()
            await asyncio.gather(self.cmd("obd leave"), self.client.disconnect())
            await wait_advertising(since)
            await asyncio.gather(self.obd_link(fresh=False), self.phone_link(fresh=False))
            ok = await self.require_two_links("both_down_up")
        except Exception as error:  # noqa: BLE001
            ok = False
            self.note("host_both_error=1 error=%s" % type(error).__name__)
        self.check("both_down_up", ok, recover_ms=int((time.monotonic() - begin) * 1000))
        await self.concurrent("after_both_down_up", 1, self.seconds(20))

    async def pairing(self, count=10):
        """Fresh authenticated pairing on each link repeatedly while the other link stays up."""
        self.phase("pairing")
        count = 2 if self.smoke else count
        for link in ("obd", "phone"):
            for attempt in range(count):
                begin = time.monotonic()
                try:
                    if link == "obd":
                        await self.cmd("obd leave")
                        await self.forget_obd()
                        await asyncio.sleep(2)
                        await self.obd_link(fresh=True)
                    else:
                        since = self.board.mark()
                        await self.client.disconnect()
                        await self.board.run(self.board.wait_line,
                                             lambda f: f.get("advertising") == "1" and f.get("autonomous") == "1",
                                             since, 20)
                        await self.client.pairing.forget()
                        await asyncio.sleep(2)
                        await self.phone_link(fresh=True)
                    ok = await self.require_two_links("pairing_%s_%d" % (link, attempt))
                except Exception as error:  # noqa: BLE001  Recorded, then the link is restored.
                    ok = False
                    self.note("host_pairing_error=1 ln=%s error=%s" % (link, type(error).__name__))
                    await self.restore_links()
                self.check("pairing_%s_%d" % (link, attempt), ok, elapsed_ms=int((time.monotonic() - begin) * 1000))

    async def restore_links(self):
        """Host-commanded restoration of whichever link is down, from fresh pairing."""
        state = await self.status()
        if state["obd"]["link"] != "1":
            await self.cmd("obd leave", success=None)
            await self.forget_obd()
            await asyncio.sleep(2)
            await self.obd_link(fresh=True)
        if state["phone"]["link"] != "1" or state["phone"]["auth"] != "1":
            await self.client.disconnect()
            await self.client.pairing.forget()
            await asyncio.sleep(2)
            await self.phone_link(fresh=True)

    async def setup(self):
        """Both links from fresh pairing; one failed attempt is recorded and retried once."""
        self.phase("setup")
        await self.radio_on()
        try:
            await self.both_links(fresh=True)
            self.check("setup_first_attempt", True)
        except Exception as error:  # noqa: BLE001
            self.check("setup_first_attempt", False, error=type(error).__name__)
            await self.restore_links()
            await self.require_two_links("setup_retry")

    async def radio_cycles(self, count=20):
        """Repeated full stack shutdown and initialization, memory recorded after each."""
        self.phase("radio_cycles")
        count = 3 if self.smoke else count
        await self.client.disconnect()
        for cycle in range(count):
            # A 15 s stop was observed (probe 2 and the first qualification run); allow it and time it.
            begin = time.monotonic()
            await self.cmd("off", timeout=60)
            self.note("host_off=1 cycle=%d off_ms=%d" % (cycle, int((time.monotonic() - begin) * 1000)))
            await asyncio.sleep(1)
            await self.cmd("sample")
            await self.radio_on()
            await asyncio.sleep(1)
        await self.forget_all()
        await asyncio.sleep(3)
        await self.both_links(fresh=True)
        await self.concurrent("after_radio_cycles", 1, self.seconds(20))

    async def restart(self):
        """Software restart; RAM bonds are lost, so both links pair again from fresh."""
        self.phase("restart")
        await self.client.disconnect()
        boots = self.board.boots
        since = self.board.mark()
        begin = time.monotonic()
        self.board.port.write(b"%d restart\n" % next(self.board.ids))
        await self.board.run(self.board.wait_line, lambda f: f.get("state") == "boot", since, 30)
        self.check("restart_boot", self.board.boots == boots + 1, boot_ms=int((time.monotonic() - begin) * 1000))
        await asyncio.sleep(2)
        await self.forget_all()
        await asyncio.sleep(3)
        await self.radio_on()
        await self.both_links(fresh=True, order="phone_first")
        self.check("restart_recovered", True, recover_ms=int((time.monotonic() - begin) * 1000))
        await self.concurrent("after_restart", 1, self.seconds(20))

    # ---- feasibility probe: does one Windows PC hold both links, and in which order? ----
    async def probe(self):
        for order in ("obd_first", "phone_first"):
            self.phase("probe_" + order)
            await self.radio_on()  # New board addresses for each order.
            for name in (("obd", "phone") if order == "obd_first" else ("phone", "obd")):
                begin = time.monotonic()
                try:
                    await (self.obd_link(True) if name == "obd" else self.phone_link(True))
                    ok, error = 1, "none"
                except Exception as caught:  # noqa: BLE001  The probe records every outcome.
                    ok, error = 0, type(caught).__name__
                self.note("host_probe=%s_%s ok=%d error=%s elapsed_ms=%d" % (
                    order, name, ok, error, (time.monotonic() - begin) * 1000))
            await asyncio.sleep(5)
            await self.require_two_links("probe_" + order)
            await self.client.disconnect()
            await asyncio.sleep(1)
            if (await self.status())["obd"]["link"] == "1":
                await self.cmd("obd leave", success=None)
            await self.forget_all()
            await asyncio.sleep(4)
            await self.cmd("off", timeout=15)

    # ---- configuration characterization (one configuration per fresh boot) ----
    async def characterize(self, config, dwell):
        dwell = self.seconds(dwell)
        self.phase("disabled")
        await asyncio.sleep(dwell / 2)
        if config == "b":
            await self.radio_on(advertise=False)
            await self.obd_link(fresh=True)
            self.phase("b_idle")
            await asyncio.sleep(dwell / 2)
            self.phase("b_load")
            await self.concurrent("b_5hz", 5, dwell, phone=False)
        elif config == "c":
            await self.radio_on()
            await self.phone_link(fresh=True)
            self.phase("c_idle")
            await asyncio.sleep(dwell / 2)
            self.phase("c_load")
            await self.concurrent("c_5hz", 5, dwell, obd=False)
        elif config == "d":
            self.withdraw()  # No adapter stand-in: scans find nothing, the phone stand-in stays away.
            await self.radio_on()
            self.phase("d_disconnected")
            end = time.monotonic() + dwell
            while time.monotonic() < end:
                await self.cmd("obd scan", success=False)  # No adapter is serving: nothing found.
                await asyncio.sleep(10)
        else:
            await self.radio_on()
            await self.both_links(fresh=True)
            self.phase("%s_connected_idle" % config)
            await asyncio.sleep(dwell)
            if config == "f":
                self.phase("f_load")
                await self.concurrent("f_5hz", 5, dwell)
            elif config == "g":
                self.phase("g_stress")
                end = time.monotonic() + dwell
                while time.monotonic() < end:
                    await self.stress()
                    self.phase("g_stress")
        if config in "efg":
            await self.require_two_links("characterize_" + config)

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
    parser.add_argument("--section", choices=["probe", "pairing", "workload", "endurance", "cycles", "faults", "stress",
                                              "config-b", "config-c", "config-d", "config-e",
                                              "config-f", "config-g"], default="workload")
    parser.add_argument("--iddist", type=int, choices=[0, 1], default=0, help="board identity-key distribution")
    parser.add_argument("--theirdist", type=int, choices=[0, 1], default=0, help="peer identity-key distribution")
    parser.add_argument("--dwell", type=int, default=120)
    args = parser.parse_args()
    board = await asyncio.to_thread(DualBoard, args.port, args.output)
    bench = Bench(board, args.smoke, args.iddist, args.theirdist)
    try:
        await bench.cmd("ping")
        await bench.serve()
        if args.section.startswith("config-"):
            await bench.characterize(args.section[-1], args.dwell)
        elif args.section == "probe":
            await bench.probe()
        else:
            await bench.setup()
            if args.section == "pairing":
                await bench.pairing()
            elif args.section == "workload":
                await bench.workload()
            elif args.section == "endurance":
                await bench.endurance()
                await bench.stress()
            elif args.section == "cycles":
                await bench.cycles()
            elif args.section == "stress":
                # Per-task CPU attribution over a representative window, then the stress rounds.
                bench.phase("cpu_attribution")
                await bench.cmd("tasks")
                await bench.concurrent("cpu_5hz", 5, bench.seconds(30))
                await bench.cmd("tasks")
                await bench.stress()
            elif args.section == "faults":
                await bench.faults()
                await bench.radio_cycles()
                await bench.restart()
        print("dual qualification section completed: " + args.section, flush=True)
    finally:
        try:
            await bench.close()
        finally:
            board.close()


if __name__ == "__main__":
    asyncio.run(main())
