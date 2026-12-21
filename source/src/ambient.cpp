// Crimes on patrol: between calls, now and then something happens near you that nobody called in. A car flies
// past or weaves through a red light, a fight breaks out on the sidewalk, someone snatches a bag and runs, a
// driver is pulled out of their car. You see it (a notice and a blip) and decide what to do: the stop, the
// chase and the arrest are the mod's own. Made from people and cars already around you, nothing appears.
//
// lpdfr.ini: patrol_events=0 turns them off; patrol_event_minutes=N roughly how often (default 4).
#include "police.h"
#include "realism.h"
#include "radio.h"

#include <algorithm>
#include <random>

namespace ambient
{
bool enabled = true;
int minutes = 4;

namespace
{
enum class Kind
{
  None,
  Speeder,
  Drunk,
  Fight,
  Snatch,
  Carjack, Directions, Property
};

struct Event
{
  Kind kind = Kind::None;
  Ped suspect, victim;
  Vehicle car;
  int blip = 0;
  double startedAt = 0, nextTask = 0, phaseUntil = 0;
  int phase = 0, variant=0;
};
Event g_ev;
double g_next = 0;

bool candidate(const Ped& p)
{
  return game::isPed(p) && !game::dead(p) && !game::isPlayer(p) && game::isHuman(p) && !game::isCop(p) &&
         !contacts::known(p) && !pursuit::involves(p) && !pursuit::lost(p) && !game::claimed(p);
}

// Somewhere you can see it: in front of the camera if possible.
bool inView(const Entity& e)
{
  float x = 0, y = 0;
  return game::screenPos(game::pos(e), &x, &y) && x > 0.05f && x < 0.95f && y > 0.05f && y < 0.95f;
}

std::vector<Ped> footPeople(float lo, float hi)
{
  std::vector<Ped> out;
  for (const Ped& p : game::nearbyPeds(hi, 64))
    if (candidate(p) && !game::inVehicle(p) && game::distTo(p) >= lo)
      out.push_back(p);
  std::stable_sort(out.begin(), out.end(), [](const Ped& a, const Ped& b) { return inView(a) && !inView(b); });
  return out;
}

std::vector<Ped> drivers(float lo, float hi)
{
  std::vector<Ped> out;
  const Vehicle mine = game::myVehicle();
  for (const Vehicle& v : game::nearbyVehicles(hi, 48))
  {
    const Ped d = game::driverOf(v);
    if (v != mine && candidate(d) && game::distTo(v) >= lo && elights::lightBar(v) != 1)
      out.push_back(d);
  }
  std::stable_sort(out.begin(), out.end(), [](const Ped& a, const Ped& b) { return inView(a) && !inView(b); });
  return out;
}

void say(const char* title, const std::string& line)
{
  radio::chirp();
  ui::toast(title, {line}, 9.0);
  core::log("patrol event: %s", line.c_str());
}

void end(const char* why)
{
  if (g_ev.kind == Kind::None)
    return;
  core::log("patrol event over: %s", why);
  game::blipRemove(g_ev.blip);
  for (const Ped& p : {g_ev.suspect, g_ev.victim})
    if (p.valid())
      game::unclaim(p); // even if the game deleted them: no stale claim left behind
  if(g_ev.kind==Kind::Directions||g_ev.kind==Kind::Property){
    const Ped p=g_ev.suspect;
    if(game::exists(p)&&!game::dead(p)&&!game::inVehicle(p)&&!game::fleeing(p)&&!contacts::known(p)&&!pursuit::involves(p))
      game::wander(p);
    if(game::exists(p)&&!contacts::known(p)&&!pursuit::involves(p))game::release(p);
    g_ev=Event{};g_next=core::now()+double(minutes)*60.0*core::randFloat(.7f,1.4f);return;
  }
  // A fighter you never dealt with goes back to being anyone (not a suspect, not deaf to the world).
  const Ped s = g_ev.suspect;
  if (game::exists(s) && !contacts::isStopped(s) && !contacts::inCustody(s) && !pursuit::involves(s))
  {
    if (contacts::isSuspect(s))
      contacts::dropSuspect(s);
    game::ignoreWorld(s, false);
    // Calmed down: out of the fight, or the speeder back to normal driving.
    game::clearTasks(s, false);
    if (game::inVehicle(s))
      game::driveWander(s, game::vehicleOf(s), 14.f, game::drive::kNormal);
    else
      game::wander(s);
  }
  g_ev = Event{};
  g_next = core::now() + double(minutes) * 60.0 * core::randFloat(0.7f, 1.4f);
}

void markSuspect(const Ped& p, const char* charge)
{
  if (charge && *charge)
    persona::conduct(p).extra.push_back(charge);
  game::claim(p);
  g_ev.blip = game::blipAdd(game::pos(p), "blip_style_heat_vehicle", game::inVehicle(p) ? "blip_car" : "blip_npc_target");
}

bool publicAssist(Kind kind){
 for(const Ped& p:footPeople(9.f,52.f)){
   if(!game::exists(p)||game::speed(p)>2.f||game::armed(p)||game::fleeing(p)||game::inScenario(p) ||
       ENTITY::IS_ENTITY_A_MISSION_ENTITY(p))continue;
   g_ev.kind=kind;g_ev.suspect=p;g_ev.startedAt=core::now();g_ev.variant=core::randInt(0,1);
   game::claim(p);
   game::keep(p);
   game::standStill(p,120000);
   g_ev.blip=game::blipAdd(game::pos(p),"blip_style_friendly","blip_npc_target");
   rp::send(kind==Kind::Directions?18:19,true);
   core::notify("Follow CALLER. Walk within 4 m to hear their request.");
   return true;
 }
 return false;
}
bool assisting(){return g_ev.kind==Kind::Directions||g_ev.kind==Kind::Property;}
bool startSpeeder(bool drunk)
{
  for (const Ped& d : drivers(35.f, 140.f))
  {
    const Vehicle v = game::vehicleOf(d);
    if (!game::exists(v))
      continue;
    g_ev.kind = drunk ? Kind::Drunk : Kind::Speeder;
    g_ev.suspect = d;
    g_ev.car = v;
    persona::Override o;
    if (drunk || core::chance(0.25f))
      o.bac = core::randFloat(0.09f, 0.19f);
    persona::setOverride(d, o);
    markSuspect(d, nullptr);
    if (drunk)
    {
      game::driveWander(d, v, 14.f, game::drive::kReckless); // slow, through red lights
      say("On patrol: Possible drunk driver", "A car ahead is weaving between lanes and just ran a red light. Possible drunk driver: pull "
                       "it over.");
    }
    else
    {
      game::driveWander(d, v, 36.f, game::drive::kRushed);
      say("On patrol: Speeding car", "A car just flew past well over the limit, passing on the wrong side. Pull it over.");
    }
    return true;
  }
  return false;
}

bool startFight()
{
  const std::vector<Ped> pool = footPeople(20.f, 110.f);
  for (size_t i = 0; i < pool.size(); ++i)
    for (size_t j = 0; j < pool.size(); ++j)
      if (i != j && game::dist(game::pos(pool[i]), game::pos(pool[j])) < 9.f)
      {
        g_ev.kind = Kind::Fight;
        g_ev.suspect = pool[i];
        g_ev.victim = pool[j];
        game::claim(pool[j]);
        persona::conduct(pool[i]).attacked = true;
        markSuspect(pool[i], nullptr);
        contacts::addSuspect(pool[i]);
        game::ignoreWorld(pool[i], true);
        game::fight(pool[i], pool[j]);
        game::fight(pool[j], pool[i]);
        say("On patrol: Fight", "A fight just broke out on the sidewalk nearby. One of them threw the first punch: break it "
                         "up.");
        return true;
      }
  return false;
}

bool startSnatch()
{
  const std::vector<Ped> pool = footPeople(25.f, 100.f);
  for (size_t i = 0; i < pool.size(); ++i)
    for (size_t j = 0; j < pool.size(); ++j)
      if (i != j && game::dist(game::pos(pool[i]), game::pos(pool[j])) < 12.f)
      {
        g_ev.kind = Kind::Snatch;
        g_ev.suspect = pool[i];
        g_ev.victim = pool[j];
        game::claim(pool[j]);
        markSuspect(pool[i], "Theft (snatched a bag)");
        game::handsUp(pool[j], pool[i], 3000);
        pursuit::start(pool[i], "Bag snatcher");
        say("On patrol: Bag snatch", "Someone just snatched a bag and ran! Chase them down.");
        return true;
      }
  return false;
}

bool startCarjack()
{
  const std::vector<Ped> walkers = footPeople(20.f, 120.f);
  for (const Ped& d : drivers(30.f, 120.f))
  {
    const Vehicle v = game::vehicleOf(d);
    if (!game::exists(v) || game::speed(v) > 6.f)
      continue; // stopped or crawling: at a light, parking
    for (const Ped& t : walkers)
      if (game::dist(game::pos(t), game::pos(v)) < 25.f)
      {
        g_ev.kind = Kind::Carjack;
        g_ev.suspect = t;
        g_ev.victim = d;
        g_ev.car = v;
        game::claim(d);
        persona::VehicleOverride vo;
        vo.stolen = true;
        persona::setVehicleOverride(v, vo);
        markSuspect(t, "Carjacking");
        game::leaveVehicle(d);
        game::enterVehicle(t, v, -1, 2.f);
        g_ev.phase = 0;
        g_ev.phaseUntil = core::now() + 15.0;
        say("On patrol: Carjacking", "A man just pulled a driver out of their car and is taking it! Stop him.");
        return true;
      }
  }
  return false;
}

bool canStart()
{
  std::string t, w;
  float d = 0;
  bool c3 = false;
  return duty::on() && !callouts::busy() && callouts::status(&t, &d, &w, &c3) == 0 && !pursuit::active() &&
         contacts::stoppedCount() == 0 && contacts::custodyCount() == 0 && !transport::busy();
}
} // namespace

Ped caller(){
 return assisting() && game::exists(g_ev.suspect) && !game::dead(g_ev.suspect)?g_ev.suspect:Ped{};
}
const char* callerStep(){
 if(!g_ev.phase)return "Approach on foot";
 if(g_ev.phase==2)return "Finishing";
 return core::now()>=g_ev.phaseUntil?"Reply":"Listening";
}
bool callerInteract(){
 auto p=caller();
 if(!p.valid()||game::inVehicle(game::me())||game::distTo(p)>4.f)return false;
 assistAction();return true;
}
void tryAssist(){
 if(!canStart()||g_ev.kind!=Kind::None)return core::notify("Finish your current assignment and go available first.");
 if(!publicAssist(core::chance(.5f)?Kind::Directions:Kind::Property))
   core::notify("No available pedestrian. Try near a busy sidewalk.");
}
void assistAction(){
 if(!assisting())return core::notify("No public assist active. Select Find public assist.");
 const Ped p=g_ev.suspect;
 if(!game::exists(p)||game::dead(p)||contacts::known(p)||game::fleeing(p)||game::inVehicle(p))return end("caller unavailable");
 if(game::inVehicle(game::me())||game::distTo(p)>4.f)return core::notify("Approach the caller on foot within 4 metres.");
 if(core::now()<g_ev.phaseUntil)return core::notify("Let them finish.");
 bool property=g_ev.kind==Kind::Property;
 const int bit=g_ev.variant;
 if(!g_ev.phase){
   TASK::TASK_TURN_PED_TO_FACE_ENTITY(p,game::me(),2400,0.f,0.f,0.f);
   rp::talk(p,(property?4:0)+bit);g_ev.phase=1;g_ev.phaseUntil=core::now()+5;
   core::log("public assist: caller speaking");g_ev.nextTask=g_ev.phaseUntil;
 }else if(g_ev.phase==1){
   core::notify("%s",property?"You take the item and ask where they found it.":bit?"You point out the transit route map.":"You suggest asking a business to call a taxi.");
   rp::talk(p,(property?6:2)+bit);
   g_ev.phase=2;g_ev.phaseUntil=core::now()+5.5;
 }
}
void tick(double now)
{
  static bool loaded = false;
  if (!loaded)
  {
    loaded = true;
    core::Ini ini;
    ini.load(core::iniPath());
    enabled = ini.geti("patrol_events", 1) != 0;
    minutes = std::max(1, std::min(30, ini.geti("patrol_event_minutes", 4)));
    g_next = now + 90.0;
  }
  if (g_ev.kind != Kind::None && !duty::on())
    return end("off duty");
  if (g_ev.kind != Kind::None)
  {
    const Ped s = g_ev.suspect;
    if (!game::exists(s) || game::dead(s))
      {if(assisting())core::notify("Caller has left the area.");return end("suspect gone");}
    if(assisting()){
      if(contacts::known(s)||pursuit::involves(s)||game::inVehicle(s)||game::fleeing(s)||
         now-g_ev.startedAt>115 || game::distTo(s)>100.f || callouts::active() || pursuit::active())
        {core::notify("Public assist ended. Caller unavailable or another job took priority.");return end("public assist interrupted");}
      if(!g_ev.phase && !ui::isOpen() && !game::inVehicle(game::me()) && game::distTo(s)<=4.f && game::inSight(s)){
        assistAction();return;
      }
      if(g_ev.phase==2 && now>=g_ev.phaseUntil){
        rp::send(g_ev.kind==Kind::Directions?20:21);
        return end("assisted");
      }
      if(now>=g_ev.nextTask){
        g_ev.nextTask=now+3.5;
        game::blipMove(g_ev.blip,game::pos(s));
        if(g_ev.phase==1 && now>=g_ev.phaseUntil){
          game::standStill(s,8500);g_ev.nextTask=now+8;
          core::notify("Press %s next to the caller to reply.",input::prompt(input::Action::Interact).c_str());
        }
      }
      return;
    }
    if (contacts::inCustody(s))
      return end("suspect arrested");
    if (game::distTo(s) > 350.f && !pursuit::involves(s))
      return end("suspect got away");
    if (now - g_ev.startedAt > 300.0 && !pursuit::involves(s) && !contacts::isStopped(s) && !contacts::inCustody(s))
      return end("timed out");
    if (contacts::isStopped(s) && g_ev.kind != Kind::Fight)
    {
      // Pulled over or stopped: the stop takes it from here.
      game::blipRemove(g_ev.blip);
      return end("stopped by you");
    }
    game::blipMove(g_ev.blip, game::pos(s));
    if (now < g_ev.nextTask)
      return;
    g_ev.nextTask = now + 2.0;
    switch (g_ev.kind)
    {
    case Kind::Fight:
      // Keeps swinging until you're close or they're stopped; the other one then backs off.
      if (game::distTo(s) > 8.f && !contacts::isStopped(s) && game::exists(g_ev.victim) && !game::dead(g_ev.victim))
        game::fight(s, g_ev.victim);
      else if (game::exists(g_ev.victim) && !game::dead(g_ev.victim))
        game::fleeFrom(g_ev.victim, game::pos(s));
      if (contacts::isStopped(s) || contacts::inCustody(s))
        return end("fight broken up");
      break;
    case Kind::Carjack:
      if (g_ev.phase == 0)
      {
        if (game::inVehicle(s) && game::vehicleOf(s) == g_ev.car)
        {
          g_ev.phase = 1;
          game::blipRemove(g_ev.blip);
          if (game::exists(g_ev.victim))
            game::fleeFrom(g_ev.victim, game::pos(s));
          pursuit::start(s, "Carjacking");
        }
        else if (now > g_ev.phaseUntil)
        {
          // Couldn't get in: runs for it.
          g_ev.phase = 1;
          game::blipRemove(g_ev.blip);
          pursuit::start(s, "Attempted carjacking");
        }
        else
          game::enterVehicle(s, g_ev.car, -1, 2.f);
      }
      break;
    case Kind::Snatch:
      if (pursuit::involves(s))
        game::blipRemove(g_ev.blip); // the pursuit has its own blip
      break;
    default:
      break;
    }
    return;
  }
  if (!enabled || now < g_next)
    return;
  if (!canStart())
  {
    g_next = now + 20.0;
    return;
  }
  // Traffic offences are likelier from a car, street crime on foot.
  const bool driving = game::inVehicle(game::me());
  std::vector<Kind> kinds = driving ? std::vector<Kind>{Kind::Speeder, Kind::Speeder, Kind::Drunk, Kind::Drunk,
                                                        Kind::Carjack, Kind::Fight, Kind::Snatch}
                                    : std::vector<Kind>{Kind::Fight, Kind::Fight, Kind::Snatch, Kind::Snatch,
                                                        Kind::Carjack, Kind::Speeder, Kind::Drunk};
  kinds.push_back(Kind::Directions);kinds.push_back(Kind::Property);
  if(!driving)kinds.push_back(Kind::Directions);
  std::shuffle(kinds.begin(), kinds.end(), std::mt19937(unsigned(now * 1000.0)));
  g_ev = Event{};
  g_ev.startedAt = now;
  for (Kind k : kinds)
  {
    bool ok = false;
    switch (k)
    {
    case Kind::Speeder: ok = startSpeeder(false); break;
    case Kind::Drunk: ok = startSpeeder(true); break;
    case Kind::Fight: ok = startFight(); break;
    case Kind::Snatch: ok = startSnatch(); break;
    case Kind::Directions:case Kind::Property:ok=publicAssist(k);break;
    case Kind::Carjack: ok = startCarjack(); break;
    default: break;
    }
    if (ok)
    {
      static const char* names[] = {"", "speeder", "drunk driver", "fight", "bag snatch", "carjacking","directions","found property"};
      core::log("patrol event: %s (%s)", names[int(k)], game::ref(g_ev.suspect).c_str());
      return;
    }
  }
  g_ev = Event{};
  g_next = now + 30.0; // nobody suitable around: look again soon
}

bool status(std::string* what)
{
  static const char* const names[] = {"", "A speeding car nearby: pull it over", "A possible drunk driver nearby",
                                      "A fight nearby: break it up", "A bag snatcher running", "A carjacking nearby","Public assist: directions","Public assist: found property"};
  if (g_ev.kind == Kind::None)
    return false;
  *what = names[int(g_ev.kind)];
  return true;
}

void clear()
{
  end("cleared");
}

void saveSettings()
{
  core::Ini ini;
  ini.load(core::iniPath());
  ini.seti("patrol_events", enabled ? 1 : 0);
  ini.seti("patrol_event_minutes", minutes);
  ini.save(core::iniPath());
}
} // namespace ambient
