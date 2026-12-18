#!/usr/bin/env python3
"""Virtual BLE peers for the combined-radio diagnostic image (docs/verification/radio/virtual-coex.md).

Runs a Bumble virtual controller for esp-emu on TCP (default 9544) and two further Bumble
controllers on the same in-process LocalLink, each with its own host and static random identity:

  * VOBD-SIM (F0:0B:D0:00:00:01): peripheral and GATT server standing in for the OBD adapter. It
    notifies synthetic 'B' frames and answers synthetic metric requests (tools/ble/frames.py).
    These are not ELM327 commands, OBD-II PIDs or ECU values.
  * VPHONE (C0:FF:EE:00:00:02): central and GATT client standing in for the phone. It writes
    synthetic 'N' frames and verifies the board's 'S' notifications.

Neither is a model of a real adapter or of iOS. Faults are bounded and scheduled from the moment
each link is first established (seconds of host time; esp-emu runs near real time but not exactly).
Run only inside a network-less container (firmware/virtual/coex_run.sh). Bumble 0.0.236 tested.
"""
import argparse
import asyncio
import logging
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "ble"))
import frames  # noqa: E402  (repository codec shared with the firmware)

from bumble import hci, ll  # noqa: E402
from bumble import controller as bumble_controller  # noqa: E402
from bumble.controller import Controller  # noqa: E402
from bumble.core import AdvertisingData  # noqa: E402
from bumble.device import Device, Peer  # noqa: E402
from bumble.gatt import Characteristic, CharacteristicValue, Service  # noqa: E402
from bumble.host import Host  # noqa: E402
from bumble.link import LocalLink  # noqa: E402
from bumble.transport import open_transport  # noqa: E402

logging.basicConfig(level=logging.WARNING)
T0 = time.monotonic()
EMU_ADDR, OBD_ADDR, PHONE_ADDR = "00:11:22:33:44:55", "F0:0B:D0:00:00:01", "C0:FF:EE:00:00:02"
FRAME = 20


def uuid(n, svc):
    return f"0064666D-C05E-C05E-C05E-C05EC0{svc:02X}00{n:02X}"


OBD_SVC, OBD_DATA, OBD_RESP, OBD_CMD = (uuid(1, 0x0B), uuid(2, 0x0B), uuid(3, 0x0B), uuid(4, 0x0B))
PH_SVC, PH_RX, PH_TX = uuid(1, 0x0F), uuid(2, 0x0F), uuid(3, 0x0F)


def log(*parts):
    print(f"PEER t={time.monotonic() - T0:8.3f}", *parts, flush=True)


def patch_controller():
    """Fill gaps in Bumble's virtual controller that NimBLE relies on (as esp-emu's bumble_test.py)."""
    def ack_ok(self, command):
        params = hci.HCI_GenericReturnParameters(data=bytes([0]))
        if isinstance(command, hci.HCI_SyncCommand):
            return params
        self.send_hci_packet(hci.HCI_Command_Complete_Event(
            num_hci_command_packets=1, command_opcode=command.op_code, return_parameters=params))
        return None

    for name in ("on_hci_le_set_privacy_mode_command", "on_hci_le_clear_resolving_list_command",
                 "on_hci_le_add_device_to_resolving_list_command",
                 "on_hci_le_remove_device_from_resolving_list_command"):
        if not hasattr(Controller, name):
            setattr(Controller, name, ack_ok)


def controller(name, link, address, **kw):
    c = Controller(name, link=link, public_address=address, **kw)
    # LocalLink routes ACL data by the sender's random address; keep it equal to the identity.
    c.random_address = hci.Address(address, hci.Address.PUBLIC_DEVICE_ADDRESS)
    return c


def model_supervision_timeout(emu):
    """Bumble's controller resets nothing on HCI Reset, so after a board restart the peers would keep
    links to a board that no longer has them. A real peer sees a supervision timeout; model that by
    terminating the emulated chip's links with reason 0x08 (connection timeout) when its host resets."""
    original = emu.on_hci_reset_command

    def reset(command):
        links = list(emu.le_connections.values())
        for conn in links:
            conn.send_ll_control_pdu(ll.TerminateInd(hci.HCI_CONNECTION_TIMEOUT_ERROR))
            del emu.le_connections[conn.peer_address]
        if links:
            log(f"emu hci_reset terminated_links={len(links)} reason=0x08 (supervision-timeout model)")
        return original(command)

    emu.on_hci_reset_command = reset


def model_credit_return(emu, per_event, interval_ms, buffers):
    """Synthetic ACL credit model (off by default). Bumble's controller returns a Number Of Completed
    Packets event as soon as it receives each ACL packet, so the host never runs out of controller
    credit. With this model the emulated chip's controller returns at most `per_event` credits per
    link every `interval_ms`, as if packets left only at connection events, from `buffers` buffers.
    It is a stated assumption, not a model of the ESP32-S3 controller, whose buffer count and timing
    are not known here."""
    emu.total_num_le_acl_data_packets = buffers
    pending = {}
    original = bumble_controller.Connection.on_hci_acl_data_packet

    def on_acl(self, packet):
        if self.controller is not emu:
            return original(self, packet)
        self.assembler.feed_packet(packet)
        pending[self.handle] = pending.get(self.handle, 0) + 1

    async def release():
        while True:
            await asyncio.sleep(interval_ms / 1000)
            for handle in list(pending):
                n = min(per_event, pending[handle])
                if n:
                    pending[handle] -= n
                    emu.send_hci_packet(hci.HCI_Number_Of_Completed_Packets_Event(
                        connection_handles=[handle], num_completed_packets=[n]))
                if not pending[handle]:
                    del pending[handle]

    bumble_controller.Connection.on_hci_acl_data_packet = on_acl
    log(f"credit model per_event={per_event} interval_ms={interval_ms} buffers={buffers}")
    return release


def local_device(name, link, address):
    c = Controller(name + "-controller", link=link, public_address=address)
    host = Host()
    host.controller = c
    c.host = host
    return Device(name=name, address=hci.Address(address), host=host)


class Obd:
    def __init__(self, link, a):
        self.a = a
        self.device = local_device("VOBD-SIM", link, OBD_ADDR)
        self.conn = None
        self.first_us = None
        self.seq = 0
        self.stats = dict(tx=0, req=0, reply=0, delayed=0, malformed=0, bad_req=0, burst=0, connects=0, drops=0,
                          away=0)
        self.data = Characteristic(OBD_DATA, Characteristic.Properties.NOTIFY, Characteristic.Permissions.READABLE,
                                   b"")
        self.resp = Characteristic(OBD_RESP, Characteristic.Properties.NOTIFY, Characteristic.Permissions.READABLE,
                                   b"")
        self.cmd = Characteristic(
            OBD_CMD, Characteristic.Properties.WRITE | Characteristic.Properties.WRITE_WITHOUT_RESPONSE,
            Characteristic.Permissions.WRITEABLE, CharacteristicValue(write=self.on_cmd))
        self.device.add_service(Service(OBD_SVC, [self.data, self.resp, self.cmd]))
        self.device.on("connection", self.on_connection)
        self.away_until = 0.0

    def adv_data(self):
        return bytes(AdvertisingData([(AdvertisingData.FLAGS, bytes([0x06])),
                                      (AdvertisingData.COMPLETE_LOCAL_NAME, b"VOBD-SIM")]))

    async def start(self):
        await self.device.power_on()
        await self.advertise()

    async def advertise(self):
        await self.device.start_advertising(advertising_data=self.adv_data(), auto_restart=False)
        log("obd advertising")

    def on_connection(self, conn):
        self.conn = conn
        self.stats["connects"] += 1
        if self.first_us is None:
            self.first_us = time.monotonic()
        log(f"obd connected peer={conn.peer_address} n={self.stats['connects']}")
        conn.on("disconnection", self.on_disconnection)

    def on_disconnection(self, reason):
        self.stats["drops"] += 1
        log(f"obd disconnected reason={reason}")
        self.conn = None
        if time.monotonic() >= self.away_until:
            asyncio.get_running_loop().create_task(self.advertise())

    def on_cmd(self, conn, value):
        self.stats["req"] += 1
        parsed = frames.metric_parse_request(bytes(value))
        if parsed is None:
            self.stats["bad_req"] += 1
            return
        seq, metric = parsed
        asyncio.get_running_loop().create_task(self.reply(conn, seq, metric, self.stats["req"]))

    async def reply(self, conn, seq, metric, n):
        text = frames.metric_response(seq, metric)
        if self.a.delay_every and n % self.a.delay_every == 0:
            self.stats["delayed"] += 1
            log(f"obd fault=delay seq={seq} s={self.a.delay_s}")
            await asyncio.sleep(self.a.delay_s)
        if self.a.malformed_every and n % self.a.malformed_every == 0:
            self.stats["malformed"] += 1
            text = text[:1] + b"Z" + text[2:]  # corrupt one hex digit of the sequence
            log(f"obd fault=malformed seq={seq}")
        for chunk in frames.chunks(text, FRAME):
            if self.conn is not conn:
                return
            await self.device.notify_subscriber(conn, self.resp, chunk)
        self.stats["reply"] += 1

    async def run(self):
        period = 1.0 / self.a.obd_rate
        burst_done = drop_done = False
        while True:
            await asyncio.sleep(period)
            conn = self.conn
            if conn is None or self.first_us is None:
                continue
            since = time.monotonic() - self.first_us
            if self.a.obd_burst_at and not burst_done and since >= self.a.obd_burst_at:
                burst_done = True
                log(f"obd fault=burst frames={self.a.burst}")
                for _ in range(self.a.burst):
                    self.seq += 1
                    await self.device.notify_subscriber(conn, self.data, frames.build("B", self.seq, FRAME))
                    self.stats["burst"] += 1
            if self.a.obd_drop_at and not drop_done and since >= self.a.obd_drop_at:
                drop_done = True
                self.stats["away"] += 1
                self.away_until = time.monotonic() + self.a.obd_away
                log(f"obd fault=disappear away_s={self.a.obd_away}")
                await conn.disconnect()
                asyncio.get_running_loop().call_later(
                    self.a.obd_away, lambda: asyncio.get_running_loop().create_task(self.advertise()))
                continue
            self.seq += 1
            try:
                await self.device.notify_subscriber(conn, self.data, frames.build("B", self.seq, FRAME))
                self.stats["tx"] += 1
            except Exception as e:  # link dropped between the check and the send
                log(f"obd notify_error {type(e).__name__}")


class Phone:
    def __init__(self, link, a):
        self.a = a
        self.device = local_device("VPHONE", link, PHONE_ADDR)
        self.conn = None
        self.rx_char = None
        self.first_us = None
        self.tracker = frames.Tracker()
        self.seq = 0
        self.stats = dict(tx=0, tx_err=0, malformed=0, burst=0, connects=0, drops=0, connect_fail=0, away=0,
                          flood_rx=0, other_rx=0)
        # Totals over earlier connections; the tracker restarts with each connection, as the board's does.
        self.rx_done = dict(count=0, missing=0, duplicate=0, reordered=0, corrupt=0)
        self.target = None
        self.away_until = 0.0

    def on_adv(self, adv):
        name = adv.data.get(AdvertisingData.COMPLETE_LOCAL_NAME)
        if name in (b"MFD-COEX", "MFD-COEX") and self.target is None:
            self.target = adv.address

    def on_notify(self, value):
        value = bytes(value)
        ok = frames.check(value)
        if ok is not None and ok[0] == "X":
            self.stats["flood_rx"] += 1  # board flood frames (f_exh), counted apart from 'S'
            return
        if ok is not None and ok[0] != "S":
            self.stats["other_rx"] += 1
            return
        self.tracker.add(ok is not None, ok[1] if ok else 0, len(value), time.monotonic())

    def rx_totals(self):
        t = self.tracker
        return {k: self.rx_done[k] + getattr(t, k) for k in self.rx_done}

    async def connect_loop(self):
        await self.device.power_on()
        self.device.on("advertisement", self.on_adv)
        while True:
            if self.conn is not None or time.monotonic() < self.away_until:
                await asyncio.sleep(0.5)
                continue
            self.target = None
            await self.device.start_scanning(filter_duplicates=False)
            for _ in range(40):
                if self.target is not None:
                    break
                await asyncio.sleep(0.25)
            await self.device.stop_scanning()
            if self.target is None:
                continue
            try:
                conn = await self.device.connect(self.target, timeout=10)
                peer = Peer(conn)
                await peer.discover_services([PH_SVC])
                svc = peer.get_services_by_uuid(PH_SVC)[0] if peer.get_services_by_uuid(PH_SVC) else None
                if svc is None:
                    raise RuntimeError("phone service not found")
                await svc.discover_characteristics()
                rx = svc.get_characteristics_by_uuid(PH_RX)[0]
                tx = svc.get_characteristics_by_uuid(PH_TX)[0]
                await tx.discover_descriptors()
                for k in self.rx_done:
                    self.rx_done[k] += getattr(self.tracker, k)
                self.tracker = frames.Tracker()  # the board's sequence restarts after a reboot
                await tx.subscribe(self.on_notify)
                self.rx_char = rx
                self.conn = conn
                self.stats["connects"] += 1
                if self.first_us is None:
                    self.first_us = time.monotonic()
                log(f"phone connected peer={conn.peer_address} n={self.stats['connects']}")
                conn.on("disconnection", self.on_disconnection)
            except Exception as e:
                self.stats["connect_fail"] += 1
                log(f"phone connect_fail {type(e).__name__}: {e}")
                await asyncio.sleep(1)

    def on_disconnection(self, reason):
        self.stats["drops"] += 1
        log(f"phone disconnected reason={reason}")
        self.conn = None
        self.rx_char = None

    async def write(self, payload):
        try:
            await self.rx_char.write_value(payload, with_response=False)
            self.stats["tx"] += 1
        except Exception as e:
            self.stats["tx_err"] += 1
            log(f"phone write_error {type(e).__name__}")

    async def run(self):
        period = 1.0 / self.a.phone_rate
        burst_done = drop_done = False
        n = 0
        while True:
            await asyncio.sleep(period)
            if self.conn is None or self.rx_char is None:
                continue
            since = time.monotonic() - self.first_us
            if self.a.phone_drop_at and not drop_done and since >= self.a.phone_drop_at:
                drop_done = True
                self.stats["away"] += 1
                self.away_until = time.monotonic() + self.a.phone_away
                log(f"phone fault=disappear away_s={self.a.phone_away}")
                await self.conn.disconnect()
                continue
            if self.a.phone_burst_at and not burst_done and since >= self.a.phone_burst_at:
                burst_done = True
                log(f"phone fault=burst frames={self.a.burst}")
                for _ in range(self.a.burst):
                    self.seq += 1
                    await self.write(frames.build("N", self.seq, FRAME))
                    self.stats["burst"] += 1
            n += 1
            self.seq += 1
            payload = bytearray(frames.build("N", self.seq, FRAME))
            if self.a.phone_malformed_every and n % self.a.phone_malformed_every == 0:
                payload[-1] ^= 0xFF
                self.stats["malformed"] += 1
            await self.write(bytes(payload))


PEERS = []


def summary(obd, phone, label="summary"):
    t = phone.rx_totals() if phone else None
    log(label,
        *(f"obd_{k}={v}" for k, v in (obd.stats.items() if obd else ())),
        *(f"phone_{k}={v}" for k, v in (phone.stats.items() if phone else ())),
        *((f"phone_rx={t['count']}", f"phone_rx_missing={t['missing']}", f"phone_rx_dup={t['duplicate']}",
           f"phone_rx_reorder={t['reordered']}", f"phone_rx_corrupt={t['corrupt']}") if t else ()))


async def report(obd, phone, every):
    while True:
        await asyncio.sleep(every)
        summary(obd, phone)


async def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--port", type=int, default=9544)
    p.add_argument("--no-obd", action="store_true")
    p.add_argument("--no-phone", action="store_true")
    p.add_argument("--obd-rate", type=float, default=5.0, help="'B' notifications per second")
    p.add_argument("--phone-rate", type=float, default=5.0, help="'N' writes per second")
    p.add_argument("--delay-every", type=int, default=0, help="delay every Nth metric reply")
    p.add_argument("--delay-s", type=float, default=4.0)
    p.add_argument("--malformed-every", type=int, default=0, help="corrupt every Nth metric reply")
    p.add_argument("--phone-malformed-every", type=int, default=0, help="corrupt every Nth phone write")
    p.add_argument("--burst", type=int, default=100, help="frames per bounded burst")
    p.add_argument("--obd-burst-at", type=float, default=0)
    p.add_argument("--phone-burst-at", type=float, default=0)
    p.add_argument("--obd-drop-at", type=float, default=0)
    p.add_argument("--obd-away", type=float, default=20)
    p.add_argument("--phone-drop-at", type=float, default=0)
    p.add_argument("--phone-away", type=float, default=20)
    p.add_argument("--start-delay", type=float, default=0, help="seconds before peers power on")
    p.add_argument("--report-every", type=float, default=10)
    p.add_argument("--credit-model", metavar="PER_EVENT,INTERVAL_MS,BUFFERS",
                   help="synthetic ACL credit return for the emulated chip (default: Bumble's immediate return)")
    a = p.parse_args()
    if a.burst > 500:
        p.error("bursts are bounded to 500 frames")
    patch_controller()
    link = LocalLink()
    log(f"emu controller tcp-server:_:{a.port}")
    transport = await open_transport(f"tcp-server:_:{a.port}")
    emu = controller("emu-controller", link, EMU_ADDR, host_source=transport.source, host_sink=transport.sink)
    # The firmware scans with legacy commands (no CONFIG_BT_NIMBLE_EXT_ADV); report legacy PDUs.
    emu.le_features &= ~hci.LeFeatureMask.LE_EXTENDED_ADVERTISING
    model_supervision_timeout(emu)
    credit_task = None
    if a.credit_model:
        per_event, interval_ms, buffers = (int(x) for x in a.credit_model.split(","))
        credit_task = model_credit_return(emu, per_event, interval_ms, buffers)
    print("[*] Waiting for esp-emu to connect", flush=True)  # readiness line for the runner
    if a.start_delay:
        await asyncio.sleep(a.start_delay)
    obd = None if a.no_obd else Obd(link, a)
    phone = None if a.no_phone else Phone(link, a)
    PEERS[:] = [obd, phone]
    tasks = [asyncio.create_task(report(obd, phone, a.report_every))]
    if credit_task:
        tasks.append(asyncio.create_task(credit_task()))
    if obd:
        await obd.start()
        tasks.append(asyncio.create_task(obd.run()))
    if phone:
        tasks.append(asyncio.create_task(phone.connect_loop()))
        tasks.append(asyncio.create_task(phone.run()))
    log(f"peers obd={obd is not None} phone={phone is not None} obd_addr={OBD_ADDR} phone_addr={PHONE_ADDR}")
    await asyncio.gather(*tasks)


if __name__ == "__main__":
    import signal
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        if PEERS:
            summary(*PEERS, label="summary final")
