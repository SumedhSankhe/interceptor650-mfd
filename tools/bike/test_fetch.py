"""Tests for fetch.py (ADR-019): grouping by stem, --latest takes the newest stem, stem collisions are saved under a new
name. A fake board stands in for the serial port, so nothing here touches a device. Run:
    python3 -I -m unittest discover -s tools/bike -p "test_*.py"
"""
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fetch  # noqa: E402

IMU_HEADER = ("mfd_imu_log=1\nsensor=QMI8658\napp=test\n{extra}data=blocks\n")


def text_log(boot, body="x" * 100, reset=True):
    head = (f"+0.013 I (13) health: health reset_reason=1 reset_name=POWERON boot_id={boot}\n" if boot
            else "+0.013 I (13) health: health reset_reason=1 reset_name=POWERON\n") if reset else ""
    return (head + f"+1.000 I (1000) mfd: {body}\n").encode()


def imu_file(boot, text_name, payload=b"\xa5" * 20):
    extra = ""
    if boot:
        extra += f"boot_id={boot}\n"
    if text_name:
        extra += f"text_log={text_name}\n"
    return IMU_HEADER.format(extra=extra).encode() + payload


class FakeBoard:
    """The card: {name: bytes}; `current` names are reported as being written."""

    def __init__(self, files, current=()):
        self.files, self.current, self.gets = dict(files), set(current), []

    def list(self):
        return [(n, len(b), n in self.current) for n, b in self.files.items()]

    def get(self, name):
        self.gets.append(name)
        return self.files[name]


class Quiet:
    def __init__(self):
        self.lines = []

    def __call__(self, text):
        self.lines.append(text)


class FetchBase(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dest = Path(self._tmp.name)
        self.say = Quiet()

    def tearDown(self):
        self._tmp.cleanup()

    def run_fetch(self, board, **kw):
        return fetch.run(board, self.dest, say=self.say, **kw)

    def names(self):
        return sorted(p.name for p in self.dest.iterdir())


class GroupingTest(unittest.TestCase):
    def test_groups_by_stem_oldest_first_and_numeric(self):
        files = [("LOG00002.TXT", 5, False), ("LOG00002.IMU", 6, False), ("LOG00001.TXT", 7, False),
                 ("LOG100000.TXT", 1, False), ("LOG99999.TXT", 1, False)]
        groups = fetch.group_by_stem(files)
        self.assertEqual(list(groups), ["LOG00001", "LOG00002", "LOG99999", "LOG100000"])
        self.assertEqual([e[0] for e in groups["LOG00002"]], ["LOG00002.IMU", "LOG00002.TXT"])

    def test_boot_id_of_text_and_imu(self):
        self.assertEqual(fetch.boot_id_of("LOG00001.TXT", text_log("1a2b3c4d")), "1a2b3c4d")
        self.assertIsNone(fetch.boot_id_of("LOG00001.TXT", text_log(None)))  # a #151 line from before ADR-019
        self.assertIsNone(fetch.boot_id_of("LOG00001.TXT", text_log("1a2b3c4d", reset=False)))
        self.assertEqual(fetch.boot_id_of("LOG00001.IMU", imu_file("0000abcd", "LOG00001.TXT")), "0000abcd")
        self.assertIsNone(fetch.boot_id_of("LOG00001.IMU", imu_file(None, None)))
        self.assertIsNone(fetch.boot_id_of("LOG00001.IMU", b"not an imu file"))
        # The id is read from the reset line only, not from any later line that happens to contain the text.
        self.assertIsNone(fetch.boot_id_of("LOG00001.TXT", b"+1 I (1) mfd: say boot_id=deadbeef\n"))


class LatestTest(FetchBase):
    def card(self):
        return {"LOG00001.TXT": text_log("11111111"), "LOG00002.TXT": text_log("22222222"),
                "LOG00002.IMU": imu_file("22222222", "LOG00002.TXT")}

    def test_latest_takes_both_files_of_the_newest_stem(self):
        board = FakeBoard(self.card())
        written = self.run_fetch(board, latest=True)
        self.assertEqual(sorted(p.name for p in written), ["LOG00002.IMU", "LOG00002.TXT"])
        self.assertEqual(self.names(), ["LOG00002.IMU", "LOG00002.TXT"])
        self.assertNotIn("LOG00001.TXT", board.gets)

    def test_latest_with_a_text_log_only(self):
        board = FakeBoard({"LOG00001.TXT": text_log("11111111")})
        self.run_fetch(board, latest=True)
        self.assertEqual(self.names(), ["LOG00001.TXT"])

    def test_the_imu_file_sorting_first_does_not_hide_the_text_log(self):
        # Before ADR-019, `files[-1:]` of the sorted list was the .TXT and the .IMU was skipped; now both are taken.
        board = FakeBoard({"LOG00007.IMU": imu_file(None, None), "LOG00007.TXT": text_log(None)})
        self.run_fetch(board, latest=True)
        self.assertEqual(self.names(), ["LOG00007.IMU", "LOG00007.TXT"])

    def test_without_latest_every_stem_is_fetched(self):
        self.run_fetch(FakeBoard(self.card()))
        self.assertEqual(self.names(), ["LOG00001.TXT", "LOG00002.IMU", "LOG00002.TXT"])

    def test_empty_card(self):
        self.assertEqual(self.run_fetch(FakeBoard({})), [])
        self.assertIn("no logs", self.say.lines[0])


class SkipAndRefreshTest(FetchBase):
    def test_a_downloaded_file_is_not_fetched_again(self):
        board = FakeBoard({"LOG00001.TXT": text_log("11111111")})
        self.run_fetch(board)
        board.gets.clear()
        self.assertEqual(self.run_fetch(board), [])
        self.assertEqual(board.gets, [])

    def test_all_fetches_again_and_overwrites_the_same_boot(self):
        board = FakeBoard({"LOG00001.TXT": text_log("11111111")})
        self.run_fetch(board)
        board.gets.clear()
        self.run_fetch(board, everything=True)
        self.assertEqual(board.gets, ["LOG00001.TXT"])
        self.assertEqual(self.names(), ["LOG00001.TXT"])

    def test_a_log_still_being_written_is_refreshed_in_place(self):
        board = FakeBoard({"LOG00001.TXT": text_log("11111111", body="a" * 50)}, current=["LOG00001.TXT"])
        self.run_fetch(board)
        board.files["LOG00001.TXT"] = text_log("11111111", body="a" * 50) + b"+2.0 I (2000) mfd: more\n"
        self.run_fetch(board)
        self.assertEqual(self.names(), ["LOG00001.TXT"])  # the same boot: overwritten, no second copy
        self.assertTrue((self.dest / "LOG00001.TXT").read_bytes().endswith(b"more\n"))


class CollisionTest(FetchBase):
    """Stem numbers repeat after the card's logs are cleared over Wi-Fi: boot A's LOG00001 is saved, the card is
    cleared, boot B is also LOG00001."""

    def first_boot(self):
        board = FakeBoard({"LOG00001.TXT": text_log("aaaaaaaa", body="first boot " * 5),
                           "LOG00001.IMU": imu_file("aaaaaaaa", "LOG00001.TXT")})
        self.run_fetch(board)
        self.original = {n: (self.dest / n).read_bytes() for n in self.names()}

    def second_boot_card(self):
        return FakeBoard({"LOG00001.TXT": text_log("bbbbbbbb", body="second boot, longer " * 9),
                          "LOG00001.IMU": imu_file("bbbbbbbb", "LOG00001.TXT", payload=b"\xa5" * 55)})

    def test_a_different_boot_id_is_saved_under_a_new_name(self):
        self.first_boot()
        written = self.run_fetch(self.second_boot_card())
        self.assertEqual(sorted(p.name for p in written), ["LOG00001-bbbbbbbb.IMU", "LOG00001-bbbbbbbb.TXT"])
        self.assertEqual(self.names(), ["LOG00001-bbbbbbbb.IMU", "LOG00001-bbbbbbbb.TXT", "LOG00001.IMU", "LOG00001.TXT"])
        for name, blob in self.original.items():  # the first boot's files are untouched
            self.assertEqual((self.dest / name).read_bytes(), blob)
        self.assertTrue(any("different boot" in line for line in self.say.lines))

    def test_the_collision_copy_is_not_fetched_again_next_time(self):
        self.first_boot()
        board = self.second_boot_card()
        self.run_fetch(board)
        board.gets.clear()
        self.assertEqual(self.run_fetch(board), [])
        self.assertEqual(board.gets, [])

    def test_a_third_boot_with_the_same_stem_gets_its_own_name(self):
        self.first_boot()
        self.run_fetch(self.second_boot_card())
        third = FakeBoard({"LOG00001.TXT": text_log("cccccccc", body="third " * 31)})
        self.run_fetch(third)
        self.assertIn("LOG00001-cccccccc.TXT", self.names())
        self.assertEqual(len([n for n in self.names() if n.endswith(".TXT")]), 3)

    def test_a_stem_in_the_other_order_pairs_the_same_way(self):
        # The text log is skipped (already saved) while the .IMU of the same boot is new: it goes beside it.
        board = FakeBoard({"LOG00001.TXT": text_log("aaaaaaaa")})
        self.run_fetch(board)
        board.files["LOG00001.IMU"] = imu_file("aaaaaaaa", "LOG00001.TXT")
        written = self.run_fetch(board)
        self.assertEqual([p.name for p in written], ["LOG00001.IMU"])

    def test_old_files_without_ids_are_overwritten_only_when_they_grew(self):
        board = FakeBoard({"LOG00001.TXT": text_log(None, body="a" * 40)})
        self.run_fetch(board)
        board.files["LOG00001.TXT"] = text_log(None, body="a" * 40) + b"+3.0 I (3) mfd: later\n"
        self.run_fetch(board)  # the old file is the start of the new one: the same boot, grown
        self.assertEqual(self.names(), ["LOG00001.TXT"])
        board.files["LOG00001.TXT"] = text_log(None, body="a different file entirely " * 4)
        self.run_fetch(board)  # not an extension, no id to decide: kept apart, never overwritten
        names = self.names()
        self.assertEqual(len(names), 2)
        self.assertTrue(any(n.startswith("LOG00001-x") for n in names))

    def test_an_id_on_one_side_only_falls_back_to_the_prefix_rule(self):
        board = FakeBoard({"LOG00001.TXT": text_log(None, body="old file " * 8)})
        self.run_fetch(board)
        board.files["LOG00001.TXT"] = text_log("dddddddd", body="a new boot " * 9)
        self.run_fetch(board)
        self.assertEqual(len(self.names()), 2)


class ScriptedBoard(fetch.Board):
    """A Board whose console is a list of lines, so get() runs without a serial port."""

    def __init__(self, console):
        self.console = console

    def send(self, command):
        pass

    def lines(self, timeout):
        return iter(self.console)


class GetTest(unittest.TestCase):
    def sdb(self, payload):
        import base64
        return "SDB " + base64.b64encode(payload).decode()

    def test_a_transfer_is_returned_as_received_without_a_size_or_crc_check(self):
        # The end line reports more bytes and a different CRC than arrived (one line lost, #161): no error, no retry.
        board = ScriptedBoard(["SD get begin name=LOG00001.TXT", self.sdb(b"abc"), self.sdb(b"def"),
                               "SD get end bytes=1542 crc32=deadbeef"])
        self.assertEqual(board.get("LOG00001.TXT"), b"abcdef")

    def test_a_stray_console_line_inside_a_transfer_is_ignored(self):
        board = ScriptedBoard(["SD get begin name=LOG00001.TXT", self.sdb(b"abc"),
                               "MAINT healthy=1 uptime_ms=30000 counts=0", self.sdb(b"def"),
                               "SD get end bytes=6 crc32=00000000"])
        self.assertEqual(board.get("LOG00001.TXT"), b"abcdef")

    def test_a_transfer_that_never_ends_is_an_error(self):
        board = ScriptedBoard(["SD get begin name=LOG00001.TXT", self.sdb(b"abc")])
        with self.assertRaises(RuntimeError):
            board.get("LOG00001.TXT")

    def test_a_board_error_is_raised(self):
        board = ScriptedBoard(["SD get error name=LOG00001.TXT reason=open"])
        with self.assertRaises(RuntimeError):
            board.get("LOG00001.TXT")


class CoredumpBoard:
    """The /COREDUMP folder of a card, as fetch.run_coredumps() sees it."""

    def __init__(self, files):
        self.files, self.gets, self.coredump_calls = dict(files), [], []

    def list(self, coredump=False):
        self.coredump_calls.append(("list", coredump))
        return [(n, len(b), False) for n, b in self.files.items()] if coredump else []

    def get(self, name, coredump=False):
        self.coredump_calls.append(("get", coredump))
        self.gets.append(name)
        return self.files[name]


class CoredumpFetchTest(FetchBase):
    def run_cd(self, board):
        return fetch.run_coredumps(board, self.dest, say=self.say)

    def test_files_go_to_the_coredump_folder_not_beside_the_logs(self):
        board = CoredumpBoard({"CD00012.BIN": b"\x01" * 40, "CD00012.TXT": b"mfd_coredump=1\n"})
        written = self.run_cd(board)
        self.assertEqual(sorted(p.name for p in written), ["CD00012.BIN", "CD00012.TXT"])
        self.assertEqual(self.names(), ["coredump"])
        self.assertEqual((self.dest / "coredump" / "CD00012.BIN").read_bytes(), b"\x01" * 40)
        self.assertTrue(all(flag for _, flag in board.coredump_calls))  # only the read-only cd commands

    def test_a_saved_file_of_the_same_size_is_not_fetched_again(self):
        board = CoredumpBoard({"CD00012.BIN": b"abcd"})
        self.run_cd(board)
        self.run_cd(board)
        self.assertEqual(board.gets, ["CD00012.BIN"])

    def test_a_different_file_of_the_same_name_is_kept_and_the_new_one_saved_beside_it(self):
        out = self.dest / "coredump"
        out.mkdir()
        (out / "CD00012.BIN").write_bytes(b"old-dump")
        self.run_cd(CoredumpBoard({"CD00012.BIN": b"new"}))
        self.assertEqual((out / "CD00012.BIN").read_bytes(), b"old-dump")
        self.assertEqual((out / "CD00012.BIN.new").read_bytes(), b"new")

    def test_an_empty_folder_creates_nothing(self):
        self.assertEqual(self.run_cd(CoredumpBoard({})), [])
        self.assertEqual(self.names(), [])
        self.assertIn("The card has no core dumps.", self.say.lines)

    def test_the_log_fetch_is_unchanged(self):
        # run() still calls list() and get() without the coredump argument.
        board = FakeBoard({"LOG00001.TXT": text_log("1a2b3c4d")})
        self.run_fetch(board)
        self.assertEqual(self.names(), ["LOG00001.TXT"])


class CoredumpCommandTest(unittest.TestCase):
    def test_the_board_commands_are_the_read_only_cd_ones(self):
        sent = []

        class Recording(ScriptedBoard):
            def send(self, command):
                sent.append(command)

        Recording(["SD ls end count=0"]).list(coredump=True)
        Recording(["SD get begin name=CD00001.BIN", "SD get end name=CD00001.BIN bytes=0 crc32=0"]).get("CD00001.BIN", coredump=True)
        Recording(["SD ls end count=0"]).list()
        Recording(["SD get begin name=LOG00001.TXT", "SD get end name=LOG00001.TXT bytes=0 crc32=0"]).get("LOG00001.TXT")
        self.assertEqual(sent, ["sd cdls", "sd cdget CD00001.BIN", "sd ls", "sd get LOG00001.TXT"])


class MainTest(unittest.TestCase):
    def test_docstring_describes_latest_by_stem(self):
        self.assertIn("LOGnnnnn.IMU", fetch.__doc__)
        self.assertIn("-<boot id>", fetch.__doc__)


if __name__ == "__main__":
    unittest.main()
