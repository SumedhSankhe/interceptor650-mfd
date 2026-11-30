"""Control the USB diagnostic commands; retain allowlisted, synthetic measurements only."""
import json
import queue
import re
import subprocess
import threading
import time
from pathlib import Path

import serial
from esptool.reset import HardReset

HERE = Path(__file__).resolve().parent


def powershell(script, input_data=None):
    result = subprocess.run(["powershell.exe","-NoProfile","-Command",script], input=input_data,
                            text=True,capture_output=True,timeout=45)
    if result.returncode:
        raise RuntimeError("Windows operation failed")
    return result.stdout.strip()


def hotspot(action, ssid="", password=""):
    result = subprocess.run(["powershell.exe","-NoProfile","-File",str(HERE/"hotspot.ps1"),action],
                            input=json.dumps(dict(ssid=ssid,password=password)),text=True,capture_output=True,timeout=45)
    if result.returncode:
        raise RuntimeError("session hotspot "+action+" failed")


def interface_ip(ap_client=False):
    selector = ("Get-NetAdapter -Physical | Where-Object { $_.InterfaceType -eq 71 -and $_.Status -eq 'Up' }"
                if ap_client else "Get-NetAdapter -IncludeHidden | Where-Object { $_.InterfaceDescription -like '*Wi-Fi Direct Virtual Adapter*' -and $_.Status -eq 'Up' }")
    script = f"$a=@({selector}); if ($a.Count -eq 1) {{ Get-NetIPAddress -InterfaceIndex $a[0].ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object {{ $_.AddressState -eq 'Preferred' -and $_.IPAddress -notlike '169.254.*' }} | Select-Object -ExpandProperty IPAddress }}"
    for _ in range(8):
        addr = powershell(script)
        if re.fullmatch(r"(\d{1,3}\.){3}\d{1,3}",addr):
            return addr
        time.sleep(1)
    raise RuntimeError("no unique active test-interface IPv4 address")


class Board:
    tag = "wifiq"  # Diagnostic log tag accepted from the firmware.

    def __init__(self, device, output):
        self.port = serial.Serial(port=None,baudrate=115200,timeout=.3,write_timeout=2)
        self.port.port = device
        self.port.dtr = self.port.rts = False
        self.port.open()
        self.events = queue.Queue()
        self.closed = threading.Event()
        self.phase = "boot"
        self.output = Path(output).open("x",encoding="utf-8",buffering=1)
        self.thread = threading.Thread(target=self.read,daemon=True)
        self.thread.start()
        HardReset(self.port,uses_usb=True).reset()
        time.sleep(2)

    def read(self):
        while not self.closed.is_set():
            line = self.port.readline().decode("utf-8",errors="replace").strip()
            match = re.fullmatch(r"I \((\d+)\) (%s|bench|example): (.+)" % self.tag,line)
            if not match:
                if any(k in line for k in ("Guru Meditation","abort() was called","assert failed","Task watchdog got triggered")):
                    self.output.write(json.dumps(dict(phase=self.phase,fault=True))+"\n")
                continue
            ms, tag, text = match.groups()
            if tag=="example" and not text.startswith(("refresh_ms=","first dashboard refresh:")):
                continue
            if tag==self.tag and not re.fullmatch(r"[a-z_]+=[A-Za-z0-9_.-]+(?: [a-z_]+=[A-Za-z0-9_.-]+)*",text):
                continue
            if tag=="bench" and not text.startswith("tick="):
                continue
            self.output.write(json.dumps(dict(ms=int(ms),phase=self.phase,tag=tag,text=text))+"\n")
            if tag==self.tag:
                self.events.put(text)

    def cmd(self, text, success=True, timeout=16):
        # Only the verb may appear in exceptions, never the provisioning arguments.
        self.port.write(text.encode("ascii")+b"\n")

        end=time.monotonic()+timeout
        result=[]
        while time.monotonic()<end:
            try:
                msg=self.events.get(timeout=max(.01,end-time.monotonic()))
            except queue.Empty:
                break
            result.append(msg)
            if msg.startswith("done="):
                if (msg=="done=0") != success:
                    raise RuntimeError("unexpected status for "+text.split()[0]+": "+msg)
                return result
        raise TimeoutError("USB command timeout: "+text.split()[0])

    def note(self, text):
        self.output.write(json.dumps(dict(phase=self.phase,tag="host",ms=0,text=text))+"\n")

    def close(self):
        self.closed.set()
        self.thread.join(2)
        self.port.close()
        self.output.close()


def temporary_firewall(address):
    """An elevated helper removes these two narrowly scoped rules on host exit."""
    import os
    import secrets
    import sys
    import ipaddress
    address = str(ipaddress.IPv4Address(address))
    name = "MFD-Bench-" + secrets.token_hex(8)
    def quoted(path):
        return "'" + str(path).replace("'", "''") + "'"
    arguments = subprocess.list2cmdline(["-NoProfile", "-File", str(HERE/"firewall.ps1"),
                                        "add", name, address, sys._base_executable, str(os.getpid())])
    powershell("Start-Process powershell.exe -WindowStyle Hidden -Verb RunAs -ArgumentList " + quoted(arguments))
    for _ in range(15):
        if powershell("if (@(Get-NetFirewallRule -Name " + quoted(name+"-*") + " -ErrorAction SilentlyContinue).Count -eq 2) {'ready'};exit 0") == "ready":
            return
        time.sleep(.5)
    raise RuntimeError("temporary bench firewall rules unavailable")