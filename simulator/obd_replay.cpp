#include "mfd/application.hpp"
#include "mfd/obd_decision.hpp"
#include <iomanip>
#include <iostream>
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
    Support support;

    void finish(bool timely, uint64_t now) {
        auto e=evaluate(cmd,asmbl.text(),headers,{asmbl.prompt,timely,asmbl.overflow},support,
                        [&](const Header &h, Kind kind, const std::optional<Value> &v) {
            if (kind==Kind::Ok && v) std::cout<<"value "<<cmd<<" "<<h.view()<<" "<<v->number<<" "<<v->unit<<"\n";
            else std::cout<<"frame "<<cmd<<" "<<h.view()<<" "
                           <<(kind==Kind::Negative?"negative":"malformed")<<"\n";
        });
        auto ms=e.valid ? prompt_ms : now;
        int pid=request_pid(cmd);
        if (cmd=="ATH1" && e.valid && e.acknowledged) headers=true;
        if (cmd=="ATRV") {
            auto ev=adapter_voltage(e.outcome==Outcome::Ok ? e.answer : View{},ms);
            app.ingest(ev,ms);
            if (ev.reading.value) std::cout<<"adapter "<<*ev.reading.value<<" V\n";
        }
        if (is_bitmap_request(cmd) && e.valid && e.bitmap_ok) {
            app.publish();
            for (int p : {12,15,66,92}) {
                auto s=support.supports(p);
                if (s==false) app.ingest(*event(p,false,{},ms,link),ms);
            }
        }
        if (!is_bitmap_request(cmd) && pid>=0) {
            // Unknown support (range never read) publishes nothing: the metric stays Missing.
            auto ev=event(pid,support.supports(pid),e.value,ms,link);
            if (ev) app.ingest(*ev,ms);
            std::cout<<"status "<<cmd<<" "<<name(e.outcome)<<"\n";
        }
        cmd.clear();
    }
};
void print_snapshot(Application &app, uint64_t now, View label) {
    app.tick(now);
    app.publish();
    const char *metrics[]={"Oil","Intake","Voltage","Rpm"};
    const char *quality[]={"Missing","Valid","Simulated","Unsupported","Error","Stale"};
    const char *sources[]={"None","Mock","Ecu","Adapter","Battery","AdapterCorrected"};
    auto snapshot=app.latest();
    for (size_t i=0;i<snapshot.telemetry.size();++i) {
        auto v=snapshot.telemetry[i];
        std::cout<<label<<" snapshot "<<metrics[i]<<" "<<quality[int(v.quality)]<<" "<<sources[int(v.source)]<<" ";
        if (v.value) std::cout<<*v.value; else std::cout<<"-";
        std::cout<<" "<<v.acquired_ms<<"\n";
    }
    auto raw=snapshot.adapter_voltage_raw;
    std::cout<<label<<" snapshot AdapterRaw "<<quality[int(raw.quality)]<<" "<<sources[int(raw.source)]<<" ";
    if (raw.value) std::cout<<*raw.value; else std::cout<<"-";
    std::cout<<" "<<raw.acquired_ms<<"\n";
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
    for (size_t i=0;i<r.support.size();++i) {
        auto h=r.support.header(i).view();
        const auto &maps=r.support.bitmaps(i);
        for (unsigned base=0;base<=192;base+=32) {
            if (maps.ranges[base/32]) std::cout<<"range "<<h<<" "<<base<<"\n";
        }
        for (unsigned p=1;p<=224;++p) if (maps.supports(p)==true)
            std::cout<<"supported "<<h<<" "<<p<<"\n";
    }
    if (!summarized) print_snapshot(r.app,now,"final");
}
