#include "mfd/obd.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
using namespace mfd;
using namespace mfd::obd;
// Vector lines may carry control characters as backslash, 'x' and two hex digits. The Python reader decodes the same way.
static std::string unescape(const std::string &text) {
    std::string out;
    for (size_t i=0;i<text.size();++i) {
        if (text[i]=='\\' && i+3<text.size() && text[i+1]=='x') {
            out.push_back(char(std::stoi(text.substr(i+2,2),nullptr,16)));
            i+=3;
        } else out.push_back(text[i]);
    }
    return out;
}
int main() {
    std::ifstream corpus("tools/obd/vectors.tsv");
    assert(corpus);
    const char *kinds[]={"Echo","Status","Error","Answer","Unrecognized","Ok","Negative","Malformed"};
    std::string row;
    unsigned rows=0;
    while (std::getline(corpus,row)) {
        if (!row.empty() && row.back()=='\r') row.pop_back();
        std::istringstream in(row);
        std::string cmd,headers,line,kind,header,payload;
        std::getline(in,cmd,'\t'); std::getline(in,headers,'\t'); std::getline(in,line,'\t');
        std::getline(in,kind,'\t'); std::getline(in,header,'\t'); std::getline(in,payload);
        line=unescape(line);
        auto wire=line+"\r\n>";
        for (size_t i=0;i<=wire.size();++i) {
            Assembler a;
            a.feed(View(wire).substr(0,i));
            assert(a.feed(View(wire).substr(i)) && !a.overflow);
            int count=0;
            parse_reply(cmd,a.text(),headers=="1",[&](Line f) {
                ++count;
                std::string h(f.header);
                h.erase(std::remove(h.begin(),h.end(),' '),h.end());
                assert((h.empty()?"-":h)==header && kinds[int(f.kind)]==kind);
                assert((f.payload.empty()?"-":f.payload)==payload);
            });
            assert(count==1);
        }
        ++rows;
    }
    assert(rows>0);
    std::ifstream values("tools/obd/values.tsv");
    assert(values);
    while (std::getline(values,row)) {
        if (!row.empty() && row.back()=='\r') row.pop_back();
        std::istringstream in(row);
        std::string cmd,payload,expected,unit;
        std::getline(in,cmd,'\t'); std::getline(in,payload,'\t');
        std::getline(in,expected,'\t'); std::getline(in,unit);
        auto v=decode(hex(View(cmd).substr(2)),payload);
        if (expected=="-") assert(!v);
        else assert(v && v->number==std::stod(expected) && v->unit==unit);
    }
    for (View wire : wire_requests) {
        auto cmd = wire.substr(0, wire.size()-1);
        auto encoded = request(cmd);
        assert(encoded && *encoded == std::string(cmd) + "\r");
        assert(encoded->find('\0') == View::npos);
    }
    for (auto c : {"ATZ","0902","04","010C\r","010c","010C ","ATSP0"}) assert(!request(c));
    Assembler a;
    assert(!a.feed(std::string(4096,'A')) && !a.overflow);
    assert(a.feed(">") && a.overflow && a.text().size()==4096);
    int seen=0;
    parse_reply("010C","7E8 04 41 0C 00 00\r7E9 04 41 0C FF FF",true,[&](Line f) {
        assert(f.kind==Kind::Ok && f.header==(seen++?"7E9":"7E8"));
    });
    assert(seen==2);
    Bitmaps b,other;
    for (unsigned base=0;base<=192;base+=32) {
        assert(!b.supports(base+32).has_value());
        assert(b.record(base,"80 00 00 01") && b.supports(base+32)==true && b.supports(base+2)==false);
    }
    assert(!other.supports(32).has_value() && !other.record(0,"00 00"));
    Telemetry t;
    struct Case { int pid; Metric metric; View lo,hi,unit; double min,max; };
    for (auto c : {Case{12,Metric::Rpm,"00 00","FF FF","rpm",0,16383.75},
                   Case{15,Metric::Intake,"00","FF","degC",-40,215},
                   Case{92,Metric::Oil,"00","FF","degC",-40,215},
                   Case{66,Metric::Voltage,"00 00","FF FF","V",0,65.535}}) {
        assert(decode(c.pid,c.lo)->number==c.min);
        auto v=decode(c.pid,c.hi);
        assert(v && v->unit==c.unit && v->number==c.max);
        assert(!decode(c.pid,"") && !decode(c.pid,"00 00 00"));
        auto e=*event(c.pid,true,v,7,1);
        assert(e.metric==c.metric && e.reading.source==Source::Ecu && e.reading.quality==Quality::Valid);
        assert(t.ingest(e.metric,e.reading,7) && t.get(e.metric,3007).quality==Quality::Stale);
        assert(event(c.pid,false,v,7,1)->reading.quality==Quality::Unsupported);
        assert(!event(c.pid,false,v,7,1)->reading.value && event(c.pid,true,{},7,1)->reading.quality==Quality::Error);
    }
    auto adapter=adapter_voltage("12.4V",1);
    assert(adapter.reading.source==Source::Adapter && adapter.ecu_link==0 && adapter.reading.value==12.4);
    assert(!adapter_voltage("NO DATA",2).reading.value);
    std::cout<<"OBD parser and "<<rows<<" shared classification vectors passed\n";
}
