#pragma once
// Saving the previous boot's core dump to the SD card: the portable part (file names, the COREDUMP summary line, the
// sidecar text, the erase decision). Portable: no ESP-IDF, no I/O, no allocation. The board side is
// firmware/waveshare/main/coredump_save.cpp (MFD_HEALTH_LOG images with the core dump to flash).
//
// Background: the `coredump` flash partition holds ONE dump, so a second crash overwrites the first. At boot, once the
// SD card and this boot's ride log are up, the dump left by the PREVIOUS boot is copied to /sdcard/COREDUMP (not
// /LOGS, so the ride-log listing and fetch tooling do not show it) and, only after the copy is verified, erased.
//
// File names: CDnnnnn.BIN (the raw dump, the bytes `esptool read-flash` would give for the dump's length) and
// CDnnnnn.TXT (the sidecar below), where nnnnn is the number of the log this boot writes (LOGnnnnn.TXT). The dump is
// of the boot BEFORE that one: CD00012 is the crash that ended LOG00011's boot, found while LOG00012 was being written.
// An existing CD file is never overwritten: the next free number is taken.
//
// The line (one physical line, key=value; the log text after the logger's "+SSSSS.mmm " stamp and the ESP-IDF
// "I (ms) coredump: " prefix). Nothing is printed when the partition is blank (no dump).
//
//   COREDUMP found=1 valid=1 exc_cause=0x45 exc_name=InterruptWDTTimoutCPU0 task=IDLE0 pc=0x4037a1c2 vaddr=0x00000000
//            a0=.. a1=.. ... a15=.. bt=0x4037a1c2:0x40379f0e bt_depth=2 bt_corrupted=0 app_sha256=a1b2c3d4e
//            dump_bytes=31204 saved=CD00012.BIN sidecar=1 erased=1
//   COREDUMP found=1 valid=1 ... dump_bytes=31204 saved=none reason=no-card
//   COREDUMP found=1 valid=0 check=ESP_ERR_INVALID_CRC saved=none reason=invalid-dump
//
// exc_cause is the raw value the dump records: an Xtensa EXCCAUSE below 64, or 64 + the panic reason (64 + 5 = 0x45 is
// the interrupt watchdog on CPU 0). The names are the ones esp-coredump prints. a0..a15 are the general registers
// of the faulting frame as the dump summary gives them; bt is the first kLineFrames backtrace addresses (colon
// separated; "-" if none); app_sha256 is the application ELF hash AS THE DUMP RECORDS IT: the first
// CONFIG_APP_RETRIEVE_LEN_ELF_SHA hex digits (9 by default), enough to find the matching interceptor650_mfd.elf by the
// `elf=` hash of the boot line. "summary=0" replaces the exception fields when the summary could not be read.
#include <cinttypes>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace mfd::coredump {

inline constexpr std::size_t kTaskNameMax = 16;   // FreeRTOS configMAX_TASK_NAME_LEN as the dump summary stores it
inline constexpr std::size_t kShaMax = 64;        // CONFIG_APP_RETRIEVE_LEN_ELF_SHA allows 8..64
inline constexpr std::size_t kRegs = 16;          // a0..a15
inline constexpr std::size_t kFrames = 16;        // the summary keeps up to 16 backtrace entries
inline constexpr std::size_t kLineFrames = 8;     // frames printed on the line (the sidecar has all)
inline constexpr std::size_t kReasonMax = 96;
// The longest line and sidecar, terminator excluded (every field at its widest). Pinned by a test; the board buffer is
// larger than both.
inline constexpr std::size_t kMaxLine = 640;
inline constexpr std::size_t kMaxSidecar = 880;
inline constexpr std::uint32_t kMaxNumber = 99999;

struct Info {
    bool summary_ok = false;
    std::uint32_t dump_bytes = 0;
    std::uint32_t exc_cause = 0;
    std::uint32_t exc_vaddr = 0;
    std::uint32_t pc = 0;
    char task[kTaskNameMax + 1] = {};
    std::uint32_t a[kRegs] = {};
    std::uint32_t bt[kFrames] = {};
    std::uint32_t bt_depth = 0;
    bool bt_corrupted = false;
    char app_sha[kShaMax + 1] = {};
    char panic_reason[kReasonMax + 1] = {};  // the dump's panic text, if it has one; sidecar only
};

enum class Reason : std::uint8_t {
    None,
    InvalidDump,   // esp_core_dump_image_check() failed
    NoCard,        // the SD log is off (no card, not FAT, no file)
    CardTimeout,   // the card was still not ready after the wait
    MkdirFailed,
    NoFreeName,
    OpenFailed,
    ReadFailed,    // reading the flash partition failed
    WriteFailed,   // a short write, or flush failed
    SyncFailed,
    SizeMismatch,  // the file on the card is not the dump's length
    CrcMismatch,   // the file's contents differ from the flash's
};

inline constexpr const char *reason_name(Reason r) {
    switch (r) {
    case Reason::None: return "none";
    case Reason::InvalidDump: return "invalid-dump";
    case Reason::NoCard: return "no-card";
    case Reason::CardTimeout: return "card-timeout";
    case Reason::MkdirFailed: return "mkdir-failed";
    case Reason::NoFreeName: return "no-free-name";
    case Reason::OpenFailed: return "open-failed";
    case Reason::ReadFailed: return "read-failed";
    case Reason::WriteFailed: return "write-failed";
    case Reason::SyncFailed: return "sync-failed";
    case Reason::SizeMismatch: return "size-mismatch";
    case Reason::CrcMismatch: return "crc-mismatch";
    }
    return "unknown";
}

// What happened to the copy. `bin` is the saved file's name, or "" when nothing was saved.
struct Outcome {
    Reason reason = Reason::None;
    char bin[16] = {};
    bool sidecar = false;
    bool erased = false;
};

// ---- names -----------------------------------------------------------------------------------------------------

// "CD00012.BIN" / "CD00012.TXT". `ext` is "BIN" or "TXT". Returns the length, 0 if it did not fit.
inline std::size_t file_name(char *out, std::size_t size, std::uint32_t number, const char *ext) {
    const int n = std::snprintf(out, size, "CD%05" PRIu32 ".%s", number, ext);
    return n > 0 && static_cast<std::size_t>(n) < size ? static_cast<std::size_t>(n) : 0;
}

// The first number >= `stem` for which neither CDnnnnn.BIN nor CDnnnnn.TXT exists. `exists(name)` answers for a file in
// the COREDUMP folder. Returns 0 when none is free up to kMaxNumber (0 is never a log number: the logs start at 1).
template <typename Exists>
std::uint32_t pick_number(std::uint32_t stem, Exists exists) {
    if (stem == 0)
        stem = 1;
    for (std::uint32_t n = stem; n <= kMaxNumber; ++n) {
        char bin[16], txt[16];
        if (!file_name(bin, sizeof bin, n, "BIN") || !file_name(txt, sizeof txt, n, "TXT"))
            return 0;
        if (!exists(bin) && !exists(txt))
            return n;
    }
    return 0;
}

// ---- the erase decision ----------------------------------------------------------------------------------------

// What the copy proved. The flash dump may be erased only when the whole file reached the card and reads back equal.
struct Verify {
    bool written = false;           // every chunk written, flushed and synced without error
    std::uint32_t dump_bytes = 0;   // the dump's length in flash
    std::uint32_t file_bytes = 0;   // the file's length when read back from the card
    std::uint32_t flash_crc = 0;    // CRC-32 of the bytes read from flash
    std::uint32_t file_crc = 0;     // CRC-32 of the bytes read back from the file
};

inline constexpr Reason verify_reason(const Verify &v) {
    if (!v.written)
        return Reason::WriteFailed;
    if (v.dump_bytes == 0 || v.file_bytes != v.dump_bytes)
        return Reason::SizeMismatch;
    if (v.file_crc != v.flash_crc)
        return Reason::CrcMismatch;
    return Reason::None;
}
inline constexpr bool may_erase(const Verify &v) { return verify_reason(v) == Reason::None; }

// ---- text ------------------------------------------------------------------------------------------------------

namespace detail {
// Bounded appender: never writes past the buffer, always terminated, remembers a truncation.
struct Out {
    char *buf;
    std::size_t size;
    std::size_t len = 0;
    bool truncated = false;
    Out(char *b, std::size_t n) : buf(b), size(n) {
        if (size)
            buf[0] = 0;
    }
    void put(const char *fmt, ...) __attribute__((format(printf, 2, 3))) {
        if (len + 1 >= size) {
            truncated = true;
            return;
        }
        va_list ap;
        va_start(ap, fmt);
        const int n = std::vsnprintf(buf + len, size - len, fmt, ap);
        va_end(ap);
        if (n < 0 || static_cast<std::size_t>(n) >= size - len) {
            truncated = true;
            len = size - 1;
        } else {
            len += static_cast<std::size_t>(n);
        }
    }
};

// A value that must stay one token: anything outside 0x21..0x7e becomes '_', and a '=' too. Empty becomes "-".
inline void token(char *out, std::size_t size, const char *in, std::size_t max_in) {
    std::size_t i = 0;
    for (; i < max_in && in[i] && i + 1 < size; ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        out[i] = (c > 0x20 && c < 0x7f && c != '=') ? static_cast<char>(c) : '_';
    }
    if (i == 0 && size > 1) {
        out[0] = '-';
        i = 1;
    }
    if (size)
        out[i] = 0;
}

// Free text for the sidecar: control characters become spaces so the value stays on one line.
inline void text(char *out, std::size_t size, const char *in, std::size_t max_in) {
    std::size_t i = 0;
    for (; i < max_in && in[i] && i + 1 < size; ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        out[i] = (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : ' ';
    }
    if (size)
        out[i] = 0;
}
}  // namespace detail

// The Xtensa EXCCAUSE name (esp-coredump's, without its "Cause" suffix), or the panic pseudo reason for 64..71.
inline const char *exc_name(std::uint32_t cause) {
    static const char *const xt[40] = {
        "IllegalInstruction", "Syscall", "InstructionFetchError", "LoadStoreError", "Level1Interrupt", "Alloca",
        "IntegerDivideByZero", "Reserved", "Privileged", "LoadStoreAlignment", "Reserved", "Reserved",
        "InstrPIFDataError", "LoadStorePIFDataError", "InstrPIFAddrError", "LoadStorePIFAddrError", "InstTLBMiss",
        "InstTLBMultiHit", "InstFetchPrivilege", "Reserved", "InstFetchProhibited", "Reserved", "Reserved",
        "Reserved", "LoadStoreTLBMiss", "LoadStoreTLBMultiHit", "LoadStorePrivilege", "Reserved", "LoadProhibited",
        "StoreProhibited", "Reserved", "Reserved", "Coprocessor0Disabled", "Coprocessor1Disabled",
        "Coprocessor2Disabled", "Coprocessor3Disabled", "Coprocessor4Disabled", "Coprocessor5Disabled",
        "Coprocessor6Disabled", "Coprocessor7Disabled"};
    static const char *const panic[8] = {"UnknownException",   "DebugException",         "DoubleException",
                                         "KernelException",    "CoprocessorException",   "InterruptWDTTimoutCPU0",
                                         "InterruptWDTTimoutCPU1", "CacheError"};
    if (cause < 40)
        return xt[cause];
    if (cause >= 64 && cause < 72)
        return panic[cause - 64];
    return "Unknown";
}

// The COREDUMP line for a dump that passed esp_core_dump_image_check().
inline std::size_t format_line(char *buf, std::size_t size, const Info &i, const Outcome &o) {
    detail::Out out(buf, size);
    char task[kTaskNameMax + 1], sha[kShaMax + 1];
    detail::token(task, sizeof task, i.task, kTaskNameMax);
    detail::token(sha, sizeof sha, i.app_sha, kShaMax);
    out.put("COREDUMP found=1 valid=1");
    if (i.summary_ok) {
        out.put(" exc_cause=0x%" PRIx32 " exc_name=%s task=%s pc=0x%08" PRIx32 " vaddr=0x%08" PRIx32, i.exc_cause,
                exc_name(i.exc_cause), task, i.pc, i.exc_vaddr);
        for (std::size_t r = 0; r < kRegs; ++r)
            out.put(" a%u=0x%08" PRIx32, static_cast<unsigned>(r), i.a[r]);
        out.put(" bt=");
        const std::size_t depth = i.bt_depth < kFrames ? i.bt_depth : kFrames;
        const std::size_t shown = depth < kLineFrames ? depth : kLineFrames;
        if (shown == 0)
            out.put("-");
        for (std::size_t f = 0; f < shown; ++f)
            out.put("%s0x%08" PRIx32, f ? ":" : "", i.bt[f]);
        out.put(" bt_depth=%u bt_corrupted=%d app_sha256=%s", static_cast<unsigned>(i.bt_depth), i.bt_corrupted ? 1 : 0,
                sha);
    } else {
        out.put(" summary=0");
    }
    out.put(" dump_bytes=%" PRIu32, i.dump_bytes);
    if (o.bin[0]) {
        char bin[sizeof o.bin];
        detail::token(bin, sizeof bin, o.bin, sizeof o.bin - 1);
        out.put(" saved=%s sidecar=%d erased=%d", bin, o.sidecar ? 1 : 0, o.erased ? 1 : 0);
    } else {
        out.put(" saved=none reason=%s", reason_name(o.reason));
    }
    return out.len;
}

// The COREDUMP line for a partition that holds something that is not a valid dump. `check` is esp_err_to_name().
inline std::size_t format_invalid(char *buf, std::size_t size, const char *check) {
    detail::Out out(buf, size);
    char tok[40];
    detail::token(tok, sizeof tok, check ? check : "", 39);
    out.put("COREDUMP found=1 valid=0 check=%s saved=none reason=%s", tok, reason_name(Reason::InvalidDump));
    return out.len;
}

// The sidecar CDnnnnn.TXT: the same facts, one key=value per line, so tooling can match the ELF without parsing the
// binary. `bin` is the CDnnnnn.BIN it describes, `log_number` the LOGnnnnn this boot writes (the boot AFTER the crash).
inline std::size_t format_sidecar(char *buf, std::size_t size, const Info &i, const char *bin, std::uint32_t log_number) {
    detail::Out out(buf, size);
    char task[kTaskNameMax + 1], sha[kShaMax + 1], reason[kReasonMax + 1], file[16];
    detail::token(task, sizeof task, i.task, kTaskNameMax);
    detail::token(sha, sizeof sha, i.app_sha, kShaMax);
    detail::text(reason, sizeof reason, i.panic_reason, kReasonMax);
    detail::token(file, sizeof file, bin, sizeof file - 1);
    out.put("mfd_coredump=1\nfile=%s\ndump_bytes=%" PRIu32 "\nfound_in_log=LOG%05" PRIu32 "\n", file, i.dump_bytes, log_number);
    out.put("note=the dump is of the boot before found_in_log\n");
    if (i.summary_ok) {
        out.put("exc_cause=0x%" PRIx32 "\nexc_name=%s\ntask=%s\npc=0x%08" PRIx32 "\nvaddr=0x%08" PRIx32 "\n", i.exc_cause,
                exc_name(i.exc_cause), task, i.pc, i.exc_vaddr);
        for (std::size_t r = 0; r < kRegs; ++r)
            out.put("a%u=0x%08" PRIx32 "\n", static_cast<unsigned>(r), i.a[r]);
        out.put("bt_depth=%u\nbt_corrupted=%d\nbt=", static_cast<unsigned>(i.bt_depth), i.bt_corrupted ? 1 : 0);
        const std::size_t depth = i.bt_depth < kFrames ? i.bt_depth : kFrames;
        if (depth == 0)
            out.put("-");
        for (std::size_t f = 0; f < depth; ++f)
            out.put("%s0x%08" PRIx32, f ? ":" : "", i.bt[f]);
        out.put("\napp_sha256=%s\n", sha);
    } else {
        out.put("summary=0\n");
    }
    if (reason[0])
        out.put("panic_reason=%s\n", reason);
    return out.len;
}

}  // namespace mfd::coredump
