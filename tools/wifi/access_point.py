"""Qualify a temporary ESP-hosted WPA2 network with the idle Windows WLAN adapter."""
import argparse

from pathlib import Path
import secrets
import subprocess
import tempfile
import time

from bench_host import Board, interface_ip, powershell, temporary_firewall
from endpoint import Endpoint
from protocol import batch


def wlan(*args):
    result = subprocess.run(["netsh", "wlan", *args], capture_output=True, timeout=15)
    if result.returncode:
        raise RuntimeError("Windows WLAN operation failed: " + args[0])


def discover(ssid, adapter):
    """Request a scan for the authorized SSID before asking WLAN to connect."""
    import ctypes
    from ctypes import wintypes
    import uuid
    guid = powershell("(Get-NetAdapter -Physical | Where-Object InterfaceType -eq 71).InterfaceGuid")
    iface = (ctypes.c_ubyte * 16).from_buffer_copy(uuid.UUID(guid.strip("{}")).bytes_le)
    api = ctypes.WinDLL("wlanapi")
    handle = wintypes.HANDLE()
    version = wintypes.DWORD()
    if api.WlanOpenHandle(2, None, ctypes.byref(version), ctypes.byref(handle)):
        raise RuntimeError("WLAN scan handle unavailable")
    class SSID(ctypes.Structure):
        _fields_ = [("length", wintypes.ULONG), ("value", ctypes.c_char * 32)]
    target = SSID(len(ssid), ssid.encode("ascii"))
    try:
        for attempt in range(3):
            code = api.WlanScan(handle, ctypes.byref(iface), ctypes.byref(target), None, None)
            if code:
                if attempt == 2:
                    raise RuntimeError(f"Windows directed scan returned {code}")
                time.sleep(2)
                continue
            time.sleep(3)
            listing = subprocess.run(["netsh","wlan","show","networks","interface="+adapter],
                                     capture_output=True, timeout=10)
            if ssid.encode("ascii") in listing.stdout:
                return
        raise RuntimeError("Windows did not discover the secured bench AP")
    finally:
        api.WlanCloseHandle(handle, None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("output")
    parser.add_argument("--firewall", action="store_true")
    args = parser.parse_args()
    # Do not interrupt an existing client connection.
    adapter = powershell("$a=@(Get-NetAdapter -Physical | Where-Object InterfaceType -eq 71); if ($a.Count -eq 1 -and $a[0].Status -eq 'Disconnected') {$a[0].Name}")
    if not adapter:
        raise RuntimeError("requires a single idle physical WLAN adapter")
    interface = "interface=" + adapter
    ssid = "MFD-" + secrets.token_hex(8)
    key = secrets.token_hex(16)
    profile = f"""<WLANProfile xmlns="http://www.microsoft.com/networking/WLAN/profile/v1"><name>{ssid}</name><SSIDConfig><SSID><name>{ssid}</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>manual</connectionMode><MSM><security><authEncryption><authentication>WPA2PSK</authentication><encryption>AES</encryption><useOneX>false</useOneX></authEncryption><sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>{key}</keyMaterial></sharedKey></security></MSM></WLANProfile>"""
    board = Board(args.port, args.output)
    added = False
    try:
        board.phase = "softap"
        board.cmd("ap " + ssid + " " + key)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "profile.xml"
            path.write_text(profile, encoding="utf-8")
            wlan("add", "profile", "filename=" + str(path), interface, "user=current")
            added = True
        for cycle in range(2):
            if cycle == 0:
                discover(ssid, adapter)
            else:
                time.sleep(3)  # Let the Windows adapter finish disconnecting.
            start = time.monotonic()
            wlan("connect", "name=" + ssid, interface)
            while "link=1 ip=1" not in board.cmd("status"):
                if time.monotonic() - start > 35:
                    raise RuntimeError("timed out waiting for client DHCP")
                time.sleep(.25)
            print(f"cycle={cycle+1} connect_dhcp_s={time.monotonic()-start:.3f}", flush=True)
            address = interface_ip(ap_client=True)
            if cycle == 0 and args.firewall:
                temporary_firewall(address)
            endpoint = Endpoint(address)
            try:
                endpoint.start()
                for kind, size in (("T", 1024), ("H", 256), ("U", 96), ("U", 1200), ("T", 8192)):
                    batch(board, kind, size, 12)
            finally:
                endpoint.close()
            wlan("disconnect", interface)
            for _ in range(30):
                if "link=0 ip=0" in board.cmd("status"):
                    break
                time.sleep(.25)
            else:
                raise RuntimeError("client disconnect was not observed")
    finally:
        try:
            if added:
                wlan("delete", "profile", "name=" + ssid, interface)
        finally:
            try:
                board.cmd("off")
            finally:
                board.close()


if __name__ == "__main__":
    main()
