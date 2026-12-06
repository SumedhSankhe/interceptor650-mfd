"""Phone-link stand-in for issue #126: a Windows PC connects to the board's pod advertisement as a central.

The live image advertises as the Tripper pod (local name RE_DISP) and takes the phone's link as a peripheral. This
script plays only the link part of the phone: it finds the advertisement, opens a GATT session (which makes Windows
connect), keeps the link up for --hold seconds and then closes it. It reads and writes nothing on the board, so the
board sees a central that never sends pod frames: enough to put the board in the "phone linked, pod advertising"
state in which the Vgate connect failed (#126), with tools/obd/vgate_sim.py as the adapter.

    python tools/ble/phone_link.py [--hold 60] [--name RE_DISP] [--scan 30]

Windows only. Needs winrt-Windows.Devices.Bluetooth, .Advertisement and .GenericAttributeProfile (4.x). Every event
goes to stdout with host UTC timestamps. No address is printed.
"""
import argparse
import asyncio
import datetime
import sys


def log(text):
    stamp = datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")
    print(f"{stamp} PHONE {text}", flush=True)


async def find(name, seconds):
    from winrt.windows.devices.bluetooth.advertisement import (BluetoothLEAdvertisementWatcher,
                                                                BluetoothLEScanningMode)
    loop = asyncio.get_running_loop()
    found = loop.create_future()
    watcher = BluetoothLEAdvertisementWatcher()
    watcher.scanning_mode = BluetoothLEScanningMode.ACTIVE

    def received(_, args):
        if args.advertisement.local_name == name and not found.done():
            result = (args.bluetooth_address, args.bluetooth_address_type, args.raw_signal_strength_in_dbm)
            loop.call_soon_threadsafe(lambda: found.done() or found.set_result(result))

    token = watcher.add_received(received)
    watcher.start()
    try:
        return await asyncio.wait_for(found, seconds)
    finally:
        watcher.stop()
        watcher.remove_received(token)


async def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--name", default="RE_DISP", help="advertised local name to connect to (default RE_DISP)")
    parser.add_argument("--hold", type=float, default=60.0, help="seconds to keep the link (default 60)")
    parser.add_argument("--scan", type=float, default=30.0, help="seconds to look for the advertisement (default 30)")
    args = parser.parse_args(argv)

    from winrt.windows.devices.bluetooth import (BluetoothCacheMode, BluetoothConnectionStatus, BluetoothLEDevice)
    from winrt.windows.devices.bluetooth.genericattributeprofile import GattSession

    log(f"scan name={args.name}")
    try:
        address, address_type, rssi = await find(args.name, args.scan)
    except asyncio.TimeoutError:
        log("scan result=not_found")
        return 1
    log(f"scan result=found rssi={rssi}")
    device = await BluetoothLEDevice.from_bluetooth_address_with_bluetooth_address_type_async(address, address_type)
    if device is None:
        log("connect result=no_device")
        return 1
    session = await GattSession.from_device_id_async(device.bluetooth_device_id)
    session.maintain_connection = True  # Windows keeps the link while the session lives
    loop = asyncio.get_running_loop()

    def status_changed(dev, _):
        state = "connected" if dev.connection_status == BluetoothConnectionStatus.CONNECTED else "disconnected"
        loop.call_soon_threadsafe(log, f"link state={state}")

    token = device.add_connection_status_changed(status_changed)
    services = await device.get_gatt_services_async(BluetoothCacheMode.UNCACHED)  # forces the connection
    log(f"connect gatt_status={int(services.status)} services={len(services.services)}")
    try:
        await asyncio.sleep(args.hold)
    finally:
        device.remove_connection_status_changed(token)
        session.maintain_connection = False
        session.close()
        device.close()
        log("link action=closed")
    return 0


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
