"""Controlled Windows test peers for the BLE bench: a GATT server and a GATT client.

Both use only a session-random service identifier and a one-time passkey delivered
to the board over USB. Pairing is temporary and removed by `forget()`.
"""
import asyncio
import time

from winrt.windows.devices.bluetooth import (BluetoothAddressType, BluetoothError,
                                             BluetoothLEDevice)
from winrt.windows.devices.bluetooth.genericattributeprofile import (
    GattCharacteristicProperties as Properties, GattLocalCharacteristicParameters,
    GattProtectionLevel, GattProtocolError, GattServiceProvider,
    GattServiceProviderAdvertisingParameters, GattWriteOption)
from winrt.windows.devices.enumeration import (DeviceInformation, DevicePairingKinds,
                                               DevicePairingProtectionLevel,
                                               DevicePairingResultStatus)
from winrt.windows.storage.streams import DataReader, DataWriter

import frames


def now_us():
    return time.perf_counter_ns() // 1000


def to_buffer(data):
    writer = DataWriter()
    writer.write_bytes(data)
    return writer.detach_buffer()


def from_buffer(buffer):
    reader = DataReader.from_buffer(buffer)
    data = bytearray(reader.unconsumed_buffer_length)
    if data:
        reader.read_bytes(data)
    return bytes(data)


class Pairing:
    """Authenticated LE pairing by passkey entry, driven without the Windows pairing UI."""

    def __init__(self):
        self.pin = None
        self.device_id = None

    def _requested(self, sender, args):
        # The board displays (was provisioned with) the passkey; Windows enters it.
        if args.pairing_kind == DevicePairingKinds.PROVIDE_PIN and self.pin:
            pin, self.pin = self.pin, None
            args.accept_with_pin(pin)

    async def pair(self, device, pin):
        """Return (status name, seconds). Only PAIRED means a new authenticated bond."""
        self.pin = pin
        self.device_id = device.device_id
        custom = device.device_information.pairing.custom
        token = custom.add_pairing_requested(self._requested)
        begin = time.monotonic()
        try:
            result = await custom.pair_with_protection_level_async(
                DevicePairingKinds.PROVIDE_PIN,
                DevicePairingProtectionLevel.ENCRYPTION_AND_AUTHENTICATION)
        finally:
            custom.remove_pairing_requested(token)
            self.pin = None
        return DevicePairingResultStatus(result.status).name, time.monotonic() - begin

    async def forget(self):
        """Remove the temporary Windows bond. Returns True when nothing remains paired."""
        if not self.device_id:
            return True
        info = await DeviceInformation.create_from_id_async(self.device_id)
        # Unpair unconditionally: a failed pairing can leave an unpaired device entry behind.
        await info.pairing.unpair_async()
        info = await DeviceInformation.create_from_id_async(self.device_id)
        return not info.pairing.is_paired


class GattServer:
    """Windows as the peripheral: the stand-in for an adapter the board connects to."""

    def __init__(self, uuids, note):
        self.uuids, self.note = uuids, note
        self.loop = asyncio.get_running_loop()
        self.pairing = Pairing()
        self.next_pin = None
        self.device = None
        self.provider = None
        self.local = {}
        self.tokens = []
        self.rx = {}
        self.seq = {}
        self.info_size, self.generation = 20, 1
        self.stall_reads = self.mute_text = False
        self.pair_result = None
        self.pair_task = None
        self.text_requests = self.text_bad = 0
        self.peer_id = None  # Session of the most recent request; notifications go only there.
        self.long_size, self.partial = 0, bytearray()
        # Adapter-style reply shaping for the concurrent bench; the defaults keep the PR #26 behavior.
        self.reply_delay = self.chunk_gap = 0.0
        self.chunk_size = frames.CHUNK
        self.truncate = self.malformed = False
        self.metric_requests = 0
        self.muted = False

    async def start(self):
        created = await GattServiceProvider.create_async(self.uuids["service"])
        if created.error != BluetoothError.SUCCESS:
            raise RuntimeError("Windows could not create the diagnostic service")
        self.provider = created.service_provider
        secure = GattProtectionLevel.ENCRYPTION_AND_AUTHENTICATION_REQUIRED
        write = Properties.WRITE | Properties.WRITE_WITHOUT_RESPONSE
        layout = (("rx", write, secure), ("tx", Properties.NOTIFY, secure),
                  ("info", Properties.READ, secure), ("hello", Properties.READ, GattProtectionLevel.PLAIN),
                  ("nosub", Properties.READ, secure), ("elm_rx", write, secure),
                  ("elm_tx", Properties.NOTIFY, secure))
        for name, properties, protection in layout:
            parameters = GattLocalCharacteristicParameters()
            parameters.characteristic_properties = properties
            parameters.read_protection_level = protection
            parameters.write_protection_level = protection
            made = await self.provider.service.create_characteristic_async(self.uuids[name], parameters)
            if made.error != BluetoothError.SUCCESS:
                raise RuntimeError("Windows could not create characteristic " + name)
            self.local[name] = made.characteristic
        for name in ("rx", "elm_rx"):
            item = self.local[name]
            self.tokens.append((item.remove_write_requested, item.add_write_requested(
                lambda sender, args, name=name: self._dispatch(self._write(name, args), args))))
        for name in ("info", "hello", "nosub"):
            item = self.local[name]
            self.tokens.append((item.remove_read_requested, item.add_read_requested(
                lambda sender, args, name=name: self._dispatch(self._read(name, args), args))))
        self.advertise()

    def advertise(self):
        parameters = GattServiceProviderAdvertisingParameters()
        parameters.is_connectable = True
        parameters.is_discoverable = True
        self.provider.start_advertising_with_parameters(parameters)

    def pause(self, advertising=False):
        """The adapter stops answering (and, unless `advertising`, advertising) but keeps its service."""
        self.muted = True
        if self.provider and not advertising:
            self.provider.stop_advertising()

    def reset_faults(self):
        self.reply_delay = self.chunk_gap = 0.0
        self.chunk_size = frames.CHUNK
        self.truncate = self.malformed = self.mute_text = self.stall_reads = self.muted = False

    def resume(self, advertising=False):
        self.muted = False
        if self.provider and not advertising:
            self.advertise()

    def stop(self):
        """Withdraw the service, as when the peer application shuts down."""
        if self.provider:
            self.provider.stop_advertising()
            for remove, token in self.tokens:
                remove(token)
        self.tokens, self.local, self.provider = [], {}, None
        if self.device:
            self.device.close()
            self.device = None

    def _dispatch(self, coroutine, args):
        deferral = args.get_deferral()

        async def run():
            try:
                await coroutine
            finally:
                deferral.complete()
        asyncio.run_coroutine_threadsafe(run(), self.loop)

    async def _read(self, name, args):
        request = await args.get_request_async()
        if request is None or self.muted:
            return
        self.peer_id = args.session.device_id.id
        if name == "info" and self.stall_reads:
            # Interrupted operation: hold the response past the board's deadline.
            await asyncio.sleep(8)
            request.respond_with_protocol_error(GattProtocolError.unlikely_error)
            return
        if name == "info":
            value = frames.build("R", self.generation, self.info_size)
        else:
            value = frames.build("H" if name == "hello" else "X", 0, frames.FRAME_MIN)
        request.respond_with_value(to_buffer(value[request.offset:]))
        if name == "hello" and self.next_pin and not self.pair_task:
            self.pair_task = asyncio.ensure_future(self._pair(args.session.device_id.id))

    async def _pair(self, device_id):
        pin, self.next_pin = self.next_pin, None
        try:
            if self.device:
                self.device.close()
            self.device = await BluetoothLEDevice.from_id_async(device_id)
            self.pair_result = await self.pairing.pair(self.device, pin)
        except OSError as error:
            self.pair_result = ("ERROR_%08X" % (error.winerror & 0xFFFFFFFF), 0.0)
        finally:
            self.pair_task = None
        self.note("host_pair=%s host_pair_ms=%d secure_connections=%d" % (
            self.pair_result[0], self.pair_result[1] * 1000,
            bool(self.device and self.device.was_secure_connection_used_for_pairing)))

    async def _write(self, name, args):
        request = await args.get_request_async()
        if request is None or self.muted:
            return
        self.peer_id = args.session.device_id.id
        data = from_buffer(request.value)
        if request.option == GattWriteOption.WRITE_WITH_RESPONSE:
            request.respond()
        if name == "rx" and self.long_size:
            # Windows delivers a long write as offset parts; check the reassembled value.
            if request.offset == 0:
                self.partial = bytearray()
            self.partial[request.offset:request.offset + len(data)] = data
            if len(self.partial) < self.long_size:
                return
            data, self.partial = bytes(self.partial), bytearray()
        if name == "elm_rx":
            await self._text(data)
            return
        parsed = frames.check(data)
        kind = parsed[0].upper() if parsed else "Z"
        self.rx.setdefault(kind, frames.Tracker()).add(bool(parsed), parsed[1] if parsed else 0,
                                                       len(data), now_us())
        if parsed and parsed[0] == "C":
            await self.notify("tx", frames.build("c", parsed[1], len(data)))

    async def _text(self, data):
        parsed = frames.elm_parse_request(data)
        metric = None if parsed else frames.metric_parse_request(data)
        self.text_requests += 1
        if not parsed and not metric:
            self.text_bad += 1
            return
        if self.mute_text:
            return
        if metric:
            self.metric_requests += 1
        reply = frames.metric_response(*metric) if metric else frames.elm_response(*parsed)
        if self.malformed:
            # A complete reply with a damaged body: the board must detect it, not accept it.
            reply = reply[:1] + b"Z" + reply[2:]
        if self.truncate:
            reply = reply[:-1]  # The prompt never arrives: an incomplete reply.
        if self.reply_delay:
            await asyncio.sleep(self.reply_delay)
        for index, chunk in enumerate(frames.chunks(reply, self.chunk_size)):
            if index and self.chunk_gap:
                await asyncio.sleep(self.chunk_gap)
            await self.notify("elm_tx", chunk)

    async def notify(self, name, value):
        """Return True when the single subscribed client accepted the notification."""
        item = self.local.get(name)
        clients = list(item.subscribed_clients) if item else []
        if not clients:
            return False
        # Windows can retain the record of a departed subscriber and then waits on it,
        # so address only the client whose requests were seen last.
        current = [c for c in clients if c.session.device_id.id == self.peer_id] or clients[-1:]
        result = await item.notify_value_for_subscribed_client_async(to_buffer(value), current[0])
        return result.status == 0  # GattCommunicationStatus.SUCCESS

    def subscribed(self, name="tx"):
        item = self.local.get(name)
        return bool(item) and len(item.subscribed_clients) > 0

    async def stream(self, kind, size, hertz, seconds, stop=None):
        """Notify one frame per period. Returns (sent, accepted)."""
        sent = accepted = 0
        begin = time.monotonic()
        while time.monotonic() - begin < seconds and not (stop and stop.is_set()):
            self.seq[kind] = seq = self.seq.get(kind, 0) + 1
            sent += 1
            accepted += await self.notify("tx", frames.build(kind, seq, size))
            await asyncio.sleep(max(0, begin + sent / hertz - time.monotonic()))
        return sent, accepted

    async def flood(self, kind, size, count):
        """Queue `count` notifications back to back. Returns (accepted, seconds to queue).
        Windows accepts them faster than the link carries them; delivery is the board's count."""
        accepted, begin = 0, time.monotonic()
        for _ in range(count):
            self.seq[kind] = seq = self.seq.get(kind, 0) + 1
            accepted += await self.notify("tx", frames.build(kind, seq, size))
        return accepted, time.monotonic() - begin

    def take(self):
        """Return and reset the receive trackers."""
        stats, self.rx = self.rx, {}
        return stats


class GattClient:
    """Windows as the central: the stand-in for the phone that connects to the board."""

    def __init__(self, uuids, note):
        from bleak import BleakClient, BleakScanner  # Only the peripheral-role bench needs bleak.
        self._client_type, self._scanner = BleakClient, BleakScanner
        self.uuids, self.note = uuids, note
        self.pairing = Pairing()
        self.found = self.client = self.device = None
        self.rx = {}
        self.seq = {}
        self.echoes = {}
        self.lost = asyncio.Event()

    async def find(self, timeout=10):
        """Locate the one advertiser carrying the session service. Returns (seconds, rssi)."""
        wanted = str(self.uuids["service"])
        seen = {}

        def match(device, advertisement):
            if wanted in advertisement.service_uuids:
                seen["rssi"] = advertisement.rssi
                return True
            return False
        begin = time.monotonic()
        self.found = await self._scanner.find_device_by_filter(match, timeout=timeout)
        if self.found is None:
            raise TimeoutError("diagnostic advertiser not found")
        return time.monotonic() - begin, seen["rssi"]

    async def open_device(self):
        address = int(self.found.address.replace(":", ""), 16)
        self.device = await BluetoothLEDevice.from_bluetooth_address_with_bluetooth_address_type_async(
            address, BluetoothAddressType.RANDOM)
        if self.device is None:
            raise RuntimeError("Windows could not open the diagnostic device")

    async def pair(self, pin):
        await self.open_device()
        status, seconds = await self.pairing.pair(self.device, pin)
        self.note("host_pair=%s host_pair_ms=%d secure_connections=%d" % (
            status, seconds * 1000, bool(self.device.was_secure_connection_used_for_pairing)))
        return status

    async def connect(self):
        """Connect and discover. Returns seconds including Windows service discovery."""
        self.lost.clear()
        begin = time.monotonic()
        self.client = self._client_type(self.found, disconnected_callback=lambda _: self.lost.set(),
                                        winrt={"use_cached_services": False})
        await self.client.connect(timeout=15)
        return time.monotonic() - begin

    def layout(self):
        """Characteristic properties as discovered, keyed by role name."""
        service = self.client.services.get_service(str(self.uuids["service"]))
        if service is None:
            return None
        names = {str(value): name for name, value in self.uuids.items()}
        return {names.get(c.uuid, "other"): sorted(c.properties) for c in service.characteristics}

    async def subscribe(self, name="tx"):
        await self.client.start_notify(str(self.uuids[name]), self._notified)

    def _notified(self, sender, data):
        parsed = frames.check(data)
        stamp = now_us()
        kind = parsed[0].upper() if parsed else "Z"
        self.rx.setdefault(kind, frames.Tracker()).add(bool(parsed), parsed[1] if parsed else 0,
                                                       len(data), stamp)
        if parsed and parsed[0] == "c":
            waiter = self.echoes.pop(parsed[1], None)
            if waiter and not waiter.done():
                waiter.set_result(stamp)

    def frame(self, kind, size):
        self.seq[kind] = seq = self.seq.get(kind, 0) + 1
        return seq, frames.build(kind, seq, size)

    async def write(self, kind, size, response):
        """One write. Returns the microseconds until Windows completed it."""
        _, data = self.frame(kind, size)
        begin = now_us()
        await self.client.write_gatt_char(str(self.uuids["rx"]), data, response=response)
        return now_us() - begin

    async def echo(self, size, timeout=2.0):
        """Write without response and await the inverted notification. Returns microseconds or None."""
        seq, data = self.frame("C", size)
        waiter = self.echoes[seq] = asyncio.get_running_loop().create_future()
        begin = now_us()
        await self.client.write_gatt_char(str(self.uuids["rx"]), data, response=False)
        try:
            return await asyncio.wait_for(waiter, timeout) - begin
        except asyncio.TimeoutError:
            self.echoes.pop(seq, None)
            return None

    async def read(self, name="info"):
        """Returns (microseconds, bytes)."""
        begin = now_us()
        data = await self.client.read_gatt_char(str(self.uuids[name]))
        return now_us() - begin, bytes(data)

    def take(self):
        stats, self.rx = self.rx, {}
        return stats

    async def disconnect(self):
        if self.client:
            try:
                await self.client.disconnect()
            except (OSError, asyncio.TimeoutError):
                pass
            self.client = None
        if self.device:
            self.device.close()
            self.device = None


class TimeServer:
    """A phone-side GATT service with one Current Time layout value, read by the board as a GATT
    client over the phone link. It stands in for the iPhone's Current Time Service (#28); it is a
    session-specific 128-bit service, not the Bluetooth SIG CTS, and serves the PC's UTC clock."""

    def __init__(self, service_uuid, value_uuid, note):
        self.service_uuid, self.value_uuid, self.note = service_uuid, value_uuid, note
        self.loop = asyncio.get_running_loop()
        self.provider = self.value = self.token = None
        self.served = 0
        self.delay = 0.0  # Seconds before answering, for delayed-response faults.

    async def start(self):
        import datetime
        self._datetime = datetime
        created = await GattServiceProvider.create_async(self.service_uuid)
        if created.error != BluetoothError.SUCCESS:
            raise RuntimeError("Windows could not create the time service")
        self.provider = created.service_provider
        parameters = GattLocalCharacteristicParameters()
        parameters.characteristic_properties = Properties.READ
        # iOS refuses unencrypted Current Time reads (#28); require an authenticated link here too.
        parameters.read_protection_level = GattProtectionLevel.ENCRYPTION_AND_AUTHENTICATION_REQUIRED
        made = await self.provider.service.create_characteristic_async(self.value_uuid, parameters)
        if made.error != BluetoothError.SUCCESS:
            raise RuntimeError("Windows could not create the time characteristic")
        self.value = made.characteristic
        self.token = self.value.add_read_requested(self._read)
        advertising = GattServiceProviderAdvertisingParameters()
        advertising.is_connectable = True
        advertising.is_discoverable = False
        self.provider.start_advertising_with_parameters(advertising)

    def _read(self, sender, args):
        deferral = args.get_deferral()

        async def respond():
            try:
                request = await args.get_request_async()
                if request is None:
                    return
                if self.delay:
                    await asyncio.sleep(self.delay)
                moment = self._datetime.datetime.now(self._datetime.timezone.utc)
                value = frames.ctime_encode(moment, moment.microsecond * 256 // 1_000_000)
                request.respond_with_value(to_buffer(value[request.offset:]))
                self.served += 1
            finally:
                deferral.complete()
        asyncio.run_coroutine_threadsafe(respond(), self.loop)

    def stop(self):
        if self.provider:
            self.provider.stop_advertising()
            self.value.remove_read_requested(self.token)
        self.provider = self.value = self.token = None
