#pragma once
#include "application.hpp"
#include <algorithm>
#include <array>
#include <string_view>

namespace mfd::obd {
using View = std::string_view;
inline constexpr View allowed[] = {"ATI","AT@1","ATRV","ATE0","ATL0","ATS1","ATH1","ATDP","ATDPN",
    "0100","0120","0140","0160","0180","01A0","01C0","010C","015C","010F","0142","0105","010B",
    "0111","010D","0104","010E","0106","0107","012F","011F","0900"};
inline std::optional<std::array<char,6>> request(View cmd) {
    if (std::find(std::begin(allowed), std::end(allowed), cmd) == std::end(allowed)) return {};
    std::array<char,6> bytes{};
    std::copy(cmd.begin(), cmd.end(), bytes.begin());
    bytes[cmd.size()] = '\r';
    return bytes;
}

struct Assembler {
    std::array<char,4096> buffer{};
    size_t used = 0;
    bool prompt = false, overflow = false;
    bool feed(View chunk) {
        if (prompt) return true;
        auto count = std::min(chunk.size(), buffer.size()-used);
        overflow |= count != chunk.size();
        std::copy_n(chunk.begin(), count, buffer.begin()+used);
        used += count;
        prompt = chunk.find('>') != View::npos;
        return prompt;
    }
    View text() const {
        View v(buffer.data(),used);
        return v.substr(0,v.find('>'));
    }
};
inline int hex(View token) {
    int value = 0;
    if (token.empty() || token.size()>3) return -1;
    for (char c : token) {
        auto digit = View("0123456789ABCDEF").find(c);
        if (digit == View::npos) return -1;
        value = value*16 + int(digit);
    }
    return value;
}
inline View pop(View &line) {
    auto n = line.find(' ');
    auto word = line.substr(0,n);
    line.remove_prefix(n == View::npos ? line.size() : n+1);
    return word;
}
enum class Kind { Echo, Status, Error, Answer, Unrecognized, Ok, Negative, Malformed };
struct Line {
    Kind kind;
    View raw, header{}, payload{};
};
// Views refer to the caller's reply until its assembler is reused.
inline Line classify(View cmd, View raw, bool headers) {
    size_t n = 0;
    for (char c : raw) {
        if (c == ' ') continue;
        if (n == cmd.size() || c != cmd[n]) { n = cmd.size()+1; break; }
        ++n;
    }
    if (n == cmd.size()) return {Kind::Echo,raw};
    constexpr View errors[] = {"NO DATA","?","CAN ERROR","BUS ERROR","BUS BUSY","DATA ERROR","FB ERROR",
        "LV RESET","STOPPED","UNABLE TO CONNECT","BUFFER FULL","ACT ALERT","<RX ERROR","<DATA ERROR"};
    bool bus = raw.substr(0,8) == "BUS INIT";
    if (std::find(std::begin(errors),std::end(errors),raw) != std::end(errors) ||
        (bus && raw.find("ERROR") != View::npos) || (raw.substr(0,3)=="ERR" && raw.size()>=5 &&
        raw[3]>='0' && raw[3]<='9' && raw[4]>='0' && raw[4]<='9')) return {Kind::Error,raw};
    if (bus || raw.substr(0,9)=="SEARCHING") return {Kind::Status,raw};
    if (cmd.substr(0,2)=="AT") return {Kind::Answer,raw};
    View data = raw;
    size_t count = 0;
    while (!data.empty()) {
        auto t = pop(data);
        if (hex(t)<0 || !(t.size()==2 || (!count && t.size()==3))) return {Kind::Unrecognized,raw};
        ++count;
    }
    if (count<2) return {Kind::Unrecognized,raw};
    data = raw;
    Line out{Kind::Malformed,raw};
    if (headers) {
        bool short_can = raw[2]!=' ';
        bool long_can = count>=6 && (raw.substr(0,6)=="18 DA " || raw.substr(0,6)=="18 DB ");
        if (short_can || long_can) {
            out.header = raw.substr(0,short_can ? 3 : 11);
            data.remove_prefix(out.header.size()+1);
            int pci = hex(pop(data));
            if (pci>15 || size_t(pci)>count-(short_can ? 2 : 5)) return out;
            data = data.substr(0,pci ? pci*3-1 : 0);
        } else {
            if (count<5) return out;
            out.header = raw.substr(0,8);
            data.remove_prefix(9);
            data.remove_suffix(3);
        }
    }
    auto service = hex(pop(data)), pid = hex(pop(data));
    if (service==0x7F && !data.empty()) out.kind = Kind::Negative;
    else if (service==hex(cmd.substr(0,2))+0x40 && pid==hex(cmd.substr(2))) {
        out.kind = Kind::Ok;
        out.payload = data;
    }
    return out;
}
template<class Visitor>
inline void parse_reply(View cmd, View text, bool headers, Visitor visit) {
    while (!text.empty()) {
        auto end = text.find_first_of("\r\n");
        auto line = text.substr(0,end);
        text.remove_prefix(end==View::npos ? text.size() : end+1);
        auto start = line.find_first_not_of(" \t\v\f");
        if (start!=View::npos) visit(classify(cmd,line.substr(start,line.find_last_not_of(" \t\v\f")-start+1),headers));
    }
}
// Store one instance per responder. An unread range has unknown support.
struct Bitmaps {
    std::array<std::optional<uint32_t>,7> ranges{};
    bool record(unsigned base, View data) {
        if (base%32 || base/32>=ranges.size() || data.size()!=11) return false;
        uint32_t bits = 0;
        for (int i=0;i<4;++i) {
            auto byte = pop(data);
            if (byte.size()!=2 || hex(byte)<0) return false;
            bits = (bits<<8) | unsigned(hex(byte));
        }
        ranges[base/32] = ranges[base/32].value_or(0) | bits;
        return true;
    }
    std::optional<bool> supports(unsigned pid) const {
        if (!pid || (pid-1)/32>=ranges.size()) return {};
        auto range = ranges[(pid-1)/32];
        if (!range) return {};
        return ((*range >> (31-(pid-1)%32)) & 1u)!=0;
    }
};
struct Value { double number; View unit; };
// SAE J1979 Mode 01 definitions in docs/research/phase-2-ecu.md.
inline std::optional<Value> decode(int pid, View data) {
    bool wide = pid==0x0C || pid==0x42 || pid==0x1F;
    bool trim = pid==6 || pid==7;
    if (data.size()!=(wide ? 5u : 2u) && !(trim && data.size()==5)) return {};
    auto first = pop(data);
    int a = hex(first), b = data.empty() ? 0 : hex(data);
    if (first.size()!=2 || a<0 || b<0 || (!data.empty() && data.size()!=2)) return {};
    double word = 256*a+b;
    switch(pid) {
    case 0x0C: return Value{word/4,"rpm"};
    case 0x42: return Value{word/1000,"V"};
    case 0x1F: return Value{word,"s"};
    case 5: case 0x0F: case 0x5C: return Value{a-40.0,"degC"};
    case 0x0B: return Value{double(a),"kPa"};
    case 0x0D: return Value{double(a),"km/h"};
    case 0x0E: return Value{a/2.0-64,"deg before TDC"};
    case 4: case 0x11: case 0x2F: return Value{std::round(a*1000.0/255)/10,"%"};
    case 6: case 7: return Value{std::nearbyint((a-128)*1000.0/128)/10,"%"};
    default: return {};
    }
}
inline std::optional<TelemetryEvent> event(int pid, bool supported, std::optional<Value> decoded,
                                            uint64_t ms, uint64_t link) {
    Metric metric;
    switch(pid) {
    case 0x0C: metric=Metric::Rpm; break;
    case 0x42: metric=Metric::Voltage; break;
    case 0x0F: metric=Metric::Intake; break;
    case 0x5C: metric=Metric::Oil; break;
    default: return {};
    }
    Reading r{{},Source::Ecu,supported ? Quality::Error : Quality::Unsupported,ms};
    if (supported && decoded) { r.value=decoded->number; r.quality=Quality::Valid; }
    return TelemetryEvent{metric,r,link};
}
inline TelemetryEvent adapter_voltage(View answer, uint64_t ms) {
    Reading r{{},Source::Adapter,Quality::Error,ms};
    if (answer.size()>1 && answer.back()=='V') {
        answer.remove_suffix(1);
        double v=0, scale=1;
        bool decimal=false, digit=false;
        for (char c : answer) {
            if (c=='.' && !decimal) { decimal=true; continue; }
            if (c<'0' || c>'9') return {Metric::Voltage,r,0};
            digit=true;
            if (decimal) { scale*=0.1; v+=(c-'0')*scale; }
            else v=v*10+(c-'0');
        }
        if (digit && std::isfinite(v)) { r.value=v; r.quality=Quality::Valid; }
    }
    return {Metric::Voltage,r,0};
}
} // namespace mfd::obd
