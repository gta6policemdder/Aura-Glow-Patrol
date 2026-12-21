namespace duty {void quickDuty();}
#include "police_extras.h"
#include "police.h"
namespace callouts {void incidentDesk(ui::Items&);}
#include "realism.h"
#include <cstring>

namespace patrolStyle {extern int mode,tempo,brightness,red,green,blue;extern bool overlay;void load();void save();}
namespace voice {std::string pushKey();}
namespace holster {void readyPose();}
namespace contacts {void checkOK();void bolo(bool);std::string bulletinText();}
namespace backup {void roster(ui::Items&);}
namespace hud {void topUp();}
namespace duty {extern bool officerHUD,vehicleHUD,plateHUD;void garages(ui::Items&);int fullness();void meals(ui::Items&);void briefing();void payroll(ui::Items&);}
namespace duty {extern bool lightHUD;}
namespace lightbar {bool panelReady();}
namespace extras {
namespace {
constexpr const char* title = "Patrol tablet";
constexpr const char* pages[] = {
    "patrol_lights","quick_cruiser","patrol_audio","patrol_channel","patrol_portable",
    "case_dispatch","patrol_traffic","patrol_canine","patrol_interview","patrol_voice",
    "patrol_routes","patrol_inbox","patrol_log"};
struct Row {
  std::string id, label, desc, type;
  bool value = false;
};
struct Menu {
  std::string id, title, desc;
  std::vector<Row> rows;
};
using Catalog = std::vector<Menu>;
bool safeId(const std::string& s) {
  return !s.empty() && s.size() <= 64 &&
      s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}

// Strict, bounded reader for vise.menu.sync. Accept either field order. No
// executable data, recursive descent into unknown objects or nested menus.
struct Reader {
  const std::string& src;
  size_t i = 0;
  void space() {
    while(i < src.size() && (src[i]==' '||src[i]=='\n'||src[i]=='\r'||src[i]=='\t')) ++i;
  }
  bool take(char c) {
    space();
    if (i == src.size() || src[i]!=c) return false;
    ++i;
    return true;
  }
  bool str(std::string& s) {
    if (!take('"')) return false;
    s.clear();
    while(i < src.size()) {
      unsigned char c = src[i++];
      if (c=='"') return true;
      if (c<32 || s.size()>=512) return false;
      if (c=='\\') {
        if (i == src.size()) return false;
        c = src[i++];
        if (c=='u') {
          unsigned code=0;
          for(int k=0;k<4;k++) {
            if(i==src.size()) return false;
            const char d=src[i++];
            unsigned v=d>='0' && d<='9' ? d-'0' : d>='a' && d<='f' ? d-'a'+10 : d>='A' && d<='F' ? d-'A'+10 : 16;
            if(v>=16) return false;
            code=code*16+v;
          }
          c=code>=32 && code<127 ? (unsigned char)code : ' ';
        } else if (c=='n'||c=='t'||c=='r'||c=='b'||c=='f') c=' ';
        else if(c!='\\' && c!='"' && c!='/') return false;
      }
      s+=char(c);
    }
    return false;
  }
  bool boolean(bool& b) {
    space();
    if (src.compare(i,4,"true")==0) {i+=4; b=true;return true;}
    if (src.compare(i,5,"false")==0) {i+=5;b=false;return true;}
    return false;
  }
  bool row(Row& r) {
    if(!take('{')) return false;
    bool haveValue=false;
    do {
      std::string k;
      if(!str(k)||!take(':')) return false;
      if(k=="value") {
        if(!boolean(r.value)) return false;
        haveValue=true;
      } else {
        std::string v;
        if(!str(v)) return false;
        if(k=="id") r.id=v;
        if(k=="type") r.type=v;
        if(k=="label") r.label=v;
        if(k=="description") r.desc=v;
      }
    } while(take(','));
    return take('}') && safeId(r.id) && !r.label.empty() &&
           (r.type=="action" || (r.type=="toggle" && haveValue));
  }
  bool menu(Menu& m) {
    if(!take('{')) return false;
    do {
      std::string k;
      if(!str(k)||!take(':')) return false;
      if(k=="items") {
        if(!take('[')) return false;
        if(!take(']')) {
          do {
            Row r;
            if(m.rows.size()>=128 || !row(r)) return false;
            m.rows.push_back(std::move(r));
          } while(take(','));
          if(!take(']')) return false;
        }
      } else {
        std::string v;
        if(!str(v)) return false;
        if(k=="id") m.id=v;
        if(k=="title") m.title=v;
        if(k=="description") m.desc=v;
      }
    } while(take(','));
    return take('}') && safeId(m.id) && !m.title.empty();
  }
  bool parse(Catalog& result) {
    std::string k;
    if(src.size()>32768 || !take('{') || !str(k) || k!="menus" || !take(':') || !take('[')) return false;
    Catalog draft;
    if(!take(']')) {
      do {
        Menu m;
        if(draft.size()>=64 || !menu(m)) return false;
        for(const auto& old:draft) if(old.id==m.id) return false;
        draft.push_back(std::move(m));
      } while(take(','));
      if(!take(']')) return false;
    }
    if(!take('}')) return false;
    space();
    if(i!=src.size()) return false;
    result.swap(draft);
    return true;
  }
};

Catalog data;
ULONGLONG readAt=0, sendAt=0;
FILETIME stamp{};
int lastCount=-1;
std::string child;
std::wstring folder() {
  wchar_t buf[1024];
  const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",buf,1024);
  return n && n<1024 ? std::wstring(buf)+L"\\VISE\\" : std::wstring();
}
const Menu* lookup(const std::string& id) {
  for(const auto& m:data) if(m.id==id) return &m;
  return nullptr;
}
// Called only by a visible extras page, with at most two metadata checks a second.
void refresh() {
  auto now=GetTickCount64();
  if(now<readAt) return;
  readAt=now+500;
  auto file=folder();
  if(file.empty()) return;
  file+=L"custom_menu.json";
  WIN32_FILE_ATTRIBUTE_DATA meta{};
  if(!GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&meta) ||
     meta.nFileSizeHigh || !meta.nFileSizeLow || meta.nFileSizeLow>32768) {
    data.clear(); stamp={}; return;
  }
  if(CompareFileTime(&meta.ftLastWriteTime,&stamp)==0) return;
  HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                        nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(h==INVALID_HANDLE_VALUE) return;
  std::string json(meta.nFileSizeLow,'\0');
  DWORD n=0;
  bool ok=ReadFile(h,json.data(),meta.nFileSizeLow,&n,nullptr) && n==meta.nFileSizeLow;
  CloseHandle(h);
  if(!ok || !Reader{json}.parse(data)) return;
  stamp=meta.ftLastWriteTime;
  int count=0;
  for(auto id:pages) if(lookup(id)) ++count;
  if(count!=lastCount) {
    lastCount=count;
    core::log("Police extras: %d/13 script pages available",count);
  }
}
bool send(const std::string& page,const Row& row) {
  if(!safeId(page) || !safeId(row.id) || (row.type!="action" && row.type!="toggle")) return false;
  const auto dir=folder();
  if(dir.empty()) return false;
  static const auto session=std::to_string(GetCurrentProcessId())+std::to_string(GetTickCount64());
  static unsigned seq=0;
  const std::string body="{\"session\":\""+session+"\",\"seq\":"+std::to_string(++seq)+
    ",\"menu_id\":\""+page+"\",\"item_id\":\""+row.id+"\",\"type\":\""+row.type+
    "\",\"value\":"+(row.type=="toggle"&&!row.value?"true":"false")+"}";
  const auto tmp=dir+L"lpdfr-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(seq)+L".tmp";
  HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(h==INVALID_HANDLE_VALUE) return false;
  DWORD n=0;
  bool ok=WriteFile(h,body.data(),DWORD(body.size()),&n,nullptr) && n==body.size();
  CloseHandle(h);
  if(ok && MoveFileExW(tmp.c_str(),(dir+L"custom_menu_cmd.json").c_str(),MOVEFILE_REPLACE_EXISTING)) return true;
  DeleteFileW(tmp.c_str());
  return false;
}
void buildPage(ui::Items& list,const std::string& id,bool tape=false) {
  refresh();
  auto menu=lookup(id);
  if(!menu || menu->rows.empty()) {
    list.push_back(ui::action("Return to extras","This script is unavailable.",ui::pop));
    return;
  }
  for(const auto& r:menu->rows) {
    if(tape && r.id!="roll" && r.id!="tapeundo" && r.id!="tapeclear") continue;
    auto item=ui::action(r.label,r.desc,[id,r] {
      auto now=GetTickCount64();
      if(now<sendAt) return;
      if(!send(id,r)) { core::notify("Could not reach the police script."); return; }
      sendAt=now+250;
      readAt=now+260;
    });
    if(r.type=="toggle") item.value=[v=r.value] {return v?"On":"Off";};
    list.emplace_back(std::move(item));
  }
}
void computer(ui::Items& l){
  if(!duty::on()){l.push_back(ui::action("Go on duty first","Use the police menu to start your shift.",ui::pop));return;}
  l.push_back(ui::info("Unit",[]{return radio::callsign();},"Live LPDFR dispatch and stop records."));
  std::string name,where;float dist=0;bool urgent=false;
  int phase=callouts::status(&name,&dist,&where,&urgent);
  if(phase) {
    l.push_back(ui::info(phase==1?"Incoming":phase==2?"Responding":"On scene",[dist]{return core::fmt("%.0f m",dist);},name+" / "+where));
    l.push_back(ui::info("Response",[urgent]{return std::string(urgent?"Code 3":"Routine");},name));
  }
  auto stats=duty::shift();
  l.push_back(ui::info("Shift totals",[stats]{return core::fmt("%d stops / %d arrests",stats.stops,stats.arrests);},
    core::fmt("%d calls, %d citations, %d warnings this shift.",stats.callouts,stats.citations,stats.warnings)));
  l.push_back(ui::action("Dispatch update","Hear the current LPDFR assignment again and see distance and district.",radio::replayDispatch));
  l.push_back(ui::action("Status OK","Acknowledge dispatch after a long stop.",[]{
    if(contacts::stoppedCount()==0)return core::notify("No active stop.");
    contacts::checkOK();
  }));
  l.push_back(ui::action("Request cover","Routine traffic stop cover, lights only.",[]{backup::request(backup::Type::Patrol2);}));
  l.push_back(ui::action("Urgent backup","Request a Code 3 response.",[]{backup::request(backup::Type::Patrol3);}));
  l.push_back(ui::action("Unit status","See patrol activity, distance to the closest unit and current shift counts.",[]{
    auto s=duty::shift();const float d=backup::nearestUnit(game::pos(game::me()));std::string incident;
    if(!ambient::status(&incident))incident="No nearby patrol event";
    ui::toast("Patrol | "+radio::callsign(),{incident,d<99999?core::fmt("Closest unit %.0f m away",d):"No cover nearby",
      core::fmt("%d stops, %d warnings, %d citations",s.stops,s.warnings,s.citations),
      core::fmt("%d arrests, %d calls",s.arrests,s.callouts)},10.0);
  }));
  l.push_back(ui::link("Records","Review completed ID and vehicle returns from dispatch.",records::open));
  l.push_back(ui::section("Traffic stop"));
  auto row=[&](int n,const char* label,const char* desc){l.push_back(ui::action(label,desc,[n]{contacts::consoleAction(n);}));};
  row(0,"Run plate","Nearest stopped driver within 35 m. Dispatch checks registration and insurance.");
  row(1,"Stop summary","See which checks you have performed on the driver.");
  row(5,"Can I see your license?","Ask at the window. Use Check ID to submit the documents.");
  row(6,"Is this your vehicle?","Ask about the owner or registration.");
  row(7,"Do you have proof of insurance?","Hear the driver's reply.");
  row(8,"Are you all right?","Give the driver a chance to explain.");
  row(2,"Check ID","Stand within 4 m on foot to check the driver's ID.");
  row(3,"Breath test","Test the stopped driver at the window.");
  row(4,"Driver options","Open the driver's full LPDFR menu for warnings, tickets or release.");
  l.push_back(ui::section("Public assistance"));
  l.push_back(ui::action("Find public assist","Start a nearby civilian request between assignments.",ambient::tryAssist));
  l.push_back(ui::action("Talk to caller","Walk up to the caller on foot. Select here or use Interact to reply.",ambient::assistAction));
  l.push_back(ui::action("Radio availability","Toggle 10-6 busy or 10-8 available between assignments.",[]{
    if(callouts::active()||callouts::pending())return core::notify("Handle your current call first.");
    callouts::setBusy(!callouts::busy());
  }));
}
const char* const toneNames[]={"Wail","Yelp","Priority","HiLo","Phaser","Mechanical","Dual","Metro Sweep", "Rapid Yelp", "Hi Lo Burst", "Piercer", "Low Rumbler", "Alternator", "Pulse Stack", "Rescue Sweep","Harbor Wail", "Twin Yelp", "Interceptor", "County Hi Lo", "Night Shift", "Rapid Phaser"};
const char* const effects[]={"Classic red / blue","K9 perimeter","Amber left sweep","Amber right sweep","Blue split","White scene flood","Low glare red / blue","State Patrol blue / white","Crossfire","Amber center out","Blue double pulse","Rear guard","Red / blue pursuit sweep","Highway split", "Amber escort", "Blue orbit", "Red rear sweep", "Intersection clear", "Blue amber relay", "Scene perimeter"};
std::string lightValue(const char* page,const char* key){
 auto menu=lookup(page);
 if(menu)for(const auto& row:menu->rows)if(row.id==key){
    if(row.type=="toggle")return row.value?"ON":"OFF";
    auto bar=row.label.find('|');
    if(bar==std::string::npos)return "";
    auto start=row.label.find_first_not_of(' ',bar+1);
    return start==std::string::npos?"":row.label.substr(start);
 }
 return "";
}
void panelCommand(ui::Items& rows,std::string page,std::string id,std::string label,std::string help,bool selected=false){
 auto item=ui::action(label,help,[page,id,label]{
   if(!lightbar::panelReady())return core::notify("Drive a police vehicle first.");
   if(GetTickCount64()<sendAt)return;
   Row r{id,label,"","action",false};
   if(auto m=lookup(page))for(const auto& row:m->rows)if(row.id==id){r=row;break;}
   if(!send(page,r))return core::notify("Police lights unavailable.");
   sendAt=GetTickCount64()+250;readAt=sendAt;
 });
 if(selected)item.value=[]{return std::string("SET");};
 rows.push_back(std::move(item));
}
void lightChoices(ui::Items& items,int kind){
 refresh();
 auto current=lightValue("quick_cruiser",kind==0?"bar":kind==1?"design":"tone");
 int n=kind==0?5:kind==1?20:21;
 for(int j=0;j<n;j++){
   auto num=std::to_string(j+1);
   std::string label=kind==0?"Flash pattern "+num:std::string(kind==1?effects[j]:toneNames[j]);
   panelCommand(items,kind==2?"patrol_audio":"patrol_lights",std::string(kind==0?"pattern":kind==1?"glow":"tone")+num,label,
    kind==2?"Start this siren with lights. O shuts both off.":kind==1?"Apply this lighting effect to your patrol car.":"Select the physical lightbar pattern.",
    kind==0?current==num+" of 5":current==label);
 }
}
void panelMenu(ui::Items& rows){
 refresh();
 rows.push_back(ui::toggle("Show light panel",&duty::lightHUD,"Show the movable light controller on duty.",duty::save));
 if(!lightbar::panelReady()){
   rows.push_back(ui::section("Take the driver seat of a police car"));
   return;
 }
 panelCommand(rows,"patrol_lights","stages","Cycle response  [G]","Lights, lights and siren, then off. O shuts everything off.");
 panelCommand(rows,"patrol_lights","lights","Lights only","Toggle custom lights.");
 for(int i=0;i<3;i++){
   std::string label=i==0?"Lightbar patterns (5)":i==1?"Lighting effects (20)":"Siren tones (21)";
   rows.push_back(ui::link(label,"Select with U or Num 5. O shuts off lights and siren.",[i,label]{
     child=label;ui::push({label,[i](ui::Items& items){lightChoices(items,i);}});
   }));
 }
 panelCommand(rows,"patrol_lights","quiet","Siren on / off","Keep emergency lighting on.");
 panelCommand(rows,"patrol_audio","airhorn","Air horn","Play a short blast.");
 for(auto id:{"extra_glow","super"}){
   auto state=lightValue("patrol_lights",id);
   if(!state.empty())panelCommand(rows,"patrol_lights",id,std::string(id[0]=='s'?"Super bright":"Reflections")+"   "+state,"Toggle patrol vehicle reflections.");
 }
}
void build(ui::Items& list) {
  if(!duty::on()){
    list.push_back(ui::colored(ui::action("Quick duty here","On foot, start with the local department in a patrol uniform.",duty::quickDuty),ui::kGreen));
    list.push_back(ui::link("Choose agency and uniform","Customize your shift or start at a station.",duty::openClockIn));
  }
  if(callouts::pending()){
    std::string name,where;float distance=0;bool urgent=false;
    callouts::status(&name,&distance,&where,&urgent);
    list.push_back(ui::colored(ui::action("Accept dispatch",name+" / "+where+" / Set route and respond.",[]{callouts::accept();}),ui::kGreen));
  }
  list.push_back(ui::link("Patrol computer","Dispatch, backup, traffic stops, records and public assistance.",[]{
    child="Patrol computer";ui::push({child,computer});
  }));
  list.push_back(ui::link("Police light panel","Bar patterns, lighting effects, brightness and sirens.",[]{
    child="Police light panel";ui::push({child,panelMenu});
  }));
  list.push_back(ui::link("Station garages","Blue map stars, live distances and patrol vehicle pickup.",[]{
    child="Station garages";ui::push({child,[](ui::Items& rows){
      duty::garages(rows);
      rows.insert(rows.begin()+std::min<size_t>(rows.size(),3),ui::action("Refuel unit","Top up simulated fuel while parked at a station.",hud::topUp));
    }});
  }));
  list.push_back(ui::link(core::fmt("Patrol meals   %d%%",duty::fullness()),"Eat or drink water on patrol. New calls pause at zero fullness.",[]{
    child="Patrol meals";ui::push({child,duty::meals});
  }));
  list.push_back(ui::link("Police payroll","Check earnings or buy a field resupply.",[]{
    child="Police payroll";ui::push({child,duty::payroll});
  }));
  list.push_back(ui::link("Dispatch desk","Officer roster, safety checks and BOLO alerts.",[]{
    child="Dispatch desk";ui::push({child,[](ui::Items& rows){
      rows.push_back(ui::action("Shift briefing","Rank, assigned beat, merit and supervisor reviews.",duty::briefing));
      rows.push_back(ui::action("Status OK","Confirm you are safe.",contacts::checkOK));
      rows.push_back(ui::link("Incident intelligence","911 line, repeat reports, recent calls and hotspots.",[]{
        ui::push({"Incident intelligence",callouts::incidentDesk});
      }));
      rows.push_back(ui::action("Latest BOLO",contacts::bulletinText(),[]{core::notify("%s",contacts::bulletinText().c_str());}));
      rows.push_back(ui::action("Request BOLO","Check nearby civilian traffic for a vehicle of interest.",[]{contacts::bolo(true);}));
      rows.push_back(ui::section("Assigned officers"));
      backup::roster(rows);
    }});
  }));
  list.push_back(ui::link("Voice dispatch","Hold push to talk on duty. Say Dispatch first when near a civilian.",[]{
    child="Voice dispatch";ui::push({child,[](ui::Items& rows){
      rows.push_back(ui::info("Hold to speak",[]{return voice::pushKey();},"Close the menu. Hold the key, speak after the chirp and release. Copy alone acknowledges only."));
      rows.push_back(ui::action("Test dispatcher audio","Plays the reply. For a microphone test, say Dispatch, radio check.",[]{
        radio::say(radio::callsignSpoken()+", radio check, loud and clear.",true);
      }));
      auto example=[&](const char* label,const char* phrase){
        rows.push_back(ui::info(label,[phrase]{return std::string(phrase);},"Say Dispatch, then the phrase shown."));
      };
      example("Accept","Show me responding");
      example("Decline","Reassign the call");
      example("Repeat","Say again");
      example("Location","Assignment status");
      example("Arrival","On scene");
      example("Backup","Request backup");
      example("Available","Ten eight");
      example("Busy","Ten six");
    }});
  }));
  list.push_back(ui::link("Police tape","Roll, undo or collect tape. Traffic Control has working road barriers.",[]{
    child="Police tape";ui::push({child,[](ui::Items& rows){buildPage(rows,"patrol_traffic",true);}});
  }));
  list.push_back(ui::link("Pursuit and scene","Spike strips, roadblocks, PIT requests and road closures.",[]{
    child="Pursuit and scene";ui::push({child,[](ui::Items& rows){
      if(!duty::on()){rows.push_back(ui::action("Go on duty first","Start a shift from M.",ui::pop));return;}
      tactics::addRows(rows);
      rows.push_back(ui::action(scene::trafficStopped()?"Reopen road":"Hold traffic within 40 m","Hold civilian traffic around your position or release it.",[]{scene::stopTraffic(!scene::trafficStopped(),40.f);}));
      rows.push_back(ui::action("Request cover","Send a patrol car.",[]{backup::request(backup::Type::Patrol2);}));
      rows.push_back(ui::action("Hand on holster","On foot with a holstered sidearm. Draw normally to cancel the pose.",[]{ui::close();holster::readyPose();}));
      rows.push_back(ui::info("Sprint intercept",[]{return std::string("Hold I");},"Run close behind a fleeing suspect on foot. They may break away. Cuff after surrender."));
    }});
  }));
  list.push_back(ui::link("Records","Look up your recent ID and vehicle checks.",records::open));
  list.push_back(ui::link("Display and bodycam","Acrylic glow, colour, animation speed and camera timestamp.",[]{
    child="Display and bodycam";
    ui::push({child,[](ui::Items& rows){
      patrolStyle::load();
      auto option=[&](const char* name,std::vector<std::string> choices,int* index,const char* help){
        auto item=ui::choice(name,choices,index,help);
        item.adjust=[fn=item.adjust](int dir){fn(dir);patrolStyle::save();};
        rows.push_back(std::move(item));
      };
      option("Menu colour",{"Endless Glow","Blue","Red","Purple","Gold","Teal","RGB","Custom RGB"},&patrolStyle::mode,"Use left and right to preview. Changes save automatically.");
      option("Glow speed",{"Slow","Normal","Fast"},&patrolStyle::tempo,"One colour cycle every 32, 16 or 8 seconds.");
      auto slider=[&](const char* label,int* val,int limit){
        auto it=ui::action(label,"Left / right adjusts in steps of five. Saved automatically.",[]{});
        it.value=[val,limit]{return std::to_string(*val)+(limit==100?"%":"");};
        it.adjust=[val,limit](int dir){*val=std::clamp(*val+dir*5,0,limit);patrolStyle::save();};
        rows.push_back(std::move(it));
      };
      slider("Glow brightness",&patrolStyle::brightness,100);
      if(patrolStyle::mode==7){
        slider("Red",&patrolStyle::red,255);
        slider("Green",&patrolStyle::green,255);
        slider("Blue",&patrolStyle::blue,255);
      }
      rows.push_back(ui::link("Edit HUD layout","Drag panels or use arrows. Back saves.",[]{ui::push({"Edit HUD layout",[](ui::Items&){}});}));
      rows.push_back(ui::toggle("Officer HUD",&duty::officerHUD,"Rank, pending merit, duty time, payroll and needs.",duty::save));
      rows.push_back(ui::toggle("Vehicle dashboard",&duty::vehicleHUD,"Speed, emergency lights, engine condition and estimated fuel.",duty::save));
      rows.push_back(ui::toggle("Automatic plate reader",&duty::plateHUD,"Scan forward traffic for LPDFR plate alerts.",duty::save));
      rows.push_back(ui::toggle("Bodycam timestamp",&patrolStyle::overlay,"Simulated REC indicator and timestamp. Use Game Bar to capture video."));
      rows.push_back(ui::info("Game Bar capture",[]{return std::string("Win + Alt + R");},"With Xbox Game Bar enabled, close the menu and use this shortcut to start or stop recording."));
    }});
  }));
  refresh();
  unsigned missing=0;
  for(auto id:pages) {
    if(!strcmp(id,"patrol_lights"))list.push_back(ui::section("Vehicle and radio"));
    if(!strcmp(id,"case_dispatch"))list.push_back(ui::section("Field operations"));
    if(!strcmp(id,"patrol_routes"))list.push_back(ui::section("Routes and reports"));
    const auto m=lookup(id);
    if(!m || m->rows.empty()) {++missing;continue;}
    list.push_back(ui::link(m->title,m->desc,[id,name=m->title] {
      child=name;
      ui::push({name,[id](ui::Items& items){buildPage(items,id);}});
    }));
  }
  if(missing) list.push_back(ui::action("Refresh missing pages","Wait for the police scripts to load. Select to refresh.",[]{
    stamp={}; readAt=0; refresh();
  }));
  list.push_back(ui::action("Main police menu","Duty, station travel and LPDFR settings.",ui::pop));
}
}
bool panelPage(){
 auto title=ui::pageTitle();
 return title=="Police light panel"||title=="Lightbar patterns (5)"||title=="Lighting effects (20)"||title=="Siren tones (21)";
}
void lightReadout(std::string& bar,std::string& fx,std::string& tone,bool& playing){
 refresh();
 bar=lightValue("quick_cruiser","bar");fx=lightValue("quick_cruiser","design");
 tone=lightValue("quick_cruiser","tone");
 playing=lightValue("patrol_lights","quiet")=="ACTIVE";
 if(lightValue("patrol_lights","extra_glow")=="OFF")fx="Reflections off";
}
void open() {
  readAt=0;
  child.clear();
  ui::push({title,build});
}
bool showing() {
  auto current=ui::pageTitle();
  return current==title || (!child.empty() && current==child);
}
void addLink(ui::Items& items) {
  items.push_back(ui::link("Patrol tablet [F4]","Lights, Quick Garage, sirens, investigations and K9.",open));
}
}
