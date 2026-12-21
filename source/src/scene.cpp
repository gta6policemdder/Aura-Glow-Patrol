// The scene around you while on duty:
//  - Calm bystanders: the game's "shocking events" (sirens, a drawn gun, a crash, a body) make passers-by panic,
//    run and drive off wildly. On duty they're suppressed, so the street stays calm around police work.
//    lpdfr.ini: calm_bystanders = 0 turns it off.
//  - Shots fired: when you fire a gun (not the taser) dispatch is told at once, "shots fired, 10-99", and two
//    Code 3 units are sent. lpdfr.ini: shots_fired_backup = 0 turns it off.
//  - Under fire: anyone in a fight with you or your backup, or who just hurt you, is an attacker. Backup units
//    on scene take them on, and being shot at calls the 10-99 like firing yourself.
//  - Traffic control: from the radio page, stop all traffic within a radius of where you stand (shown on the
//    map); drivers wait until you open the road again or walk well away.
#include "police.h"
#include "radio.h"

namespace backup {std::vector<Vehicle> sirenUnits();}
namespace lightbar {int responseStage(const Vehicle& v);}
namespace scene
{
namespace
{
constexpr uint64_t kSuppressShocking = 0xB1B1B1967B66B052ull; // SUPPRESS_SHOCKING_EVENTS_NEXT_FRAME
constexpr uint64_t kRemoveShocking = 0xD546F23B2B85E973ull;   // REMOVE_ALL_SHOCKING_EVENTS
constexpr uint64_t kIsShooting = 0x32F80E5ECB9E97D7ull;       // IS_PED_SHOOTING
constexpr uint64_t kHeldWeapon = 0xA8FED2547BDA3A0Full;       // _GET_PED_CURRENT_HELD_WEAPON
constexpr uint64_t kRadiusBlip = 0x15C345EFBC2ED6F4ull;       // BLIP_ADD_FOR_RADIUS

constexpr uint32_t kUnarmed = 0xA2719263u;
constexpr uint32_t kTasers[] = {0xF591E1D5u, 0x5BCC9B46u};
constexpr double kShotsCooldown = 150.0;

bool yieldEnabled=true;
bool g_loaded = false, g_calm = true, g_shotsBackup = true;
double g_nextRemove = 0, g_lastShotsCall = -1e9, g_nextShotCheck = 0;

// Attackers
constexpr uint64_t kInCombatWith = 0x9959D871B7A60E03ull;  // IS_PED_IN_COMBAT(ped, target)
constexpr uint64_t kDamagedBy = 0xEEBC537984918413ull;     // HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY
constexpr double kRememberAttacker = 180.0;
struct Attacker
{
  Ped ped;
  double seen;
};
std::vector<Attacker> g_attackers;
double g_nextAttackScan = 0;
int g_lastHealth = -1;

// Traffic control
bool g_trafficStopped = false;
Vector3 g_trafficAt{};
float g_trafficRadius = 40.f;
int g_radiusBlip = 0;
double g_nextTraffic = 0;
struct Held
{
  Vehicle v;
  Ped driver;
};
std::vector<Held> g_held;

void loadSettings()
{
  core::Ini ini;
  ini.load(core::iniPath());
  yieldEnabled = ini.geti("traffic_yield",1)!=0;
  g_calm = ini.geti("calm_bystanders", 1) != 0;
  g_shotsBackup = ini.geti("shots_fired_backup", 1) != 0;
  g_loaded = true;
}

void calmTick(double now)
{
  if (!g_calm)
    return;
  if (game::has(kSuppressShocking))
    vh::invoke<void>(kSuppressShocking);
  if (now >= g_nextRemove && game::has(kRemoveShocking))
  {
    g_nextRemove = now + 1.0;
    vh::invoke<void>(kRemoveShocking, FALSE);
  }
}

void shotsTick(double now)
{
  if (!g_shotsBackup || now - g_lastShotsCall < kShotsCooldown || !game::has(kIsShooting))
    return;
  const Ped me = game::me();
  if (!(vh::invoke<uint64_t>(kIsShooting, me) & 0xFF))
    return;
  const uint32_t w = game::has(kHeldWeapon) ? uint32_t(vh::invoke<uint64_t>(kHeldWeapon, me)) : 0;
  if (w == kUnarmed || std::find(std::begin(kTasers), std::end(kTasers), w) != std::end(kTasers))
    return;
  core::log("shots fired: weapon %08X", w);
  shotsFired();
}
bool yesB(uint64_t v)
{
  return (v & 0xFF) != 0;
}

void attackersTick(double now)
{
  if (now < g_nextAttackScan || !game::has(kInCombatWith))
    return;
  g_nextAttackScan = now + 0.5;
  g_attackers.erase(std::remove_if(g_attackers.begin(), g_attackers.end(),
                                   [now](const Attacker& a) {
                                     return !game::exists(a.ped) || game::dead(a.ped) || contacts::inCustody(a.ped) ||
                                            (contacts::isStopped(a.ped) && !game::armed(a.ped)) ||
                                            now - a.seen > kRememberAttacker;
                                   }),
                    g_attackers.end());
  const Ped me = game::me();
  const int health = ENTITY::GET_ENTITY_HEALTH(me);
  const bool hurt = g_lastHealth >= 0 && health < g_lastHealth;
  g_lastHealth = health;
  const std::vector<Ped> officers = backup::officers();
  bool newOne = false;
  for (const Ped& p : game::nearbyPeds(150.f, 64))
  {
    if (!game::exists(p) || game::dead(p) || p == me || game::isPlayer(p) || !game::isHuman(p) || game::isCop(p) ||
        contacts::inCustody(p) || std::find(officers.begin(), officers.end(), p) != officers.end())
      continue;
    // An attacker: someone firing a gun near you, or someone armed who is fighting you or an officer, or who just
    // hurt you. A person you stopped, or who's in custody, is never one unless they open fire (a driver on a
    // traffic stop was taken for an attacker once, and backup shot him).
    const bool shooting = game::has(kIsShooting) && game::dist(game::pos(p), game::pos(me)) < 60.f &&
                          yesB(vh::invoke<uint64_t>(kIsShooting, p));
    const bool dealtWith = contacts::known(p) && !pursuit::involves(p);
    bool attacking = shooting;
    // Someone you stopped who pulls a gun and fights you: an attacker all the same (the game puts them in combat
    // with you; a calm driver never is).
    if (!attacking && dealtWith && game::armed(p) && !contacts::inCustody(p))
      attacking = yesB(vh::invoke<uint64_t>(kInCombatWith, p, me));
    if (!attacking && !dealtWith && game::armed(p))
    {
      attacking = yesB(vh::invoke<uint64_t>(kInCombatWith, p, me));
      if (!attacking && hurt && game::has(kDamagedBy))
        attacking = yesB(vh::invoke<uint64_t>(kDamagedBy, me, p, TRUE, FALSE));
      for (size_t i = 0; !attacking && i < officers.size(); ++i)
        attacking = yesB(vh::invoke<uint64_t>(kInCombatWith, p, officers[i]));
    }
    if (!attacking)
      continue;
    auto it = std::find_if(g_attackers.begin(), g_attackers.end(), [&](const Attacker& a) { return a.ped == p; });
    if (it != g_attackers.end())
      it->seen = now;
    else
    {
      g_attackers.push_back({p, now});
      newOne = true;
      core::log("under fire: %s is attacking (%.0f m away)", game::ref(p).c_str(), game::dist(game::pos(p), game::pos(me)));
    }
  }
  // Shot at with a gun: the same 10-99 as firing yourself.
  if (newOne && g_shotsBackup && now - g_lastShotsCall >= kShotsCooldown && game::has(kIsShooting))
    for (const Attacker& a : g_attackers)
      if (yesB(vh::invoke<uint64_t>(kIsShooting, a.ped)) || game::armed(a.ped))
      {
        shotsFired();
        break;
      }
}
} // namespace

std::vector<Ped> attackers()
{
  std::vector<Ped> out;
  for (const Attacker& a : g_attackers)
    if (game::exists(a.ped) && !game::dead(a.ped))
      out.push_back(a.ped);
  return out;
}

void shotsFired()
{
  const double now = core::now();
  g_lastShotsCall = now;
  const Ped me = game::me();
  const std::string where = radio::district(game::pos(me));
  core::log("shots fired: 10-99 called");
  core::notify("Shots fired! Dispatch is sending Code 3 units to you.");
  radio::say(core::fmt("Shots fired, shots fired! %s, ten ninety nine, officer needs assistance in %s!",
                       radio::callsignSpoken().c_str(), where.c_str()));
  // One unit at a time, seconds apart: building two cars in the same moment is heavy on the game.
  radio::later(3.0, [] {
    if (backup::count() < 6)
      backup::request(backup::Type::Patrol3);
  });
  radio::later(8.0, [] {
    if (backup::count() < 6)
      backup::request(backup::Type::Patrol3);
  });
}

namespace
{
bool ignoredDriver(const Ped& d)
{
  // Also anyone you stopped or are chasing: the stop or the chase owns them, the road hold leaves them alone.
  return !game::exists(d) || game::isPlayer(d) || game::claimed(d) || game::isCop(d) || contacts::known(d) ||
         pursuit::involves(d);
}

struct Yielding {
  Vehicle car;
  Ped driver;
  Vector3 goal;
  double until;
};
std::vector<Yielding> yielding;
struct RecentYield {Vehicle car; double until;};
std::vector<RecentYield> recentYield;
double nextYield=0;
bool responding=false;


bool civilian(const Vehicle& v,const Ped& p)
{
  if (!game::exists(v) || game::dead(v) || ignoredDriver(p) || game::dead(p) ||
      game::driverOf(v)!=p || game::claimed(v) || game::sirenOn(v)) return false;
  if (game::has(0xB24B442EEC7E6F09ull) &&
      (ENTITY::IS_ENTITY_A_MISSION_ENTITY(v) || ENTITY::IS_ENTITY_A_MISSION_ENTITY(p))) return false;
  if (game::has(0x1A222320871FDED3ull) && (vh::invoke<uint64_t>(0x1A222320871FDED3ull,v)&255)) return false;
  if (game::has(0xB9A1D69F41F0839Eull)) {
    int c=int(vh::invoke<uint64_t>(0xB9A1D69F41F0839Eull,v)&255);
    if (c==8 || c==13 || (c>=14 && c<=16) || c==18 || c==19 || c>=21) return false;
  }
  return true;
}
float projection(Vector3 a,Vector3 b,Vector3 unit)
{
  return (b.x-a.x)*(unit.x-a.x)+(b.y-a.y)*(unit.y-a.y);
}
bool corridor(float ahead,float lateral,float height,float alignment,float range)
{
  return ahead>=3.5f && ahead<=range && std::fabs(lateral)<4.3f &&
         std::fabs(height)<3.f && alignment>.74f;
}
bool shoulder(float ahead,float right,float height)
{
  return ahead>=7.f && ahead<=64.f && right>.8f && right<9.f && std::fabs(height)<3.5f;
}
void yieldTick(double now,bool enabled)
{
  if(!enabled)responding=false;
  if (!enabled && yielding.empty()) {recentYield.clear();return;}
  if (enabled && now<nextYield) return;
  nextYield=now+.24;
  const Vehicle mine=enabled?game::myVehicle():Vehicle{};
  const bool driving=enabled && !g_trafficStopped && game::exists(mine) && game::driverOf(mine)==game::me();
  const int stage=driving?lightbar::responseStage(mine):0;
  const bool loud=driving && (stage==2 || (game::has(0xC32047AEEAF9E21Bull) && VEHICLE::IS_VEHICLE_SIREN_AUDIO_ON(mine)));
  const bool active=driving && (stage>0 || game::sirenOn(mine));
  struct Route {Vehicle car;Vector3 origin,front,right;float speed,range;bool loud;};
  std::vector<Route> routes;
  auto addRoute=[&](Vehicle car,bool sound){
    float pace=game::speed(car);
    routes.push_back({car,game::pos(car),game::offset(car,0.f,1.f,0.f),game::offset(car,1.f,0.f,0.f),
                      pace,std::min(110.f,60.f+pace*2.f),sound});
  };
  if(active)addRoute(mine,loud);
  if(enabled&&!g_trafficStopped)for(auto car:backup::sirenUnits())
    if(car!=mine && game::dist(game::pos(car),game::pos(game::me()))<240.f)addRoute(car,true);
  static size_t lastCount=0;
  if(lastCount!=routes.size()||responding!=!routes.empty())
    core::log("traffic response active=%d stage=%d audio=%d backup routes=%d",int(active),stage,int(loud),int(routes.size())-int(active));
  lastCount=routes.size();
  responding=!routes.empty();
  recentYield.erase(std::remove_if(recentYield.begin(),recentYield.end(),
    [now](const RecentYield& r){return r.until<=now;}),recentYield.end());
  for (size_t i=0;i<yielding.size();) {
    const auto& y=yielding[i];
    const bool ours=civilian(y.car,y.driver);
    if(ours && now<y.until){
      const auto at=game::pos(y.car);
      bool waiting=false;
      for(const auto& r:routes){
        float ahead=projection(r.origin,at,r.front);
        if(ahead>-11.f && ahead<145.f && std::fabs(projection(r.origin,at,r.right))<14.f && std::fabs(at.z-r.origin.z)<5.f){
          waiting=true;break;
        }
      }
      if(waiting){++i;continue;}
    }
    if (ours) {
      game::indicators(y.car,false,false);
      game::driveWander(y.driver,y.car,13.f,game::drive::kNormal);
    }
    recentYield.push_back({y.car,now+9.0});
    yielding.erase(yielding.begin()+i);
  }
  const bool convoy=routes.size()>size_t(active);
  const size_t limit=convoy?10:6;
  if(!responding||yielding.size()>=limit||(!convoy&&!loud&&game::speed(mine)<.5f))return;
  const auto cars=game::nearbyVehicles(convoy?360.f:routes.front().range+12.f,convoy?64:48);
  int probes=0;
  for (const Vehicle& v:cars) {
    if (v==mine || !game::exists(v) || std::any_of(yielding.begin(),yielding.end(),
        [&](const Yielding& y){return y.car==v;}) || std::any_of(recentYield.begin(),recentYield.end(),
        [&](const RecentYield& r){return r.car==v;})) continue;
    const auto at=game::pos(v);
    if(std::any_of(routes.begin(),routes.end(),[&](const Route& r){return r.car==v;}))continue;
    const auto forward=game::offset(v,0.f,1.f,0.f);
    const Route* chosen=nullptr;
    float ahead=1e6f;
    for(const auto& r:routes){
      if(!r.loud&&r.speed<.5f)continue;
      const float along=projection(r.origin,at,r.front);
      if(along>=ahead)continue;
      const float alignment=(forward.x-at.x)*(r.front.x-r.origin.x)+(forward.y-at.y)*(r.front.y-r.origin.y);
      if(!corridor(along,projection(r.origin,at,r.right),at.z-r.origin.z,alignment,r.range))continue;
      if(game::speed(v)>std::max(r.loud?16.f:9.f,r.speed+8.f))continue;
      chosen=&r;ahead=along;
    }
    if(!chosen)continue;
    const Ped p=game::driverOf(v);
    if(!civilian(v,p))continue;
    if (++probes>6) break;
    Vector3 goal{};
    const auto side=game::offset(v,1.f,0.f,0.f);
    auto clearGoal=[&](){
      if(!shoulder(projection(at,goal,forward),projection(at,goal,side),goal.z-at.z))return false;
      for(auto& route:routes)if(game::dist(goal,route.origin)<6.f)return false;
      for(auto& y:yielding)if(game::dist(goal,y.goal)<8.f)return false;
      for(auto& other:cars)if(other!=v && game::exists(other) && game::dist(goal,game::pos(other))<5.5f)return false;
      return true;
    };
    bool found=game::roadsideSpot(v,&goal)&&clearGoal();
    if(!found && game::has(0x737FF61BE90B904Eull)){
      for(float distance:{14.f,24.f,46.f}){
        alignas(16) float out[4]={};
        auto probe=game::offset(v,2.4f,distance,0.f);
        if(!PATHFIND::GET_POSITION_BY_SIDE_OF_ROAD(probe,-1,Any(reinterpret_cast<uintptr_t>(out))))continue;
        if(out[0]==0.f && out[1]==0.f)continue;
        goal=game::vec(out[0],out[1],out[2]);
        if(clearGoal()){found=true;break;}
      }
    }
    if(!found)continue;
    const float pace=std::max(6.f,std::min(16.f,game::speed(v)*.85f));
    if (game::driveTo(p,v,goal,pace,game::drive::kNormal,1.25f)) {
      game::indicators(v,false,true);
      yielding.push_back({v,p,goal,now+14.0});
      static double logAfter=0;
      if(now>=logAfter){core::log("traffic response: civilian yielding %.0f m ahead of %s",ahead,chosen->car==mine?"player":"backup");logAfter=now+4;}
      if (yielding.size()>=limit) break;
    }
  }
}

void releaseTraffic()
{
  for (const Held& h : g_held)
    if (game::exists(h.v) && game::exists(h.driver) && !game::dead(h.driver) && !ignoredDriver(h.driver))
      game::unhalt(h.driver, h.v);
  g_held.clear();
}

void trafficTick(double now)
{
  if (!g_trafficStopped || now < g_nextTraffic)
    return;
  g_nextTraffic = now + 0.5;
  // Walked or drove 100 m past the edge of the zone: the road opens again.
  if (game::dist2d(game::pos(game::me()), g_trafficAt) > g_trafficRadius + 100.f)
  {
    stopTraffic(false);
    core::notify("Traffic control ended: you left the area. The road is open.");
    radio::say(core::fmt("%s, traffic is moving again, clearing the area.", radio::callsignSpoken().c_str()));
    return;
  }
  const Vehicle mine = game::myVehicle();
  for (const Vehicle& v : game::nearbyVehicles(g_trafficRadius + 60.f, 64))
  {
    if (v == mine || game::dist2d(game::pos(v), g_trafficAt) > g_trafficRadius)
      continue;
    const Ped d = game::driverOf(v);
    const std::vector<Ped> runners = pursuit::runnersAll();
    if (ignoredDriver(d) || std::find(runners.begin(), runners.end(), d) != runners.end())
      continue;
    if (std::any_of(g_held.begin(), g_held.end(), [&](const Held& h) { return h.v == v; }))
      continue;
    game::haltVehicle(v, d);
    g_held.push_back({v, d});
  }
  // Keep them stopped (the halt wears off).
  static double s_nextRefresh = 0;
  if (now >= s_nextRefresh)
  {
    s_nextRefresh = now + 15.0;
    // Drop the ones a stop or a chase has taken over since (their own tasks must not be halted again).
    g_held.erase(std::remove_if(g_held.begin(), g_held.end(), [](const Held& h) { return ignoredDriver(h.driver); }),
                 g_held.end());
    for (const Held& h : g_held)
      if (game::exists(h.v) && game::exists(h.driver) && !game::dead(h.driver))
        game::haltVehicle(h.v, h.driver);
  }
}
} // namespace

void stopTraffic(bool on, float radius)
{
  if (on)
  {
    releaseTraffic();
    g_trafficStopped = true;
    g_trafficAt = game::pos(game::me());
    g_trafficRadius = radius;
    g_nextTraffic = 0;
    game::blipRemove(g_radiusBlip);
    if (game::has(kRadiusBlip))
    {
      g_radiusBlip = vh::invoke<int>(kRadiusBlip, core::joaat("blip_style_objective_minor"), g_trafficAt, radius, FALSE);
      game::blipColour(g_radiusBlip, {"color_red"});
    }
    core::log("traffic control: stopped within %.0f m of %.0f, %.0f", radius, g_trafficAt.x, g_trafficAt.y);
    core::notify("Traffic stopped within %.0f m. Open the road from the radio page.", radius);
    radio::say(core::fmt("%s, traffic is held at my location.", radio::callsignSpoken().c_str()));
    return;
  }
  if (!g_trafficStopped)
    return;
  g_trafficStopped = false;
  releaseTraffic();
  game::blipRemove(g_radiusBlip);
  core::log("traffic control: road open");
}

bool trafficStopped()
{
  return g_trafficStopped;
}

float trafficRadius()
{
  return g_trafficRadius;
}

void tick(double now)
{
  if (!g_loaded)
    loadSettings();
  if (!duty::on())
  {
    yieldTick(now,false);
    if (g_trafficStopped)
      stopTraffic(false);
    return;
  }
  yieldTick(now,yieldEnabled && !g_trafficStopped);
  if(!responding)calmTick(now);
  if (now >= g_nextShotCheck)
  {
    g_nextShotCheck = now; // every tick: a single shot is short
    shotsTick(now);
  }
  attackersTick(now);
  trafficTick(now);
}

void clear()
{
  yieldTick(core::now(),false);
  stopTraffic(false);
  g_attackers.clear();
  g_lastHealth = -1;
}

void reload()
{
  g_loaded = false;
}
} // namespace scene
