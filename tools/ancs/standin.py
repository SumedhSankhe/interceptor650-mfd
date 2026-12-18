"""Windows radio driver for the ANCS stand-in: connect to the board as BLE central and publish a local
GATT server with the ANCS service on that same link.

UNTESTED ON HARDWARE (written without radio access). Whether Windows serves a local GattServiceProvider
service over a link that Windows itself initiated, with notifications, and whether it accepts the
official ANCS UUID, is unproven; see STANDIN.md. Run a probe first: `--scenario none`.

    python tools/ancs/standin.py LOG --name BOARD_NAME_SUBSTRING --scenario navigation_session
    python tools/ancs/standin.py LOG --address AA:BB:CC:DD:EE:FF --uuid-set test --scenario none

Needs Python 3.13 with bleak 3.1.0 (brings the WinRT projections) as in docs/verification/radio/ble.md.
winrt and bleak are imported lazily, so the pure modules and the unit tests run without them.
A pairing passkey, if the board uses one, is read from the environment variable named by
--passkey-env (default ANCS_STANDIN_PASSKEY); it is never logged. Pairing is temporary and removed on exit.

Every board command is logged with a host UTC timestamp. Exit status 2 means privacy violations.
"""
import argparse
import asyncio
import datetime
import json
import os
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "ble"))  # windows_peer imports frames from here.

import standin_protocol as P  # noqa: E402
import standin_scenarios as S  # noqa: E402


def uuid_set(name):
    """Official ANCS UUIDs, or a test set (first group replaced by 7E57000n) for a firmware built with
    a test-UUID option, in case Windows refuses the official service identifier."""
    official = dict(service=P.SERVICE_UUID, notification_source=P.NOTIFICATION_SOURCE_UUID,
                    control_point=P.CONTROL_POINT_UUID, data_source=P.DATA_SOURCE_UUID)
    if name == "official":
        return {k: uuid.UUID(v) for k, v in official.items()}
    return {k: uuid.UUID("7E57000%d" % i + v[8:]) for i, (k, v) in enumerate(official.items(), 1)}


class Link:
    def __init__(self, args, standin, log):
        self.a, self.standin, self.log = args, standin, log
        self.loop = asyncio.get_running_loop()
        self.ids = uuid_set(args.uuid_set)
        self.provider = None
        self.chars = {}
        self.tokens = []
        self.subscribed = asyncio.Event()
        self.client = self.device = self.pairing = None

    # -- GATT server --------------------------------------------------------------------------
    async def publish(self):
        from winrt.windows.devices.bluetooth import BluetoothError
        from winrt.windows.devices.bluetooth.genericattributeprofile import (
            GattCharacteristicProperties as Props, GattLocalCharacteristicParameters,
            GattProtectionLevel, GattServiceProvider, GattServiceProviderAdvertisingParameters)
        created = await GattServiceProvider.create_async(self.ids["service"])
        if created.error != BluetoothError.SUCCESS:
            raise RuntimeError("Windows refused to create the service (%s); try --uuid-set test" % created.error)
        self.provider = created.service_provider
        level = (GattProtectionLevel.PLAIN if self.a.plain
                 else GattProtectionLevel.ENCRYPTION_AND_AUTHENTICATION_REQUIRED)
        for name, props in (("notification_source", Props.NOTIFY), ("data_source", Props.NOTIFY),
                            ("control_point", Props.WRITE)):
            p = GattLocalCharacteristicParameters()
            p.characteristic_properties = props
            p.read_protection_level = level
            p.write_protection_level = level
            made = await self.provider.service.create_characteristic_async(self.ids[name], p)
            if made.error != BluetoothError.SUCCESS:
                raise RuntimeError("Windows refused characteristic " + name)
            self.chars[name] = made.characteristic
        cp = self.chars["control_point"]
        self.tokens.append((cp.remove_write_requested, cp.add_write_requested(self._on_write)))
        for name in ("notification_source", "data_source"):
            ch = self.chars[name]
            self.tokens.append((ch.remove_subscribed_clients_changed, ch.add_subscribed_clients_changed(
                lambda sender, _a, name=name: self.loop.call_soon_threadsafe(self._subs, name, len(sender.subscribed_clients)))))
        adv = GattServiceProviderAdvertisingParameters()
        adv.is_connectable = True
        adv.is_discoverable = False  # As TimeServer in tools/ble/windows_peer.py.
        self.provider.start_advertising_with_parameters(adv)
        self.log("standin event=published service=%s" % self.ids["service"])

    def unpublish(self):
        if self.provider:
            self.provider.stop_advertising()
            for remove, token in self.tokens:
                remove(token)
        self.provider, self.tokens, self.chars = None, [], {}

    def _subs(self, name, count):
        self.log("board->standin cccd %s subscribed=%s" % (name, bool(count)))
        self.standin.note_subscription(name, bool(count))
        if name == "notification_source" and count:
            self.subscribed.set()

    def _on_write(self, sender, args):
        deferral = args.get_deferral()

        async def run():
            try:
                request = await args.get_request_async()
                if request is None:
                    return
                from windows_peer import from_buffer
                outcome = self.standin.handle_control_point_write(from_buffer(request.value))
                if outcome.att_error is not None:
                    request.respond_with_protocol_error(outcome.att_error)
                    return
                request.respond()
                for piece in outcome.data_source:
                    await self.notify("data_source", piece)
            finally:
                deferral.complete()
        asyncio.run_coroutine_threadsafe(run(), self.loop)

    async def notify(self, name, value):
        from windows_peer import to_buffer
        ch = self.chars.get(name)
        clients = list(ch.subscribed_clients) if ch else []
        if not clients:
            self.log("standin event=notify_dropped characteristic=%s (no subscriber)" % name)
            return False
        result = await ch.notify_value_for_subscribed_client_async(to_buffer(value), clients[-1])
        return result.status == 0

    # -- GATT client side: connect to the board as central -----------------------------------------
    async def connect(self):
        from bleak import BleakClient, BleakScanner
        from winrt.windows.devices.bluetooth import BluetoothAddressType, BluetoothLEDevice
        from windows_peer import Pairing
        want_name, want_addr = (self.a.name or "").lower(), (self.a.address or "").upper()

        def match(device, adv):
            return ((want_addr and device.address.upper() == want_addr)
                    or (want_name and want_name in (adv.local_name or device.name or "").lower()))
        found = await BleakScanner.find_device_by_filter(match, timeout=self.a.scan_timeout)
        if found is None:
            raise TimeoutError("board advertiser not found")
        self.log("standin event=found")
        passkey = os.environ.get(self.a.passkey_env)
        if passkey:
            address = int(found.address.replace(":", ""), 16)
            self.device = await BluetoothLEDevice.from_bluetooth_address_with_bluetooth_address_type_async(
                address, BluetoothAddressType.RANDOM)
            self.pairing = Pairing()
            status, seconds = await self.pairing.pair(self.device, passkey)
            self.log("standin event=pair status=%s seconds=%.1f" % (status, seconds))
        self.client = BleakClient(found, disconnected_callback=lambda _: self.log("standin event=link_lost"),
                                  winrt={"use_cached_services": False})
        await self.client.connect(timeout=15)
        self.log("standin event=connected")

    async def disconnect(self):
        if self.client:
            try:
                await self.client.disconnect()
            except (OSError, asyncio.TimeoutError):
                pass
        if self.device:
            self.device.close()

    async def forget(self):
        if self.pairing:
            ok = await self.pairing.forget()
            self.log("standin event=forget removed=%s" % ok)

    # -- scenario actions ----------------------------------------------------------------------------
    async def execute(self, action):
        if action[0] == "source":
            self.log("standin->board notification_source %s" % action[1].hex())
            await self.notify("notification_source", action[1])
        elif action[0] == "pause":
            await asyncio.sleep(action[1])
        elif action[0] == "disconnect":
            self.log("standin event=disconnect_requested")
            await self.disconnect()
        elif action[0] == "service_changed":
            # Best effort: Windows exposes no Service Changed API; recreating the provider changes
            # the database and MAY make Windows indicate it. Unverified.
            self.log("standin event=service_changed_best_effort")
            self.unpublish()
            await asyncio.sleep(1.0)
            await self.publish()


async def main(args):
    out = open(args.log, "x", encoding="utf-8", newline="\n")

    def log(text):
        if out.closed:
            return
        line = "%s %s" % (P.utc_now(), text)
        print(line, flush=True)
        out.write(line + "\n")
        out.flush()

    allow = args.allow or [S.MAPS]
    standin = P.AncsStandIn(allowlist=allow, payload=args.payload, log=log)
    link = Link(args, standin, log)
    log("standin start scenario=%s payload=%d uuid_set=%s allow=%s" % (args.scenario, args.payload, args.uuid_set, allow))
    try:
        await link.publish()
        await link.connect()
        try:
            await asyncio.wait_for(link.subscribed.wait(), args.subscribe_timeout)
        except asyncio.TimeoutError:
            log("standin event=no_subscription_within_%ss (board never enabled Notification Source)" % args.subscribe_timeout)
        if args.scenario != "none":
            for step in S.all_scenarios()[args.scenario].steps:
                for action in S.actions_for(step, standin):
                    await link.execute(action)
        await asyncio.sleep(args.linger)
    finally:
        log("standin summary %s" % json.dumps(standin.report(), sort_keys=True))
        link.unpublish()
        await link.disconnect()
        await link.forget()
        out.close()
    return 2 if standin.violations else 0


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("log", help="new log file (must not exist)")
    p.add_argument("--name", help="substring of the board's advertised local name")
    p.add_argument("--address", help="board address as reported by the scanner")
    p.add_argument("--scenario", default="navigation_session", choices=["none"] + sorted(S.all_scenarios()))
    p.add_argument("--payload", type=int, default=P.DEFAULT_PAYLOAD, help="Data Source bytes per notification (MTU - 3)")
    p.add_argument("--uuid-set", choices=("official", "test"), default="official")
    p.add_argument("--plain", action="store_true", help="no encryption requirement on the characteristics")
    p.add_argument("--allow", action="append", help="allowlisted app id (default com.google.Maps); repeatable")
    p.add_argument("--passkey-env", default="ANCS_STANDIN_PASSKEY")
    p.add_argument("--scan-timeout", type=float, default=20.0)
    p.add_argument("--subscribe-timeout", type=float, default=60.0)
    p.add_argument("--linger", type=float, default=10.0, help="seconds to stay connected after the scenario")
    a = p.parse_args()
    if not (a.name or a.address):
        p.error("give --name or --address")
    sys.exit(asyncio.run(main(a)))
