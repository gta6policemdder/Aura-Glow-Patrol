// Callouts: dispatch sends you calls near you. Every call is a definition: who is involved (one or more people,
// an attacker and a victim, a group, a driver, two racers, someone fighting an officer), how they behave when you
// arrive (comply / flee / fight weights), what they carry (a gun, a warrant, drink, a stolen car), and twists
// that change the call while you're on it (event= lines: on arrival, after a while, when you get close, once
// they're stopped). Definitions come from, in order (a later one with the same [id] replaces an earlier one):
// LPDFR's built-in calls, mods\lpdfr\callouts.ini, every .ini in mods\lpdfr\callouts\ (callout packs), and
// other mods through ViceHook's event bus (docs/CALLOUTS.md).
#include "police.h"
#include "radio.h"
#include "fleet.h"
#include "places.inc"

#include <cctype>
#include <cstring>
#include <random>
#include <cstdlib>
namespace radio {bool lineFree(); void patchLine(const std::string&,const std::string&,bool,int=0,int=0);}
namespace persona {uint64_t caseSeed(const Ped&);void linkCase(const Ped&,uint64_t);}

namespace duty {bool mealDue();}
namespace contacts {void bolo(bool);}
namespace game {bool patrolModelReady(uint64_t);}
namespace callouts
{
extern int distance;
struct DeskEntry {std::string title,result; int seconds;};
static std::vector<DeskEntry> deskHistory;
static double totalResponse=0;
static int arrivals=0;
void resetDesk(){deskHistory.clear();totalResponse=0;arrivals=0;}
static std::string displayTime(int t){return t<0?"No arrival":core::fmt("%d:%02d",t/60,t%60);}
void deskReport(ui::Items& items){
 items.push_back(ui::section("Dispatch / acceptance to arrival"));
 items.push_back(ui::info("Average response",[]{return arrivals?displayTime(int(totalResponse/arrivals+0.5)):std::string("No arrivals");}));
 if(deskHistory.empty())items.push_back(ui::info("Call outcomes",[]{return std::string("None yet");}));
 for(auto it=deskHistory.rbegin();it!=deskHistory.rend();++it){
  auto e=*it;
  items.push_back(ui::action(e.title+" / "+displayTime(e.seconds),e.result,[e]{ui::toast(e.title,{"Response: "+displayTime(e.seconds),e.result},7.);}));
 }
}
namespace
{
enum class Kind
{
  Single,  // one person on foot
  Assault, // an attacker and a victim
  Group,   // two or three people fighting each other
  Driver,  // a driver
  Racers,  // two drivers
  Officer  // someone attacking a police officer
};

// A twist: when TRIGGER happens (once per call), with CHANCE percent, do ACTION.
enum class Trigger
{
  Arrive,  // you arrive on scene
  After,   // ARG seconds after you arrived
  Near,    // you come within ARG metres of a suspect
  Stopped  // a suspect is stopped (they complied, or you stopped them)
};
enum class Action
{
  Flee,       // the suspect runs (a pursuit)
  Fight,      // the suspect attacks you
  Surrender,  // hands up
  Comply,     // stops and waits for you
  Arm,        // the suspect has a gun after all
  Accomplice, // another suspect turns up; TEXT: what they do (fight, flee or comply)
  VictimFlee, // the victim runs away
  Say,        // the suspect says TEXT
  Notify,     // a message on screen: TEXT
  Radio,      // dispatch says TEXT
  Backup,     // a Code 3 unit is sent to you
  End         // the call ends; TEXT: the outcome
};
struct Event
{
  Trigger trigger = Trigger::Arrive;
  float arg = 0.f;
  int chance = 100;
  Action action = Action::Notify;
  std::string text;
  bool all = false; // the action is for every suspect, not just the first
};

struct Def
{
  std::string id, title, details, onScene; // title, details and on_scene may hold variants: a | b | c
  Kind kind = Kind::Single;
  int comply = 50, flee = 30, fight = 20;
  int armed = 0; // percent
  bool warrant = false, drunk = false, stolen = false;
  int weight = 10, code = 2;
  bool enabled = true;
  int minSuspects = 0, maxSuspects = 0; // single and group calls: how many (0: the kind's own number)
  std::vector<Event> events;
  bool eventsSet = false; // any event= line (event=none clears): without one, a replacement keeps the old twists
  std::string source; // where it came from (built-in, callouts.ini, a pack, a mod)
  // Title and details are still LPDFR's own (callouts.ini starts as a copy of them): at a named place they're swapped
  // for text that fits the place. Someone's own text is left as they wrote it.
  bool stockText = false;
};

const char* const kDefaults = R"(# LPDFR callouts. Each [section] is one call dispatch can send you.
# Edit while the game is closed. Add your own sections to make new calls.
#
#   title     what dispatch calls it
#   details   what the caller reported (shown when you respond)
#   on_scene  shown when you arrive (optional)
#   kind      single   one person on foot
#             assault  an attacker and a victim (the attacker is the suspect)
#             group    two or three people fighting each other (all suspects)
#             driver   a driver in a car
#             racers   two drivers racing each other
#             officer  someone attacking a police officer
#   comply / flee / fight   how likely each reaction is when you arrive (relative weights)
#                           a driver who complies pulls over; one who fights gets out and attacks
#   armed     percent chance the suspect has a gun
#   warrant   1 = the suspect has an outstanding warrant
#   drunk     1 = the suspect is over the legal limit
#   stolen    1 = the car is reported stolen (driver kinds)
#   weight    how often this call comes up compared to the others
#   code      2 = respond normally, 3 = lights and siren
#   enabled   0 turns the call off
#   suspects  how many people (single and group calls), like 2 or 1-3
#   title / details / on_scene can hold variants: Burglary|Break-in  (one is picked each time), and
#             {district} {direction} {distance} {desc} {callsign} {place} are filled in
#   event     a twist, as many lines as you like:  event=<when> [chance%] -> <what>[:<text>]
#             when:  arrive | after:<seconds> | near:<metres> | stopped
#             what:  flee | fight | surrender | comply | arm   (add :all for every suspect)
#                    accomplice:<fight|flee|comply> | victim_flee | say:<line> | notify:<text>
#                    radio:<text> | backup | end:<outcome>
#             A section that replaces one of LPDFR's calls keeps its twists unless it has event= lines
#             of its own (event=none removes them).

[suspicious]
title=Suspicious person
details=A caller reports a person acting suspiciously.
on_scene=Talk to the subject: check their ID and decide what to do.
kind=single
comply=55
flee=25
fight=20
armed=5
weight=12
event=near:10 12% -> arm
event=near:8 12% -> fight
event=stopped 10% -> flee

[assault]
title=Assault in progress
details=Two people are fighting. One of them is attacking the other.
kind=assault
comply=10
flee=45
fight=45
weight=10
code=3
event=arrive 35% -> victim_flee
event=after:25 20% -> accomplice:fight

[armed]
title=Armed suspect
details=A caller reports a person with a gun. Approach with caution.
kind=single
comply=10
flee=15
fight=75
armed=100
weight=6
code=3
event=near:25 35% -> surrender
event=arrive 50% -> say:Stay back! I swear I'll do it!

[stolen]
title=Stolen vehicle
details=A vehicle reported stolen was seen nearby. Stop the driver.
kind=driver
comply=25
flee=75
fight=0
stolen=1
weight=9
code=3
event=stopped 20% -> flee

[warrant]
title=Wanted person
details=A person with an outstanding warrant was seen nearby.
on_scene=Confirm their identity and take them into custody.
kind=single
comply=40
flee=45
fight=15
warrant=1
weight=9
event=stopped 25% -> flee
event=near:6 10% -> fight

[shots]
title=Shots fired
details=Several callers report gunshots. A person with a gun was seen leaving.
kind=single
comply=5
flee=35
fight=60
armed=100
weight=5
code=3
event=after:20 30% -> accomplice:fight
event=arrive -> radio:All units, shots fired in {district}. Use caution.

[drunk]
title=Drunk and disorderly
details=An intoxicated person is shouting at passers-by.
on_scene=Check how drunk they are: a breathalyzer test is in the Talk menu.
kind=single
comply=60
flee=15
fight=25
drunk=1
weight=10
event=after:40 20% -> fight
event=arrive 40% -> say:Heeey, officer! Come have a drink!

[shoplifter]
title=Shoplifter
details=Store security reports a shoplifter who just ran out of a shop.
kind=single
comply=15
flee=80
fight=5
weight=9
event=near:12 20% -> surrender

[reckless]
title=Reckless driver
details=Callers report a car weaving through traffic at high speed.
kind=driver
comply=55
flee=45
fight=0
weight=9

[dui]
title=Possible DUI
details=A caller is following a car that keeps drifting across lanes.
on_scene=Pull the car over and test the driver.
kind=driver
comply=75
flee=25
fight=0
drunk=1
weight=9
event=stopped 15% -> flee

[hitrun]
title=Hit and run
details=A car struck another vehicle and drove off.
kind=driver
comply=30
flee=70
fight=0
weight=7
code=3

[fight]
title=Street fight
details=A group of people are fighting in the street.
kind=group
comply=30
flee=40
fight=30
weight=7
code=3
event=near:15 30% -> flee:all

[domestic]
title=Domestic disturbance
details=Neighbours report a couple screaming at each other. It may be getting physical.
kind=assault
comply=50
flee=20
fight=30
weight=8
event=arrive 30% -> victim_flee
event=near:8 25% -> fight
event=arrive 30% -> say:This is a private matter!

[trespass]
title=Trespasser
details=A property owner reports someone on their land who refuses to leave.
kind=single
comply=75
flee=20
fight=5
weight=8
event=stopped 10% -> flee
event=arrive 40% -> say:I have every right to be here!

[racing]
title=Street racing
details=Two cars are racing through the streets.
kind=racers
comply=20
flee=80
fight=0
weight=5
code=3

[officer]
title=Officer needs assistance
details=An officer is being attacked. All available units respond.
kind=officer
comply=5
flee=25
fight=70
armed=40
weight=4
code=3
event=arrive -> backup
event=after:15 30% -> accomplice:fight
)";

// LPDFR's newer calls, always loaded (a section with the same [id] in callouts.ini or a pack replaces one; enabled=0
// turns one off). Same format as callouts.ini.
const char* const kExtra = R"(
[burglary]
title=Burglary in progress|Break-in in progress|Residential burglary
details=A homeowner hears someone breaking in downstairs.|Neighbours see people climbing through a window in {district}.|An alarm company reports a forced entry, someone is still inside.
kind=single
suspects=1-2
comply=20
flee=60
fight=20
armed=15
weight=8
code=3
event=near:20 30% -> flee:all
event=after:20 25% -> accomplice:flee
event=arrive 30% -> radio:{callsign}, caller says the suspects are still on the property.

[robbery]
title=Armed robbery|Robbery in progress|Store robbery
details=A clerk reports a robbery at gunpoint. The suspect is still nearby.|A person with a gun just robbed a convenience store in {district}.
kind=single
comply=10
flee=50
fight=40
armed=80
weight=6
code=3
event=near:25 30% -> fight
event=near:12 25% -> surrender
event=arrive -> radio:All units, armed robbery suspect in {district}, approach with caution.

[carjacking]
title=Carjacking|Vehicle hijacking
details=A driver was pulled out of their car at a light. The suspect took off in it.|A caller reports a carjacking in {district}, the suspect may be armed.
kind=driver
comply=10
flee=80
fight=10
armed=40
stolen=1
weight=6
code=3
event=stopped 30% -> fight

[vandalism]
title=Vandalism|Graffiti in progress|Criminal mischief
details=Someone is spray painting a wall in {district}.|A caller reports kids smashing car windows.|A person is kicking in shop windows.
kind=single
suspects=1-3
comply=45
flee=50
fight=5
weight=8
event=near:20 40% -> flee:all
event=stopped 20% -> say:It's art, man! It's not a crime!

[noise]
title=Noise complaint|Loud party|Disturbance
details=Neighbours complain about loud music and shouting.|A caller reports a party that's out of control in {district}.
kind=single
comply=80
flee=5
fight=15
drunk=1
weight=8
event=arrive 50% -> say:What? I can't hear you over the music!
event=stopped 15% -> fight

[panhandler]
title=Aggressive panhandler|Person harassing customers
details=A person is following shoppers and demanding money.|Store staff report a man blocking the entrance and yelling at customers.
kind=single
comply=60
flee=15
fight=25
weight=7
event=near:8 20% -> fight
event=arrive 40% -> say:I just need a couple bucks, that's all!

[crisis]
title=Person in crisis|Welfare check|Distressed person
details=A caller reports a person shouting and talking to themselves in the street.|Family members ask for a welfare check, the person isn't answering.|A person is standing in traffic yelling at cars.
on_scene=Approach calmly. Talk to them before anything else.
kind=single
comply=55
flee=30
fight=15
weight=7
event=arrive 60% -> say:Stay back! Everybody's watching me!|Please, just leave me alone!
event=after:30 40% -> surrender
event=near:4 10% -> fight

[roadrage]
title=Road rage|Drivers fighting in traffic
details=Two drivers are tailgating and cutting each other off.|Two cars are chasing each other through {district} after a fender bender.
kind=racers
comply=30
flee=40
fight=30
weight=6
code=3
event=stopped 30% -> fight:all

[wrongway]
title=Wrong-way driver|Vehicle driving against traffic
details=Several callers report a car driving the wrong way.|A car is driving into oncoming traffic in {district}.
kind=driver
comply=60
flee=40
fight=0
drunk=1
weight=5
code=3

[asleep]
title=Driver asleep at the wheel|Unresponsive driver
details=A car is stopped in a lane with the driver slumped over.|Callers report a driver passed out at a green light.
on_scene=Wake the driver, then check if they're fit to drive.
kind=driver
comply=90
flee=10
fight=0
drunk=1
weight=6
event=stopped 20% -> flee
event=stopped 30% -> say:Huh? What? Where am I?

[drugdeal]
title=Drug deal in progress|Narcotics activity
details=A caller sees two people trading packages on a corner in {district}.|Residents report drug dealing outside an apartment block.
kind=single
suspects=2
comply=20
flee=60
fight=20
armed=25
weight=7
event=near:25 50% -> flee
event=after:15 25% -> accomplice:fight

[barfight]
title=Bar fight|Fight outside a bar
details=Bouncers report a brawl spilling into the street.|Several drunk patrons are fighting outside a bar in {district}.
kind=group
suspects=2-4
comply=30
flee=30
fight=40
drunk=1
weight=6
code=3
event=near:10 30% -> fight:all

[driveoff]
title=Gas drive-off|Fuel theft
details=A driver filled up and drove off without paying.|A gas station reports a car that left without paying.
kind=driver
comply=40
flee=60
fight=0
weight=6

[felon]
title=Fleeing felon|Escaped prisoner spotted
details=A person who walked away from a work program was seen in {district}.|A wanted felon was recognised by a store clerk.
kind=single
comply=15
flee=70
fight=15
armed=30
warrant=1
weight=5
code=3
event=near:20 40% -> flee
event=arrive -> radio:All units, the subject is a known flight risk.

[brandishing]
title=Person waving a gun|Brandishing a weapon
details=A man is waving a pistol at passing cars.|Callers report someone threatening people with a gun in {district}.
kind=single
comply=15
flee=25
fight=60
armed=100
weight=4
code=3
event=near:25 45% -> surrender
event=arrive -> say:Back off! Everybody back off!

[getaway]
title=Robbery getaway car|Bank robbery suspects fleeing
details=A bank was robbed, the suspects drove off in a car. They're armed.|Robbery suspects are fleeing in a car through {district}.
kind=driver
comply=5
flee=85
fight=10
armed=70
stolen=1
weight=4
code=3
event=arrive -> radio:All units, robbery suspects are armed and dangerous.
event=stopped 40% -> fight

[harassment]
title=Harassment|Person being followed
details=A woman reports a man following her and shouting at her.|A caller says someone keeps grabbing people's arms in {district}.
kind=assault
comply=55
flee=30
fight=15
weight=6
event=arrive 40% -> victim_flee
event=stopped 20% -> say:I didn't touch anybody!

[hitrunped]
title=Hit and run, pedestrian struck|Pedestrian hit by a car
details=A car hit a pedestrian and didn't stop.|Witnesses say a driver ran over someone in {district} and kept going.
kind=driver
comply=20
flee=80
fight=0
weight=4
code=3
event=arrive -> radio:EMS has been dispatched to the victim. Find that car.

[streettakeover]
title=Street takeover|Cars doing donuts in an intersection
details=Cars are blocking an intersection and doing donuts in {district}.|A crowd is watching cars spin out in a parking lot.
kind=racers
comply=10
flee=85
fight=5
weight=4
code=3
)";

std::vector<Def> g_defs;
std::vector<Def> g_apiDefs; // calls other mods registered (kept when the files are loaded again)
struct Inbox
{
  std::string name, json;
};
std::vector<Inbox> g_inbox; // API requests, handled on LPDFR's own tick
bool g_busy = false;        // 10-6: you told dispatch you're busy, no calls until 10-8

// Why dispatch won't send you a call now (nullptr: it will).
const char* holdReason()
{
  if(duty::mealDue())return "meal needed. F4 > Patrol meals";
  if (g_busy)
    return "you're 10-6";
  if (contacts::custodyCount() > 0)
    return "you have someone in custody";
  // A traffic stop or someone detained: dispatch waits until you've let them go (or arrested them and booked
  // them), then a minute more.
  bool traffic = false;
  if (contacts::stoppedCount(&traffic) > 0)
    return traffic ? "you're on a traffic stop" : "you have someone detained";
  std::string crime;
  if (ambient::status(&crime))
    return "you're dealing with something on patrol";
  return nullptr;
}

enum class Act
{
  Waiting,
  Comply,
  Flee,
  Fight
};

struct Suspect
{
  Ped ped;
  Vehicle car; // the car made for them (driving calls): released with the call
  int blip = 0;
  Act act = Act::Waiting;
  bool resolved = false;
  const char* outcome = nullptr;
  double farSince = 0, nextAim = 0;
};

enum class State
{
  None,
  Pending,
  EnRoute,
  OnScene
};

// Local change, 2026-12-20: show the pending call before the player accepts it.
// Keep these handles separate from navigation, suspect and scene blips.
#include "patrol_reports.inc"
struct OfferPreview
{
  int radar = 0, map = 0;
  double nextUpdate = 0;

  void clear()
  {
    game::blipRemove(radar);
    game::blipRemove(map);
    nextUpdate = 0;
  }

  void show(Vector3 at, double now)
  {
    // Station markers use two styles because the persistent style only shows on radar.
    auto update = [&](int& handle, const char* style) {
      if (!handle)
        handle = game::blipAdd(at, style, "blip_npc_target");
      else
        game::blipMove(handle, at);
    };
    update(radar, "blip_style_cop_persistent");
    update(map, "blip_style_friendly");
    nextUpdate = now + 1.0;
  }
};

struct Incident{
 std::string area,title,result,model,seed,unit,link;
 int id=0;
 float x=0,y=0;
};
std::vector<Incident> cases;
int activity(const std::string& area){
 int count=0;
 for(int i=int(cases.size())-1;i>=0&&i>=int(cases.size())-10;--i)
   if(cases[i].area==area)++count;
 return count;
}
const Incident* busiest(){
 const Incident* best=nullptr;int score=1;
 for(auto i=cases.rbegin();i!=cases.rend();++i){
   int n=activity(i->area);
   if(n>score){best=&*i;score=n;}
 }
 return best;
}
void append(Incident row){
 if(cases.size()>=24)cases.erase(cases.begin());
 cases.push_back(row);
}

void caseFile(bool write=false){
 static bool ready=false;
 if(!write&&ready)return;
 ready=true;
 auto path=core::dataDir()+L"DispatchHistory.ini";
 core::Ini ini;
 if(!write&&!ini.load(path))return;
 int n=write?int(cases.size()):std::clamp(ini.geti("count",0),0,24);
 for(int i=0;i<n;i++){
  Incident entry=write?cases[i]:Incident{};
  std::string key="case"+std::to_string(i)+"_";
  auto field=[&](const char* label,std::string& val){
    if(write)ini.set(key+label,val);else val=ini.get(key+label);
  };
  field("area",entry.area);field("title",entry.title);field("result",entry.result);
  field("model",entry.model);field("seed",entry.seed);field("link",entry.link);field("unit",entry.unit);
  if(write){
    ini.seti(key+"id",entry.id);ini.setf(key+"x",entry.x);ini.setf(key+"y",entry.y);
  }else{
    entry.id=ini.geti(key+"id",0);entry.x=ini.getf(key+"x",0);entry.y=ini.getf(key+"y",0);
    if(entry.id>0&&entry.id<100000000&&!entry.area.empty()&&std::isfinite(entry.x)&&std::isfinite(entry.y))append(entry);
  }
 }
 if(write){
  ini.seti("count",n);
  auto tmp=path+L".tmp";
  if(!ini.save(tmp)||!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))
    core::log("dispatch: history save failed");
 }
}
struct Call
{
  Incident record;
  int turn=0,tone=0,style=0;
  double nextLine=0;
  std::string followup;
  uint64_t repeatModel=0,repeatSeed=0;
  std::string prior;
  State state = State::None;
  int def = 0;
  std::vector<Suspect> suspects;
  Ped victim;
  const char* statement=nullptr;
  bool heard=false,clash=false,greeted=false,walking=false,approached=false,warning=false;
  double walkUntil=0,nextReply=0;
  std::vector<uint64_t> warmPeds,warmCars,warmOfficers;
  uint64_t readyOfficer=0;
  double streamingAt=-1,nextStream=0;
  bool drivePending=false;
  double clashAt=0;
  double offeredAt = 0, acceptedAt = 0;
  // A call away from you: the people are made at the scene when you get close.
  bool atScene = false, spawned = false;
  Vector3 scene{};
  float sceneHeading = 0.f;
  int sceneBlip = 0;
  OfferPreview preview;
  std::vector<uint64_t> pedModels, carModels; // what people and cars look like around here
  std::string title, details, onScene;        // this call's text (a variant, placeholders filled)
  std::vector<char> fired;                    // the definition's events that already happened
  std::vector<char> globalFired;              // the twists every call can have
  bool profiled = false;                      // the suspects' backgrounds rolled
  std::vector<std::pair<Ped, int>> asked;     // questions about the call already reacted to (person, topic)
  double onSceneAt = 0;
  std::string place; // the named place it happens at ("the 247 Gas in Belville"), "" on a street
  PlaceKind placeKind = PlaceKind::Store; // what kind of place that is (when there is one)
  bool attackNoticed = false;             // "The suspect is attacking!" was shown (once a call, not per suspect)
  bool victimMade = false;                // the attacked officer was made for the call (not one of the game's own)
};
// Officers made for "officer needs assistance" calls that ended: they walk off and are taken away once out of sight
// (not left wandering the streets with the call's guns).
struct Leaving
{
  Ped ped;
  double since = 0;
};
std::vector<Leaving> g_leaving;
Call g;
double nextPriority=0,nextBolo=0; double g_nextOffer = 0;
bool spawnActors(); // the people of a call away from you, made when you get close
void startScene();
void beginClash(const Def& d);
const char* testimony(const std::string& id){
  if(id=="cw02")return "I work nights with the porter. They missed our handover and I got worried.";
  if(id=="cw03")return "They were lifting that drain cover. I didn't see a work truck.";
  if(id=="cw05")return "I paid them the deposit. This key doesn't even fit the front door.";
  if(id=="cw06")return "That exit has to stay clear. I saw them putting a chain on it.";
  if(id=="cw07")return "I hired the security team. Those two aren't on my list.";
  if(id=="cw09")return "I called about the alarm. The rental next door is supposed to be empty.";
  if(id=="cw10")return "They've been looking for their service dog. Could you help them?";
  if(id=="cw11")return "I was on the bus. I heard them threatening the driver.";
  if(id=="watch01")return "I made the call. I was afraid they'd hear me. Can we talk over here?";
  if(id=="watch02")return "I saw them trying door handles along this row of cars.";
  if(id=="watch04")return "I called because they kept following me. Can you check the protection order?";
  if(id=="watch12")return "They wanted cash to keep my power on. The utility company said it was a scam.";
  if(id=="suspicious")return "I called you. They've been hanging around here for a while.";
  if(id=="armed")return "I thought I saw a gun. I'm staying back.";
  if(id=="warrant")return "I recognize that face. Can you check their identification?";
  if(id=="shots")return "I heard the shots from over there. I didn't see who fired.";
  if(id=="drunk")return "They've been yelling at people. I'm worried they'll get hurt.";
  if(id=="shoplifter")return "I work at the store. Can we check the receipt together?";
  if(id=="trespass")return "I asked them to leave twice. They're still here.";
  if(id=="burglary")return "I called about a possible break-in. I haven't touched anything.";
  if(id=="robbery")return "I called about the robbery. I was too scared to get closer.";
  if(id=="vandalism")return "I came out when I heard the noise. That's who I saw.";
  if(id=="noise")return "I live nearby. The noise has been going on for hours.";
  if(id=="panhandler")return "They kept asking for money after I said no.";
  if(id=="crisis")return "I'm worried about them. Please take it slow.";
  if(id=="drugdeal")return "I thought I saw an exchange. I couldn't tell what it was.";
  if(id=="felon")return "They look like someone from the bulletin. Could you check?";
  if(id=="brandishing")return "I saw someone waving a gun. Please be careful.";
  if(id.rfind("ls02_",0)==0)return "I work with the crew. Nobody told us to remove those fence panels.";
  if(id.rfind("ls03_",0)==0)return "They got off at the wrong stop. The clinic's been trying to reach them.";
  if(id.rfind("ls04_",0)==0)return "Those wristbands were canceled. I was working at the gate.";
  if(id.rfind("ls05_",0)==0)return "We paid for the shutters weeks ago. Nobody ever came back.";
  if(id.rfind("ls07_",0)==0)return "They don't seem to hear me. They may have lost their hearing aid.";
  if(id.rfind("ls08_",0)==0)return "I work at the courthouse. I recognized them from the hearing list.";
  if(id.rfind("ls10_",0)==0)return "They nearly stepped in front of a car. I was worried they'd get hit.";
  if(id.rfind("ls11_",0)==0)return "That's where my camera tracker last showed a signal.";
  if(id.rfind("ls12_",0)==0)return "Someone was checking our utility boxes. I couldn't see a badge.";
  if(id.rfind("ls13_",0)==0)return "I'm the vendor. We argued about a refund. They threatened me, but I didn't see a weapon.";
  if(id.rfind("ls14_",0)==0)return "They asked for my car keys. The venue doesn't have valet parking.";
  if(id.rfind("ls15_",0)==0)return "We came up one short at roll call. Can you check their name?";
  if(id.rfind("ls17_",0)==0)return "I used to supervise them. Could you check the warrant before you do anything?";
  if(id.rfind("ls18_",0)==0)return "The medical team moved. They need directions to the new handover point.";
  if(id.rfind("ls19_",0)==0)return "I gave a statement about a crash. Now they're trying to scare me.";
  if(id.rfind("ls20_",0)==0)return "That cable looks freshly cut. We had no work scheduled here.";

  if(id=="cw01")return "Officer, my code opened that locker too. The parcel with the blue label is mine.";
  if(id=="cw04")return "I found the wallet. They got the name wrong. Ask about the photo behind the license.";
  if(id=="cw08")return "I work at the clinic. They threatened our receptionist. I couldn't see their hands.";
  if(id=="cw12")return "I saw two people carrying the donation box. Ask who sent them to collect it.";
  if(id=="ls01_charity_collector_check")return "My mum ran that fund. It closed last year. Ask where the cash is going.";
  if(id=="ls06_bag_snatch_at_pickup")return "That's the person who took my bag. I've got a photo of the patch I sewed on it.";
  if(id=="ls09_unauthorized_street_toll")return "They wanted ten dollars just to drive through here. I never saw a permit.";
  if(id=="ls16_counterfeit_parking_permits")return "I saw my permit number on three different passes. Mine's still on my windshield.";
  return nullptr;
}
bool g_waypoint = false; // LPDFR set the map waypoint for this call
Vector3 g_waypointAt{};
double g_nextWaypoint = 0;
bool g_restoreRoute = false;
Vector3 g_beforeCall{};

bool readWaypoint(Vector3& at)
{
  if (!game::has(0x3954A11BDFD4E440ull) || !game::has(0x3C0878C4D64CF2F8ull) || !HUD::IS_WAYPOINT_ACTIVE())
    return false;
  at = MAP::_GET_WAYPOINT_COORDS();
  return std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z) &&
         std::fabs(at.x)<30000.f && std::fabs(at.y)<30000.f;
}

void routeToCall(Vector3 at)
{
  g_waypointAt = at;
  g_waypoint = true;
  g_nextWaypoint = core::now() + 10.0;
  game::setWaypoint(at);
}

void dropWaypoint()
{
  if (g_waypoint)
  {
    Vector3 current{};
    const bool active = readWaypoint(current);
    // Leave a destination the player picked during the call alone.
    if (!active || game::dist2d(current, g_waypointAt) < 65.f)
    {
      if (g_restoreRoute) game::setWaypoint(g_beforeCall);
      else game::clearWaypoint();
    }
  }
  g_waypoint = false;
  g_restoreRoute = false;
}
bool g_wasOnDuty = false;

const Def& def()
{
  return g_defs[size_t(g.def)];
}

bool drivers(Kind k)
{
  return k == Kind::Driver || k == Kind::Racers;
}

Kind kindOf(const std::string& s)
{
  if (s == "assault")
    return Kind::Assault;
  if (s == "group")
    return Kind::Group;
  if (s == "driver")
    return Kind::Driver;
  if (s == "racers")
    return Kind::Racers;
  if (s == "officer")
    return Kind::Officer;
  return Kind::Single;
}

std::string lower(std::string s)
{
  for (char& c : s)
    c = char(tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim(const std::string& s)
{
  const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// "near:15 40% -> fight:all", "after:30 -> accomplice:flee", "arrive 25% -> say:Get away from me!"
bool parseEvent(const std::string& line, Event* e)
{
  const size_t arrow = line.find("->");
  if (arrow == std::string::npos)
    return false;
  const std::string left = lower(trim(line.substr(0, arrow))), right = trim(line.substr(arrow + 2));
  // Left: the trigger (with its number) and an optional chance.
  std::string trig = left, pct;
  const size_t sp = left.find(' ');
  if (sp != std::string::npos)
    trig = left.substr(0, sp), pct = trim(left.substr(sp + 1));
  const size_t colon = trig.find(':');
  const std::string tname = trig.substr(0, colon);
  e->arg = colon == std::string::npos ? 0.f : float(atof(trig.c_str() + colon + 1));
  if (tname == "arrive")
    e->trigger = Trigger::Arrive;
  else if (tname == "after")
    e->trigger = Trigger::After;
  else if (tname == "near")
    e->trigger = Trigger::Near;
  else if (tname == "stopped")
    e->trigger = Trigger::Stopped;
  else
    return false;
  if (e->trigger == Trigger::Near && e->arg <= 0.f)
    e->arg = 15.f;
  e->chance = pct.empty() ? 100 : std::max(0, std::min(100, atoi(pct.c_str())));
  // Right: the action and its text.
  const size_t c2 = right.find(':');
  const std::string aname = lower(trim(right.substr(0, c2)));
  e->text = c2 == std::string::npos ? std::string() : trim(right.substr(c2 + 1));
  static const std::pair<const char*, Action> kActions[] = {
      {"flee", Action::Flee},          {"fight", Action::Fight},           {"surrender", Action::Surrender},
      {"comply", Action::Comply},      {"arm", Action::Arm},               {"accomplice", Action::Accomplice},
      {"victim_flee", Action::VictimFlee}, {"say", Action::Say},           {"notify", Action::Notify},
      {"radio", Action::Radio},        {"backup", Action::Backup},         {"end", Action::End}};
  bool found = false;
  for (const auto& a : kActions)
    if (aname == a.first)
      e->action = a.second, found = true;
  if (!found)
    return false;
  const Action a = e->action;
  if ((a == Action::Flee || a == Action::Fight || a == Action::Surrender || a == Action::Comply || a == Action::Arm) &&
      lower(e->text) == "all")
    e->all = true, e->text.clear();
  return true;
}

std::vector<Def> parse(const std::string& text)
{
  std::vector<Def> out;
  Def* cur = nullptr;
  size_t at = 0;
  while (at <= text.size())
  {
    size_t end = text.find('\n', at);
    if (end == std::string::npos)
      end = text.size();
    std::string line = text.substr(at, end - at);
    at = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
      line.pop_back();
    const size_t first = line.find_first_not_of(" \t");
    if (first == std::string::npos)
      continue;
    line = line.substr(first);
    if (line[0] == '#' || line[0] == ';')
      continue;
    if (line[0] == '[')
    {
      const size_t close = line.find(']');
      out.push_back(Def{});
      cur = &out.back();
      cur->id = line.substr(1, close == std::string::npos ? std::string::npos : close - 1);
      cur->title = cur->id;
      continue;
    }
    const size_t eq = line.find('=');
    if (!cur || eq == std::string::npos)
      continue;
    std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    while (!k.empty() && (k.back() == ' ' || k.back() == '\t'))
      k.pop_back();
    const size_t vs = v.find_first_not_of(" \t");
    v = vs == std::string::npos ? std::string() : v.substr(vs);
    for (char& c : k)
      c = char(tolower(static_cast<unsigned char>(c)));
    const int n = atoi(v.c_str());
    if (k == "title")
      cur->title = v;
    else if (k == "details")
      cur->details = v;
    else if (k == "on_scene")
      cur->onScene = v;
    else if (k == "kind")
    {
      std::string lv = v;
      for (char& c : lv)
        c = char(tolower(static_cast<unsigned char>(c)));
      cur->kind = kindOf(lv);
    }
    else if (k == "comply")
      cur->comply = std::max(0, n);
    else if (k == "flee")
      cur->flee = std::max(0, n);
    else if (k == "fight")
      cur->fight = std::max(0, n);
    else if (k == "armed")
      cur->armed = std::max(0, std::min(100, n));
    else if (k == "warrant")
      cur->warrant = n != 0;
    else if (k == "drunk")
      cur->drunk = n != 0;
    else if (k == "stolen")
      cur->stolen = n != 0;
    else if (k == "weight")
      cur->weight = std::max(0, n);
    else if (k == "code")
      cur->code = n == 3 ? 3 : 2;
    else if (k == "enabled")
      cur->enabled = n != 0;
    else if (k == "suspects")
    {
      const size_t dash = v.find('-');
      cur->minSuspects = std::max(1, std::min(4, n));
      cur->maxSuspects = dash == std::string::npos ? cur->minSuspects
                                                   : std::max(cur->minSuspects, std::min(4, atoi(v.c_str() + dash + 1)));
    }
    else if (k == "event")
    {
      cur->eventsSet = true;
      if (lower(trim(v)) == "none")
        continue;
      Event e;
      if (parseEvent(v, &e))
        cur->events.push_back(e);
      else
        core::log("callouts: [%s] event not understood: %s", cur->id.c_str(), v.c_str());
    }
  }
  return out;
}

bool usable(const Def& d)
{
  return d.enabled && d.weight >= 0 && d.comply + d.flee + d.fight > 0; // weight 0: only offered on request
}

const char* compass(Vector3 from, Vector3 to)
{
  static const char* const k[] = {"north", "north-east", "east", "south-east",
                                  "south", "south-west", "west", "north-west"};
  float deg = std::atan2(to.x - from.x, to.y - from.y) * 57.29578f;
  if (deg < 0)
    deg += 360.f;
  return k[int((deg + 22.5f) / 45.f) % 8];
}

bool candidate(const Ped& p)
{
  return game::isPed(p) && !game::dead(p) && !game::isPlayer(p) && game::isHuman(p) && !game::isCop(p) &&
         !contacts::known(p) && !pursuit::involves(p) && !pursuit::lost(p) && !game::claimed(p);
}

Vector3 focus()
{
  for (const Suspect& s : g.suspects)
    if (!s.resolved && game::exists(s.ped))
      return game::pos(s.ped);
  if (g.atScene && !g.spawned)
    return g.scene;
  return game::pos(game::me());
}

float focusDistance()
{
  return game::dist(focus(), game::pos(game::me()));
}

void scheduleNext(double now)
{
  const double base = double(std::max(1, duty::calloutMinutes)) * 60.0;
  g_nextOffer = now + base * double(core::randFloat(0.7f, 1.3f));
}

void releaseStream(){
 for(auto* pool:{&g.warmPeds,&g.warmCars,&g.warmOfficers}){
   for(auto key:*pool)game::releaseModel(key);
   pool->clear();
 }
 g.streamingAt=-1;
}
void releaseAll()
{
  releaseStream();
  g.preview.clear();
  dropWaypoint();
  game::blipRemove(g.sceneBlip);
  for (Suspect& s : g.suspects)
  {
    game::blipRemove(s.blip);
    const bool owned = game::exists(s.ped) && (contacts::inCustody(s.ped) || contacts::isStopped(s.ped) ||
                                               pursuit::involves(s.ped));
    if (game::exists(s.ped) && !owned)
    {
      contacts::dropSuspect(s.ped);
      game::ignoreWorld(s.ped, false);
      // Back to being anyone: out of any fight, driving normally or walking on (not left swinging or speeding).
      game::clearTasks(s.ped, false);
      if (game::inVehicle(s.ped))
        game::driveWander(s.ped, game::vehicleOf(s.ped), 14.f, game::drive::kNormal);
      else
        game::wander(s.ped);
      game::release(s.ped);
    }
    // Their car too, unless a stop or a chase still has it (or the driver is still in it, owned).
    if (game::exists(s.car) && !owned && !contacts::ownerOf(s.car).valid())
      game::release(s.car);
  }
  if (g.victimMade && game::exists(g.victim) && !game::dead(g.victim))
  {
    // The officer made for the call walks off (still claimed, so nobody else takes them over) and is taken away
    // once out of sight: left to the game, they'd roam the streets with the call's loadout.
    game::ignoreWorld(g.victim, false);
    game::clearTasks(g.victim, false);
    game::wander(g.victim);
    g_leaving.push_back({g.victim, core::now()});
    g = Call{};
    return;
  }
  if (g.victim.valid())
    game::unclaim(g.victim); // even if the game deleted them (the claim list would keep a stale handle)
  if (game::exists(g.victim))
  {
    if(g.walking&&!contacts::known(g.victim)&&!game::dead(g.victim)&&!game::fleeing(g.victim))game::wander(g.victim);
    game::ignoreWorld(g.victim, false);
    game::release(g.victim);
  }
  g = Call{};
}

std::vector<Ped> footPool(float minD, float maxD)
{
  std::vector<Ped> pool;
  for (const Ped& p : game::nearbyPeds(maxD, 64))
    if (candidate(p) && !game::inVehicle(p) && game::distTo(p) >= minD)
      pool.push_back(p);
  std::reverse(pool.begin(), pool.end()); // farthest first
  return pool;
}

std::vector<Ped> driverPool(float minD, float maxD)
{
  std::vector<Ped> pool;
  for (const Vehicle& v : game::nearbyVehicles(maxD, 48))
  {
    const Ped d = game::driverOf(v);
    if (candidate(d) && game::distTo(v) >= minD)
      pool.push_back(d);
  }
  return pool;
}

// Who they are for this call: a warrant, drink, a temper, a stolen car.
void prepare(Call& c, const Def& d)
{
  for (const Suspect& s : c.suspects)
  {
    game::keep(s.ped);
    persona::Override o;
    if (d.warrant && persona::of(s.ped).warrant.empty())
      o.warrant = persona::randomWarrant();
    if (d.drunk)
      o.bac = core::randFloat(0.09f, 0.22f);
    if (d.kind == Kind::Group || d.kind == Kind::Assault || d.kind == Kind::Officer)
      o.attitude = 2;
    persona::setOverride(s.ped, o);
    if (d.stolen && game::inVehicle(s.ped))
      persona::setVehicleOverride(game::vehicleOf(s.ped), {true, false});
  }
  if (game::exists(c.victim))
  {
    game::keep(c.victim);
    if (d.kind == Kind::Officer)
      game::claim(c.victim);
  }
}

// A call with the people already around you (the fallback when no scene away from you can be found).
bool buildNear(int index)
{
  const Def& d = g_defs[size_t(index)];
  Call c;
  c.def = index;
  switch (d.kind)
  {
  case Kind::Single:
  {
    std::vector<Ped> pool = footPool(40.f, 180.f);
    if (pool.empty())
      return false;
    if (d.warrant)
    {
      // Someone with a real warrant if there is one; otherwise someone gets one.
      for (const Ped& p : pool)
        if (!persona::of(p).warrant.empty())
        {
          c.suspects.push_back({p});
          break;
        }
    }
    if (c.suspects.empty())
      c.suspects.push_back({pool[size_t(core::randInt(0, int(std::min<size_t>(pool.size(), 6)) - 1))]});
    // More than one: people standing near the first.
    const int want = d.minSuspects ? core::randInt(d.minSuspects, d.maxSuspects) : 1;
    for (const Ped& p : pool)
      if (int(c.suspects.size()) < want && p != c.suspects[0].ped &&
          game::dist(game::pos(p), game::pos(c.suspects[0].ped)) < 15.f)
        c.suspects.push_back({p});
    break;
  }
  case Kind::Assault:
  case Kind::Group:
  {
    const std::vector<Ped> pool = footPool(40.f, 180.f);
    for (size_t i = 0; i < pool.size() && c.suspects.empty(); ++i)
    {
      std::vector<Ped> nearby;
      for (size_t j = 0; j < pool.size(); ++j)
        if (i != j && game::dist(game::pos(pool[i]), game::pos(pool[j])) < 15.f)
          nearby.push_back(pool[j]);
      if (nearby.empty())
        continue;
      c.suspects.push_back({pool[i]});
      if (d.kind == Kind::Assault)
        c.victim = nearby[0];
      else
        for (size_t k = 0; k < nearby.size() && k < 2; ++k)
          c.suspects.push_back({nearby[k]});
    }
    break;
  }
  case Kind::Driver:
  {
    const std::vector<Ped> pool = driverPool(50.f, 220.f);
    if (!pool.empty())
      c.suspects.push_back({pool[size_t(core::randInt(0, int(std::min<size_t>(pool.size(), 4)) - 1))]});
    break;
  }
  case Kind::Racers:
  {
    const std::vector<Ped> pool = driverPool(50.f, 250.f);
    for (size_t i = 0; i < pool.size() && c.suspects.empty(); ++i)
      for (size_t j = i + 1; j < pool.size(); ++j)
        if (game::dist(game::pos(pool[i]), game::pos(pool[j])) < 60.f)
        {
          c.suspects.push_back({pool[i]});
          c.suspects.push_back({pool[j]});
          break;
        }
    break;
  }
  case Kind::Officer:
  {
    std::vector<Ped> cops;
    for (const Ped& p : game::nearbyPeds(220.f, 64))
      if (game::isCop(p) && !game::dead(p) && !game::isPlayer(p) && !game::inVehicle(p) && game::distTo(p) > 40.f &&
          !game::claimed(p))
        cops.push_back(p);
    const std::vector<Ped> pool = footPool(30.f, 240.f);
    for (const Ped& cop : cops)
    {
      for (const Ped& p : pool)
        if (game::dist(game::pos(p), game::pos(cop)) < 30.f)
        {
          c.suspects.push_back({p});
          c.victim = cop;
          break;
        }
      if (!c.suspects.empty())
        break;
    }
    break;
  }
  }
  if (c.suspects.empty())
    return false;
  prepare(c, d);
  c.state = State::Pending;
  c.offeredAt = core::now();
  g = c;
  return true;
}

// The distance band for calls (Settings: near / medium / far).
void distanceBand(float* lo, float* hi)
{
  switch (distance)
  {
  case 0: *lo = 300.f, *hi = 550.f; break;
  case 2: *lo = 1000.f, *hi = 1800.f; break;
  default: *lo = 550.f, *hi = 1100.f; break;
  }
}

// Where each kind of call happens (by its id): a shoplifter at a store or a gas station, a drunk at a bar, a domestic
// at a home... A call not listed (or with a driver) happens on a street. callouts.ini's place=store,gas sets it too.
const std::vector<PlaceKind>& placesFor(const Def& d)
{
  using K = PlaceKind;
  static const std::vector<K> none;
  if (drivers(d.kind))
    return none;
  struct Row
  {
    const char* id;
    std::vector<K> kinds;
  };
  static const std::vector<Row> rows = {
      {"shoplifter", {K::Store, K::Gas, K::Store}}, {"panhandler", {K::Store, K::Gas, K::Food}},
      {"drunk", {K::Bar, K::Bar, K::Food}},           {"fight", {K::Bar, K::Venue, K::Park}},
      {"assault", {K::Bar, K::Food, K::Park, K::Store}}, {"armed", {K::Store, K::Gas, K::Park}},
      {"brandishing", {K::Store, K::Gas, K::Bar}},    {"suspicious", {K::Store, K::Bank, K::Park, K::Gas}},
      {"burglary", {K::Store, K::Bank, K::Home}},     {"vandalism", {K::Park, K::Store, K::Gym}},
      {"drugdeal", {K::Park, K::Venue, K::Gas}},      {"noise", {K::Bar, K::Venue, K::Home}},
      {"domestic", {K::Home}},                        {"trespass", {K::Venue, K::Park, K::Store}},
      {"shots", {K::Park, K::Venue, K::Bar}},         {"warrant", {K::Food, K::Store, K::Gas, K::Bar}},
      {"officer", {K::Gas, K::Store, K::Park}},
  };
  for (const Row& r : rows)
    if (d.id == r.id)
      return r.kinds;
  return none;
}

const char* placeArticle(PlaceKind k)
{
  return k == PlaceKind::Home ? "a residence at" : "";
}

// What the caller reports at a named place: LPDFR's own text was written for a street (a homeowner hearing someone
// downstairs, neighbours complaining), which reads wrong at a store, a bank or a bar. {place} is the place's name.
// FALSE: no text for that call there (the definition's own is used).
bool placeText(const std::string& id, PlaceKind k, std::string* title, std::string* details)
{
  using K = PlaceKind;
  struct Row
  {
    const char* id;
    int kind; // a PlaceKind, or -1 for any place
    const char* title; // nullptr: the definition's own
    const char* details;
  };
  static const Row rows[] = {
      {"burglary", int(K::Home), nullptr,
       "The resident at {place} hears someone breaking in downstairs.|Neighbours at {place} see people climbing "
       "through a window.|An alarm company reports a forced entry at {place}, someone is still inside."},
      {"burglary", int(K::Store), "Burglary in progress|Break-in in progress|Commercial burglary",
       "The alarm at {place} went off after closing, someone is still inside.|The owner of {place} sees people "
       "breaking in on the shop's camera."},
      {"burglary", int(K::Bank), "Burglary in progress|Break-in in progress|Bank alarm",
       "The alarm at {place} went off after hours, someone is still inside.|Security at {place} reports a forced "
       "back door."},
      {"noise", int(K::Bar), "Disturbance|Drunk patron causing a disturbance",
       "Staff at {place} report a drunk customer shouting at people outside.|Callers complain about someone yelling "
       "in the street outside {place}."},
      {"noise", int(K::Venue), nullptr,
       "Callers complain about loud music and shouting outside {place}.|A caller reports a crowd getting out of hand "
       "outside {place}."},
      {"noise", int(K::Home), nullptr,
       "Neighbours at {place} complain about loud music and shouting.|A caller reports a party at {place} that's out "
       "of control."},
      {"trespass", int(K::Store), nullptr,
       "Staff at {place} report someone who was told to leave and won't go.|The manager of {place} reports a person "
       "who keeps coming back after being banned."},
      {"trespass", int(K::Venue), nullptr,
       "Security at {place} report someone who got in where they shouldn't and refuses to leave."},
      {"trespass", int(K::Park), nullptr,
       "Staff at {place} report someone in a closed-off area who refuses to leave.|A caller reports someone camping "
       "at {place} who won't move on."},
      {"vandalism", int(K::Park), nullptr,
       "Someone is spray painting the walls at {place}.|A caller reports kids smashing things up at {place}."},
      {"vandalism", -1, nullptr,
       "Someone is spray painting the front of {place}.|Staff at {place} report a person kicking in the windows."},
      {"drugdeal", int(K::Park), nullptr,
       "A caller sees two people trading packages at {place}.|Residents report drug dealing at {place}."},
      {"drugdeal", int(K::Venue), nullptr, "Security at {place} report two people dealing drugs outside."},
      {"drugdeal", int(K::Gas), nullptr, "The clerk at {place} reports two people trading packages by the pumps."},
      {"panhandler", int(K::Gas), nullptr,
       "The clerk at {place} reports a person following customers at the pumps and demanding money."},
      {"panhandler", int(K::Food), nullptr,
       "Staff at {place} report a person going from table to table demanding money."},
      {"panhandler", -1, nullptr,
       "A person is following shoppers outside {place} and demanding money.|Staff at {place} report a man blocking "
       "the entrance and yelling at customers."},
      {"shoplifter", -1, nullptr,
       "Security at {place} reports a shoplifter who just ran out.|Staff at {place} saw someone leave with goods they "
       "didn't pay for."},
      {"drunk", int(K::Food), nullptr, "Staff at {place} report a drunk customer shouting at diners."},
      {"drunk", -1, nullptr,
       "Staff at {place} report a drunk customer shouting at people.|An intoxicated person is shouting at "
       "passers-by outside {place}."},
      {"fight", int(K::Park), nullptr, "A group of people are fighting at {place}."},
      {"fight", -1, nullptr,
       "Staff at {place} report a group of people fighting outside.|Security at {place} report a brawl spilling "
       "into the street."},
      {"assault", -1, nullptr, "Two people are fighting at {place}. One of them is attacking the other."},
      {"armed", -1, nullptr, "A caller reports a person with a gun at {place}. Approach with caution."},
      {"brandishing", -1, nullptr,
       "A man is waving a pistol outside {place}.|Callers report someone threatening people with a gun at {place}."},
      {"suspicious", int(K::Bank), nullptr,
       "Staff at {place} report a person watching the entrance and taking photos."},
      {"suspicious", -1, nullptr, "A caller reports a person acting suspiciously at {place}."},
      {"domestic", int(K::Home), nullptr,
       "Neighbours at {place} report a couple screaming at each other. It may be getting physical."},
      {"shots", -1, nullptr, "Several callers report gunshots at {place}. A person with a gun was seen leaving."},
      {"warrant", -1, nullptr,
       "A person with an outstanding warrant was seen at {place}.|Staff at {place} recognised a wanted person."},
      {"officer", -1, nullptr, "An officer is being attacked at {place}. All available units respond."},
  };
  for (const Row& r : rows)
    if (id == r.id && (r.kind < 0 || r.kind == int(k)))
    {
      if (r.title)
        *title = r.title;
      *details = r.details;
      return true;
    }
  return false;
}

// A named place of one of those kinds in the call's distance band (the nearer ones a little likelier), with a spot
// on the pavement in front of it. FALSE when there's none.
bool placeScene(const Def& d, Call& c, float lo, float hi)
{
  const std::vector<PlaceKind>& kinds = placesFor(d);
  if (kinds.empty())
    return false;
  const Vector3 here = game::pos(game::me());
  std::vector<const Place*> pool;
  for (int pass = 0; pass < 2 && pool.empty(); ++pass)
    for (const Place& p : kPlaces)
    {
      if (std::find(kinds.begin(), kinds.end(), p.kind) == kinds.end())
        continue;
      const float dd = game::dist2d(here, game::vec(p.x, p.y, 0.f));
      if (dd >= lo && dd <= hi * (pass ? 1.6f : 1.f))
        pool.push_back(&p);
    }
  if (pool.empty())
    return false;
  std::shuffle(pool.begin(), pool.end(), std::mt19937(unsigned(core::now() * 1000.0)));
  for (size_t i = 0; i < pool.size() && i < 12; ++i)
  {
    const Place& p = *pool[i];
    Vector3 spot;
    if (!fleet::footSpot(game::vec(p.x, p.y, p.z), &spot) || game::dist(spot, game::vec(p.x, p.y, p.z)) > 40.f)
      continue;
    if(game::dist2d(spot,here)<lo)continue;
    c.scene = spot;
    c.sceneHeading = core::randFloat(0.f, 360.f);
    c.place = p.name;
    c.placeKind = p.kind;
    core::log("callout: at %s (%.0f m away)", p.name, game::dist2d(here, spot));
    return true;
  }
  return false;
}

// A call away from you: a scene at a fitting place (or on a road) some distance off, with the kind of people and cars
// seen here.
bool buildScene(int index)
{
  Call c;
  c.def = index;
  const Vector3 here = game::pos(game::me());
  float lo = 0, hi = 0;
  distanceBand(&lo, &hi);
  caseFile();
  bool found = placeScene(g_defs[size_t(index)], c, lo, hi);
  int highways = 0;
  for (int tries = 0; tries < 32 && !found; ++tries)
  {
    const float a = core::randFloat(0.f, 6.2832f), d = core::randFloat(lo, hi);
    float direction=a;
    if(tries==0&&core::randInt(1,100)<=45){
      if(auto hot=busiest())direction=std::atan2(hot->y-here.y,hot->x-here.x)+core::randFloat(-.3f,.3f);
    }
    const Vector3 probe = game::vec(here.x + std::cos(direction) * d, here.y + std::sin(direction) * d, here.z);
    Vector3 node;
    float h = 0.f;
    if (fleet::roadAt(probe, &node, &h) && game::dist2d(node, here) >= lo && game::dist2d(node, probe) < 300.f)
    {
      // Not on a highway: calls happen on streets, where people walk.
      if (fleet::onHighway(node))
      {
        ++highways;
        continue;
      }
      c.scene = node;
      c.sceneHeading = h;
      found = true;
    }
  }
  if (highways)
    core::log("callout: %d highway spot(s) skipped", highways);
  if (!found)
    return false;
  for (const Ped& p : game::nearbyPeds(120.f, 48))
    if (game::isHuman(p) && !game::isCop(p) && !game::isPlayer(p) && !game::dead(p))
    {
      const uint64_t m = game::model(p);
      if (m && std::find(c.pedModels.begin(), c.pedModels.end(), m) == c.pedModels.end())
        c.pedModels.push_back(m);
    }
  for (const Vehicle& v : game::nearbyVehicles(160.f, 32))
  {
    const Ped dr = game::driverOf(v);
    if (game::exists(dr) && !game::isCop(dr))
    {
      const uint64_t m = game::model(v);
      if (m && std::find(c.carModels.begin(), c.carModels.end(), m) == c.carModels.end())
        c.carModels.push_back(m);
    }
  }
  // No traffic right here: parked cars will do (not police cars), so driving calls aren't skipped for it.
  if (c.carModels.empty())
    for (const Vehicle& v : game::nearbyVehicles(200.f, 32))
    {
      const uint64_t m = game::model(v);
      if (m && !game::exists(game::driverOf(v)) && v != game::vehicleOf(game::me()) && elights::lightBar(v) != 1 &&
          std::find(c.carModels.begin(), c.carModels.end(), m) == c.carModels.end())
        c.carModels.push_back(m);
    }
  if (c.pedModels.empty() || (drivers(g_defs[size_t(index)].kind) && c.carModels.empty()))
    return false;
  c.atScene = true;
  c.state = State::Pending;
  c.offeredAt = core::now();
  g = c;
  return true;
}

bool build(int index)
{
  // Calls are given away from you; one made of people already around you only on the Near setting (and only
  // when no spot in the band could be found).
  if (buildScene(index))
    return true;
  if (distance != 0)
  {
    core::log("callout: no spot %s away found for this call; dispatch will try again", distance == 2 ? "far" : "medium");
    return false;
  }
  return buildNear(index);
}

Ped spawnKey(uint64_t key, Vector3 at, float heading)
{
  Ped p;
  if(!key||!game::patrolModelReady(key))return p;
  game::createPed(key, at, heading, &p);
  return p;
}

uint64_t anyOf(const std::vector<uint64_t>& v)
{
  return v.empty() ? 0 : v[size_t(core::randInt(0, int(v.size()) - 1))];
}

// One of "a | b | c".
std::string variant(const std::string& text)
{
  std::vector<std::string> parts;
  size_t at = 0;
  for (;;)
  {
    const size_t bar = text.find('|', at);
    parts.push_back(trim(text.substr(at, bar == std::string::npos ? std::string::npos : bar - at)));
    if (bar == std::string::npos)
      break;
    at = bar + 1;
  }
  return parts[size_t(core::randInt(0, int(parts.size()) - 1))];
}

// {district}, {direction}, {distance}, {desc} (the suspect, when dispatch has a description) and {callsign}.
std::string fill(std::string text)
{
  const Vector3 at = focus();
  std::string desc = "no description yet";
  if (!g.suspects.empty() && game::exists(g.suspects[0].ped))
    desc = radio::describe(g.suspects[0].ped, persona::of(g.suspects[0].ped).age);
  const std::pair<const char*, std::string> keys[] = {
      {"{district}", radio::district(at)},
      {"{direction}", compass(game::pos(game::me()), at)},
      {"{distance}", core::fmt("%.0f m", focusDistance())},
      {"{desc}", desc},
      {"{callsign}", radio::callsignSpoken()},
      {"{place}", g.place.empty() ? std::string("the scene") : g.place}};
  for (const auto& k : keys)
    for (size_t p = text.find(k.first); p != std::string::npos; p = text.find(k.first, p + k.second.size()))
      text.replace(p, strlen(k.first), k.second);
  return text;
}

void emit(const char* name, const std::string& json);
std::string jsonText(const std::string& s);

// Offers call INDEX (FALSE when it can't be set up here). Announced on screen, on the radio and on the bus.
// The calls offered lately (ids, newest last): held back so the same few don't come round again and again. Kept
// in lpdfr.ini (recent_calls) so a game restart doesn't forget them: most sessions only see a few calls, and
// without it the first call of every session was the heaviest one (suspicious person, assault).
std::vector<std::string> g_recentCalls;
bool g_recentLoaded = false;

void loadRecent()
{
  if (g_recentLoaded)
    return;
  g_recentLoaded = true;
  core::Ini ini;
  ini.load(core::iniPath());
  const std::string list = ini.get("recent_calls");
  size_t at = 0;
  while (at < list.size())
  {
    size_t comma = list.find(',', at);
    if (comma == std::string::npos)
      comma = list.size();
    const std::string id = trim(list.substr(at, comma - at));
    if (!id.empty())
      g_recentCalls.push_back(id);
    at = comma + 1;
  }
}

void saveRecent()
{
  std::string list;
  for (const std::string& id : g_recentCalls)
    list += (list.empty() ? "" : ",") + id;
  core::Ini ini;
  ini.load(core::iniPath());
  ini.set("recent_calls", list);
  ini.save(core::iniPath());
}

int stress(const std::string& id,std::string title,int code,bool assault,bool group,int armed){
 for(char& c:title)c=char(std::tolower((unsigned char)c));
 auto has=[&](const char* word){return title.find(word)!=std::string::npos;};
 if(id=="watch01"||id=="watch04"||id=="domestic"||id=="harassment"||has("followed")||has("witness intimidation"))return 3;
 if(assault||id=="shots"||id=="armed"||id=="hitrunped"||id=="wrongway"||id=="robbery"||id=="brandishing"||id=="carjacking"||id=="cw14"||has("gunshot")||has("shots fired")||has("under attack")||armed>=75)return 2;
 if(group||code==3||armed>=30||id=="reckless"||id=="racing"||id=="dui"||id=="hitrun"||id=="crisis"||has("threat")||has("danger")||has("fuel")||has("fight")||has("robbery")||has("impaired")||has("snatch"))return 1;
 return 0;
}
std::string witness(const std::string& id,const std::string& title,bool assault,bool group,bool racing,bool alt){
 if(id=="shots")return alt?"I heard shots! I think somebody's shooting!":"Those were gunshots! Please, send somebody!";
 if(id=="armed"||id=="brandishing")return alt?"There's a gun! Someone's got a gun!":"I can see a gun! Please hurry!";
 if(id=="hitrunped")return "Someone just got hit by a car! The driver kept going!";
 if(id=="wrongway")return "That car's going the wrong way! They're heading right into traffic!";
 if(id=="robbery")return "There's been a robbery! I think they have a gun!";
 if(id=="domestic")return "I can hear screaming next door. I'm scared someone's getting hurt.";
 if(id=="watch01")return "Please, I can't talk right now. I need help.";
 if(id=="watch04"||id=="harassment")return "Someone's following me. I don't want them to hear me.";
 if(id=="cw14")return "It's the driver! Something's wrong. They need help!";
 if(id=="shoplifter")return "I think someone just ran out of the store without paying.";
 if(id=="noise")return "It's really loud over here. Could you send somebody by?";
 if(id=="suspicious")return "Someone's acting strange around here. Could somebody check it out?";
 if(id=="stolen")return "I think I just saw a stolen car.";
 if(id=="reckless"||id=="dui")return "This car keeps swerving. I'm worried they're gonna hit someone.";
 if(id=="hitrun")return "I just saw a crash and one of the drivers took off!";
 if(id=="trespass")return "There's somebody here who won't leave.";
 if(id=="carjacking")return "They just took somebody's car! Please hurry!";
 if(id=="drunk")return "Someone's yelling at people out here. I think they've been drinking.";
 if(id=="crisis")return "I'm really worried about somebody here. Could you send help?";
 if(id=="burglary")return "I think there's been a break-in.";
 if(id=="watch02")return "Someone's going along the cars trying the doors.";
 if(id=="cw15")return "I think there's fuel leaking out here. I'm moving away.";
 if(assault)return alt?"Someone's being attacked! Please get here fast!":"They're hurting somebody! I need the police!";
 if(racing)return "There are cars racing out here. They're going way too fast!";
 if(group)return alt?"There's a fight breaking out here!":"People are fighting. Can you send somebody?";
 return "I'm calling about "+title+".";
}
bool offerIndex(int index)
{
  if (index < 0 || index >= int(g_defs.size()) || !build(index))
    return false;
  const Def& d = g_defs[size_t(index)];
  std::string title = d.title, details = d.details;
  if (!g.place.empty() && d.stockText)
    placeText(d.id, g.placeKind, &title, &details);
  g.title = fill(variant(title));
  g.details = fill(variant(details));
  g.onScene = d.onScene.empty() ? std::string() : variant(d.onScene);
  g.fired.assign(d.events.size(), 0);
  const Vector3 at = focus();
  g.preview.show(at, core::now());
  g_restoreRoute = readWaypoint(g_beforeCall);
  routeToCall(at);
  core::log("callout GPS: offered %s, route set, awaiting response", d.id.c_str());
  core::log("callout preview: radar %d, map %d, %.0f m", g.preview.radar, g.preview.map, focusDistance());
  const std::string where = radio::district(at);
  caseFile();
  auto& r=g.record;r.area=where;r.title=g.title;r.x=at.x;r.y=at.y;
  r.id=cases.empty()?1:cases.back().id+1;
  if(d.kind==Kind::Officer)r.unit=core::randInt(0,1)?"3 Adam 12":"7 Baker 16";
  g.tone=stress(d.id,g.title,d.code,d.kind==Kind::Assault,d.kind==Kind::Group,d.armed);
  g.style=core::randInt(0,5);
  g.nextLine=core::now()+1;
  core::notify("GPS set: %s %s, %.0f m %s of you%s. %s to accept or F4 > Accept dispatch.", g.title.c_str(),
               (g.place.empty() ? "in " + where : "at " + g.place + " in " + where).c_str(),
               focusDistance(), compass(game::pos(game::me()), at), d.code == 3 ? ", Code 3" : "",
               input::prompt(input::Action::Radio).c_str());
  radio::sfx(radio::Sfx::Alert);
  const std::string atText = g.place.empty() ? "in " + where : "at " + g.place + ", " + where;
  // "report of an armed robbery", not "a Armed robbery".
  std::string what = g.title;
  if (!what.empty() && !(what.size() > 1 && std::isupper(static_cast<unsigned char>(what[1]))))
    what[0] = char(std::tolower(static_cast<unsigned char>(what[0])));
  const bool vowel = !what.empty() && std::strchr("aeiouAEIOU", what[0]) != nullptr;
  std::string spoken = core::fmt("%s, %s, report of %s %s %s.", radio::callsignSpoken().c_str(),
                                 d.code == 3 ? "code three" : "code two", vowel ? "an" : "a", what.c_str(),
                                 atText.c_str());
  const size_t extraAt = spoken.size();
  if (!g.suspects.empty())
  {
    const Ped s0 = g.suspects[0].ped;
    if (drivers(d.kind))
      spoken += " Driver is " + radio::describe(s0, persona::of(s0).age) + ".";
    else if (d.kind != Kind::Group)
      spoken += " Suspect described as " + radio::describe(s0, persona::of(s0).age) + ".";
  }
  if (d.armed >= 50)
    spoken += " Suspect may be armed.";
  // Local scanner reports use the actual district, priority and unit. The card
  // retains the exact business name and any dynamically generated description.
  std::vector<std::string> clips;
  for (const auto& report : kReports)
  {
    if (d.id != report.id)
      continue;
    std::string area = "d_";
    for (unsigned char ch : where)
      area += char(std::isalnum(ch) ? std::tolower(ch) : '_');
    clips = {radio::callsignSpoken()=="9 Henry 21" ? "unit" : "unit_any", report.key,
             area, d.code==3 ? "code3" : "code2"};
    if (d.armed >= 50)
      clips.push_back("armed");
    spoken = radio::callsignSpoken() + ". " + report.text + " Location " +
             (g.place.empty() ? where : g.place + ", " + where) + ". " +
             (d.code==3 ? "Code three." : "Code two.") + spoken.substr(extraAt);
    break;
  }
  radio::sayClips(spoken, std::move(clips), true);
  if(!r.unit.empty())core::notify("%s requesting immediate cover in %s.",r.unit.c_str(),where.c_str());
  if(activity(where)>=2)core::notify("Hotspot: %s / %d recent calls",where.c_str(),activity(where));
  g_recentCalls.erase(std::remove(g_recentCalls.begin(), g_recentCalls.end(), d.id), g_recentCalls.end());
  g_recentCalls.push_back(d.id);
  while (g_recentCalls.size() > 20)
    g_recentCalls.erase(g_recentCalls.begin());
  saveRecent();
  core::log("callout offered: %s (%s, from %s), %s %.0f m away", g.title.c_str(), d.id.c_str(), d.source.c_str(),
            g.atScene ? "scene" : "suspect nearby", focusDistance());
  emit("lpdfr.callout.offered", core::fmt("{\"id\":%s,\"title\":%s,\"district\":%s,\"distance\":%.0f,\"code\":%d}",
                                          jsonText(d.id).c_str(), jsonText(g.title).c_str(), jsonText(where).c_str(),
                                          focusDistance(), d.code));
  return true;
}

bool offer(bool priorityOnly=false)
{
  if (g_defs.empty())
    return false;
  loadRecent();
  // A weighted shuffle where each call's chance of coming first is in proportion to its weight (key = u^(1/w)).
  // The calls offered lately go to the back of the line: the last third of all calls (up to 12) can't come
  // first at all, older ones count less the more recent they are, and a call not seen lately counts extra.
  // Weights are softened (square root) so a weight 12 call isn't three times a weight 4 one.
  int usable = 0;
  for (const Def& d : g_defs)
    usable += d.weight > 0;
  const long blocked = std::min<long>(12, usable / 3);
  std::vector<std::pair<float, int>> order;
  for (int i = 0; i < int(g_defs.size()); ++i)
  {
    const Def& d = g_defs[size_t(i)];
    if (d.weight <= 0 || (priorityOnly && d.code!=3))
      continue;
    float w = std::sqrt(float(d.weight));
    if(d.kind==Kind::Officer)w*=priorityOnly?6.f:2.f;
    float tier = 1.f; // 0: held back (tried only after every other call failed to set up)
    const auto it = std::find(g_recentCalls.rbegin(), g_recentCalls.rend(), d.id);
    if (it != g_recentCalls.rend())
    {
      const long back = long(it - g_recentCalls.rbegin()); // 0: the last one
      if (back < blocked)
        tier = 0.f;
      else
        w *= 0.3f + 0.7f * float(back) / 20.f;
    }
    else
      w *= 1.5f;
    const float u = std::max(1e-6f, core::randFloat(0.f, 1.f));
    order.push_back({tier + std::pow(u, 1.f / w) * 0.999f, i});
  }
  std::sort(order.begin(), order.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
    return a.first > b.first;
  });
  for (const auto& o : order)
    if (offerIndex(o.second))
      return true;
  return false;
}

Act roll(const Def& d)
{
  const int total = d.comply + d.flee + d.fight;
  const int r = core::randInt(0, std::max(1, total) - 1);
  if (r < d.comply)
    return Act::Comply;
  if (r < d.comply + d.flee)
    return Act::Flee;
  return Act::Fight;
}

void act(Suspect& s, Act a)
{
  s.act = a;
  const Ped self = game::me();
  switch (a)
  {
  case Act::Comply:
    // They wait for you (facing you, or pulled up in their car): you stop them yourself when you get there (no
    // "you stopped X" or 10-11 from 50 m away, and their "stopped" twists fire when you do).
    if (game::inVehicle(s.ped))
      game::haltVehicle(game::vehicleOf(s.ped), s.ped);
    else
    {
      game::clearTasks(s.ped, false);
      game::turnToFace(s.ped, self);
      game::standStill(s.ped, 30000);
    }
    break;
  case Act::Flee:
    pursuit::start(s.ped, g.title.c_str());
    break;
  case Act::Fight:
    game::ignoreWorld(s.ped, true);
    if (game::inVehicle(s.ped))
      game::leaveVehicle(s.ped);
    game::fight(s.ped, self);
    persona::conduct(s.ped).fought = true;
    if (!g.attackNoticed)
      core::notify(g.suspects.size() > 1 ? "The suspects are attacking!" : "The suspect is attacking!");
    g.attackNoticed = true;
    radio::react(s.ped, radio::Line::Fighting);
    break;
  case Act::Waiting:
    break;
  }
}

void surrender(Suspect& s)
{
  game::clearTasks(s.ped, !game::inVehicle(s.ped));
  contacts::stop(s.ped, false, true); // gave up: a high-risk contact
  game::handsUp(s.ped, game::me(), 20000);
  contacts::hold(s.ped, 20.0);
  s.act = Act::Comply;
  core::notify("The suspect gives up.");
  radio::react(s.ped, radio::Line::Surrender);
}

void resolve(Suspect& s, const char* outcome)
{
  if (s.resolved)
    return;
  s.resolved = true;
  s.outcome = outcome;
  game::blipRemove(s.blip);
  core::log("callout suspect %s: %s", game::ref(s.ped).c_str(), outcome);
  emit("lpdfr.callout.suspect", core::fmt("{\"id\":%s,\"outcome\":%s}", jsonText(def().id).c_str(),
                                          jsonText(outcome).c_str()));
}

void complete()
{
  const char* how = "Code 4";
  for (const Suspect& s : g.suspects)
    if (s.outcome)
      how = s.outcome;
  finish(how);
}

// ---- Twists ----

// The suspect an action is for: the first one still in play.
int targetIndex()
{
  for (size_t i = 0; i < g.suspects.size(); ++i)
  {
    const Suspect& s = g.suspects[i];
    if (!s.resolved && game::exists(s.ped) && !game::dead(s.ped) && !contacts::inCustody(s.ped))
      return int(i);
  }
  return -1;
}

// Someone you had stopped is let go by contacts (quietly), so the twist can take over.
void takeBack(Suspect& s)
{
  if (contacts::isStopped(s.ped))
  {
    contacts::letGo(s.ped);
    if (game::inVehicle(s.ped))
      game::unhalt(s.ped, game::vehicleOf(s.ped));
  }
}

void doTo(Suspect& s, Action a)
{
  if (s.resolved || !game::exists(s.ped) || game::dead(s.ped) || contacts::inCustody(s.ped))
    return;
  const bool chased = pursuit::involves(s.ped);
  switch (a)
  {
  case Action::Flee:
    if (!chased)
    {
      takeBack(s);
      act(s, Act::Flee);
    }
    break;
  case Action::Fight:
    if (!chased)
    {
      takeBack(s);
      act(s, Act::Fight);
    }
    break;
  case Action::Surrender:
    // Someone you already stopped has nothing to give up (and contacts has them); someone waiting for you just
    // puts their hands up, without "gives up" over a person who never resisted.
    if (chased || contacts::isStopped(s.ped))
      break;
    if (s.act == Act::Comply)
      game::handsUp(s.ped, game::me(), 20000);
    else
      surrender(s);
    break;
  case Action::Comply:
    if (!chased && !contacts::isStopped(s.ped))
      act(s, Act::Comply);
    break;
  case Action::Arm:
  {
    game::armBasic(s.ped);
    persona::Override o;
    o.armed = 1;
    persona::setOverride(s.ped, o);
    break;
  }
  default:
    break;
  }
}

// You'd see it happen: on screen and within 120 m (game::inSight, for a spot rather than an entity).
bool seen(Vector3 at)
{
  float x = 0, y = 0;
  return game::dist(at, game::pos(game::me())) < 120.f && game::screenPos(at, &x, &y) && x > -0.05f && x < 1.05f &&
         y > -0.05f && y < 1.05f;
}

// Another suspect turns up near the first and does WHAT (fight, flee or comply). Someone already around (a bystander
// within 35 m of the suspect) if there is one; otherwise someone made 40-60 m off, out of your sight, who runs in.
// Nobody appears out of thin air next to the suspect.
void accomplice(const std::string& what)
{
  const int t = targetIndex();
  const Vector3 around = t >= 0 ? game::pos(g.suspects[size_t(t)].ped) : focus();
  Ped p;
  float best = 35.f;
  for (const Ped& c : game::nearbyPeds(game::dist(around, game::pos(game::me())) + 40.f, 64))
  {
    const float d = game::dist(game::pos(c), around);
    bool involved = c == g.victim;
    for (const Suspect& s : g.suspects)
      involved = involved || c == s.ped;
    if (d < best && d > 3.f && !involved && candidate(c) && !game::inVehicle(c) && game::distTo(c) > 6.f)
      best = d, p = c;
  }
  const bool made = !p.valid();
  if (made)
  {
    if (g.pedModels.empty())
      for (const Ped& c : game::nearbyPeds(120.f, 32))
        if (game::isHuman(c) && !game::isCop(c) && !game::isPlayer(c) && !game::dead(c))
          g.pedModels.push_back(game::model(c));
    for (int tries = 0; tries < 10 && !p.valid(); ++tries)
    {
      const float a = core::randFloat(0.f, 6.283f), r = core::randFloat(40.f, 60.f);
      const Vector3 probe = game::vec(around.x + std::cos(a) * r, around.y + std::sin(a) * r, around.z);
      Vector3 spot;
      if (!fleet::footSpot(probe, &spot) || seen(spot) || game::dist(spot, game::pos(game::me())) < 30.f)
        continue;
      for(auto key:g.pedModels){
        if(!game::patrolModelReady(key))continue;
        p=spawnKey(key,spot,core::randFloat(0.f,360.f));break;
      }
    }
  }
  if (!game::exists(p))
    return;
  Suspect ns;
  ns.ped = p;
  game::keep(p);
  if (!made)
    game::clearTasks(p, false); // a passer-by: out of whatever they were doing
  persona::Override o;
  o.attitude = 2;
  persona::setOverride(p, o);
  ns.blip = game::blipAdd(game::pos(p), "blip_style_heat_vehicle", "blip_npc_target");
  contacts::addSuspect(p);
  g.suspects.push_back(ns);
  core::notify("A second suspect has shown up!");
  const std::string w = lower(what);
  Suspect& s = g.suspects.back();
  if (w == "comply" && made)
  {
    // Running in to see what's going on: they wait for you once there.
    s.act = Act::Comply;
    if (!game::runTo(p, around))
      act(s, Act::Comply);
  }
  else
    act(s, w == "flee" ? Act::Flee : w == "comply" ? Act::Comply : Act::Fight); // a fighter runs in to fight
}

void apply(const Event& e);

void runEvent(const Def& d, size_t i)
{
  core::log("callout %s: twist %d fires", d.id.c_str(), int(i));
  emit("lpdfr.callout.twist", core::fmt("{\"id\":%s,\"event\":%d}", jsonText(d.id).c_str(), int(i)));
  apply(d.events[i]);
}

void apply(const Event& e)
{
  const int t = targetIndex();
  switch (e.action)
  {
  case Action::Flee:
  case Action::Fight:
  case Action::Surrender:
  case Action::Comply:
  case Action::Arm:
    if (e.all)
    {
      for (size_t k = 0; k < g.suspects.size(); ++k)
        doTo(g.suspects[k], e.action);
    }
    else if (t >= 0)
      doTo(g.suspects[size_t(t)], e.action);
    break;
  case Action::Accomplice:
    accomplice(e.text);
    break;
  case Action::VictimFlee:
    if (game::exists(g.victim) && !game::dead(g.victim) && !game::isCop(g.victim))
    {
      game::ignoreWorld(g.victim, true);
      game::fleeFrom(g.victim, t >= 0 ? game::pos(g.suspects[size_t(t)].ped) : game::pos(game::me()));
    }
    break;
  case Action::Say:
    if (t >= 0 && !e.text.empty())
      radio::pedSay(g.suspects[size_t(t)].ped, fill(variant(e.text)), true);
    break;
  case Action::Notify:
    if (!e.text.empty())
      core::notify("%s", fill(variant(e.text)).c_str());
    break;
  case Action::Radio:
    if (!e.text.empty())
      radio::say(fill(variant(e.text)));
    break;
  case Action::Backup:
    backup::request(backup::Type::Patrol3);
    break;
  case Action::End:
  {
    static std::string s_how;
    s_how = e.text.empty() ? "Code 4" : e.text;
    finish(s_how.c_str());
    break;
  }
  }
}

// Twists any call can have, on top of its own (each once per call, with its chance; halved for a call that has
// twists of its own). Every call can go differently.
const std::vector<Event>& globalTwists()
{
  static const std::vector<Event> k = [] {
    std::vector<Event> v;
    auto add = [&](Trigger t, float arg, int chance, Action a, const char* text) {
      Event e;
      e.trigger = t, e.arg = arg, e.chance = chance, e.action = a, e.text = text;
      v.push_back(e);
    };
    add(Trigger::Arrive, 0.f, 10, Action::Arm, "");          // secretly armed
    add(Trigger::Near, 14.f, 8, Action::Flee, "");           // bolts as you walk up
    add(Trigger::Near, 5.f, 5, Action::Fight, "");           // swings when you get close
    add(Trigger::Stopped, 0.f, 6, Action::Accomplice, "flee"); // a friend turns up and runs for it
    add(Trigger::After, 50.f, 6, Action::Flee, "");          // runs while you're busy with it
    add(Trigger::Stopped, 0.f, 10, Action::Surrender, "");   // gives up at once
    return v;
  }();
  return k;
}

// The suspects' backgrounds, rolled when you arrive: a warrant, a drink too many.
void profileSuspects()
{
  if (g.profiled)
    return;
  g.profiled = true;
  for (const Suspect& s : g.suspects)
  {
    if (!game::exists(s.ped))
      continue;
    persona::Override o;
    bool any = false;
    if (core::chance(0.15f))
    {
      static const char* const kWarrants[] = {"Failure to appear", "Probation violation", "Burglary", "Aggravated assault",
                                              "Grand theft auto", "Possession with intent"};
      o.warrant = kWarrants[core::randInt(0, 5)];
      any = true;
    }
    if (core::chance(0.10f))
    {
      o.bac = 0.08f + float(core::randInt(0, 10)) * 0.01f;
      any = true;
    }
    if (any)
    {
      persona::setOverride(s.ped, o);
      core::log("callout: %s rolled%s%s", game::ref(s.ped).c_str(), o.warrant.empty() ? "" : " a warrant",
                o.bac > 0.f ? " drunk" : "");
    }
  }
}

// The definition's twists whose moment has come (each once per call, with its chance).
void fireEvents(double now)
{
  if (g.state != State::OnScene)
    return;
  profileSuspects();
  {
    const std::vector<Event>& gt = globalTwists();
    if (g.globalFired.size() != gt.size())
      g.globalFired.assign(gt.size(), 0);
    const bool ownTwists = !def().events.empty();
    for (size_t i = 0; i < gt.size() && g.state == State::OnScene; ++i)
    {
      if (g.globalFired[i])
        continue;
      const Event& e = gt[i];
      bool due = false;
      switch (e.trigger)
      {
      case Trigger::Arrive:
        due = true;
        break;
      case Trigger::After:
        due = now - g.onSceneAt >= double(e.arg);
        break;
      case Trigger::Near:
        for (const Suspect& s : g.suspects)
          due = due || (!s.resolved && game::exists(s.ped) && game::distTo(s.ped) <= e.arg);
        break;
      case Trigger::Stopped:
        for (const Suspect& s : g.suspects)
          due = due || (!s.resolved && game::exists(s.ped) && contacts::isStopped(s.ped));
        break;
      }
      if (!due)
        continue;
      g.globalFired[i] = 1;
      if (core::randInt(1, 100) <= (ownTwists ? e.chance / 2 : e.chance))
      {
        core::log("callout: a twist any call can have fires (%d)", int(i));
        apply(e);
      }
    }
  }
  const Def& d = def();
  if (g.fired.size() != d.events.size())
    g.fired.assign(d.events.size(), 0);
  for (size_t i = 0; i < d.events.size() && g.state == State::OnScene; ++i)
  {
    if (g.fired[i])
      continue;
    const Event& e = d.events[i];
    bool due = false;
    switch (e.trigger)
    {
    case Trigger::Arrive:
      due = true;
      break;
    case Trigger::After:
      due = now - g.onSceneAt >= double(e.arg);
      break;
    case Trigger::Near:
      for (const Suspect& s : g.suspects)
        due = due || (!s.resolved && game::exists(s.ped) && game::distTo(s.ped) <= e.arg);
      break;
    case Trigger::Stopped:
      for (const Suspect& s : g.suspects)
        due = due || (!s.resolved && game::exists(s.ped) && contacts::isStopped(s.ped));
      break;
    }
    if (!due)
      continue;
    g.fired[i] = 1;
    if (core::randInt(1, 100) <= e.chance)
      runEvent(d, i);
  }
}
}

// ---- The API: other mods (Lua or plugins) over ViceHook's event bus. docs/CALLOUTS.md ----
namespace
{
bool readText(const std::wstring& path, std::string* out)
{
  FILE* fp = _wfopen(path.c_str(), L"rb");
  if (!fp)
    return false;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), fp)) > 0)
    out->append(buf, n);
  fclose(fp);
  return true;
}

std::string jsonText(const std::string& s)
{
  std::string out = "\"";
  for (unsigned char c : s)
  {
    if (c == '"' || c == '\\')
      out += '\\', out += char(c);
    else if (c == '\n')
      out += "\\n";
    else if (c < 0x20)
      out += ' ';
    else
      out += char(c);
  }
  return out + "\"";
}

// A field of a flat JSON object: a string (unescaped) or a number, as text. Empty when it isn't there.
std::string jsonField(const std::string& json, const char* key)
{
  const std::string k = std::string("\"") + key + "\"";
  size_t at = json.find(k);
  if (at == std::string::npos)
    return std::string();
  at = json.find(':', at + k.size());
  if (at == std::string::npos)
    return std::string();
  at = json.find_first_not_of(" \t\r\n", at + 1);
  if (at == std::string::npos)
    return std::string();
  if (json[at] != '"')
  {
    const size_t end = json.find_first_of(",}", at);
    return trim(json.substr(at, end == std::string::npos ? std::string::npos : end - at));
  }
  std::string out;
  for (size_t i = at + 1; i < json.size(); ++i)
  {
    const char c = json[i];
    if (c == '"')
      break;
    if (c != '\\' || i + 1 >= json.size())
    {
      out += c;
      continue;
    }
    const char e = json[++i];
    if (e == 'n')
      out += '\n';
    else if (e == 't')
      out += '\t';
    else if (e == 'r')
      out += '\r';
    else if (e == 'u' && i + 4 < json.size())
    {
      const unsigned cp = unsigned(strtoul(json.substr(i + 1, 4).c_str(), nullptr, 16));
      i += 4;
      if (cp < 0x80)
        out += char(cp);
      else if (cp < 0x800)
        out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
      else
        out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
    }
    else
      out += e;
  }
  return out;
}

void emit(const char* name, const std::string& json)
{
  using Fn = BOOL (*)(const char*, const char*);
  static Fn fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleA("ViceHook.dll"), "eventEmit"));
  if (fn)
    fn(name, json.c_str());
}

void onApiEvent(const char* name, const char* json, void*)
{
  if (g_inbox.size() < 64)
    g_inbox.push_back({name ? name : "", json ? json : ""});
}

void subscribeApi()
{
  static bool done = false;
  if (done)
    return;
  done = true;
  using Fn = int (*)(HMODULE, const char*, void (*)(const char*, const char*, void*), void*);
  const Fn sub = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleA("ViceHook.dll"), "eventSubscribe"));
  if (!sub)
  {
    core::log("callout API: this ViceHook has no event bus (0.12.0 or newer needed)");
    return;
  }
  for (const char* n : {"lpdfr.callouts.register", "lpdfr.callouts.remove", "lpdfr.callouts.offer",
                        "lpdfr.callouts.end", "lpdfr.callouts.list"})
    sub(g_module, n, onApiEvent, nullptr);
  core::log("callout API: listening on the event bus");
  emit("lpdfr.ready", core::fmt("{\"version\":%s}", jsonText(MOD_VERSION).c_str()));
}

int indexOf(const std::string& id)
{
  for (size_t i = 0; i < g_defs.size(); ++i)
    if (g_defs[i].id == id)
      return int(i);
  return -1;
}

void handleApi(const Inbox& m)
{
  // The text may be a JSON object ({"ini": "..."}) or, for register, the ini text itself.
  const bool object = !m.json.empty() && m.json[0] == '{';
  if (m.name == "lpdfr.callouts.register")
  {
    const std::string ini = object ? jsonField(m.json, "ini") : m.json;
    std::string source = object ? jsonField(m.json, "source") : std::string();
    if (source.empty())
      source = "a mod";
    int added = 0;
    for (Def d : parse(ini))
    {
      d.source = source;
      auto same = std::find_if(g_apiDefs.begin(), g_apiDefs.end(), [&d](const Def& o) { return o.id == d.id; });
      if (same != g_apiDefs.end())
        *same = d;
      else
        g_apiDefs.push_back(d);
      const int at = indexOf(d.id);
      if (!usable(d))
        continue;
      if (at >= 0)
        g_defs[size_t(at)] = d;
      else
        g_defs.push_back(d);
      ++added;
    }
    core::log("callout API: %s registered %d call(s)", source.c_str(), added);
    emit("lpdfr.callouts.registered", core::fmt("{\"source\":%s,\"count\":%d}", jsonText(source).c_str(), added));
  }
  else if (m.name == "lpdfr.callouts.remove")
  {
    const std::string id = object ? jsonField(m.json, "id") : m.json;
    g_apiDefs.erase(std::remove_if(g_apiDefs.begin(), g_apiDefs.end(), [&id](const Def& d) { return d.id == id; }),
                    g_apiDefs.end());
    const int at = indexOf(id);
    if (at >= 0 && !(g.state != State::None && g.def == at))
    {
      g_defs.erase(g_defs.begin() + at);
      if (g.state != State::None && g.def > at)
        --g.def;
    }
  }
  else if (m.name == "lpdfr.callouts.offer")
  {
    const std::string id = object ? jsonField(m.json, "id") : m.json;
    const int at = indexOf(id);
    const char* why = !duty::on() ? "off duty" : g.state != State::None ? "busy" : at < 0 ? "unknown id" : holdReason();
    if (!why && !offerIndex(at))
      why = "no place for it here";
    if (why)
      emit("lpdfr.callout.refused", core::fmt("{\"id\":%s,\"why\":%s}", jsonText(id).c_str(), jsonText(why).c_str()));
    else
      g_nextOffer = 1e18;
  }
  else if (m.name == "lpdfr.callouts.end")
  {
    static std::string s_how;
    s_how = object ? jsonField(m.json, "outcome") : m.json;
    if (s_how.empty())
      s_how = "Code 4";
    finish(s_how.c_str());
  }
  else if (m.name == "lpdfr.callouts.list")
  {
    std::string ids;
    for (const Def& d : g_defs)
      ids += (ids.empty() ? "" : ",") + jsonText(d.id);
    emit("lpdfr.callouts", "{\"ids\":[" + ids + "]}");
  }
}
}

void load()
{
  // A reload can drop or reorder calls: end the current one first (its index would be stale).
  if (g.state != State::None)
  {
    core::notify("Dispatch: the current call was closed to reload the callouts.");
    releaseAll();
    scheduleNext(core::now());
  }
  // Every source in order; a later [id] replaces an earlier one (so a pack can change or turn off a call).
  std::vector<Def> all;
  auto merge = [&all](std::vector<Def> defs, const std::string& source) {
    for (Def& d : defs)
    {
      d.source = source;
      auto same = std::find_if(all.begin(), all.end(), [&d](const Def& o) { return o.id == d.id; });
      d.stockText = source == "built-in" ||
                    (same != all.end() && same->stockText && same->title == d.title && same->details == d.details);
      if (same != all.end())
      {
        if (!d.eventsSet)
          d.events = same->events;
        *same = d;
      }
      else
        all.push_back(d);
    }
  };
  merge(parse(kDefaults), "built-in");
  merge(parse(kExtra), "built-in");
  const std::wstring path = core::dataDir() + L"callouts.ini";
  std::string text;
  if (readText(path, &text))
    merge(parse(text), "callouts.ini");
  else if (FILE* out = _wfopen(path.c_str(), L"wb"))
  {
    fwrite(kDefaults, 1, strlen(kDefaults), out);
    fclose(out);
  }
  // Callout packs: every .ini in callouts\ (alphabetical, so a pack can be named to load after another).
  const std::wstring dir = core::dataDir() + L"callouts";
  CreateDirectoryW(dir.c_str(), nullptr);
  std::vector<std::wstring> packs;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((dir + L"\\*.ini").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE)
  {
    do
      if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        packs.push_back(fd.cFileName);
    while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  std::sort(packs.begin(), packs.end());
  for (const std::wstring& f : packs)
  {
    std::string pack;
    if (!readText(dir + L"\\" + f, &pack))
      continue;
    const std::string name(f.begin(), f.end());
    const std::vector<Def> defs = parse(pack);
    core::log("callout pack %s: %d call(s)", name.c_str(), int(defs.size()));
    merge(defs, "pack " + name);
  }
  for (const Def& d : g_apiDefs)
    merge({d}, d.source);
  all.erase(std::remove_if(all.begin(), all.end(), [](const Def& d) { return !usable(d); }), all.end());
  g_defs = all;
  subscribeApi();
  core::log("%d callouts loaded", int(g_defs.size()));
}

int distance = 1;

std::string questioned(const Ped& p, int topic)
{
  if (g.state != State::OnScene || topic < 0)
    return std::string();
  Suspect* s = nullptr;
  for (Suspect& c : g.suspects)
    if (c.ped == p && !c.resolved)
      s = &c;
  if (!s || contacts::inCustody(p) || pursuit::involves(p))
    return std::string();
  // Each kind of question moves them once.
  const std::pair<Ped, int> key{p, topic};
  if (std::find(g.asked.begin(), g.asked.end(), key) != g.asked.end())
    return std::string();
  g.asked.push_back(key);

  const persona::Record r = persona::of(p);
  const bool hostile = r.attitude == 2, nervous = r.attitude == 1, calm = r.attitude == 0;
  const bool hiding = r.contraband || r.armed || !r.warrant.empty();
  const bool bold = r.nerve >= 60;
  const int roll = core::randInt(1, 100);
  persona::Conduct& c = persona::conduct(p);
  auto say = [&](const std::string& line) {
    radio::pedSay(p, line, true);
    return "\"" + line + "\"";
  };
  auto runs = [&]() {
    core::log("callout: %s runs after a question (topic %d)", game::ref(p).c_str(), topic);
    doTo(*s, Action::Flee);
    return std::string("They bolt!");
  };
  auto swings = [&]() {
    core::log("callout: %s fights after a question (topic %d)", game::ref(p).c_str(), topic);
    doTo(*s, Action::Fight);
    return std::string("They come at you!");
  };
  switch (topic)
  {
  case 0: // what happened
    if (hostile && hiding && roll <= (bold ? 18 : 10))
      return swings();
    if ((nervous || hostile) && hiding && roll <= 25)
      return runs();
    if ((calm || nervous) && roll <= (hiding ? 30 : 15))
    {
      c.extra.push_back("Admitted to " + g.title);
      return say(core::chance(0.5f) ? "Okay, okay. Yes. It was me. I'm sorry." : "Fine. I did it. Happy now?") +
             "  (They confess.)";
    }
    break;
  case 1: // what they carry
    if (r.armed)
    {
      if (hostile && roll <= (bold ? 30 : 15))
        return swings();
      if (roll <= 20)
        return runs();
      if (roll <= 60)
      {
        c.extra.push_back("Admitted carrying a weapon");
        return say("There's... there's a weapon on me. I'm not going to do anything with it.") +
               "  (They admit to a weapon: careful.)";
      }
    }
    else if (r.contraband)
    {
      if (roll <= 12)
        return runs();
      if (roll <= 45)
      {
        c.extra.push_back("Admitted possession");
        return say("Alright, I've got a little something in my pocket. It's just for me.") + "  (They admit it.)";
      }
    }
    break;
  case 2: // anyone else
    if ((hiding || hostile) && roll <= 25)
    {
      const std::string line = say(core::chance(0.5f) ? "My buddy's around here somewhere. Ask him."
                                                       : "I wasn't alone, alright? He's still close.");
      accomplice(core::chance(0.6f) ? "flee" : "comply");
      return line + "  (Someone else is involved.)";
    }
    break;
  case 3: // will you cooperate
    if (hostile && roll <= (bold ? 35 : 20))
      return core::chance(0.5f) ? swings() : runs();
    if ((hostile || nervous) && roll <= 70)
    {
      persona::Override o;
      o.attitude = 0;
      persona::setOverride(p, o);
      return say("Okay. Okay, I'll cooperate. Just tell me what you need.") + "  (They calm down.)";
    }
    break;
  default:
    break;
  }
  return std::string();
}

std::string reasonFor(const Ped& p)
{
  if (g.state == State::None)
    return std::string();
  for (const Suspect& s : g.suspects)
    if (s.ped == p)
      return def().id;
  return std::string();
}

// The charge for what the call was about, for a suspect of it who's arrested ("" for calls that aren't a crime).
std::string chargeFor(const std::string& id)
{
  static const std::pair<const char*, const char*> k[] = {
      {"shoplifter", "Retail theft"},          {"burglary", "Burglary"},
      {"assault", "Assault and battery"},      {"fight", "Affray (fighting in public)"},
      {"armed", "Armed robbery"},              {"brandishing", "Brandishing a firearm"},
      {"shots", "Discharging a firearm in public"}, {"drunk", "Drunk and disorderly"},
      {"domestic", "Domestic battery"},        {"trespass", "Trespassing"},
      {"vandalism", "Criminal mischief"},      {"drugdeal", "Sale of a controlled substance"},
      {"stolen", "Grand theft auto"},          {"carjacking", "Carjacking"},
      {"reckless", "Reckless driving"},        {"racing", "Street racing"},
      {"hitrun", "Leaving the scene of a crash"}, {"hitrunped", "Hit and run causing injury"},
      {"panhandler", "Aggressive panhandling"}, {"officer", "Battery on a law enforcement officer"},
      {"wrongway", "Reckless driving (wrong way)"},
  };
  for (const auto& e : k)
    if (id == e.first)
      return e.second;
  return std::string();
}

int definitionCount()
{
  return int(g_defs.size());
}

std::string callerReport(){
 const auto& d=def();
 return witness(d.id,g.title,d.kind==Kind::Assault,d.kind==Kind::Group,d.kind==Kind::Racers,g.style%2);
}
std::string callerPlace(){
 return g.place.empty()?"I'm in "+g.record.area+".":"I'm at "+g.place+", in "+g.record.area+".";
}
void liveLine(double now){
 if((g.state!=State::Pending&&g.state!=State::EnRoute)||now<g.nextLine||g.turn>=4||!radio::lineFree())return;
 auto& r=g.record;
 bool officer=!r.unit.empty();
 std::string location=g.place.empty()?r.area:g.place+", "+r.area;
 if(g.turn==0){
   if(officer)radio::patchLine(r.unit,r.unit+" to dispatch, I'm under attack in "+location+". Send me another unit, now!",true);
   else radio::say("Nine one one. Where do you need help?",true);
 }else if(g.turn==1){
   if(officer)radio::say("Copy, "+r.unit+". "+radio::callsignSpoken()+(g.state==State::Pending?", can you take that?":" is responding."),true);
   else {
     std::string report=callerReport(),place=callerPlace();
     std::string line=g.tone==2?report+" "+place:g.tone==1?"Um, "+place+" "+report:place+" "+report;
     radio::patchLine("911 CALLER",line,false,g.tone,g.style);
   }
 }else if(g.turn==2){
   if(officer){g.turn=4;return;}
   radio::say(g.tone==3?"Only speak if it's safe. Can you stay on the line?":g.tone==2?"Stay with me. Are you somewhere safe?":g.tone==1?"Keep your distance. Are you safe there?":"Okay, thank you. Can you stay on the line?",true);
 }else{
   bool alt=g.style%2;
   std::string reply=g.tone==3?(alt?"Okay. I'll be quiet.":"Yes, but I can't talk much.") :
     g.tone==2?(alt?"I'm trying! Please, how long until they get here?":"Yeah, I'm back now. Oh God, please hurry!") :
     g.tone==1?(alt?"Yeah, I'm keeping back. Is someone coming?":"I think so. I'm staying out of the way.") :
     (alt?"Sure, I'll stay on.":"Yeah, of course. Thanks.");
   int tone=g.tone==2&&!alt?1:g.tone;
   radio::patchLine("911 CALLER",reply,false,tone,g.style);
 }
 ++g.turn;g.nextLine=now+3.5;
}
void incidentDesk(ui::Items& rows){
 caseFile();
 if(g.state==State::Pending||g.state==State::EnRoute){
   rows.push_back(ui::section(g.record.unit.empty()?"911 / Caller":"Officer / "+g.record.unit));
   auto ask=[&](const char* label,bool location){
    rows.push_back(ui::action(label,"Relay a follow-up through dispatch.",[location]{
     if(g.state!=State::Pending&&g.state!=State::EnRoute)return;
     if(!g.followup.empty())return core::notify("Waiting for a reply.");
     g.followup=location?callerPlace():(!g.record.unit.empty()?"I'm under attack. I need cover now.":callerReport());
     radio::say(location?"Confirm your location for the responding unit.":"Can you tell me what happened?",true);
     g.nextLine=core::now()+2.5;
    }));
   };
   ask("Confirm location",true);ask("Ask what happened",false);
 }
 auto hot=busiest();
 rows.push_back(ui::section(hot?core::fmt("Hotspot / %s (%d)",hot->area.c_str(),activity(hot->area)):"No repeat district in last 10 calls"));
 if(cases.empty())rows.push_back(ui::section("No closed incidents yet"));
 for(auto i=cases.rbegin();i!=cases.rend();++i){
   auto r=*i;
   rows.push_back(ui::action(core::fmt("#%d  %s",r.id,r.title.c_str()),r.area+" / "+r.result,[r]{
     ui::toast("Dispatch report "+std::to_string(r.id),{r.title,r.area,r.result,
       r.unit.empty()?"911 report":"Officer "+r.unit,r.link.empty()?"No prior link":r.link},10.);
   }));
 }
}
namespace {
void driveScene(const Def&);
void beginStream(double now){
  g.streamingAt=now;
  if(core::randInt(1,100)<=45){
    for(auto i=cases.rbegin();i!=cases.rend();++i){
      if(i->seed.empty()||i->model.empty())continue;
      auto model=std::strtoull(i->model.c_str(),nullptr,10);
      if(!model||std::find(g.pedModels.begin(),g.pedModels.end(),model)==g.pedModels.end())continue;
      g.repeatModel=model;g.repeatSeed=std::strtoull(i->seed.c_str(),nullptr,10);
      g.prior=core::fmt("Prior report #%d / %s in %s",i->id,i->title.c_str(),i->area.c_str());
      break;
    }
  }

  auto add=[](auto& pool,uint64_t key){
    if(key&&std::find(pool.begin(),pool.end(),key)==pool.end()){
      pool.push_back(key);game::requestModel(key);
    }
  };
  add(g.warmPeds,g.repeatModel);
  for(auto key:g.pedModels){add(g.warmPeds,key);if(g.warmPeds.size()>=3)break;}
  if(drivers(def().kind))for(auto key:g.carModels){add(g.warmCars,key);if(g.warmCars.size()>=2)break;}
  if(def().kind==Kind::Officer){
    add(g.warmOfficers,game::modelKey(duty::officerModel().c_str()));
    add(g.warmOfficers,game::modelKey("s_m_x_vb_policeambient_00"));
  }
}
bool sceneReady(double now){
  if(now<g.nextStream)return false;
  g.nextStream=now+.15;
  auto ready=[](const auto& pool){
    std::vector<uint64_t> v;
    for(auto key:pool)if(game::patrolModelReady(key))v.push_back(key);
    return v;
  };
  auto people=ready(g.warmPeds),cars=ready(g.warmCars),officers=ready(g.warmOfficers);
  if(people.empty()||(drivers(def().kind)&&cars.empty())||(def().kind==Kind::Officer&&officers.empty())){
    for(auto* pool:{&g.warmPeds,&g.warmCars,&g.warmOfficers})
      for(auto key:*pool)if(!game::patrolModelReady(key))game::requestModel(key);
    return false;
  }
  if(people.size()<2&&g.warmPeds.size()>1&&now-g.streamingAt<.7)return false;
  if(!officers.empty())g.readyOfficer=officers.front();
  if(g.repeatModel&&!game::patrolModelReady(g.repeatModel)){g.repeatModel=g.repeatSeed=0;}
  g.pedModels=std::move(people);if(!cars.empty())g.carModels=std::move(cars);
  return true;
}
}
void tick(double now)
{
  const bool onDuty = duty::on();
  if (onDuty && !g_wasOnDuty)
    {nextPriority=now+140;nextBolo=now+65;g_nextOffer = now + 30.0;}
  g_wasOnDuty = onDuty;
  while (!g_inbox.empty())
  {
    const Inbox m = g_inbox.front();
    g_inbox.erase(g_inbox.begin());
    handleApi(m);
  }
  for (size_t i = 0; i < g_leaving.size();)
  {
    Leaving& l = g_leaving[i];
    if (game::exists(l.ped) && game::inSight(l.ped) && now - l.since < 240.0)
    {
      ++i;
      continue;
    }
    // Out of sight: taken away. Still in view after four minutes (you stayed with them): left to the game rather
    // than vanishing in front of you.
    game::unclaim(l.ped);
    if (game::exists(l.ped) && (game::inSight(l.ped) || !game::removePed(l.ped)))
      game::release(l.ped);
    g_leaving.erase(g_leaving.begin() + long(i));
  }
  if (!onDuty)
    return;
  if(!g.followup.empty()){
    if((g.state==State::Pending||g.state==State::EnRoute)&&now>=g.nextLine&&radio::lineFree()){
      bool officer=!g.record.unit.empty();
      radio::patchLine(officer?g.record.unit:"911 CALLER",g.followup,officer,g.tone,g.style);
      g.followup.clear();g.nextLine=now+4;g.turn=std::max(2,g.turn);
    }
  }else liveLine(now);

  if (g.state == State::None)
  {
    // No new calls while you are busy with a pursuit.
    // Held (10-6, or someone in custody): the next call comes a minute after the hold ends at the earliest.
    if(duty::autoCallouts&&(now>=nextPriority||now>=nextBolo)&&now<g_nextOffer&&!pursuit::active()&&!ui::isOpen()&&!holdReason()){
      if(now>=nextPriority){
        nextPriority=now+core::randInt(200,340);
        if(offer(true)){g_nextOffer=1e18;core::notify("Priority call / T to accept");return;}
      }else if(now>=nextBolo && g_nextOffer-now>20){
        nextBolo=now+240;contacts::bolo(false);
      }
    }
    if(duty::mealDue())return;
    if (holdReason() && g_nextOffer < now + 60.0)
      g_nextOffer = now + 60.0;
    if (duty::autoCallouts && now >= g_nextOffer && !pursuit::active() && !holdReason())
    {
      if (!offer())
        g_nextOffer = now + 20.0;
      else
        g_nextOffer = 1e18;
    }
    return;
  }

  if (g.state == State::Pending)
  {
    bool gone = false;
    for (const Suspect& s : g.suspects)
      gone = gone || !game::exists(s.ped) || game::dead(s.ped);
    if (gone || now - g.offeredAt > 90.0)
    {
      core::notify(gone ? "Dispatch: the call was cancelled." : "Dispatch: another unit took the call.");
      releaseAll();
      scheduleNext(now);
    }
    else if (now >= g.preview.nextUpdate && (!g.atScene || !g.preview.map || !g.preview.radar))
    {
      const auto at = focus();
      g.preview.show(at, now);
      if (!g.atScene && g_waypoint && game::dist2d(at, g_waypointAt) > 60.f)
      {
        Vector3 current{};
        if (!readWaypoint(current) || game::dist2d(current, g_waypointAt) < 65.f)
          routeToCall(at);
      }
    }
    return;
  }

  const Ped self = game::me();
  const Vector3 here = game::pos(self);
  if (g.atScene && !g.spawned)
  {
    // Accepted long ago and never gone to: another unit takes it (or no new call would ever come).
    if (g.state == State::EnRoute && g.acceptedAt > 0 && now - g.acceptedAt > 600.0)
    {
      core::notify("Dispatch: another unit has taken that call.");
      finish("Handled by another unit");
      return;
    }
    // On the way: the people appear when you're close enough for the game to have the area loaded.
    if (g_waypoint && now >= g_nextWaypoint)
      g_nextWaypoint = now + 10.0;
    float range=game::dist2d(g.scene,here);
    if(range<390.f&&g.streamingAt<0)beginStream(now);
    if(range>600.f&&g.streamingAt>=0)releaseStream();
    if(range>=(drivers(def().kind)?175.f:220.f))return;
    if(!sceneReady(now)){
      if(now-g.streamingAt>=8.0){
        core::log("callout %s: streaming timeout",def().id.c_str());
        core::notify("Dispatch: scene unavailable. Another unit is taking over.");
        finish("Handled by another unit");
      }
      return;
    }
    if(!spawnActors())
    {
      core::notify("Dispatch: the caller hung up. Nothing found at the location.");
      finish("Nothing found");
    }
    return;
  }
  for (Suspect& s : g.suspects)
  {
    if (s.resolved)
      continue;
    if (pursuit::lost(s.ped))
    {
      resolve(s, "Suspect escaped");
      continue;
    }
    if (!game::exists(s.ped))
    {
      resolve(s, "Suspect left the area");
      continue;
    }
    if (game::dead(s.ped))
    {
      game::noteCasualty(s.ped);
      resolve(s, "Suspect neutralized");
      continue;
    }
    if (contacts::inCustody(s.ped))
    {
      resolve(s, "Suspect arrested");
      continue;
    }
    if (pursuit::involves(s.ped))
    {
      game::blipRemove(s.blip); // the pursuit has its own blip
      continue;
    }
    if (!s.blip)
      s.blip = game::blipAdd(game::pos(s.ped), "blip_style_heat_vehicle",
                             game::inVehicle(s.ped) ? "blip_car" : "blip_npc_target"); // back after a chase ended
    const Vector3 at = game::pos(s.ped);
    const float d = game::dist(at, here);
    game::blipMove(s.blip, at);

    if (g.state == State::OnScene && d > 320.f && !contacts::isStopped(s.ped))
    {
      if (s.farSince == 0)
        s.farSince = now;
      else if (now - s.farSince > 15.0)
      {
        resolve(s, "Suspect escaped");
        core::notify("Dispatch: we lost the suspect.");
        continue;
      }
    }
    else
      s.farSince = 0;

    if (s.act == Act::Fight && now >= s.nextAim)
    {
      s.nextAim = now + 1.5;
      const bool aimed = game::aimedAt() == s.ped && d < 18.f;
      if (aimed && core::chance(0.25f))
        surrender(s);
    }
  }

  // The waypoint follows a scene that moves (a driver on the road).
  if (g.state == State::EnRoute && g_waypoint && now >= g_nextWaypoint)
  {
    g_nextWaypoint = now + 10.0;
    const Vector3 at = focus();
    if (game::dist2d(at, g_waypointAt) > 60.f)
    {
      g_waypointAt = at;
      game::setWaypoint(at);
    }
  }
  const Kind kind=def().kind;
  if(g.drivePending&&g.state==State::EnRoute&&focusDistance()<=115.f){
    g.drivePending=false;
    bool free=!g.suspects.empty();
    for(const auto& actor:g.suspects)if(actor.resolved||!game::exists(actor.ped)||game::dead(actor.ped)||
      pursuit::involves(actor.ped)||contacts::isStopped(actor.ped)||contacts::inCustody(actor.ped))free=false;
    if(free)driveScene(def());
  }
  const bool conflict=kind==Kind::Assault || kind==Kind::Officer || kind==Kind::Group;
  if(g.state==State::EnRoute && conflict && !g.clash && !g.suspects.empty() && focusDistance()<58.f){
    bool ready=kind==Kind::Group?g.suspects.size()>1:
      game::exists(g.victim)&&!game::dead(g.victim)&&!contacts::known(g.victim);
    for(auto& actor:g.suspects)
      if(actor.resolved||!game::exists(actor.ped)||game::dead(actor.ped)||contacts::isStopped(actor.ped)||pursuit::involves(actor.ped))ready=false;
    if(ready){
      g.clash=true;g.clashAt=now;beginClash(def());
      core::log("callout %s: confrontation started at %.1f m", def().id.c_str(),focusDistance());
    }
  }
  const float sceneRange=drivers(kind)?75.f:conflict&&g.clash&&now-g.clashAt<6.0?14.f:conflict?32.f:40.f;
  if (g.state == State::EnRoute && focusDistance() < sceneRange)
  {
    g.state = State::OnScene;
    g.onSceneAt = now;
    if(now>=g.acceptedAt){totalResponse+=now-g.acceptedAt;++arrivals;}
    dropWaypoint();
    core::log("callout on scene: %s", g.title.c_str());
    radio::chirp();
    radio::say(core::fmt("Copy %s, on scene at %s.", radio::callsignSpoken().c_str(), radio::district(focus()).c_str()));
    {
      const Vector3 at = focus();
      emit("lpdfr.callout.on_scene", core::fmt("{\"id\":%s,\"title\":%s,\"x\":%.1f,\"y\":%.1f,\"z\":%.1f,\"suspects\":%d}",
                                               jsonText(def().id).c_str(), jsonText(g.title).c_str(), at.x, at.y, at.z,
                                               int(g.suspects.size())));
    }
    if (!g.onScene.empty())
      core::notify("%s", g.onScene.c_str());
    // The fight stops when you arrive: everyone reacts to you instead.
    for (Suspect& s : g.suspects)
      if (!s.resolved && !pursuit::involves(s.ped) && !contacts::isStopped(s.ped))
        act(s, roll(def()));
    if(conflict&&!g.clash&&!g.suspects.empty()){
      core::notify("Check the marked subject. The reported confrontation is no longer in progress.");
    }
    if(g.statement && game::exists(g.victim) && !game::dead(g.victim)){
      core::notify("Approach the green WITNESS marker for a statement.");
      if(!contacts::known(g.victim))game::standStill(g.victim,45000);
    }
    else if (game::exists(g.victim) && !game::dead(g.victim) && !game::isCop(g.victim))
    {
      game::ignoreWorld(g.victim, false);
      game::clearTasks(g.victim, false);
    }
  }

  if(g.state==State::OnScene && !ui::isOpen()){
    bool foot=!game::inVehicle(self);
    bool safe=true;
    for(const auto& actor:g.suspects)
      if(!actor.resolved&&(actor.act==Act::Fight||actor.act==Act::Flee||pursuit::involves(actor.ped)))safe=false;
    bool support=game::exists(g.victim)&&!game::dead(g.victim)&&!contacts::inCustody(g.victim);
    if(g.statement&&support&&!g.heard){
      float range=game::distTo(g.victim);
      bool free=!contacts::known(g.victim)&&!game::fleeing(g.victim)&&!game::inVehicle(g.victim);
      if(g.walking&&(!free||!foot||!safe||range<4.f||range>22.f||now>=g.walkUntil)){
        g.walking=false;
        if(free){game::standStill(g.victim,25000);}
      }
      if(free&&foot&&safe&&!g.approached&&range>6.f&&range<17.f){
        g.approached=true;g.walkUntil=now+6;
        g.walking=game::goTo(g.victim,self,3.5f,1.25f);
      }
      if(foot&&free&&range<8.f&&radio::lineFree()){
        g.heard=true;g.walking=false;g.nextReply=now+4.5;
        game::turnToFace(g.victim,self);game::standStill(g.victim,30000);
        radio::pedSay(g.victim,g.statement,true);
        core::log("callout %s: witness statement delivered",def().id.c_str());
      }
    }
    if(!g.warning&&now-g.onSceneAt>=2.5&&!g.greeted){
      g.warning=true;
      if(kind==Kind::Single&&!support&&testimony(def().id))
        core::notify("Caller statement: %s",testimony(def().id));
      else if(conflict&&!safe&&support&&radio::lineFree())
        radio::pedSay(g.victim,kind==Kind::Officer?"Officer! I need cover over here!":"Officer! Please help me!",true);
      else if(safe)core::notify("Face the marked person and press %s to speak.",input::prompt(input::Action::Interact).c_str());
    }
    if(!g.greeted&&foot&&safe&&(!g.walking||!support)&&now>g.nextReply&&now-g.onSceneAt>1.0&&radio::lineFree()){
      for(const auto& actor:g.suspects){
        auto p=actor.ped;
        if(actor.resolved||actor.act!=Act::Comply||!game::exists(p)||game::dead(p)||
           contacts::inCustody(p)||contacts::isStopped(p)||game::distTo(p)>8.f||game::fleeing(p))continue;
        auto& id=def().id;
        const char* line=id=="ls13_threat_at_a_payment_dispute"?"I wanted my refund. I never said I'd hurt anyone.":
          id=="ls03_patient_at_the_wrong_stop"?"I can't find the clinic. Can you help me?":
          id=="cw04"?"I can describe what's in the wallet. Just let me explain.":
          id=="cw05"?"The landlord gave me that key. I didn't know it didn't fit.":
          id=="ls01_charity_collector_check"?"I was told this was a real fundraiser.":
          id=="watch02"?"I was looking for my car. They all look the same.":
          id=="crisis"?"Can you give me a little space, please?":
          kind==Kind::Group?"Ask the others. I wasn't the one who started this.":
          kind==Kind::Assault?"I'll stay here. Let me tell you what happened.":
          kind==Kind::Officer?"I'm done. I'm not going to fight you.":
          g.heard?"Hold on, officer. You haven't heard my side of this.":nullptr;
        g.greeted=true;
        if(!game::inVehicle(p)){
          game::turnToFace(p,self);game::standStill(p,25000);
        }
        if(line)radio::pedSay(p,line,true);
        else radio::react(p,game::inVehicle(p)?radio::Line::PulledOver:radio::Line::Stopped);
        core::notify("Press %s facing the subject to continue.",input::prompt(input::Action::Interact).c_str());
        core::log("callout %s: subject responded",id.c_str());
        break;
      }
    }
  }
  fireEvents(now);
  if (g.state == State::None)
    return; // a twist ended the call
  bool all = true;
  for (const Suspect& s : g.suspects)
    all = all && s.resolved;
  if (all)
    complete();
}

int offerSeconds(){
  return g.state==State::Pending?std::max(0,int(90.999-(core::now()-g.offeredAt))):0;
}
bool pending()
{
  return g.state == State::Pending;
}

bool active()
{
  return g.state == State::EnRoute || g.state == State::OnScene;
}

void request()
{
  if (!duty::on())
    return core::notify("Go on duty first.");
  if (g.state != State::None)
    return core::notify("You already have a call.");
  if (const char* why = holdReason())
    return core::notify("Dispatch: no calls while %s.", why);
  if (!offer())
    core::notify("Dispatch: nothing to report close you. Try a busier area.");
}

namespace
{
// The drivers do what the call says: asleep at the wheel stopped in the lane, the wrong way or weaving through
// traffic, a drunk drifting along slowly, a getaway at full speed, racers one right behind the other.
void driveScene(const Def& d)
{
  constexpr uint64_t kFollow = 0xF9D91C4903ABA560ull; // TASK_VEHICLE_FOLLOW (driver, car, target, speed, style, gap, ?)
  constexpr uint64_t kAbility = 0xFBD03A3C4E6A0057ull; // SET_DRIVER_ABILITY
  const bool flees = d.flee > d.comply;
  for (size_t i = 0; i < g.suspects.size(); ++i)
  {
    const Ped p = g.suspects[i].ped;
    if (!game::inVehicle(p))
      continue;
    const Vehicle car = game::vehicleOf(p);
    if (d.id == "asleep")
    {
      game::haltVehicle(car, p); // stopped in the lane, as the callers said
      continue;
    }
    if (d.kind == Kind::Racers || flees)
      game::ignoreWorld(p, true);
    if (d.kind == Kind::Racers)
    {
      // The first sets off, the others stay on its tail (two separate wanders went separate ways). Without the
      // follow task they all rush off the same way they face.
      const Ped lead = g.suspects[0].ped;
      if (i > 0 && game::inVehicle(lead) && game::has(kFollow))
        TASK::TASK_VEHICLE_FOLLOW(p, car, game::vehicleOf(lead), 32.f, Hash(game::drive::kRushed), 8, FALSE);
      else
        game::driveWander(p, car, 30.f, game::drive::kRushed);
    }
    else if (flees)
      game::driveWander(p, car, 30.f, game::drive::kRushed);
    else if (d.id == "wrongway" || d.id == "reckless" || d.id=="watch08" || d.id=="ls34_wrong_turn_at_roadworks")
      game::driveWander(p, car, 24.f, game::drive::kReckless); // oncoming lanes, never stopping for anyone
    else if (d.drunk || d.id=="ls27_phone_at_the_wheel")
    {
      // Drifting across lanes at a crawl: a poor driver who doesn't keep to the rules of the road.
      if (game::has(kAbility))
        PED::SET_DRIVER_ABILITY(p, 0.05f);
      game::driveWander(p, car, 11.f, game::drive::kReckless);
    }
    else
      game::driveWander(p, car, 14.f, game::drive::kNormal);
  }
}

// The suspects get their blips and weapons, and whatever was going on starts (a fight, a getaway).
void startScene()
{
  const Def& d = def();
  if(!g.suspects.empty()&&game::exists(g.suspects[0].ped)){
    auto p=g.suspects[0].ped;
    auto model=game::model(p);
    if(g.repeatSeed&&model==g.repeatModel){
      persona::linkCase(p,g.repeatSeed);
      g.record.link=g.prior;
      for(auto& old:cases)if(old.seed==std::to_string(g.repeatSeed))old.seed.clear();
      caseFile(true);
      core::notify("Possible repeat suspect / %s",g.prior.c_str());
      radio::say("Possible match to an earlier incident. Verify identification. "+g.prior,true);
    }
    g.record.model=std::to_string(model);
    g.record.seed=std::to_string(persona::caseSeed(p));
  }
  for (size_t i = 0; i < g.suspects.size(); ++i)
  {
    Suspect& s = g.suspects[i];
    s.blip = game::blipAdd(game::pos(s.ped), "blip_style_heat_vehicle", drivers(d.kind) ? "blip_car" : "blip_npc_target");
    contacts::addSuspect(s.ped);
    if (d.armed > 0 && core::randInt(0, 99) < d.armed)
    {
      game::armBasic(s.ped);
      persona::Override o;
      o.armed = 1;
      persona::setOverride(s.ped, o);
    }
  }
  if(drivers(d.kind)){
    g.drivePending=g.atScene&&focusDistance()>115.f;
    if(!g.drivePending)driveScene(d);
  }
  if(g.atScene&&!g.suspects.empty()&&(d.kind==Kind::Assault||d.kind==Kind::Group||d.kind==Kind::Officer)){
    for(size_t i=0;i<g.suspects.size();++i){
      auto who=g.suspects[i].ped;
      auto other=d.kind==Kind::Group?g.suspects[(i+1)%g.suspects.size()].ped:g.victim;
      if(game::exists(other)&&who!=other){
        game::standStill(who,60000);game::turnToFace(who,other);
      }
    }
    if(game::exists(g.victim)){
      game::standStill(g.victim,60000);game::turnToFace(g.victim,g.suspects[0].ped);
    }
  }
}
void beginClash(const Def& d)
{
  if (d.kind == Kind::Assault && game::exists(g.victim))
  {
    game::ignoreWorld(g.suspects[0].ped, true);
    game::fight(g.suspects[0].ped, g.victim);
    persona::conduct(g.suspects[0].ped).attacked = true;
  }
  else if (d.kind == Kind::Group && g.suspects.size() > 1)
    for (size_t i = 0; i < g.suspects.size(); ++i)
    {
      game::ignoreWorld(g.suspects[i].ped, true);
      game::fight(g.suspects[i].ped, g.suspects[(i + 1) % g.suspects.size()].ped);
      persona::conduct(g.suspects[i].ped).attacked = true;
    }
  else if (d.kind == Kind::Officer && game::exists(g.victim))
  {
    game::ignoreWorld(g.suspects[0].ped, true);
    game::fight(g.suspects[0].ped, g.victim);
    persona::conduct(g.suspects[0].ped).fought = true;
  }

}

// You're close to the scene: the people of the call are made there.
bool validSpacing(float gap,float dz,float minGap,float maxGap){
 return gap>=minGap&&gap<=maxGap&&std::fabs(dz)<=2.8f;
}
bool spawnActors()
{
  const Def& d = def();
  const Vector3 node = g.scene;
  const float h = g.sceneHeading;
  bool firstActor=true;
  auto actorModel=[&]()->uint64_t{
    bool first=firstActor;firstActor=false;
    return first&&g.repeatModel?g.repeatModel:anyOf(g.pedModels);
  };
  auto scenePed=[](uint64_t model,Vector3 at,float heading){
    Ped p{};
    if(game::patrolModelReady(model))game::createPed(model,at,heading,&p);
    return p;
  };
  std::vector<Vector3> taken;
  auto position=[&](bool witness,Vector3& spot){
    auto anchor=taken.empty()?node:taken.front();
    const float heading=h*.017453293f+float(taken.size())*2.40f;
    for(int attempt=0;attempt<12;attempt++){
      float angle=heading+attempt*2.4f;
      float radius=taken.empty()?(attempt==0?0.f:6.f):(witness?8.f:4.5f)+float(attempt%4)*1.6f;
      auto probe=game::vec(anchor.x+radius*std::cos(angle),anchor.y+radius*std::sin(angle),anchor.z);
      if(!fleet::footSpot(probe,&spot))continue;
      if(!validSpacing(game::dist2d(spot,anchor),spot.z-anchor.z,taken.empty()?0.f:witness?6.f:3.5f,taken.empty()?26.f:witness?17.f:13.f))continue;
      bool clear=true;
      for(auto p:taken)if(game::dist2d(spot,p)<(witness?5.f:3.5f))clear=false;
      if(!clear)continue;
      taken.push_back(spot);return true;
    }
    return false;
  };
  auto onFoot = [&]() {
    Vector3 spot;
    if(!position(false,spot)){
      if(!taken.empty()){if(position(true,spot))return scenePed(actorModel(),spot,h);return Ped{};}
      spot=node;taken.push_back(spot);
    }
    return scenePed(actorModel(), spot, core::randFloat(0.f, 360.f));
  };
  auto driver = [&](float along) {
    const float a = h * 0.0174533f;
    // Along the road (heading 0 north, anticlockwise): forward is (-sin, cos).
    const Vector3 at = game::vec(node.x - std::sin(a) * along, node.y + std::cos(a) * along, node.z + 0.5f);
    Vehicle car;
    const uint64_t cm = anyOf(g.carModels);
    if (!cm || !game::patrolModelReady(cm))
      return Ped{};
    game::createVehicle(cm, at, h, &car);
    if (!game::exists(car))
      return Ped{};
    Ped p = scenePed(actorModel(), game::offset(car, -2.f, 0.f, 0.f), h);
    if (!game::exists(p))
    {
      game::removeVehicle(car);
      return Ped{};
    }
    game::seatIn(p, car, -1);
    game::keep(car);
    return p; // how they drive is the call's (startScene)
  };
  switch (d.kind)
  {
  case Kind::Single:
  {
    const int n = d.minSuspects ? core::randInt(d.minSuspects, d.maxSuspects) : 1;
    for (int i = 0; i < n; ++i)
      g.suspects.push_back({onFoot()});
    break;
  }
  case Kind::Assault:
    g.suspects.push_back({onFoot()});
    g.victim = onFoot();
    break;
  case Kind::Group:
  {
    const int n = d.minSuspects ? std::max(2, core::randInt(d.minSuspects, d.maxSuspects)) : core::randInt(2, 3);
    for (int i = 0; i < n; ++i)
      g.suspects.push_back({onFoot()});
    break;
  }
  case Kind::Driver:
    g.suspects.push_back({driver(0.f)});
    break;
  case Kind::Racers:
    g.suspects.push_back({driver(22.f)}); // the one in front leads, the other follows
    g.suspects.push_back({driver(0.f)});
    break;
  case Kind::Officer:
  {
    g.suspects.push_back({onFoot()});
    Vector3 spot = node;
    if(!position(false,spot)){
      core::log("callout %s: no clear officer position, try wider placement",d.id.c_str());
      if(!position(true,spot))break;
    }
    g.victim = scenePed(g.readyOfficer,spot,0.f);
    if (game::exists(g.victim))
    {
      // Armed to defend themselves, but a poor shot: with a full loadout and the game's aim they killed the
      // suspect before you got there.
      game::armBasic(g.victim);
      game::setAccuracy(g.victim, 8);
      g.victimMade = true;
    }
    break;
  }
  }
  g.suspects.erase(std::remove_if(g.suspects.begin(), g.suspects.end(),
                                  [](const Suspect& s) { return !game::exists(s.ped); }),
                   g.suspects.end());
  for (Suspect& s : g.suspects)
    if (game::inVehicle(s.ped))
      s.car = game::vehicleOf(s.ped); // made (and kept) for them: let go when the call ends
  // People on foot doing something until you arrive (made with no task, they stood frozen): a few together face
  // each other and talk, an armed one stands their ground, anyone else walks about.
  if (d.kind == Kind::Single)
    for (size_t i = 0; i < g.suspects.size(); ++i)
    {
      const Ped p = g.suspects[i].ped;
      if (g.suspects.size() > 1)
      {
        game::turnToFace(p, g.suspects[(i + 1) % g.suspects.size()].ped);
        game::standStill(p, 60000);
      }
      else if (d.armed >= 50)
        game::standStill(p, 60000);
      else
        game::wander(p);
    }
  if(d.kind==Kind::Single && !g.suspects.empty()){
    if(const char* line=testimony(d.id)){
      auto subject=g.suspects.front().ped;
      Vector3 spot;
      if(position(true,spot)){
        uint64_t model=anyOf(g.pedModels);
        if(g.pedModels.size()>1&&model==game::model(subject))
          model=g.pedModels.front()==model?g.pedModels.back():g.pedModels.front();
        g.victim=scenePed(model,spot,h);
      }
      if(!game::exists(g.victim)){
        core::log("callout %s: no separate witness position, using caller report",d.id.c_str());
      }
      if(game::exists(g.victim)){
        g.statement=line;
        game::clearTasks(subject,false);
        game::standStill(subject,60000);
        game::standStill(g.victim,60000);
        game::turnToFace(subject,g.victim);
        game::turnToFace(g.victim,subject);
      }
    }
  }
  if (d.kind == Kind::Assault && game::exists(g.victim) && !g.suspects.empty())
    game::turnToFace(g.victim, g.suspects[0].ped);
  releaseStream();
  g.spawned = true;
  game::blipRemove(g.sceneBlip);
  if (g.suspects.empty())
    return false;
  prepare(g, d);
  startScene();
  core::log("callout scene %s: %d suspects, supporting actor %d",d.id.c_str(),int(g.suspects.size()),int(game::exists(g.victim)));
  return true;
}
}

void accept()
{
  if (g.state != State::Pending)
    return;
  g.preview.clear();
  g.state = State::EnRoute;
  g.acceptedAt = core::now();
  const Def& d = def();
  if (g.atScene)
    g.sceneBlip = game::blipAdd(g.scene, "blip_style_heat_vehicle", "blip_npc_target");
  else
    startScene();
  core::notify("Responding%s: %s. %s", d.code == 3 ? " Code 3" : "", g.title.c_str(), g.details.c_str());
  routeToCall(focus());
  core::log("callout GPS: accepted %s, en route", d.id.c_str());
  for(auto i=cases.rbegin();i!=cases.rend();++i)if(i->area==g.record.area){
    core::notify("Dispatch log / Previous in %s: #%d %s - %s",i->area.c_str(),i->id,i->title.c_str(),i->result.c_str());break;
  }
  radio::chirp();
  radio::say(core::fmt("Copy %s, show you en route%s.", radio::callsignSpoken().c_str(), d.code == 3 ? ", code three" : ""));
  emit("lpdfr.callout.accepted", core::fmt("{\"id\":%s,\"title\":%s}", jsonText(d.id).c_str(), jsonText(g.title).c_str()));
  ui::close();
}

void decline()
{
  if (g.state != State::Pending)
    return;
  core::notify("Dispatch: understood, call reassigned.");
  radio::say("Copy, call reassigned.");
  releaseAll();
  scheduleNext(core::now());
}

void finish(const char* how)
{
  if (g.state == State::None)
    return;
  // A call nobody dealt with (another unit took it, nothing was found) isn't one you handled: no code four, not
  // counted.
  const bool unhandled = strcmp(how, "Handled by another unit") == 0 || strcmp(how, "Nothing found") == 0;
  const bool counted = (g.state == State::EnRoute || g.state == State::OnScene) && !unhandled;
  core::notify("Callout over (%s): %s.", g.title.c_str(), how);
  emit("lpdfr.callout.ended", core::fmt("{\"id\":%s,\"title\":%s,\"outcome\":%s}", jsonText(def().id).c_str(),
                                        jsonText(g.title).c_str(), jsonText(how).c_str()));
  if (counted)
    radio::say(core::fmt("Copy %s, code four, back in service.", radio::callsignSpoken().c_str()));
  else if (unhandled)
    radio::say(core::fmt("%s, disregard, that call is closed.", radio::callsignSpoken().c_str()));
  if(g.state==State::EnRoute || g.state==State::OnScene){
    if(deskHistory.size()>=20)deskHistory.erase(deskHistory.begin());
    deskHistory.push_back({g.title,how,g.state==State::OnScene?int(std::max(0.0,g.onSceneAt-g.acceptedAt)+0.5):-1});
  }
  if(counted&&g.record.id){
    auto r=g.record;
    r.result=how;
    const char* result=g.suspects.empty()?nullptr:g.suspects[0].outcome;
    if(!result||(strcmp(result,"Suspect escaped")&&strcmp(result,"Suspect left the area")))r.seed.clear();
    if(result&&r.result!=result)r.result+=" / "+std::string(result);
    append(r);caseFile(true);
  }
  if (counted && strcmp(how, "Code 4") != 0)
    duty::countCallout();
  releaseAll();
  scheduleNext(core::now());
}

void released(const Ped& p)
{
  for (Suspect& s : g.suspects)
    if (s.ped == p && !s.resolved && (g.state == State::EnRoute || g.state == State::OnScene))
      resolve(s, "Subject released");
}

void clear()
{
  releaseAll();
}

bool demandSurrender(const Ped& p)
{
  for (Suspect& s : g.suspects)
    if (s.ped == p && !s.resolved && s.act == Act::Fight)
    {
      const persona::Record r = persona::of(p);
      float pct = 0.6f - (r.armed ? 0.2f : 0.f) - (r.attitude == 2 ? 0.1f : 0.f);
      if (!core::chance(std::max(0.1f, pct)))
        return false;
      surrender(s);
      return true;
    }
  return false;
}

std::vector<Person> people()
{
  std::vector<Person> out;
  if (!(g.state == State::OnScene || (g.state == State::EnRoute && g.spawned)))
    return out;
  const bool officerCall = def().kind == Kind::Officer;
  for (const Suspect& s : g.suspects)
  {
    if (s.resolved || !game::exists(s.ped) || game::dead(s.ped) || contacts::inCustody(s.ped))
      continue;
    Person p{s.ped, "SUSPECT", contacts::known(s.ped) ? contacts::status(s.ped) : "Talk to them", ui::kAmber};
    if (s.act == Act::Fight)
      p.tag = "HOSTILE", p.sub = "Fighting", p.accent = ui::kRed;
    else if (s.act == Act::Flee || pursuit::involves(s.ped))
      p.tag = "FLEEING", p.sub = "Stop them", p.accent = ui::kRed;
    out.push_back(p);
  }
  if (game::exists(g.victim) && !game::dead(g.victim) && !contacts::inCustody(g.victim))
    out.push_back({g.victim, officerCall ? "OFFICER" : g.statement?"WITNESS":"VICTIM",
                   contacts::known(g.victim) ? contacts::status(g.victim) : (officerCall ? "Needs help" : g.statement?(g.heard?"Statement taken":"Approach to hear statement"):"Talk to them"),
                   officerCall ? ui::kBlue : ui::kGreen});
  return out;
}

std::vector<Ped> hostiles()
{
  std::vector<Ped> out;
  if (!active())
    return out;
  for (const Suspect& s : g.suspects)
    if (!s.resolved && s.act == Act::Fight && game::exists(s.ped) && !game::dead(s.ped) &&
        !contacts::inCustody(s.ped))
      out.push_back(s.ped);
  return out;
}

void setBusy(bool busy)
{
  if (g_busy == busy)
    return;
  g_busy = busy;
  radio::chirp();
  if (busy)
  {
    core::notify("10-6: you're busy. Dispatch holds your calls until you go 10-8.");
    radio::say(core::fmt("%s, ten six.", radio::callsignSpoken().c_str()));
    radio::later(2.5, [] { radio::say(core::fmt("Copy %s, ten six.", radio::callsignSpoken().c_str())); });
  }
  else
  {
    core::notify("10-8: back in service. Calls resume.");
    radio::say(core::fmt("%s, ten eight.", radio::callsignSpoken().c_str()));
    radio::later(2.5, [] { radio::say(core::fmt("Copy %s, ten eight, back in service.", radio::callsignSpoken().c_str())); });
    scheduleNext(core::now());
  }
}

bool busy()
{
  return g_busy;
}

void requestCall(const std::string& id);

void addRows(ui::Items& items)
{
  // Your status first: 10-6 (busy, no calls) or 10-8 (available).
  items.push_back(ui::section("Status"));
  if (g_busy)
    items.push_back(ui::colored(ui::action("10-8: back in service", "You're 10-6. Tell dispatch you're available for calls again.",
                                           [] { setBusy(false); }),
                                ui::kGreen));
  else
    items.push_back(ui::action("10-6: busy, hold my calls", "Dispatch sends you no callouts until you go 10-8.",
                               [] { setBusy(true); }));

  if (g.state == State::Pending)
  {
    items.push_back(ui::section("Dispatch"));
    items.push_back(ui::colored(ui::action(core::fmt("Respond: %s", g.title.c_str()), g.details, [] {
                                  accept();
                                }),
                                ui::kAmber));
    items.push_back(ui::action("Decline the call", "Let another unit take it.", [] {
      decline();
    }));
    return;
  }
  if (active())
  {
    items.push_back(ui::section("Current call"));
    if (g.state == State::EnRoute)
      items.push_back(ui::action("Restore call GPS", "Set the route to the current scene or suspect.", [] {
        if (g.state == State::EnRoute)
        {
          routeToCall(focus());
          core::notify("GPS restored: %s", g.title.c_str());
          ui::close();
        }
      }));
    items.push_back(ui::info(
        g.title,
        [] {
          return core::fmt("%s  %.0f m", g.state == State::OnScene ? "on scene" : "en route", focusDistance());
        },
        g.details));
    items.push_back(ui::action("Code 4: end the call", "End this callout now.", [] {
      finish("Code 4");
    }));
    return;
  }
  items.push_back(ui::action("Request a callout", "Ask dispatch for a call close you.", [] {
    request();
  }));
  items.push_back(ui::link("Choose a callout...", "Pick the call you want and dispatch sends it to you.", [] {
    ui::push({"Choose a callout", [](ui::Items& list) {
                // Every call that can be given (callouts.ini, packs and the built-in ones), A to Z.
                std::vector<std::pair<std::string, int>> calls;
                for (int i = 0; i < int(g_defs.size()); ++i)
                  if (usable(g_defs[size_t(i)]))
                  {
                    const std::string& t = g_defs[size_t(i)].title;
                    calls.push_back({trim(t.substr(0, t.find('|'))), i});
                  }
                std::sort(calls.begin(), calls.end());
                list.push_back(ui::section(core::fmt("%d calls", int(calls.size()))));
                for (const auto& c : calls)
                {
                  const Def& d = g_defs[size_t(c.second)];
                  const std::string details = trim(d.details.substr(0, d.details.find('|')));
                  const std::string id = d.id;
                  list.push_back(ui::action(c.first + (d.code == 3 ? "  (Code 3)" : ""),
                                            details.empty() ? "Dispatch sends you this call." : details, [id] {
                                              requestCall(id);
                                            }));
                }
              }});
  }));
}

void requestCall(const std::string& id)
{
  if (!duty::on())
    return core::notify("Go on duty first.");
  if (g.state != State::None)
    return core::notify("You already have a call. End it first (Code 4).");
  const int at = indexOf(id);
  if (at < 0)
    return core::notify("That call is no longer in the list.");
  if (!offerIndex(at))
    return core::notify("Dispatch: no place for that call around here. Try again, or somewhere busier.");
  g_nextOffer = 1e18; // as with any offered call, the next one is timed once this one ends
  ui::close();
}

int status(std::string* title, float* distance, std::string* where, bool* code3)
{
  if (g.state == State::None || !(g.state == State::Pending || active()))
    return 0;
  *title = g.title;
  *distance = focusDistance();
  *where = radio::district(focus());
  *code3 = def().code == 3;
  return g.state == State::Pending ? 1 : g.state == State::OnScene ? 3 : 2;
}

std::string hudLine(uint32_t* color)
{
  if (g.state == State::Pending)
  {
    *color = ui::kAmber;
    return core::fmt("DISPATCH: %s  %.0f m  (%s to respond)", g.title.c_str(), focusDistance(),
                     input::prompt(input::Action::Radio).c_str());
  }
  if (active())
  {
    *color = g.state == State::OnScene ? ui::kRed : ui::kWhite;
    return core::fmt("%s%s  %s  %.0f m", def().code == 3 ? "CODE 3  " : "", g.title.c_str(),
                     g.state == State::OnScene ? "ON SCENE" : "EN ROUTE", focusDistance());
  }
  if (g_busy && duty::on())
  {
    *color = ui::kGrey;
    return "10-6  BUSY: no calls";
  }
  return std::string();
}
}
