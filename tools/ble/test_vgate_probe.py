"""Offline tests for vgate_probe helpers (no BLE stack: `bleak` is replaced by a stub)."""
import asyncio
import sys
import types
from unittest import TestCase


class _Scanner:
    result = None

    @staticmethod
    async def find_device_by_name(name, timeout):
        _Scanner.asked = (name, timeout)
        return _Scanner.result


sys.modules.setdefault("bleak", types.SimpleNamespace(BleakClient=object, BleakScanner=_Scanner))
import vgate_probe  # noqa: E402  (after the stub)


class FindTest(TestCase):
    def setUp(self):
        self.records = []
        vgate_probe.BleakScanner = _Scanner

    def log(self, **record):
        self.records.append(record)

    def test_not_found_is_logged_before_exit(self):
        _Scanner.result = None
        with self.assertRaises(SystemExit) as cm:
            asyncio.run(vgate_probe.find("IOS-Vlink", self.log))
        self.assertIn("IOS-Vlink not found within 15 s", str(cm.exception.code))
        self.assertEqual(self.records, [{"event": "not_found", "name": "IOS-Vlink", "timeout_s": 15}])
        self.assertEqual(_Scanner.asked, ("IOS-Vlink", 15))

    def test_found_logs_nothing(self):
        _Scanner.result = dev = object()
        self.assertIs(asyncio.run(vgate_probe.find("IOS-Vlink", self.log)), dev)
        self.assertEqual(self.records, [])
