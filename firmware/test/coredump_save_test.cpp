#include "mfd/coredump_save.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <set>
#include <string>

using namespace mfd::coredump;

namespace {
Info sample() {
    Info i;
    i.summary_ok = true;
    i.dump_bytes = 31204;
    i.exc_cause = 0x45;
    i.exc_vaddr = 0;
    i.pc = 0x4037a1c2;
    std::strcpy(i.task, "IDLE0");
    for (std::size_t r = 0; r < kRegs; ++r)
        i.a[r] = 0x3fc90000u + static_cast<std::uint32_t>(r);
    i.bt[0] = 0x4037a1c2;
    i.bt[1] = 0x40379f0e;
    i.bt_depth = 2;
    std::strcpy(i.app_sha, "a1b2c3d4e");
    std::strcpy(i.panic_reason, "Interrupt wdt timeout on CPU0");
    return i;
}

Outcome saved() {
    Outcome o;
    std::strcpy(o.bin, "CD00012.BIN");
    o.sidecar = true;
    o.erased = true;
    return o;
}

std::string line(const Info &i, const Outcome &o) {
    char buf[kMaxLine + 64];
    const std::size_t n = format_line(buf, sizeof buf, i, o);
    assert(n == std::strlen(buf));
    assert(n <= kMaxLine);
    return buf;
}

void names_are_zero_padded_and_the_first_free_number_is_taken() {
    char name[16];
    assert(file_name(name, sizeof name, 12, "BIN") == 11 && std::string(name) == "CD00012.BIN");
    assert(file_name(name, sizeof name, 99999, "TXT") == 11 && std::string(name) == "CD99999.TXT");
    assert(file_name(name, 5, 12, "BIN") == 0);  // does not fit

    std::set<std::string> files;
    auto exists = [&](const char *n) { return files.count(n) > 0; };
    assert(pick_number(12, exists) == 12);
    files.insert("CD00012.BIN");
    assert(pick_number(12, exists) == 13);  // never overwritten
    files.insert("CD00013.TXT");            // a lone sidecar blocks the number too
    assert(pick_number(12, exists) == 14);
    assert(pick_number(0, exists) == 1);    // no log number: start at 1
    files.insert("CD99999.BIN");
    assert(pick_number(99999, exists) == 0);  // none free
}

void the_erase_decision_needs_a_complete_matching_copy() {
    Verify v;
    v.written = true;
    v.dump_bytes = 31204;
    v.file_bytes = 31204;
    v.flash_crc = v.file_crc = 0xdeadbeef;
    assert(may_erase(v) && verify_reason(v) == Reason::None);

    Verify w = v;
    w.written = false;
    assert(!may_erase(w) && verify_reason(w) == Reason::WriteFailed);

    Verify s = v;
    s.file_bytes = 31203;
    assert(!may_erase(s) && verify_reason(s) == Reason::SizeMismatch);
    s.file_bytes = 31205;
    assert(!may_erase(s));

    Verify z = v;
    z.dump_bytes = z.file_bytes = 0;  // an empty "dump" is never a reason to erase
    assert(!may_erase(z));

    Verify c = v;
    c.file_crc ^= 1;
    assert(!may_erase(c) && verify_reason(c) == Reason::CrcMismatch);
}

void the_line_for_a_saved_interrupt_watchdog_dump() {
    assert(line(sample(), saved()) ==
           "COREDUMP found=1 valid=1 exc_cause=0x45 exc_name=InterruptWDTTimoutCPU0 task=IDLE0 pc=0x4037a1c2 "
           "vaddr=0x00000000 a0=0x3fc90000 a1=0x3fc90001 a2=0x3fc90002 a3=0x3fc90003 a4=0x3fc90004 a5=0x3fc90005 "
           "a6=0x3fc90006 a7=0x3fc90007 a8=0x3fc90008 a9=0x3fc90009 a10=0x3fc9000a a11=0x3fc9000b a12=0x3fc9000c "
           "a13=0x3fc9000d a14=0x3fc9000e a15=0x3fc9000f bt=0x4037a1c2:0x40379f0e bt_depth=2 bt_corrupted=0 "
           "app_sha256=a1b2c3d4e dump_bytes=31204 saved=CD00012.BIN sidecar=1 erased=1");
}

void failures_say_why_and_never_claim_a_file() {
    Outcome o;
    o.reason = Reason::NoCard;
    const std::string l = line(sample(), o);
    assert(l.find(" dump_bytes=31204 saved=none reason=no-card") != std::string::npos);
    assert(l.find("erased") == std::string::npos);
    for (Reason r : {Reason::CardTimeout, Reason::MkdirFailed, Reason::NoFreeName, Reason::OpenFailed, Reason::ReadFailed,
                     Reason::WriteFailed, Reason::SyncFailed, Reason::SizeMismatch, Reason::CrcMismatch}) {
        o.reason = r;
        assert(line(sample(), o).find(std::string("saved=none reason=") + reason_name(r)) != std::string::npos);
    }
}

void an_unreadable_summary_is_reported_without_exception_fields() {
    Info i = sample();
    i.summary_ok = false;
    Outcome o;
    o.reason = Reason::NoCard;
    assert(line(i, o) == "COREDUMP found=1 valid=1 summary=0 dump_bytes=31204 saved=none reason=no-card");
}

void an_invalid_partition_content_is_one_line() {
    char buf[200];
    const std::size_t n = format_invalid(buf, sizeof buf, "ESP_ERR_INVALID_CRC");
    assert(n == std::strlen(buf));
    assert(std::string(buf) == "COREDUMP found=1 valid=0 check=ESP_ERR_INVALID_CRC saved=none reason=invalid-dump");
    format_invalid(buf, sizeof buf, nullptr);
    assert(std::string(buf).find("check=- ") != std::string::npos);
}

void values_stay_single_tokens() {
    Info i = sample();
    std::strcpy(i.task, "a b=c");
    i.app_sha[0] = 0;
    i.bt_depth = 0;
    i.bt_corrupted = true;
    const std::string l = line(i, saved());
    assert(l.find(" task=a_b_c ") != std::string::npos);
    assert(l.find(" bt=- bt_depth=0 bt_corrupted=1 app_sha256=- ") != std::string::npos);
    assert(l.find('\n') == std::string::npos);
}

void a_deep_backtrace_prints_eight_frames_on_the_line_and_all_in_the_sidecar() {
    Info i = sample();
    i.bt_depth = 16;
    for (std::size_t f = 0; f < kFrames; ++f)
        i.bt[f] = 0x40000000u + static_cast<std::uint32_t>(f);
    const std::string l = line(i, saved());
    assert(l.find("bt=0x40000000:0x40000001:0x40000002:0x40000003:0x40000004:0x40000005:0x40000006:0x40000007 bt_depth=16") !=
           std::string::npos);
    char buf[kMaxSidecar + 64];
    format_sidecar(buf, sizeof buf, i, "CD00012.BIN", 12);
    assert(std::string(buf).find(":0x4000000f\n") != std::string::npos);
}

void the_sidecar_names_the_file_and_the_boot_after_the_crash() {
    char buf[kMaxSidecar + 64];
    const std::size_t n = format_sidecar(buf, sizeof buf, sample(), "CD00012.BIN", 12);
    assert(n == std::strlen(buf));
    assert(n <= kMaxSidecar);
    const std::string s = buf;
    assert(s.rfind("mfd_coredump=1\nfile=CD00012.BIN\ndump_bytes=31204\nfound_in_log=LOG00012\n", 0) == 0);
    assert(s.find("\nexc_cause=0x45\nexc_name=InterruptWDTTimoutCPU0\ntask=IDLE0\npc=0x4037a1c2\n") != std::string::npos);
    assert(s.find("\na5=0x3fc90005\n") != std::string::npos);
    assert(s.find("\nbt=0x4037a1c2:0x40379f0e\napp_sha256=a1b2c3d4e\n") != std::string::npos);
    assert(s.find("\npanic_reason=Interrupt wdt timeout on CPU0\n") != std::string::npos);
}

void names_of_causes() {
    assert(std::string(exc_name(0)) == "IllegalInstruction");
    assert(std::string(exc_name(28)) == "LoadProhibited");
    assert(std::string(exc_name(29)) == "StoreProhibited");
    assert(std::string(exc_name(0x45)) == "InterruptWDTTimoutCPU0");
    assert(std::string(exc_name(0x46)) == "InterruptWDTTimoutCPU1");
    assert(std::string(exc_name(64)) == "UnknownException");
    assert(std::string(exc_name(39)) == "Coprocessor7Disabled");
    assert(std::string(exc_name(40)) == "Unknown");
    assert(std::string(exc_name(200)) == "Unknown");
}

void the_widest_line_and_sidecar_fit() {
    Info i;
    i.summary_ok = true;
    i.dump_bytes = 0xffffffffu;
    i.exc_cause = 0xffffffffu;
    i.exc_vaddr = i.pc = 0xffffffffu;
    std::memset(i.task, 'T', kTaskNameMax);
    for (auto &r : i.a)
        r = 0xffffffffu;
    for (auto &f : i.bt)
        f = 0xffffffffu;
    i.bt_depth = 0xffffffffu;
    i.bt_corrupted = true;
    std::memset(i.app_sha, 'f', kShaMax);
    std::memset(i.panic_reason, 'r', kReasonMax);
    Outcome o;
    std::strcpy(o.bin, "CD100000.BIN");
    o.sidecar = o.erased = true;
    char buf[kMaxLine + 64];
    const std::size_t n = format_line(buf, sizeof buf, i, o);
    assert(n <= kMaxLine);
    assert(std::string(buf).find("erased=1") != std::string::npos);  // not truncated
    char side[kMaxSidecar + 64];
    const std::size_t m = format_sidecar(side, sizeof side, i, o.bin, 100000);
    assert(m <= kMaxSidecar);
    assert(std::string(side).find("panic_reason=rrrr") != std::string::npos);
    std::cout << "widest line=" << n << " sidecar=" << m << "\n";
}

void a_short_buffer_is_cut_and_terminated() {
    char buf[40];
    const std::size_t n = format_line(buf, sizeof buf, sample(), saved());
    assert(n == std::strlen(buf));
    assert(n < sizeof buf);
    assert(std::strncmp(buf, "COREDUMP found=1 valid=1", 24) == 0);
    assert(format_line(buf, 0, sample(), saved()) == 0);
    char side[30];
    assert(format_sidecar(side, sizeof side, sample(), "CD00012.BIN", 12) < sizeof side);
}
}  // namespace

int main() {
    names_are_zero_padded_and_the_first_free_number_is_taken();
    the_erase_decision_needs_a_complete_matching_copy();
    the_line_for_a_saved_interrupt_watchdog_dump();
    failures_say_why_and_never_claim_a_file();
    an_unreadable_summary_is_reported_without_exception_fields();
    an_invalid_partition_content_is_one_line();
    values_stay_single_tokens();
    a_deep_backtrace_prints_eight_frames_on_the_line_and_all_in_the_sidecar();
    the_sidecar_names_the_file_and_the_boot_after_the_crash();
    names_of_causes();
    the_widest_line_and_sidecar_fit();
    a_short_buffer_is_cut_and_terminated();
    std::cout << "coredump_save_test: ok\n";
}
