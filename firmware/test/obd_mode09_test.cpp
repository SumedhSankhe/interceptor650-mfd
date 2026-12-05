// Tests for the Mode 09 reader (obd_mode09.hpp) and the allowlist for Mode 09. All replies are SYNTHETIC: they
// follow the J1979 layouts, but no Mode 09 reply from the Interceptor's ECU (responder 7E8) had been captured when
// they were written. The CALID and CVN values are made up. Run from the repository root.
#include "mfd/obd_mode09.hpp"
#include <cassert>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>
using namespace mfd::obd;

namespace {
constexpr ReplyFacts good{true, true, false};

struct Parsed {
    Mode09Read read;
    std::string line;
};
Parsed parse(Mode09Pid pid, const std::string &reply, ReplyFacts facts = good, bool headers = true) {
    static Mode09Reader reader;
    Parsed p;
    p.read.reset(pid, 7, 1234);
    reader.parse(pid, reply, headers, facts, p.read);
    char out[400];
    format_mode09(p.read, out, sizeof out);
    p.line = out;
    return p;
}
bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

// One ISO 15765-2 message as the adapter prints it: a single frame, or a first frame and consecutive frames padded
// with zero bytes. Every line ends in CR.
std::string isotp(const std::string &header, const std::vector<int> &msg) {
    std::string out;
    char buf[16];
    auto byte = [&](int b) { std::snprintf(buf, sizeof buf, " %02X", b); out += buf; };
    if (msg.size() <= 7) {
        out = header + " 0" + char('0' + int(msg.size()));
        for (int b : msg) byte(b);
        return out + "\r";
    }
    std::snprintf(buf, sizeof buf, " 1%X %02X", unsigned(msg.size() >> 8), unsigned(msg.size() & 255));
    out = header + buf;
    for (std::size_t i = 0; i < 6; ++i) byte(msg[i]);
    out += "\r";
    int sn = 1;
    for (std::size_t i = 6; i < msg.size(); i += 7, sn = (sn + 1) & 15) {
        std::snprintf(buf, sizeof buf, " 2%X", sn);
        out += header + buf;
        for (std::size_t j = i; j < i + 7; ++j) byte(j < msg.size() ? msg[j] : 0);
        out += "\r";
    }
    return out;
}
std::vector<int> with_fill(std::vector<int> head, std::size_t count, int value) {
    head.insert(head.end(), count, value);
    return head;
}

void test_allowlist() {
    // Mode 09 is read-only and narrow: exactly 0900, 0904 and 0906. Never the VIN (0902), whatever the bitmap says.
    for (unsigned pid = 0; pid < 256; ++pid) {
        char cmd[8];
        std::snprintf(cmd, sizeof cmd, "09%02X", pid);
        const bool allowed = pid == 0x00 || pid == 0x04 || pid == 0x06;
        assert(bool(request(cmd)) == allowed);
    }
    assert(!request("0902") && !request("0901") && !request("0908") && !request("090A") && !request("09"));
    assert(!request("0902\r") && !request("09 02") && !request("0902 ") && !request("0A02"));
    // Clears, freeze frames and writes stay out too.
    for (auto bad : {"04", "02", "0200", "0201", "08", "0800", "2F", "3101", "3B90", "2701", "14FF00", "ATZ", "ATSP0"})
        assert(!request(bad));
    // Every Mode 09 entry of the table is one of the three, and the three helpers agree with the table.
    for (View w : wire_requests) {
        if (w.substr(0, 2) == "09") assert(w == "0900\r" || w == "0904\r" || w == "0906\r");
    }
    for (unsigned i = 0; i < mode09_count; ++i) {
        const auto pid = static_cast<Mode09Pid>(i);
        assert(request(mode09_command(pid)));
        char cmd[8];
        std::snprintf(cmd, sizeof cmd, "09%02X", unsigned(mode09_pid(pid)));
        assert(mode09_command(pid) == cmd);
    }
}

void test_bitmap() {
    auto p = parse(Mode09Pid::Supported, "7E8 06 49 00 55 40 00 00\r\r");
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 3 && p.read.length == 4 && p.read.responders == 1);
    assert(mode09_advertises(p.read, 1) == false && mode09_advertises(p.read, 2) == true &&
           mode09_advertises(p.read, 3) == false && mode09_advertises(p.read, 4) == true &&
           mode09_advertises(p.read, 6) == true && mode09_advertises(p.read, 8) == true &&
           mode09_advertises(p.read, 10) == true && mode09_advertises(p.read, 5) == false &&
           mode09_advertises(p.read, 32) == false && !mode09_advertises(p.read, 0) && !mode09_advertises(p.read, 33));
    assert(has(p.line, "pid=0900 name=supported status=ok link=7 t=1234 layout=3") && has(p.line, "hdr=7E8") &&
           has(p.line, "len=4 hex=55 40 00 00") && !has(p.line, "ascii="));
    // Wrong length is an error that keeps the bytes.
    p = parse(Mode09Pid::Supported, "7E8 05 49 00 55 40 00\r\r");
    assert(p.read.status == Mode09Status::Error && p.read.layout == 0 && p.read.length == 3);
    // The bitmap is only known after a good read.
    Mode09Read none;
    assert(!mode09_advertises(none, 4) && !mode09_advertises(p.read, 4));
}

void test_calid_multiframe() {
    // 19 bytes: 49 04, NODI 1, "SYNTHETIC-CAL-01". The adapter does not print its flow-control frame.
    const std::string reply = "7E8 10 13 49 04 01 53 59 4E\r7E8 21 54 48 45 54 49 43 2D\r7E8 22 43 41 4C 2D 30 31 00\r\r";
    auto p = parse(Mode09Pid::CalibrationId, reply);
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 1 && p.read.items == 1 && p.read.length == 17);
    assert(p.read.data[0] == 1 && p.read.data[1] == 'S' && p.read.data[16] == '1');
    assert(has(p.line, "pid=0904 name=calibration_id status=ok") && has(p.line, "layout=1 items=1 responders=1 hdr=7E8"));
    assert(has(p.line, "len=17 hex=01 53 59 4E") && has(p.line, " ascii=SYNTHETIC-CAL-01"));
    // The same reply with the echo and a SEARCHING line in front, CRLF line ends and padding bytes of 55.
    p = parse(Mode09Pid::CalibrationId, "0904\rSEARCHING...\r\n7E8 10 13 49 04 01 53 59 4E\r\n7E8 21 54 48 45 54 49 43 2D\r\n"
                                       "7E8 22 43 41 4C 2D 30 31 55\r\n\r\n");
    assert(p.read.status == Mode09Status::Ok && has(p.line, "ascii=SYNTHETIC-CAL-01"));
    // 18 payload bytes after 49 04: neither 1+16n nor 16n. Error, bytes kept, no layout claimed.
    p = parse(Mode09Pid::CalibrationId, "7E8 10 14 49 04 01 41 42 43\r7E8 21 44 45 46 47 48 49 4A\r7E8 22 4B 4C 4D 4E 4F 50 00\r\r");
    assert(p.read.status == Mode09Status::Error && p.read.layout == 0 && p.read.length == 18 && has(p.line, "status=error"));
}

void test_calid_two_items_and_bare_layout() {
    // NODI 2: 49 04 02 and two 16-byte items = 35 bytes.
    auto p = parse(Mode09Pid::CalibrationId, isotp("7E8", with_fill(with_fill({0x49, 0x04, 0x02}, 16, 'A'), 16, 'B')) + "\r");
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 1 && p.read.items == 2 && p.read.length == 33);
    assert(has(p.line, "ascii=AAAAAAAAAAAAAAAA|BBBBBBBBBBBBBBBB"));
    // No NODI byte: 49 04 followed by one 16-byte item (18 bytes). Accepted as the bare layout, flagged as layout 2.
    const std::string bare = "7E8 10 12 49 04 43 41 4C 49\r7E8 21 42 52 41 54 49 4F 4E\r7E8 22 2D 30 32 00 00 00 00\r\r";
    p = parse(Mode09Pid::CalibrationId, bare);
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 2 && p.read.items == 1 && p.read.length == 16);
    assert(has(p.line, "layout=2 items=1") && has(p.line, "ascii=CALIBRATION-02"));
}

void test_cvn() {
    auto p = parse(Mode09Pid::Cvn, "7E8 07 49 06 01 DE AD BE EF\r\r");
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 1 && p.read.items == 1 && p.read.length == 5);
    assert(has(p.line, "pid=0906 name=cvn status=ok") && has(p.line, "hex=01 DE AD BE EF") && !has(p.line, "ascii="));
    // Two CVNs, multi-frame (49 06 02 + 8 bytes = 11).
    p = parse(Mode09Pid::Cvn, "7E8 10 0B 49 06 02 01 02 03\r7E8 21 04 05 06 07 08 00 00\r\r");
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 1 && p.read.items == 2 && p.read.length == 9);
    // Bare 4-byte item (no NODI): 49 06 + 4 bytes = 6 bytes, a single frame.
    p = parse(Mode09Pid::Cvn, "7E8 06 49 06 DE AD BE EF\r\r");
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 2 && p.read.items == 1);
    // NODI that disagrees with the length: error, bytes kept.
    p = parse(Mode09Pid::Cvn, "7E8 07 49 06 02 DE AD BE EF\r\r");
    assert(p.read.status == Mode09Status::Error && p.read.layout == 0 && p.read.length == 5);
}

void test_29_bit_and_responders() {
    auto p = parse(Mode09Pid::Cvn, "18 DA F1 10 07 49 06 01 DE AD BE EF\r\r");
    assert(p.read.status == Mode09Status::Ok && has(p.line, "hdr=18DAF110"));
    // Two responders answer: the first one's bytes are kept and both are counted.
    p = parse(Mode09Pid::Cvn, "7E8 07 49 06 01 DE AD BE EF\r7E9 07 49 06 01 01 02 03 04\r\r");
    assert(p.read.status == Mode09Status::Ok && p.read.responders == 2 && p.read.data[1] == 0xDE && has(p.line, "hdr=7E8"));
}

void test_no_answer_and_refusal() {
    auto p = parse(Mode09Pid::Supported, "NO DATA\r\r");
    assert(p.read.status == Mode09Status::NoData && p.read.length == 0 && has(p.line, "status=no_data") && has(p.line, "hex=-"));
    p = parse(Mode09Pid::CalibrationId, "7E8 03 7F 09 12\r\r");  // sub-function not supported
    assert(p.read.status == Mode09Status::Negative && p.read.negative_code == 0x12 && has(p.line, "nrc=12"));
    p = parse(Mode09Pid::CalibrationId, "7E8 03 7F 01 12\r\r");  // a refusal of another service is not an answer
    assert(p.read.status == Mode09Status::Error);
    for (const char *error : {"?", "CAN ERROR", "BUS BUSY", "BUFFER FULL", "UNABLE TO CONNECT", "<DATA ERROR"}) {
        p = parse(Mode09Pid::Supported, std::string(error) + "\r\r");
        assert(p.read.status == Mode09Status::Error);
    }
}

void test_malformed_replies() {
    const Mode09Pid pid = Mode09Pid::CalibrationId;
    // The wrong PID, the wrong service, junk.
    assert(parse(pid, "7E8 06 49 06 01 DE AD BE\r\r").read.status == Mode09Status::Error);
    assert(parse(pid, "7E8 07 41 04 01 DE AD BE\r\r").read.status == Mode09Status::Error);
    assert(parse(pid, "GARBAGE\r\r").read.status == Mode09Status::Error);
    assert(parse(pid, "\r\r").read.status == Mode09Status::Error);
    // A first frame without its consecutive frames: error, nothing guessed.
    assert(parse(pid, "7E8 10 13 49 04 01 53 59 4E\r\r").read.status == Mode09Status::Error);
    // Consecutive frames out of order, or with no first frame.
    assert(parse(pid, "7E8 10 13 49 04 01 53 59 4E\r7E8 22 54 48 45 54 49 43 2D\r7E8 21 43 41 4C 2D 30 31 00\r\r").read.status ==
           Mode09Status::Error);
    assert(parse(pid, "7E8 21 54 48 45 54 49 43 2D\r\r").read.status == Mode09Status::Error);
    // A short consecutive frame in the middle, and a first frame whose length is out of range.
    assert(parse(pid, "7E8 10 13 49 04 01 53 59 4E\r7E8 21 54 48 45\r7E8 22 43 41 4C 2D 30 31 00\r\r").read.status ==
           Mode09Status::Error);
    assert(parse(pid, "7E8 10 FF 49 04 01 53 59 4E\r\r").read.status == Mode09Status::Error);
    // Flow-control frames are never printed by the adapter: read as errors.
    assert(parse(pid, "7E8 30 00 00\r\r").read.status == Mode09Status::Error);
    // Headers off, a missing prompt, a late prompt, an overflow, non-CAN framing.
    assert(parse(pid, "7E8 07 49 06 01 DE AD BE EF\r\r", good, false).read.status == Mode09Status::Error);
    assert(parse(pid, "7E8 07 49 06 01 DE AD BE EF\r\r", {false, true, false}).read.status == Mode09Status::Error);
    assert(parse(pid, "7E8 07 49 06 01 DE AD BE EF\r\r", {true, false, false}).read.status == Mode09Status::Timeout);
    assert(parse(pid, "7E8 07 49 06 01 DE AD BE EF\r\r", {true, true, true}).read.status == Mode09Status::Error);
    assert(parse(pid, "48 6B 10 49 04 01 41 42 43 44 45 46 47 00\r\r").read.status == Mode09Status::Error);
    // A 4-hex-digit token is not a byte.
    assert(parse(pid, "7E8 07 49 06 0100 DE AD BE\r\r").read.status == Mode09Status::Error);
}

void test_bounds() {
    // A first frame longer than the workspace (96 bytes) is refused.
    auto p = parse(Mode09Pid::CalibrationId, "7E8 11 00 49 04 05 41 41 41\r\r");  // length 256
    assert(p.read.status == Mode09Status::Error);
    // A message that fits the workspace but not the 72-byte read buffer is kept truncated, says so and claims no layout.
    p = parse(Mode09Pid::CalibrationId, isotp("7E8", with_fill({0x49, 0x04, 0x04}, 77, 'A')) + "\r");  // 80 bytes
    assert(p.read.status == Mode09Status::Error && p.read.truncated && p.read.length == Mode09Read::capacity && p.read.layout == 0);
    assert(has(p.line, "truncated=1"));
    // Four CALIDs (the most the buffer is sized for): 49 04 04 + 64 bytes = 67 bytes.
    p = parse(Mode09Pid::CalibrationId, isotp("7E8", with_fill({0x49, 0x04, 0x04}, 64, 'A')) + "\r");
    assert(p.read.status == Mode09Status::Ok && p.read.layout == 1 && p.read.items == 4 && p.read.length == 65);
    // The formatted line fits the board's 400-byte log buffer even then.
    assert(p.line.size() < 380);
    // A small output buffer is cut, never overrun, and stays NUL terminated.
    char tiny[24];
    assert(format_mode09(p.read, tiny, sizeof tiny) < sizeof tiny && tiny[sizeof tiny - 1] == '\0');
}

void test_ascii_is_printable() {
    // Non-printable bytes inside a CALID show as '.', trailing zero bytes are dropped.
    auto p = parse(Mode09Pid::CalibrationId, "7E8 10 13 49 04 01 41 07 42\r7E8 21 7F 80 43 00 44 00 00\r7E8 22 00 00 00 00 00 00 00\r\r");
    assert(p.read.status == Mode09Status::Ok && has(p.line, "ascii=A.B..C.D"));
}
} // namespace

int main() {
    test_allowlist();
    test_bitmap();
    test_calid_multiframe();
    test_calid_two_items_and_bare_layout();
    test_cvn();
    test_29_bit_and_responders();
    test_no_answer_and_refusal();
    test_malformed_replies();
    test_bounds();
    test_ascii_is_printable();
    std::cout << "OBD Mode 09 assertions passed\n";
}
