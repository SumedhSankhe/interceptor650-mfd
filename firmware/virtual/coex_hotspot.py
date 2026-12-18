#!/usr/bin/env python3
"""Echo service behind esp-emu's built-in access point (docs/verification/radio/virtual-coex.md).

esp-emu's user-mode network maps the gateway address to the container's loopback, so the firmware's
Wi-Fi station reaches this service at <gateway>:7777. Together with the emulator's WPA2 access point,
DHCP and NAT, it is a functional stand-in for the phone's Personal Hotspot. It does not model iOS,
cellular data or RF behaviour. Each 48-byte synthetic 'W' frame is echoed unchanged unless a
bounded fault is scheduled. Run only in a network-less container (firmware/virtual/coex_run.sh).
"""
import argparse
import asyncio
import time

FRAME = 48
T0 = time.monotonic()
stats = dict(connections=0, frames=0, echoed=0, delayed=0, corrupted=0, closed=0)


def log(*parts):
    print(f"HOTSPOT t={time.monotonic() - T0:8.3f}", *parts, flush=True)


async def serve(reader, writer, a):
    stats["connections"] += 1
    log(f"connection n={stats['connections']}")
    try:
        while True:
            data = await reader.readexactly(FRAME)
            stats["frames"] += 1
            n = stats["frames"]
            if a.close_every and n % a.close_every == 0:
                stats["closed"] += 1
                log(f"fault=close frame={n}")
                break
            if a.delay_every and n % a.delay_every == 0:
                stats["delayed"] += 1
                log(f"fault=delay frame={n} s={a.delay_s}")
                await asyncio.sleep(a.delay_s)
            if a.corrupt_every and n % a.corrupt_every == 0:
                stats["corrupted"] += 1
                log(f"fault=corrupt frame={n}")
                data = data[:-1] + bytes([data[-1] ^ 0xFF])
            writer.write(data)
            await writer.drain()
            stats["echoed"] += 1
    except (asyncio.IncompleteReadError, ConnectionError):
        pass
    finally:
        writer.close()


async def report(every):
    while True:
        await asyncio.sleep(every)
        log("summary", *(f"{k}={v}" for k, v in stats.items()))


async def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--port", type=int, default=7777)
    p.add_argument("--delay-every", type=int, default=0)
    p.add_argument("--delay-s", type=float, default=4.0)
    p.add_argument("--corrupt-every", type=int, default=0)
    p.add_argument("--close-every", type=int, default=0)
    p.add_argument("--report-every", type=float, default=10)
    a = p.parse_args()
    server = await asyncio.start_server(lambda r, w: serve(r, w, a), "127.0.0.1", a.port)
    log(f"listening port={a.port}")
    asyncio.create_task(report(a.report_every))
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    import signal
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        log("summary final", *(f"{k}={v}" for k, v in stats.items()))
