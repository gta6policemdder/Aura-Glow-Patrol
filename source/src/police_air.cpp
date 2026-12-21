#include "air_scope.h"
// LPDFR integration for the GPL-3.0 station engine. The only audio source
// is the dispatcher's own mono buffer. No external player, mic or capture.
#include "police_air.h"
#include "air_feed.h"
#include "../audio.hpp"
#include "../engine/station.hpp"
#include "../engine/inject.hpp"
#include "../hud.hpp"
#include <atomic>
#include <cstdio>

namespace {
sr::ipc::GameRing buffer{};
std::atomic<police_air::Route> output{police_air::Route::Handheld};
bool running=false, attempted=false;
std::wstring logfile;
std::string caption;
ULONGLONG lastCheck=0;
bool inCar=false;

void note(const std::string& msg) {
    if (auto* f=_wfopen(logfile.c_str(), L"ab")) {
        std::fprintf(f,"%llu %s\n",static_cast<unsigned long long>(GetTickCount64()), msg.c_str());
        std::fclose(f);
    }
}
}
namespace sr::audio {
ipc::GameRing* OpenGameRing(){return &buffer;}
void CloseGameRing(ipc::GameRing*){}
}

namespace police_air {
bool handheldOnly=false;
bool readyForTune(){return running && sr::station::Installed();}
bool selected(){return readyForTune() && sr::station::PlayerTuned();}
void start(const std::wstring& folder) {
    if (running) return;
    running=true; attempted=false;
    logfile=folder+L"PoliceStation.log";
    sr::station::Options opt;
    opt.name="Police Dispatch";
    opt.albumArt=false;
    opt.dataDir=folder+L"PatrolDispatch";
    opt.log=note;
    note("Starting Police Dispatch.");
    sr::hud::Init();
    sr::station::Start(opt);
}
void tick(bool seated,bool onDuty) {
    if (!running) return;
    const auto now=GetTickCount64();
    if (now-lastCheck<80 && inCar==seated) return;
    inCar=seated;lastCheck=now;
    if (!sr::station::Installed()) {output.store(Route::Handheld);return;}
    if (!attempted) {
        attempted=true;
        const bool ok=sr::inject::Start(sr::station::Image());
        note(sr::inject::Status());
        if (!ok) {note("Vehicle audio unavailable. Keeping handheld dispatch."); return;}
        sr::inject::SetGain(1.f);
        caption.clear();
    }
    if (!sr::inject::Installed()) {output.store(Route::Handheld);return;}
    const auto selected=sr::station::PlayerTuned();
    Route next=Route::Handheld;
    if (seated && !handheldOnly) {
        if (!selected) next=onDuty?Route::Handheld:Route::Quiet;
        else if (sr::inject::MsSinceGamePlayed()<550) next=Route::Station;
    }
    if (next!=output.exchange(next)) {
        note(next==Route::Station?"Police Dispatch tuned.":next==Route::Quiet?"Vehicle on another channel.":"Handheld dispatch.");
    }
    if(caption.empty()) title(onDuty?"In service":"Off duty");
}
void title(const std::string& label) {
    if (!running || !sr::station::Installed() || label==caption) return;
    caption=label;
    sr::station::SetSong(label,"LPDFR");
}
Route route(){return output.load();}
void stop() {
    if (!running) return;
    running=false;
    output.store(Route::Handheld);
    WriteRelease(&buffer.feeding,0);
    sr::inject::Stop();
    sr::station::Stop();
}
bool broadcast(const std::vector<int16_t>& data) {
    if(data.empty() || route()!=Route::Station) return false;
    Feed feed{data};
    auto read=static_cast<unsigned>(ReadAcquire(&buffer.read));
    auto write=static_cast<unsigned>(ReadAcquire(&buffer.write));
    auto last=GetTickCount64();
    // Let the mixer discard a previous interrupted transmission first.
    while (read!=write && route()==Route::Station && GetTickCount64()-last<150) {
        Sleep(4);
        read=static_cast<unsigned>(ReadAcquire(&buffer.read));
    }
    if(read!=write || route()!=Route::Station) return false;
    airscope::Meter meter;
    const unsigned initial=read;
    bool finished=false;
    while(route()==Route::Station) {
        const auto r=static_cast<unsigned>(ReadAcquire(&buffer.read));
        if(r!=read) {last=GetTickCount64();read=r;meter.update(data,uint64_t(r-initial)*147/320);}
        if(feed.pos==feed.total() && write-read<=256){finished=true;break;}
        if(GetTickCount64()-last>800) break;
        const auto added=feed.fill(buffer.data,sr::ipc::kRingFrames-1,write,read);
        if(added) {
            write+=added;
            WriteRelease(&buffer.write,static_cast<LONG>(write));
            WriteRelease(&buffer.feeding,1);
        }
        Sleep(8);
    }
    WriteRelease(&buffer.feeding,0);
    return finished;
}
}
