#include "mfd/obd.hpp"
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
using namespace mfd;
using namespace mfd::obd;

struct Replay {
    Application app{0};
    uint64_t link=app.set_ecu(true,0), prompt_ms=0;
    Assembler asmbl;
    bool headers=false;
    std::string cmd;
    std::map<std::string,Bitmaps> maps;

    std::optional<bool> support(int pid) const {
        std::optional<bool> result;
        for (const auto &entry : maps) {
            auto s=entry.second.supports(pid);
            if (s && *s) return true;
            if (s) result=false;
        }
        return result;
    }
    void finish(bool timely, uint64_t now) {
        bool valid=asmbl.prompt && timely && !asmbl.overflow;
        auto ms=valid ? prompt_ms : now;
        bool bitmap=cmd.substr(0,2)=="01" && hex(View(cmd).substr(2))%32==0;
        int pid=cmd.substr(0,2)=="01" ? hex(View(cmd).substr(2)) : -1;
        bool positive=false, ok=false, error=false, no_data=false, malformed=false, acknowledged=false;
        std::map<std::string,std::optional<Value>> values;
        View answer;
        parse_reply(cmd,asmbl.text(),headers,[&](Line line) {
            std::string h(line.header);
            h.erase(std::remove(h.begin(),h.end(),' '),h.end());
            if (h.empty()) h="-";
            if (line.kind==Kind::Answer) { answer=line.raw; acknowledged |= answer=="OK"; }
            if (line.kind==Kind::Error) { error=true; no_data |= line.raw=="NO DATA"; }
            malformed |= line.kind==Kind::Malformed || line.kind==Kind::Negative || line.kind==Kind::Unrecognized;
            if (!valid) return;
            if (line.kind==Kind::Negative || line.kind==Kind::Malformed) {
                values[h]={};
                std::cout<<"frame "<<cmd<<" "<<h<<" "<<(line.kind==Kind::Negative?"negative":"malformed")<<"\n";
            }
            if (line.kind!=Kind::Ok) return;
            positive=true;
            if (bitmap) {
                if (maps[h].record(pid,line.payload)) ok=true;
                else malformed=true;
            } else if (pid>=0) {
                auto v=decode(pid,line.payload);
                values[h]=v;
                if (v) {
                    ok=true;
                    std::cout<<"value "<<cmd<<" "<<h<<" "<<v->number<<" "<<v->unit<<"\n";
                } else {
                    malformed=true;
                    std::cout<<"frame "<<cmd<<" "<<h<<" malformed\n";
                }
            }
        });
        if (cmd=="ATH1" && valid && acknowledged) headers=true;
        if (cmd=="ATRV") {
            auto e=adapter_voltage(valid && !error ? answer : View{},ms);
            app.ingest(e,ms);
            if (e.reading.value) std::cout<<"adapter "<<*e.reading.value<<" V\n";
        }
        if (bitmap && valid && ok) {
            app.publish();
            auto voltage = app.latest().telemetry[static_cast<unsigned>(Metric::Voltage)];
            for (int p : {12,15,66,92}) {
                // ECU capability discovery says nothing about the adapter measurement.
                if (p==0x42 && voltage.source==Source::Adapter) continue;
                if (support(p)==false) app.ingest(*event(p,false,{},ms,link),ms);
            }
        }
        if (!bitmap && pid>=0) {
            std::optional<Value> selected;
            bool conflict=false;
            for (const auto &entry : values) {
                auto it=maps.find(entry.first);
                if (!entry.second || it==maps.end() || it->second.supports(pid)!=true) continue;
                if (selected && selected->number!=entry.second->number) conflict=true;
                selected=entry.second;
            }
            auto e=event(pid,support(pid)!=false,conflict ? std::nullopt : selected,ms,link);
            if (e) app.ingest(*e,ms);
            auto status=!timely?"timeout":asmbl.overflow?"malformed":ok?"ok":positive?"malformed":no_data?"no_data":
                error?"error":malformed?"malformed":"empty";
            std::cout<<"status "<<cmd<<" "<<status<<"\n";
        }
        cmd.clear();
    }
};
void print_snapshot(Application &app, uint64_t now, View label) {
    app.tick(now);
    app.publish();
    const char *metrics[]={"Oil","Intake","Voltage","Rpm"};
    const char *quality[]={"Missing","Valid","Simulated","Unsupported","Error","Stale"};
    const char *sources[]={"None","Mock","Ecu","Adapter","Battery"};
    auto snapshot=app.latest();
    for (size_t i=0;i<snapshot.telemetry.size();++i) {
        auto v=snapshot.telemetry[i];
        std::cout<<label<<" snapshot "<<metrics[i]<<" "<<quality[int(v.quality)]<<" "<<sources[int(v.source)]<<" ";
        if (v.value) std::cout<<*v.value; else std::cout<<"-";
        std::cout<<" "<<v.acquired_ms<<"\n";
    }
}

int main() {
    Replay r;
    bool summarized=false;
    uint64_t now=0;
    std::cout<<std::setprecision(15);
    std::string line;
    while (std::getline(std::cin,line)) {
        std::istringstream in(line);
        std::string op,arg;
        uint64_t stamp;
        if (!(in>>stamp>>op) || stamp<now) return 2;
        now=stamp;
        in>>arg;
        if (op=="tx") {
            if (!request(arg) || !r.cmd.empty()) return 2;
            r.cmd=arg;
            r.asmbl={};
        } else if (op=="rx" && !r.cmd.empty()) {
            if (arg.size()%2) return 2;
            std::string bytes;
            for (size_t i=0;i<arg.size();i+=2) {
                int b=hex(View(arg).substr(i,2));
                if (b<0) return 2;
                bytes.push_back(char(b));
            }
            if (!r.asmbl.prompt && r.asmbl.feed(bytes)) r.prompt_ms=now;
        } else if (op=="reply") {
            if (r.cmd.empty() || r.cmd!=arg) return 2;
            int timely;
            if (!(in>>timely)) return 2;
            r.finish(timely,now);
        } else if (op=="summary") {
            if (!r.cmd.empty()) r.finish(false,now);
            print_snapshot(r.app,now,"summary");
            summarized=true;
        } else if (op=="lost") {
            r.cmd.clear();
            r.app.set_ecu(false,now);
            if (summarized) print_snapshot(r.app,now,"disconnected");
        }
    }
    if (!r.cmd.empty()) r.finish(false,now);
    for (const auto &entry : r.maps) {
        for (unsigned base=0;base<=192;base+=32) {
            if (entry.second.ranges[base/32]) std::cout<<"range "<<entry.first<<" "<<base<<"\n";
        }
        for (unsigned p=1;p<=224;++p) if (entry.second.supports(p)==true)
            std::cout<<"supported "<<entry.first<<" "<<p<<"\n";
    }
    if (!summarized) print_snapshot(r.app,now,"final");
}
