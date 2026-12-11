import unittest

import summarize

LOG = [
    "2026-12-03T10:00:00.000Z I (100) cts: CTS boot us=1",
    "2026-12-03T10:00:01.000Z HOST note key on",
    "2026-12-03T10:00:05.000Z I (5000) obd: OBD status t_s=5 acq=polling link=1 ecu=1 timeouts=0 stack_hwm=4000 elf=x",
    "2026-12-03T10:00:06.000Z I (6000) obd: OBD ev m=voltage q=valid src=adapter v=12.400 at=6000 ok=1",
    "2026-12-03T10:00:06.500Z I (6500) obd: OBD reading m=voltage q=valid src=adapter v=13.400 at=6000",
    "2026-12-03T10:00:07.000Z HOST note battery 13.30 V key on",
    "2026-12-03T10:00:08.000Z POD state t_us=8 what=time detail=10:00",
    "2026-12-03T10:00:09.000Z POD nav t_us=9 b1=45 icon=14 dist=400 unit=1 applied=active",
    "2026-12-03T10:00:10.000Z I (10000) mfd: step=2 free=120000 min=77000 largest=36864",
    "2026-12-03T10:01:00.000Z CTS link=1 itvl_us=30000 latency=0 timeout_ms=720 enc=0",
    "2026-12-03T10:01:01.000Z POD tx t_us=1 hex=30303030303030303030000000000000000049c2 rc=0",
    "2026-12-03T10:01:03.000Z POD nav t_us=3 b1=45 icon=15 dist=100 unit=1 applied=active",
    "2026-12-03T10:02:00.000Z CTS link=0 reason=520 gen=3 us=9",
    "2026-12-03T10:02:01.000Z CTS link=1 itvl_us=30000 latency=0 timeout_ms=720 enc=0",
    "2026-12-03T10:02:01.500Z CTS stale-callback cb=on_local_before status=7 gen=3 now=4",
    "2026-12-03T10:02:02.000Z POD state t_us=5 what=error detail=-",
    "2026-12-03T10:02:03.000Z CTS link=0 reason=531 gen=4 us=10",
]


class SummarizeTest(unittest.TestCase):
    def report(self):
        lines = [(summarize.datetime.fromisoformat(l[:23]), l[25:]) for l in LOG]
        return summarize.summarize(lines)

    def test_sections(self):
        r = self.report()
        self.assertIn("Boots seen 1", r)
        self.assertIn("key on", r)
        self.assertIn("link (link != 0): 1 of 1", r)
        self.assertIn("min 4000", r)
        self.assertIn("77000 B", r)
        self.assertIn("voltage", r)
        self.assertIn("applied {'active': 2}", r)
        self.assertIn("board 10:00", r)

    def test_bike_status(self):
        lines = [
            "+1.000 I (1000) obd: OBD param pid=0101 name=monitor_status q=valid link=1 t=1000 age=0 raw=00446C00 mil=0flag(off) ok=1",
            "+2.000 I (2000) obd: OBD param pid=0103 name=fuel_system_status q=valid link=1 t=2000 age=0 raw=2100 ok=1",
            "+3.000 I (3000) obd: OBD param pid=0103 name=fuel_system_status q=valid link=1 t=3000 age=0 raw=0200 ok=1",
            "+4.000 I (4000) obd: OBD param pid=0101 name=monitor_status q=valid link=1 t=4000 age=0 raw=82446C00 mil=1flag(on) ok=1",
            "+5.000 I (5000) obd: OBD param pid=0101 name=monitor_status q=error link=1 t=5000 age=0 raw=- ok=1",
            "+6.000 I (6000) obd: OBD sum pid=0101 name=monitor_status q=valid link=1 t=4000 age=2000 raw=82446C00",
            "+7.000 I (7000) obd: OBD bikestatus mil=on why=none count=2 mil_q=valid loop=closed codes=present total=2 list=P0133/stored",
        ]
        base = summarize.datetime(2000, 1, 1)
        r = summarize.summarize([(base + summarize.timedelta(seconds=float(l[1:6])), l[7:]) for l in lines])
        self.assertIn("0101 reads: 2 valid (1 with the warning light on), others {'error': 1}; stored-code counts {0: 1, 2: 1}", r)
        self.assertIn("0103 fuel system 1: 02 closed loop x1; 21 UNDEFINED x1", r)
        self.assertIn("status line changes ('OBD bikestatus'): 1", r)
        self.assertIn("mil=on why=none count=2", r)

    def test_bike_status_absent(self):
        r = self.report()
        self.assertIn("(no 0101 read logged)", r)
        self.assertIn("status line changes ('OBD bikestatus'): 0", r)

    def test_battery_gate(self):
        r = self.report()
        self.assertIn("meter 13.30 V", r)
        self.assertIn("displayed 13.40 V (diff +0.10, PASS)", r)
        self.assertIn("acquired 12.40 V", r)

    def test_phone_links(self):
        r = self.report()
        self.assertIn("ID reply +1.0 s; directions +3.0 s (1 frames); up 60 s, ended: radio lost", r)
        self.assertIn("(after 1 s) NO ID REPLY; no directions; up 2 s, ended: phone ended the link", r)
        self.assertIn("stale callbacks ignored 1; ERRORS 1", r)
        self.assertIn("connections 2; radio-lost drops 1; connections without an ID reply 1", r)

    def test_card_log(self):
        import os
        import tempfile
        lines = [
            "+4.200 CTS boot us=4200000",
            "+5.000 POD state t_us=5000000 what=time detail=13:22",
            "+6.000 I (6000) obd: OBD ev m=rpm q=valid src=ecu v=1200.000 at=6000 ok=1",
            "+7.000 POD nav t_us=7 b1=45 icon=14 dist=300 unit=1 applied=active",
        ]
        with tempfile.NamedTemporaryFile("w", suffix=".TXT", delete=False) as f:
            f.write("\n".join(lines) + "\n")
            path = f.name
        try:
            r = summarize.summarize(summarize.parse(path))
        finally:
            os.unlink(path)
        self.assertIn("Boots seen 1", r)
        self.assertIn("13:21:59", r)  # 4.2 s uptime mapped through the 13:22 set at 5.0 s
        self.assertIn("clock set 13:22:00 board time -> board 13:22", r)  # the app's local time, not UTC
        self.assertNotIn(" UTC", r)
        self.assertIn("rpm", r)
        self.assertIn("applied {'active': 1}", r)

    def _card(self, lines):
        import os
        import tempfile
        with tempfile.NamedTemporaryFile("w", suffix=".TXT", delete=False) as f:
            f.write("\n".join(lines) + "\n")
            path = f.name
        try:
            return summarize.summarize(summarize.parse(path))
        finally:
            os.unlink(path)

    def test_board_health(self):
        lines = [
            "+0.900 I (900) health: health reset_reason=9 reset_name=BROWNOUT",
            "+10.000 I (10000) health: health uptime_ms=10000 int_free=60000 int_min=55400 int_big=30000 "
            "psram_free=7000000 psram_min=6900000 psram_big=6500000 chip_temp_c=41.5 sd=on sd_werr=0 "
            "sd_wslow_ms=12 sd_free_kb=15000000 obd=up obd_disc=0 obd_rssi=-61 phone=down phone_disc=1 phone_rssi=-",
            "+20.000 I (20000) health: health uptime_ms=20000 int_free=59000 int_min=54000 int_big=29000 "
            "psram_free=7000000 psram_min=6900000 psram_big=6500000 chip_temp_c=- sd=on sd_werr=1 "
            "sd_wslow_ms=- sd_free_kb=15000000 obd=up obd_disc=2 obd_rssi=-70 phone=up phone_disc=1 phone_rssi=-48",
        ]
        r = self._card(lines)
        self.assertIn("boot reset: BROWNOUT (esp_reset_reason 9)", r)
        self.assertIn("health lines: 2", r)
        self.assertIn("int_min: min 54000 max 55400 last 54000 B (internal heap, lifetime minimum)", r)
        # A missing reading is not a 0: one temperature of 41.5, one line without it.
        self.assertIn("chip_temp_c: min 41.5 max 41.5 last 41.5 C (chip, not ambient); missing on 1 of 2 lines", r)
        self.assertIn("sd_wslow_ms: min 12 max 12 last 12 ms (slowest card write per interval); missing on 1 of 2", r)
        self.assertIn("sd_werr (card write errors, cumulative): last 1", r)
        self.assertIn("obd link per line: {'up': 2}; disconnects since boot: 2; RSSI -70 to -61 dBm over 2 lines", r)
        self.assertIn("phone link per line: {'down': 1, 'up': 1}; disconnects since boot: 1; "
                      "RSSI -48 to -48 dBm over 1 lines", r)
        self.assertIn("Boots seen 0", r)  # the reset line is not a boot marker of its own

    def test_no_health_lines(self):
        r = self._card(["+1.000 CTS boot us=1"])
        self.assertIn("no reset-reason line", r)

    def test_empty(self):
        self.assertIn("No stamped lines", summarize.summarize(iter(())))


class ImuSectionTest(unittest.TestCase):
    """ADR-019: summarize.py reads an adjacent LOGnnnnn.IMU through the decoder and the imu_digest lines of the text log."""

    RESET = "+0.050 I (50) health: health reset_reason=1 reset_name=POWERON boot_id=1a2b3c4d"
    DIGEST = ("+{t} I ({ms}) imu_log: imu_digest file=LOG00049.IMU blocks=0-43 samples=1109 lost=0 missed={missed} "
              "repeated=0 sets_per_s=110.80 a_min_g=1.021 a_max_g=1.022 gyro_max_dps=0.9 temp_c=32.3 boot_id=1a2b3c4d")

    def setUp(self):
        import os
        import sys
        import tempfile
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "imu"))
        import test_decode_imu_log as t
        self.t = t
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = self._tmp.name

    def tearDown(self):
        self._tmp.cleanup()

    def write(self, name, data, mode="wb"):
        import os
        path = os.path.join(self.dir, name)
        with open(path, mode) as f:
            f.write(data)
        return path

    def sidecar_bytes(self, header, outage=True):
        t = self.t
        mid = t.run_block(1, 1025, 134, host_ms=1226) if outage else t.run_block(1, 1025, 24, host_ms=1226)
        nxt = t.run_block(2, 1160 if outage else 1050, 24, host_ms=1452)
        return header + t.run_block(0, 1000, 24, host_ms=1000) + mid + nxt

    def text(self, reset=True, digests=True, missed=110):
        lines = [self.RESET] if reset else []
        lines.append("+1.000 I (1000) mfd: step=1")
        if digests:
            lines += [self.DIGEST.format(t="10.000", ms=10000, missed=0), self.DIGEST.format(t="20.000", ms=20000, missed=missed)]
        return ("\n".join(lines) + "\n")

    def report(self, text_name="LOG00049.TXT", **kw):
        path = self.write(text_name, self.text(**kw), "w")
        return summarize.summarize(summarize.parse(path), summarize.sidecar_for(path), text_name)

    def test_section_with_matching_sidecar_and_digests(self):
        self.write("LOG00049.IMU", self.sidecar_bytes(self.t.PAIRED_HEADER))
        r = self.report()
        self.assertIn("IMU sidecar", r)
        self.assertIn("sidecar LOG00049.IMU: 3 blocks, 75 samples", r)
        self.assertIn("samples dropped by the board (lost) 0; damaged regions 0", r)
        self.assertIn("jumps in-block: 1 with missing sets (110 sets", r)  # what the old decoder summary did not show
        self.assertIn("block 1 (board time 1.226 s): 110 sets never read", r)
        self.assertIn("boot id: sidecar header 1a2b3c4d, text log reset line 1a2b3c4d: match", r)
        self.assertIn("text_log in the header: LOG00049.TXT (this log: LOG00049.TXT) match", r)
        self.assertIn("digest lines in the text log: 2 (file LOG00049.IMU, last block range 0-43)", r)
        self.assertIn("missed 110", r)
        self.assertIn("sets_per_s per digest: min 110.80 max 110.80", r)
        self.assertIn("boot reset: POWERON (esp_reset_reason 1) at", r)
        self.assertIn("boot id 1a2b3c4d", r)

    def test_boot_id_mismatch_is_flagged(self):
        self.write("LOG00049.IMU", self.sidecar_bytes(self.t.PAIRED_HEADER.replace(b"1a2b3c4d", b"99999999")))
        self.assertIn("boot id: sidecar header 99999999, text log reset line 1a2b3c4d: MISMATCH", self.report())

    def test_text_log_name_mismatch_is_flagged_but_a_collision_copy_matches(self):
        self.write("LOG00049-1a2b3c4d.IMU", self.sidecar_bytes(self.t.PAIRED_HEADER))
        self.assertIn("(this log: LOG00049-1a2b3c4d.TXT) match", self.report("LOG00049-1a2b3c4d.TXT"))
        self.write("LOG00050.IMU", self.sidecar_bytes(self.t.PAIRED_HEADER))
        self.assertIn("(this log: LOG00050.TXT) MISMATCH", self.report("LOG00050.TXT"))

    def test_sidecar_without_pairing_keys(self):
        self.write("LOG00049.IMU", self.sidecar_bytes(self.t.HEADER, outage=False))
        r = self.report(reset=False, digests=False)
        self.assertIn("boot id: not in the sidecar header (written before ADR-019)", r)
        self.assertIn("no 'imu_digest' lines in the text log", r)
        self.assertIn("0 with missing sets (0 sets)", r)

    def test_digests_without_the_sidecar_file(self):
        r = self.report()
        self.assertIn("digest lines in the text log: 2", r)
        self.assertIn("the sidecar file was not found beside this log", r)

    def test_no_section_for_an_ordinary_text_log(self):
        self.assertNotIn("IMU sidecar", self.report(reset=True, digests=False))

    def test_damaged_sidecar_header_is_reported_not_raised(self):
        self.write("LOG00049.IMU", b"not an imu record")
        self.assertIn("LOG00049.IMU: not readable", self.report(digests=False))

    def test_main_finds_the_adjacent_sidecar(self):
        import contextlib
        import io
        self.write("LOG00049.IMU", self.sidecar_bytes(self.t.PAIRED_HEADER))
        path = self.write("LOG00049.TXT", self.text(), "w")
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(summarize.main([path]), 0)
        self.assertIn("sidecar LOG00049.IMU: 3 blocks", out.getvalue())

    def test_no_sidecar_lookup_for_a_host_capture(self):
        path = self.write("session.log", "2026-12-03T10:00:00.000Z I (1) mfd: x" + chr(10), "w")
        self.assertIsNone(summarize.sidecar_for(path))

class LinkAndBusLinesTest(unittest.TestCase):
    """The unified link lines (LINK, LINKSTAT) and the bus counters (I2CSTAT), docs/log-download.md."""

    NEW = [
        "+10.000 I (10000) link: LINK src=phone ev=connected",
        "+10.500 I (10500) link: LINK src=phone ev=adv detail=fast",
        "+11.000 I (11000) link: LINK src=obd ev=connecting rssi_dbm=-60 rc=0",
        "+11.500 I (11500) link: LINK src=obd ev=connected",
        "+12.000 I (12000) link: LINK src=obd ev=ready conn=1",
        "+15.000 I (15000) link: LINKSTAT phone=up phone_age_ms=900 phone_rx=12 phone_bad=1 phone_connects=1 "
        "phone_disconnects=0 phone_last_reason=- obd=up obd_age_ms=80 obd_rx=300 obd_adapter_age_ms=40 "
        "obd_connects=1 obd_disconnects=0 obd_last_reason=-",
        "+16.000 I (16000) i2c: I2CSTAT imu_n=500 imu_err=0 imu_tmo=0 imu_lockfail=0 imu_max_us=410 imu_wait_max_us=30 "
        "touch_n=40 touch_err=- touch_tmo=- touch_lockfail=0 touch_max_us=900 touch_wait_max_us=2000 "
        "rtc_n=1 rtc_err=0 rtc_tmo=0 rtc_lockfail=0 rtc_max_us=700 rtc_wait_max_us=5 int_st=0x0",
        "+20.000 I (20000) link: LINK src=phone ev=disconnect reason=0x208",
        "+21.000 I (21000) link: LINK src=obd ev=drop why=acquisition",
        "+21.100 I (21100) link: LINK src=obd ev=disconnect reason=0x216",
        "+25.000 I (25000) link: LINKSTAT phone=down phone_age_ms=5900 phone_rx=12 phone_bad=1 phone_connects=1 "
        "phone_disconnects=1 phone_last_reason=0x208 obd=down obd_age_ms=4000 obd_rx=300 obd_adapter_age_ms=3900 "
        "obd_connects=1 obd_disconnects=1 obd_last_reason=0x216",
        "+26.000 I (26000) i2c: I2CSTAT imu_n=1200 imu_err=2 imu_tmo=1 imu_lockfail=3 imu_max_us=20010 imu_wait_max_us=20000 "
        "touch_n=90 touch_err=- touch_tmo=- touch_lockfail=1 touch_max_us=1500 touch_wait_max_us=20000 "
        "rtc_n=1 rtc_err=0 rtc_tmo=0 rtc_lockfail=0 rtc_max_us=0 rtc_wait_max_us=0 int_st=0x8",
        "+31.000 I (31000) i2c: I2CSTAT imu_n=1700 imu_err=2 imu_tmo=1 imu_lockfail=3 imu_max_us=400 imu_wait_max_us=20 "
        "touch_n=130 touch_err=- touch_tmo=- touch_lockfail=1 touch_max_us=800 touch_wait_max_us=10 "
        "rtc_n=1 rtc_err=0 rtc_tmo=0 rtc_lockfail=0 rtc_max_us=0 rtc_wait_max_us=0 int_st=0x8",
    ]
    OLD = [
        "+10.000 CTS boot us=1",
        "+11.000 POD state t_us=11000000 what=connected detail=-",
        "+12.000 I (12000) vgate: VGATE link event=disconnect reason=0x208",
    ]

    def report(self, raw):
        import os
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "LOG00001.TXT")
            with open(path, "w", encoding="utf-8") as f:
                f.write("\n".join(raw) + "\n")
            return summarize.summarize(summarize.parse(path))

    def test_link_events_and_statistics(self):
        r = self.report(self.NEW)
        self.assertIn("phone: 3 events {'connected': 1, 'adv': 1, 'disconnect': 1}", r)
        self.assertIn("obd: 5 events", r)
        self.assertIn("disconnect: radio lost (supervision timeout) (0x208)", r)
        self.assertIn("disconnect: board ended the link (0x216)", r)
        self.assertIn("LINKSTAT lines: 2", r)
        self.assertIn("phone: state per line {'up': 1, 'down': 1}; age of last frame: max 5900 ms (max 900 ms while up)", r)
        self.assertIn("obd: state per line {'up': 1, 'down': 1}; age of last ECU reply: max 4000 ms (max 80 ms while up)", r)
        self.assertIn("last: phone_rx=12 phone_bad=1 phone_connects=1 phone_disconnects=1 phone_last_reason=0x208", r)
        self.assertIn("last disconnect reason: radio lost (supervision timeout) (0x208)", r)

    def test_i2c_counters(self):
        r = self.report(self.NEW)
        self.assertIn("I2CSTAT lines: 3", r)
        self.assertIn("imu: n=1700 err=2 tmo=1 lockfail=3; longest transfer 20010 us, longest lock wait 20000 us", r)
        self.assertIn("touch: n=130 err=- tmo=- lockfail=1; longest transfer 1500 us, longest lock wait 20000 us", r)
        self.assertIn("touch err and tmo are '-'", r)
        self.assertIn("int_st (I2C port 0 interrupt status) per line: {'0x0': 1, '0x8': 2}", r)
        self.assertIn("longest run of identical non-zero int_st lines: 2", r)

    def test_a_quiet_zero_int_st_has_no_run(self):
        raw = [l.replace("int_st=0x8", "int_st=0x0") for l in self.NEW]
        self.assertIn("longest run of identical non-zero int_st lines: none", self.report(raw))

    def test_old_logs_still_parse_and_say_the_new_lines_are_absent(self):
        r = self.report(self.OLD)
        self.assertIn("(no LINK or LINKSTAT lines", r)
        self.assertIn("(no I2CSTAT lines", r)
        self.assertIn("Boots seen 1", r)
        self.assertIn("states: {'connected': 1}", r)

    def test_new_and_old_lines_in_one_log(self):
        r = self.report(self.OLD + self.NEW)
        self.assertIn("LINKSTAT lines: 2", r)
        self.assertIn("states: {'connected': 1}", r)

    def test_linkstat_is_not_taken_for_a_link_event(self):
        r = self.report(self.NEW)
        self.assertNotIn("'?'", r.split("Links (")[1].split("I2C bus")[0])

    def test_dash_values_are_not_counted_as_ages(self):
        raw = ["+5.000 I (5000) link: LINKSTAT phone=down phone_age_ms=- phone_rx=0 phone_bad=0 phone_connects=0 "
               "phone_disconnects=0 phone_last_reason=- obd=down obd_age_ms=- obd_rx=0 obd_adapter_age_ms=- "
               "obd_connects=0 obd_disconnects=0 obd_last_reason=-"]
        r = self.report(raw)
        self.assertIn("phone: state per line {'down': 1}; no frame/reply seen in any line", r)
        self.assertNotIn("last disconnect reason", r)


if __name__ == "__main__":
    unittest.main()
