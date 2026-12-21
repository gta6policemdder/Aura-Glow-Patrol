// Backup: units dispatched to you, made out of sight on a road nearby and driven in. Patrol units (Code 2 or
// Code 3), a SWAT team, an air unit and EMS. Ground units follow you, fight hostile suspects, run down
// runners, get back in their car and follow you when you drive off, and chase in pursuits. Released units
// drive away and are taken out of the world once out of sight.
#include "police.h"
#include "realism.h"
#include "radio.h"
#include "fleet.h"
#include "officer_turn.h"

namespace backup
{
namespace
{
constexpr int kMaxUnits = 4;
constexpr uint64_t kHeliChase = 0xC72F525F537C4E24ull;
constexpr uint64_t kIsSirenOn = 0x2BD8340A7E0612F6ull;

struct Member
{
  int badge=0;
  Ped ped;
  Ped target;
  Ped patient;          // EMS: the one this medic is treating
  double blindSince = 0; // police: fighting someone they can't see since (0: they can)
  double pushUntil = 0;   // police: running in on a shooter they can't see, until
  Ped arresting;        // police: a caught runner this officer is cuffing
  int taser = 0;          // police: 0 not given yet, 1 carries one, -1 couldn't be given
  uint32_t taserHash = 0;
  bool tasing = false;    // police: firing the taser at a runner
  double nextTaser = 0;
  double busyUntil = 0;   // police: busy with something on scene (notebook, photos, a body...) until
  Ped busyWith;           // the body or prisoner they're seeing to, if any
  bool busyPlaying = false;
  double arrestAt = 0;  // the arrest move started (0: still walking up)
  double arrestSince = 0;
  double workUntil = 0; // EMS: treatment done at
  double walkSince = 0; // EMS: walking to the patient since
  bool working = false;
  int seat = -1;
  int slot = 0;
  double nextTask = 0;
};

enum class Stage
{
  Responding,
  OnScene,
  Leaving
};

struct Unit
{
  Type type = Type::Patrol3;
  Vehicle car;
  std::vector<Member> crew;
  // A patrol car is built empty. No seats, AI tasks, lights or sirens until
  // the game has finished attaching parts and the fleet has released it.
  bool preparing = false;
  std::vector<std::vector<std::string>> roster;
  float heading = 0;
  double readySince = 0;
  int blip = 0;
  Stage stage = Stage::Responding;
  bool code3 = false, mounted = true, pursuitUnit = false, sirenChecked = false;
  int stopBay = 0;
  bool arrivalReported=false;
  Ped coveredDriver;
  bool brakingIn = false;
  double brakeCheck = 0;
  bool boarding = false;
  double boardAt = 0, retryBoard = 0, nextBoardTask = 0;
  double deadline = 0, nextTask = 0, progressAt = 0, nextSiren = 0, leaveAt = 0;
  double dispatchedAt = 0, movedAt = 0; // when it was sent, and last moved closer
  float best = 1e9f;
  int broughtClose = 0;
  int stalls = 0;          // re-tasks without progress: the driving style is switched each time
  Vector3 roadGoal{};      // the road point beside where it's going (a car can't route to a point off the road)
  Vector3 roadFor{};
  bool hasRoadGoal = false;
  Vector3 taskedTo{};      // where the drive task last sent it, and when
  double taskedAt = -1e9;
  Vector3 leaveFrom{};
  // The chase task: who it was given for, and the closest it has got to them since (it's given again only for a
  // new target or when it stops closing in: every new chase task re-plans the route and the car brakes).
  Vehicle following{};
  double stoppedSince = -1;
  float approachSpeed = -1;
  Ped chaseTarget;
  float chaseBest = 1e9f;
  double chaseProgressAt = 0;
  // Air: where it is searching (orbiting the last sighting, wider as time goes on).
  float sweepAngle = 0.f;
  // EMS: who needs them, and what each medic is doing
  std::vector<Ped> patients, treated;
  double nextScan = 0, idleSince = 0;
};
std::vector<Unit> g_units;
int g_nextSlot = 0;
int g_pursuitQueue = 0;
double g_nextPursuitCar = 0;

bool preparingPatrol()
{
  for (const Unit& u : g_units)
    if (u.preparing) return true;
  const Vehicle playerCar = duty::patrolCar();
  return game::exists(playerCar) && (fleet::building(playerCar) || fleet::held(playerCar));
}

bool useFactoryPatrol(std::vector<fleet::Model>& models, const std::string& agency)
{
  // The Vice Beach Gauntlet was being refitted during a pursuit crash.
  // Use the game's police presets for those responding units only.
  constexpr uint64_t gauntlet=0x1E4C5B339626C217ull;
  const bool factory=agency=="Vice_Beach_PD" || (!models.empty() && models.front().key==gauntlet);
  if (factory)
  {
    models=fleet::cruisers(false);
    // Prefer the four-door Buffalo also used by Vice Beach.
    std::stable_partition(models.begin(),models.end(),[](const fleet::Model& m){
      return m.key==0x006FB8715D528CAEull;
    });
  }
  else
    models.erase(std::remove_if(models.begin(),models.end(),[](const fleet::Model& m){
      return m.key==gauntlet;
    }),models.end());
  return factory;
}

const char* const kNames[] = {"Patrol unit (Code 2)", "Patrol unit (Code 3)", "SWAT team", "Air unit", "EMS"};

bool police(Type t)
{
  return t == Type::Patrol2 || t == Type::Patrol3 || t == Type::Swat;
}

Ped driverOf(const Unit& u)
{
  return u.crew.empty() ? Ped{} : u.crew.front().ped;
}

bool ours(const Ped& p)
{
  for (const Unit& u : g_units)
    for (const Member& m : u.crew)
      if (m.ped == p)
        return true;
  return false;
}

Vector3 slotOffset(int slot)
{
  static const float k[6][2] = {{-1.6f, -1.8f}, {1.6f, -1.8f}, {0.f, -3.0f}, {-2.6f, -3.4f}, {2.6f, -3.4f}, {0.f, -4.6f}};
  return game::vec(k[slot % 6][0], k[slot % 6][1], 0.f);
}

void removeUnit(Unit& u)
{
  game::blipRemove(u.blip);
  for (Member& m : u.crew)
  {
    game::unclaim(m.ped);
    if (game::exists(m.ped) && !game::dead(m.ped))
      game::removePed(m.ped);
    else if (game::exists(m.ped))
      game::release(m.ped);
  }
  if (game::exists(u.car))
  {
    if (game::myVehicle() == u.car)
      game::release(u.car); // you took their car: it's yours
    else
      game::removeVehicle(u.car);
  }
  u.crew.clear();
}

Ped nearestRunner(Vector3 from, float within, Ped current = Ped{})
{
  Ped best;
  float bestD = within;
  for (const Ped& r : pursuit::runnersAll())
  {
    if (!game::exists(r) || game::dead(r) || contacts::inCustody(r)) continue;
    const float d = game::dist(game::pos(r), from);
    // Keep the current moving suspect through intersections and multi-car callouts.
    if (r==current && d<within && game::inVehicle(r)) return r;
    if (d < bestD)
      bestD = d, best = r;
  }
  return best;
}

// Each kind of unit has its own colour on the map, a little larger than the game's blips: patrol blue, SWAT
// purple, air yellow, EMS green.
void colourBlip(int blip, Type t)
{
  switch (t)
  {
  case Type::Patrol2:
  case Type::Patrol3:
    game::blipColour(blip, {"color_blue", "color_bluelight", "color_white"});
    break;
  case Type::Swat:
    game::blipColour(blip, {"color_purple", "color_purplelight", "color_red"});
    break;
  case Type::Air:
    game::blipColour(blip, {"color_yellow"});
    break;
  case Type::Ems:
    game::blipColour(blip, {"color_green", "color_greenlight", "color_white"});
    break;
  case Type::Count:
    break;
  }
  game::blipScale(blip, 1.3f);
}

bool onScreen(const Entity& e)
{
  float x = 0, y = 0;
  return game::screenPos(game::pos(e), &x, &y) && x > 0.f && x < 1.f && y > 0.f && y < 1.f;
}

// SOUND: the siren sounds (responding Code 3, or after a runner); otherwise lights only.
void sirenUpkeep(Unit& u, double now, bool sound)
{
  if (!u.code3 || now < u.nextSiren || !game::exists(u.car))
    return;
  u.nextSiren = now + 2.0;
  if (!sound)
  {
    fleet::lightsOnly(u.car);
    return;
  }
  game::siren(u.car, true); // AI driving can switch it off: keep it on while responding
  // The sound is a separate "muted" flag on the car: when the lights are on but it's silent, unmute again.
  constexpr uint64_t kSirenAudioOn = 0xC32047AEEAF9E21Bull, kMutedSirens = 0xA8F21F3C1960BF50ull;
  const bool lit = game::has(kIsSirenOn) && VEHICLE::IS_VEHICLE_SIREN_ON(u.car) != FALSE;
  const bool loud = game::has(kSirenAudioOn) && (vh::invoke<uint64_t>(kSirenAudioOn, u.car) & 0xFF);
  if (lit && !loud && game::has(kMutedSirens))
    vh::invoke<void>(kMutedSirens, u.car, FALSE);
  if (!u.sirenChecked && now - u.progressAt > 3.0)
  {
    u.sirenChecked = true;
    constexpr uint64_t kLawVehicle = 0x1A222320871FDED3ull, kVehicleClass = 0xB9A1D69F41F0839Eull; // VISE
    const int law = game::has(kLawVehicle) ? int(vh::invoke<uint64_t>(kLawVehicle, u.car) & 0xFF) : -1;
    const int cls = game::has(kVehicleClass) ? int(vh::invoke<uint64_t>(kVehicleClass, u.car) & 0xFF) : -1;
    core::log("backup: %s 3 s in: lights %d, siren sound %d, law enforcement %d, class %d, light bar %d, lit %d",
              kNames[int(u.type)], lit ? 1 : 0, loud ? 1 : 0, law, cls, elights::lightBar(u.car), elights::lit(u.car) ? 1 : 0);
  }
}

// A unit that can't get through is never dropped on the scene: it's moved to a road `lo`-`hi` m from the
// target, at least `fromMe` m from you and not in front of your camera, and drives in from there. FALSE: none
// found (the unit just keeps driving).
bool relocateOutOfView(const Vehicle& car, Vector3 target, float lo, float hi, float fromMe)
{
  if (fleet::building(car) || onScreen(car))
    return false; // still taking its parts: moved once it's whole
  const Vector3 me = game::pos(game::me()), cam = game::camPos(), fwd = game::camForward();
  for (float dist : {(lo + hi) / 2.f, hi, lo + 10.f, hi - 20.f})
  {
    Vector3 at;
    float h = 0.f;
    if (!fleet::roadNear(target, dist, &at, &h))
      continue;
    const float ds = game::dist2d(at, target), dm = game::dist2d(at, me);
    if (ds < lo || ds > hi + 30.f || dm < fromMe)
      continue;
    const float dx = at.x - cam.x, dy = at.y - cam.y;
    const float len = std::max(1.f, std::sqrt(dx * dx + dy * dy));
    if ((dx * fwd.x + dy * fwd.y) / len > 0.32f && dm < 250.f)
      continue; // you'd see it appear
    if (game::dist2d(game::pos(car), target) < ds + 20.f)
      return false; // it's no further back than that already
    game::teleport(car, game::vec(at.x, at.y, at.z + 0.5f));
    game::setHeading(car, h);
    core::log("backup: a stuck unit was moved to a road %.0f m from where it's going (%.0f m from you)", ds, dm);
    return true;
  }
  return false;
}

// Keep a moving target instead of restarting a drive-to whenever the player moves.
bool followCruiser(Unit& u, const Ped& driver, const Vehicle& target, float distance, double now)
{
  if (!game::exists(target) || target==u.car || !game::has(0xF9D91C4903ABA560ull))
    return false;
  const int gap=12+5*u.stopBay;
  const bool changed=u.following!=target;
  if (changed || distance<gap+30.f || game::speed(u.car)>1.f || game::speed(target)<3.f)
    u.stoppedSince=-1;
  else if (u.stoppedSince<0)
    u.stoppedSince=now;
  if (changed || (u.stoppedSince>=0 && now-u.stoppedSince>=9.0))
  {
    TASK::TASK_VEHICLE_FOLLOW(driver,u.car,target,32.f,Hash(game::drive::kNormal),gap,FALSE);
    u.following=target;
    u.stoppedSince=-1;
    u.chaseTarget=Ped{};
    u.taskedAt=-1e9;
    core::log("backup: rolling escort, gap %d m, %s",gap,changed?"new vehicle":"stopped recovery");
  }
  return true;
}

// After a runner in a car. The chase task is given once for each target and kept: given again only when the unit
// hasn't closed in on them for 10 s (and isn't already right behind them).
void chase(Unit& u, const Ped& driver, const Ped& runner, double now)
{
  if(!game::exists(u.car)||!game::exists(driver)||game::driverOf(u.car)!=driver||
     !game::exists(runner)||game::dead(runner)||!game::inVehicle(runner))return;
  const Vehicle target=game::vehicleOf(runner);
  if(!game::exists(target)||target==u.car||game::driverOf(target)!=runner)return;
  const float d = game::dist(game::pos(u.car), game::pos(runner));
  u.following=Vehicle{};
  const bool fresh = u.chaseTarget != runner;
  if (!fresh && d < u.chaseBest - 5.f)
    u.chaseBest = d, u.chaseProgressAt = now;
  const bool blocked = !fresh && d > 45.f && now-u.chaseProgressAt >= 6.0 && game::speed(u.car)<1.5f;
  if (!fresh && !blocked && (game::speed(u.car)>1.5f || now - u.chaseProgressAt < 10.0 || d < 35.f))
    return;
  if (blocked || !game::driveChase(driver, u.car, runner))
  {
    // Try a road approach when the native chase cannot get moving. Re-evaluate
    // the moving target on the next driving tick instead of chasing an old point.
    Vector3 road=game::pos(runner);
    float heading=0.f;
    Vector3 nearRoad;
    if (fleet::roadAt(road,&nearRoad,&heading)) road=nearRoad;
    game::driveTo(driver,u.car,road,30.f,game::drive::kRushed,12.f);
    u.chaseTarget=Ped{};
    core::log("backup: routing stalled unit toward pursuit (%.0f m)",d);
    return;
  }
  if (game::has(0x5341B1229C649BD0ull))
    TASK::SET_TASK_VEHICLE_CHASE_IDEAL_PURSUIT_DISTANCE(driver, 20.f);
  if (!fresh)
    core::log("backup: %s not closing in on the suspect (%.0f m): chase given again", kNames[int(u.type)], d);
  u.chaseTarget = runner;
  u.chaseBest = d;
  u.chaseProgressAt = now;
}

bool repositionForPursuit(const Vehicle& car, Vector3 suspect)
{
  return relocateOutOfView(car, suspect, 150.f, 300.f, 120.f);
}

bool crewAndStart(Unit& u, const std::vector<std::vector<std::string>>& crew, float heading)
{
  const Type t=u.type;
  static const int seats[] = {-1, 0, 1, 2, 3, 4};
  for (size_t i = 0; i < crew.size(); ++i)
  {
    Ped p = fleet::spawnPed(crew[i], game::offset(u.car, -3.f, float(i), 0.f), heading);
    if (!game::exists(p))
    {
      if (u.preparing && i==0) return false;
      continue;
    }
    Member m;
    m.ped = p;
    m.seat = seats[i % 6];
    m.slot = g_nextSlot++;
    game::keep(p);
    game::claim(p);
    game::ignoreWorld(p, true);
    // Loading a ped can yield to the game. Check again before using its seat.
    const bool valid = game::exists(u.car) && (!u.preparing ||
        (game::myVehicle()!=u.car && !game::dead(u.car) && game::seatFree(u.car,m.seat)));
    const bool seated = valid && game::seatIn(p, u.car, m.seat);
    if (u.preparing && !seated)
    {
      game::unclaim(p);
      game::removePed(p);
      if (i==0 || !game::exists(u.car) || game::myVehicle()==u.car) return false;
      continue;
    }
    if (police(t))
    {
      game::armBasic(p);
      game::setAccuracy(p, t == Type::Swat ? 70 : 45);
    }
    m.badge=int(u.crew.size());
    u.crew.push_back(m);
  }
  if (u.crew.empty()) return false;
  core::log("backup: crew of %d seated in completed vehicle",int(u.crew.size()));
  game::engine(u.car, true);
  if (u.code3)
  {
    game::siren(u.car, true);
    elights::keep(u.car, true);
  }
  return true;
}

enum class BuildState { Wait, Start, Cancel };
BuildState readiness(Unit& u, double now)
{
  if (u.stage==Stage::Leaving || !duty::on() || (u.pursuitUnit && !pursuit::active()) ||
      !game::exists(u.car) || game::dead(u.car) ||
      game::myVehicle()==u.car || now-u.dispatchedAt>24.0) return BuildState::Cancel;
  if (fleet::held(u.car) || fleet::building(u.car))
  {
    u.readySince=0;
    return BuildState::Wait;
  }
  if (!u.readySince) u.readySince=now;
  return now-u.readySince>=0.5 ? BuildState::Start : BuildState::Wait;
}

bool spawn(Type t, bool forPursuit)
{
  const bool patrol=t==Type::Patrol2 || t==Type::Patrol3;
  if (patrol && preparingPatrol()) return false;
  bool factory=false;
  const Vector3 here = game::pos(game::me());
  const std::string code = duty::departmentCode();
  const bool sheriff = duty::department().find("Sheriff") != std::string::npos;
  Unit u;
  u.type = t;
  u.code3 = t != Type::Patrol2;
  u.pursuitUnit = forPursuit;

  Vector3 at;
  float heading = 0.f;
  std::vector<fleet::Model> models;
  std::vector<std::vector<std::string>> crew;
  switch (t)
  {
  case Type::Patrol2:
  case Type::Patrol3:
    models = fleet::forDepartment(duty::departmentKey(), code, sheriff);
    factory=useFactoryPatrol(models,duty::departmentKey());
    crew = {duty::streetOfficers(code, false), duty::streetOfficers(code, core::chance(0.4f))};
    break;
  case Type::Swat:
    models = {fleet::riotVan()};
    for (const fleet::Model& m : fleet::forDepartment(duty::departmentKey(), code, sheriff))
      models.push_back(m);
    for (int i = 0; i < 4; ++i)
      crew.push_back({core::fmt("s_m_x_%s_tactical%s_00", code.c_str(), i % 2 ? "heavy" : "light"),
                      core::fmt("s_m_x_%s_tacticallight_00", code.c_str()), "s_m_x_aa_lightarmoredswat_00",
                      "s_m_x_aa_armoredswat_00"});
    break;
  case Type::Ems:
    // The base ambulance (its own light bar) first; the kit version 2 if it can't be made.
    models = {fleet::ambulance(), {game::modelKey("ambulance2"), {0xFA358EC9u}, "Ambulance (version 2)"}};
    crew = {{"s_m_x_aa_emt_00"}, {core::chance(0.5f) ? "s_f_x_aa_emt_00" : "s_m_x_aa_emt_00", "s_m_x_aa_emt_00"}};
    break;
  case Type::Air:
    models = {fleet::helicopter()};
    crew = {{"s_m_x_vc_policehelicopter_00", duty::streetOfficers(code, false).front()}};
    break;
  case Type::Count:
    return false;
  }

  if (t == Type::Air)
  {
    const float a = core::randFloat(0.f, 6.283f);
    at = game::vec(here.x + std::cos(a) * 260.f, here.y + std::sin(a) * 260.f, here.z + 75.f);
    heading = std::atan2(-(here.x - at.x), here.y - at.y) * 57.29578f;
  }
  // Close enough to be there in well under a minute, far enough to come in out of sight. (Further out, the road
  // home can loop a long way round: a unit 220 m off can have a 1 km drive.)
  // (Not on top of you: 70 m+ away and out of sight when it can be. Pursuit units come in on the chase's road.)
  else if (!(!forPursuit && fleet::awaySpot(here, 110.f, 170.f, 70.f, &at, &heading)) &&
           !fleet::roadNear(here, forPursuit ? 200.f : 110.f, &at, &heading) &&
           !fleet::roadNear(here, 90.f, &at, &heading))
  {
    core::log("backup: no road found to bring a unit in on");
    return false;
  }
  const double tCar = core::now();
  u.car = factory ? fleet::spawnVehicle(models, at, heading, "", "") :
                    fleet::spawnVehicle(models, at, heading, t == Type::Ems ? "EMS" : duty::departmentKey(), code);
  const double carMs = (core::now() - tCar) * 1000.0;
  if (!game::exists(u.car))
  {
    core::log("backup: no vehicle could be made for %s", kNames[int(t)]);
    return false;
  }
  game::keep(u.car);
  if (patrol)
  {
    u.preparing=true;
    u.roster=std::move(crew);
    u.heading=heading;
    fleet::holdUntilBuilt(u.car);
    core::log("backup: preparing empty %s patrol car, %.0f ms", factory ? "factory" : "agency",carMs);
  }
  else if (!crewAndStart(u,crew,heading))
  {
    removeUnit(u);
    return false;
  }
  u.blip = game::blipAdd(game::pos(u.car), t == Type::Ems ? "blip_style_friendly" : "blip_style_cop_persistent", nullptr);
  colourBlip(u.blip, t);
  const double now = core::now();
  u.progressAt = now;
  u.dispatchedAt = now;
  u.deadline = now + 20.0; // not there by then: brought in close
  if (t == Type::Air && game::has(kHeliChase))
    TASK::TASK_HELI_CHASE(driverOf(u), game::me(), game::vec(0.f, 0.f, 45.f));
  core::log("backup: %s dispatched %.0f m away", kNames[int(t)], game::dist(here, at));
  // Keep the same space even when an earlier unit leaves.
  if (police(t)) {
    bool taken[kMaxUnits]={};
    for (const auto& other:g_units)
      if (police(other.type) && other.stopBay<kMaxUnits) taken[other.stopBay]=true;
    while(u.stopBay+1<kMaxUnits && taken[u.stopBay]) ++u.stopBay;
  }
  g_units.push_back(u);
  return true;
}

void startLeaving(Unit& u, double now)
{
  // A runner an officer was still cuffing: the cuffs go on now (they're yours), not left half done.
  for (Member& m : u.crew)
    if (m.arresting.valid())
    {
      if (game::exists(m.arresting) && !game::dead(m.arresting) && !contacts::inCustody(m.arresting))
        contacts::arrest(m.arresting, true);
      m.arresting = Ped{};
    }
  u.stage = Stage::Leaving;
  u.leaveAt = now;
  if (u.preparing) return;
  u.leaveFrom = game::exists(u.car) ? game::pos(u.car) : game::pos(game::me());
  if (game::exists(u.car))
  {
    game::siren(u.car, false);
    elights::keep(u.car, false);
  }
  for (Member& m : u.crew)
    if (game::exists(m.ped) && !(game::inVehicle(m.ped) && game::vehicleOf(m.ped) == u.car))
      game::enterVehicle(m.ped, u.car, m.seat, 2.f);
  if (u.type == Type::Air && game::has(kHeliChase))
    TASK::TASK_HELI_CHASE(driverOf(u), game::me(), game::vec(500.f, 500.f, 150.f));
}

// The officer cuffs a runner they caught: up to them, the game's arrest move, and then the suspect is in your
// custody (cuffed, ready for your car or the transport unit). TRUE while busy with it.
bool arrestStep(Member& m, double now)
{
  const Ped s = m.arresting;
  if (!s.valid())
    return false;
  if (!game::exists(s) || game::dead(s) || contacts::inCustody(s))
  {
    m.arresting = Ped{};
    return false;
  }
  if (game::inVehicle(m.ped))
  {
    game::leaveVehicle(m.ped);
    return true;
  }
  const float d = game::dist(game::pos(m.ped), game::pos(s));
  if (m.arrestAt == 0)
  {
    if (d < 1.8f || now - m.arrestSince > 20.0)
    {
      if (d >= 1.8f)
        game::teleport(m.ped, game::offset(s, 0.f, -0.9f, 0.f)); // couldn't reach them: only ever a step away
      game::clearTasks(m.ped, false);
      game::arrestAnim(m.ped, s);
      m.arrestAt = now;
      core::log("backup: officer cuffing %s", game::ref(s).c_str());
    }
    else if (now >= m.nextTask)
    {
      game::goTo(m.ped, s, 1.0f, d > 8.f ? 3.f : 1.f);
      m.nextTask = now + 2.0;
    }
    return true;
  }
  // The move done (or not taken): the cuffs go on and they're yours.
  if (game::cuffed(s) || now - m.arrestAt > 7.0)
  {
    contacts::arrest(s, true);
    radio::say("Suspect in custody.");
    m.arresting = Ped{};
    m.arrestAt = 0;
    m.target = Ped{};
    m.nextTask = now + 2.0;
    return false;
  }
  return true;
}

// An officer about to fight: goes after the shooter (advances from cover to cover, chases on foot, never
// flees), with a gun in hand.
void readyToFight(const Ped& p)
{
  // This build's combat attribute numbers (VISE's eCombatAttributes for 1.0.2.1, not GTA V's: those set "can
  // arrest" and the like): 7 always fight, 16 can charge, 17 chase on foot, 23 fight armed peds unarmed, 43 never
  // flee from combat, 102 use cover.
  constexpr int kAlwaysFight = 7, kCanCharge = 16, kChaseOnFoot = 17, kCanFightArmedWhenUnarmed = 23, kNoFlee = 43,
                kUseCover = 102;
  // (102 use cover left out until it has run safely: config flag 801 crashed the game; ids up to 58 have run fine.)
  (void)kUseCover;
  for (int a : {kAlwaysFight, kCanFightArmedWhenUnarmed, kChaseOnFoot, kCanCharge, kNoFlee})
    PED::SET_PED_COMBAT_ATTRIBUTES(p, a, TRUE);
  PED::SET_PED_COMBAT_ABILITY(p, 2);
  PED::SET_PED_COMBAT_MOVEMENT(p, 2); // will advance
  PED::SET_PED_COMBAT_RANGE(p, 0);    // close
  if (!game::armed(p))
    game::armBasic(p);
}

// With nobody to chase or fight: the officer looks busy working the scene. With a body near, one kneels by it or
// photographs it; with your prisoners near, one stands guard by them; otherwise each picks something an officer
// does on scene (notes, the clipboard or tablet, photos, a phone call, looking the area over, standing guard)
// near you, for half a minute or so, then something else. Walk off and they stop and follow you.
void busyOnScene(Unit& u, Member& m, double now, float d)
{
  (void)u;
  const Ped self = game::me();
  // No "Police Guard" (797321EB, hitches the duty belt over and over) and no "Stand Inspect" (A1784D18, arms up
  // as if on a pull-up bar).
  constexpr uint32_t kNotebook = 0x34609DACu, kClipboard = 0xD5BA327Du, kTablet = 0x671519D0u,
                     kPhone1 = 0x924F0761u, kPhone2 = 0x8EC5546Eu, kPhonePhoto = 0xF7356024u, kCamera = 0x7A36875Au,
                     kArms = 0x03F4C5C7u;
  // Only scenarios whose names say what they are (no unnamed "kneel"/"squat" ones: some are gym moves). Any that
  // still looks silly can be listed in lpdfr.ini backup_idle_skip=HASH,HASH (the log names each one played).
  static std::vector<uint32_t> s_skip;
  static bool s_loaded = false, s_scenarios = false;
  if (!s_loaded)
  {
    s_loaded = true;
    core::Ini ini;
    ini.load(core::iniPath());
    // The game's scenarios are off unless asked for: some of them look like gym moves (pull-ups) on an officer,
    // and which one does it couldn't be pinned down. Without them officers stand by, face what they're watching
    // and look around.
    s_scenarios = ini.geti("backup_idle_scenarios", 0) != 0;
    std::string list = ini.get("backup_idle_skip");
    for (char& ch : list)
      if (ch == ',' || ch == ';')
        ch = ' ';
    for (const char* c = list.c_str(); *c;)
    {
      char* end = nullptr;
      const unsigned long h = std::strtoul(c, &end, 16);
      if (end == c)
        break;
      if (h)
        s_skip.push_back(uint32_t(h));
      c = end;
    }
  }
  auto play = [&](uint32_t h, uint32_t fallback) {
    if (!s_scenarios)
    {
      // Stand and watch: the body or prisoner they're seeing to, else the scene around you.
      const std::vector<Ped> held = contacts::custodyOnFoot();
      const Ped look = m.busyWith.valid() && game::exists(m.busyWith) ? m.busyWith
                       : !held.empty() && core::chance(0.5f)           ? held.front()
                                                                        : self;
      manner::face(m.ped, look);
      return;
    }
    if (std::find(s_skip.begin(), s_skip.end(), h) != s_skip.end())
      h = fallback;
    game::scenario(m.ped, h);
    core::log("backup: officer on scene plays scenario %08X", h);
  };
  // Walked off (or never close): stop what they're doing and come along.
  if (d > 14.f)
  {
    if (m.busyPlaying)
    {
      game::clearTasks(m.ped, false);
      m.busyPlaying = false;
    }
    m.busyUntil = 0;
    game::follow(m.ped, self, slotOffset(m.slot), d > 25.f ? 3.f : 2.f);
    m.nextTask = now + 3.0;
    return;
  }
  // Going to a body or a prisoner: there yet?
  if (!m.busyPlaying && m.busyWith.valid() && game::exists(m.busyWith))
  {
    if (game::dist(game::pos(m.ped), game::pos(m.busyWith)) > 1.8f && now < m.busyUntil)
    {
      game::follow(m.ped, m.busyWith, game::vec(1.1f, 0.4f, 0.f), 1.f);
      m.nextTask = now + 2.0;
      return;
    }
    if (s_scenarios) manner::face(m.ped, m.busyWith);
    const bool dead = game::dead(m.busyWith);
    play(dead ? (core::chance(0.5f) ? kCamera : (core::chance(0.5f) ? kNotebook : kPhonePhoto)) : kArms, kArms);
    m.busyPlaying = true;
    m.busyUntil = now + core::randFloat(18.f, 30.f);
    m.nextTask = now + 3.0;
    return;
  }
  if (now < m.busyUntil && (m.busyPlaying || m.busyWith.valid()))
  {
    m.nextTask = now + 3.0;
    return;
  }
  // Something new to do.
  if (m.busyPlaying)
    game::clearTasks(m.ped, false);
  m.busyPlaying = false;
  m.busyWith = Ped{};
  const Vector3 here = game::pos(self);
  constexpr uint64_t kIsPedMale = 0x8B7745B99260A055ull;
  const bool male = !game::has(kIsPedMale) || PED::IS_PED_MALE(m.ped) != FALSE;
  auto assigned=[&](const Ped& subject){
    for(const auto& unit:g_units) if(unit.stage==Stage::OnScene)
      for(const auto& other:unit.crew) if(other.ped!=m.ped &&
          (other.busyWith==subject || other.patient==subject)) return true;
    return false;
  };
  if (m.slot % 2 == 0)
    for (const Ped& b : game::casualties(here, 35.f))
      if (game::exists(b) && game::dead(b) && !assigned(b))
      {
        m.busyWith = b;
        break;
      }
  // Your prisoners: someone keeps an eye on them.
  if (!m.busyWith.valid() && m.slot % 3 == 1)
  {
    const std::vector<Ped> held = contacts::custodyOnFoot();
    for (const auto& person:held) if(!assigned(person)) {m.busyWith=person;break;}
  }
  if (m.busyWith.valid())
  {
    m.busyUntil = now + 20.0; // time to get there
    m.nextTask = now;
    return;
  }
  // Otherwise: something an officer does on scene, a few steps from you.
  if (d > 7.f)
  {
    game::follow(m.ped, self, slotOffset(m.slot), 1.f);
    m.nextTask = now + 2.0;
    return;
  }
  std::vector<uint32_t> jobs = {kArms, kArms, kNotebook, kNotebook, kPhone1, kPhone2, kPhonePhoto};
  if (male)
    for (uint32_t j : {kClipboard, kTablet, kCamera})
      jobs.push_back(j);
  const uint32_t job = jobs[size_t(core::randInt(0, int(jobs.size()) - 1))];
  play(job, kArms);
  m.busyPlaying = true;
  m.busyUntil = now + core::randFloat(18.f, 35.f);
  m.nextTask = now + 3.0;
}

void onSceneMember(Unit& u, Member& m, double now, const std::vector<Ped>& threats, const std::vector<Ped>& runners)
{
  const Ped self = game::me();
  // Don't overwrite a leave-vehicle task with combat before the door opens.
  if (game::inVehicle(m.ped))
  {
    if (now>=m.nextTask)
    {
      game::leaveVehicle(m.ped);
      m.nextTask=now+2.5;
    }
    return;
  }
  if (arrestStep(m, now))
    return;
  // A fight: take on the nearest hostile suspect.
  Ped best;
  float bestD = 150.f;
  for (const Ped& t : threats)
  {
    if (!game::exists(t) || game::dead(t) || t==self || ours(t) || contacts::inCustody(t)) continue;
    const float d = game::dist(game::pos(t), game::pos(m.ped));
    if (d < bestD)
      bestD = d, best = t;
  }
  if (best.valid())
  {
    if (best!=m.target || m.tasing)
    {
      if (m.busyPlaying || m.tasing) game::clearTasks(m.ped,false);
      m.busyPlaying=false; m.busyWith=Ped{}; m.busyUntil=0;
      m.tasing=false; m.pushUntil=0; m.blindSince=0; m.nextTask=0;
      m.target=Ped{};
    }
    // Can't see the shooter for a few seconds (behind cover, round a corner): run in towards them, then fight
    // again from there. Officers find the fight rather than wait behind their car.
    const bool sees = (ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(m.ped, best, 17, FALSE) & 0xFF) != 0;
    if (sees || bestD < 12.f)
      m.blindSince = 0;
    else if (m.blindSince == 0)
      m.blindSince = now;
    if (m.pushUntil > now)
    {
      if (sees || bestD < 12.f)
        m.pushUntil = 0, m.nextTask = 0; // in sight: back to fighting
      else
        return;
    }
    if (m.blindSince != 0 && now - m.blindSince > 5.0 && !game::inVehicle(m.ped))
    {
      game::goTo(m.ped, best, 8.f, 2.f);
      m.pushUntil = now + 6.0;
      m.blindSince = now;
      m.target = best;
      return;
    }
    // Re-tasked when the target changes, or every few seconds while they aren't actually fighting it.
    const bool inCombat = (PED::IS_PED_IN_COMBAT(m.ped, best) & 0xFF) != 0;
    if (best != m.target || (now >= m.nextTask && !inCombat))
    {
      if (best != m.target)
        core::log("backup: officer %s engaging %s (%.0f m)", game::ref(m.ped).c_str(), game::ref(best).c_str(), bestD);
      readyToFight(m.ped);
      game::fight(m.ped, best);
      m.target = best;
      m.nextTask = now + 4.0;
    }
    return;
  }
  // A runner on foot nearby: run them down flat out (no shooting); the pursuit has them give up when an
  // officer reaches them, and the officer then cuffs them.
  Ped runner;
  float runnerD = 250.f;
  for (const Ped& r : runners)
  {
    if (!game::exists(r) || game::dead(r) || game::inVehicle(r) || r==self || ours(r) || contacts::inCustody(r)) continue;
    const float d = game::dist(game::pos(r), game::pos(m.ped));
    if (d < runnerD)
      runnerD = d, runner = r;
  }
  if (runner.valid())
  {
    if (m.busyPlaying || (m.tasing && m.target!=runner))
    {
      game::clearTasks(m.ped,false);
      m.busyPlaying=false; m.tasing=false; m.nextTask=0;
    }
    m.busyWith=Ped{}; m.busyUntil=0; m.blindSince=0; m.pushUntil=0;
    // Close behind a runner on foot, in clear sight: the taser. Once they're down, the officer closes in and the
    // pursuit has them give up (the officer cuffs them).
    constexpr uint64_t kIsRagdoll = 0xA7E3A4AAB81B1688ull;
    const bool down = game::has(kIsRagdoll) && (vh::invoke<uint64_t>(kIsRagdoll, runner) & 0xFF);
    const bool sees = (ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(m.ped, runner, 17, FALSE) & 0xFF) != 0;
    if (m.taser == 1 && !down && runnerD > 3.f && runnerD < 14.f && sees && (m.tasing || now>=m.nextTaser) &&
        (!m.tasing || now < m.nextTask))
    {
      if (!m.tasing)
      {
        WEAPON::SET_CURRENT_PED_WEAPON(m.ped, m.taserHash, TRUE, 0, FALSE, FALSE, 0);
        game::fight(m.ped, runner);
        m.tasing = true;
        m.target = runner;
        m.nextTask = now + 2.5;
        core::log("backup: officer %s tasing %s (%.0f m)", game::ref(m.ped).c_str(), game::ref(runner).c_str(), runnerD);
      }
      return;
    }
    if (m.tasing)
    {
      m.tasing = false;
      m.nextTaser=now+5.0;
      game::clearTasks(m.ped, false);
      m.nextTask = 0;
    }
    if (runner != m.target || now >= m.nextTask)
    {
      if (game::inVehicle(m.ped))
        game::leaveVehicle(m.ped);
      else
        game::goTo(m.ped, runner, 0.5f, 3.f);
      m.target = runner;
      m.nextTask = now + 1.5;
    }
    return;
  }
  if (m.tasing)
  {
    m.tasing = false;
    game::clearTasks(m.ped, false);
  }
  if (m.target.valid())
  {
    m.target = Ped{};
    game::clearTasks(m.ped, false);
    m.nextTask = 0;
  }
  if (now < m.nextTask || u.mounted)
    return;
  const float d = game::distTo(m.ped);
  // On a traffic stop, backup is there to help: the first officer covers the passenger side of the stopped car (a
  // step back from the rear door, watching the occupants), the others stand by you. Guns stay holstered.
  const Ped driver = contacts::stoppedDriverNear(45.f);
  const Vehicle stopped = game::exists(driver) && game::inVehicle(driver) ? game::vehicleOf(driver) : Vehicle{};
  if (game::exists(stopped) && game::speed(stopped)>.9f) {m.nextTask=now+1.2;return;}
  if (game::exists(stopped) && m.ped==driverOf(u))
  {
    // With your partner at the passenger side's rear door, this officer stands back behind them (not shoulder to
    // shoulder in the same spot).
    const Vector3 off = partner::present() ? game::vec(2.55f,-3.5f-2.2f*u.stopBay,0.f)
                                          : game::vec(2.0f,-1.3f-2.2f*u.stopBay,0.f);
    const Vector3 spot = game::offset(stopped, off.x, off.y, 0.f);
    if (game::dist(game::pos(m.ped), spot) > 1.5f)
      game::follow(m.ped, stopped, off, game::dist(game::pos(m.ped), spot) > 12.f ? 2.f : 1.f);
    else {
      manner::face(m.ped,driver);
      if(u.coveredDriver!=driver && d<18.f && !contacts::highRisk(driver)){
        u.coveredDriver=driver;
        rp::talk(m.ped,partner::present()||u.stopBay>0?23:22);
      }
    }
    m.nextTask = now + core::randFloat(2.6f,4.2f);
    return;
  }
  if (game::exists(stopped))
  {
    if(m.seat==0 && game::exists(u.car) && game::distTo(u.car)<34.f) {
      const Vector3 corner=game::offset(u.car,1.8f,-1.1f,0.f);
      const float gap=game::dist(game::pos(m.ped),corner);
      if(gap>1.7f) game::follow(m.ped,u.car,game::vec(1.8f,-1.1f,0.f),gap>12.f?2.f:1.f);
      else manner::face(m.ped,stopped);
    }
    else if (d > 4.f)
      game::follow(m.ped, self, slotOffset(m.slot), manner::pace(d,game::speed(self)));
    else
      manner::face(m.ped, stopped);
    m.nextTask = now + 4.0;
    return;
  }
  // Leave one officer per car free to accompany the player, even if another
  // officer is busy watching a detainee or documenting the scene.
  if (m.ped==driverOf(u))
  {
    if (m.busyPlaying) game::clearTasks(m.ped,false);
    m.busyPlaying=false; m.busyWith=Ped{}; m.busyUntil=0;
    if (d>5.2f) {
      game::follow(m.ped,self,slotOffset(m.slot),manner::pace(d,game::speed(self)));
      m.nextTask=now+core::randFloat(1.6f,2.5f);
    } else {
      if (game::speed(self)<.7f && core::chance(.35f)) manner::face(m.ped,self);
      m.nextTask=now+core::randFloat(2.2f,3.8f);
    }
    return;
  }
  busyOnScene(u, m, now, d);
}

const char* unitName(int i){
 static const char* names[]={"3 Adam 14","6 Mary 12","2 Lincoln 30","5 David 16"};
 return names[i%4];
}
void reportArrival(Unit& u){
 if(!police(u.type)||u.crew.empty()||u.arrivalReported)return;
 u.arrivalReported=true;
 const auto id=std::to_string(u.stopBay);
 std::string n=unitName(u.stopBay);
 bool second=u.crew.front().badge==1;
 radio::sayClips(n+(second?" Bravo, I am here with you.":" on scene. I have your back."),{(second?"adv_f":"adv_m")+id},true);
 static double last=-100;
 double now=core::now();
 if(now-last>18.0&&!callouts::pending()){
   radio::sayClips("Copy that. Hold the scene and keep us posted.",{"adv_d"},true);
   last=now;
 }
}
void tickUnit(Unit& u, double now, const std::vector<Ped>& threats, const std::vector<Ped>& runners)
{
  const Ped self = game::me();
  const Ped driver = driverOf(u);
  if (game::exists(u.car))
    game::blipMove(u.blip, game::pos(u.car));

  if (u.stage == Stage::Leaving)
  {
    if (game::exists(driver) && now - u.leaveAt > 3.0 && now >= u.nextTask && u.type != Type::Air)
    {
      bool allIn = true;
      for (Member& m : u.crew)
        allIn = allIn && game::inVehicle(m.ped) && game::vehicleOf(m.ped) == u.car;
      if (!allIn && now-u.leaveAt>12.0 && game::exists(u.car)) {
        allIn=true;
        for(auto& m:u.crew) {
          if(!game::exists(m.ped) || game::dead(m.ped) || (game::inVehicle(m.ped) && game::vehicleOf(m.ped)==u.car)) continue;
          if(!game::inSight(m.ped) && !game::inSight(u.car) && game::seatFree(u.car,m.seat)
              && game::seatIn(m.ped,u.car,m.seat)) continue;
          allIn=false;
          if(game::seatFree(u.car,m.seat)) game::enterVehicle(m.ped,u.car,m.seat,1.f);
        }
        u.nextTask=now+5.0;
      }
      if (allIn && game::exists(u.car) && game::driverOf(u.car)==driver)
      {
        game::driveWander(driver, u.car, 18.f, game::drive::kNormal);
        u.nextTask = now + 30.0;
      }
    }
    return;
  }

  // ---- Air unit: overhead, on the suspect in a pursuit ----
  if (u.type == Type::Air)
  {
    // Shot down (or its pilot is): it's out of the fight, and its slot is freed.
    if (!game::exists(u.car) || game::dead(u.car) || !game::exists(driver) || game::dead(driver))
    {
      core::notify("Air One is down!");
      startLeaving(u, now);
      return;
    }
    if (now >= u.nextTask && game::exists(driver) && game::has(kHeliChase))
    {
      // The runner nearest the helicopter, however far from you.
      const Ped target = nearestRunner(game::exists(u.car) ? game::pos(u.car) : game::pos(self), 8000.f);
      Vector3 seen;
      double looking = 0;
      if (target.valid() && pursuit::airSearchFor(target, &seen, &looking))
      {
        // Not spotted yet: it doesn't know where they are. It circles where they were last seen, wider as the
        // search goes on (40 m, out to 250 m). The chase task follows an entity, so it's given on you with the
        // offset from you to the point on the circle, every 3 s.
        const float radius = std::min(250.f, 40.f + 3.f * float(looking));
        u.sweepAngle += std::min(1.2f, 3.f * 22.f / radius); // about 22 m/s round the circle
        const Vector3 me = game::pos(self);
        const Vector3 at = game::vec(seen.x + radius * std::cos(u.sweepAngle), seen.y + radius * std::sin(u.sweepAngle), seen.z);
        TASK::TASK_HELI_CHASE(driver, self, game::vec(at.x - me.x, at.y - me.y, at.z - me.z + 50.f));
        u.nextTask = now + 3.0;
      }
      else
      {
        TASK::TASK_HELI_CHASE(driver, target.valid() ? target : self, game::vec(0.f, 0.f, 45.f));
        u.nextTask = now + 6.0;
      }
      u.stage = Stage::OnScene;
    }
    return;
  }

  // ---- Driving in ----
  // Lost its car or its driver on the way: it can't come, its slot is freed.
  if (u.stage == Stage::Responding && (!game::exists(u.car) || !game::exists(driver) || game::dead(driver)))
  {
    startLeaving(u, now);
    return;
  }
  if (u.stage == Stage::Responding)
  {

    if (!game::exists(driver) || !game::exists(u.car))
      return;
    // Pursuit units go after the suspect, everyone else comes to you.
    const Ped runner = police(u.type) ? nearestRunner(game::pos(u.car), 2000.f, u.chaseTarget) : Ped{};
    const bool chasingCar = game::exists(runner) && game::inVehicle(runner);
    if(!chasingCar && u.chaseTarget.valid()){
      u.chaseTarget=Ped{};u.hasRoadGoal=false;u.taskedAt=-1;u.nextTask=now;
    }
    Vector3 goal = runner.valid() ? game::pos(runner) : game::pos(self);
    // On a traffic stop: pull up behind your car (about 9 m back, in line with it), lights on, as a cover unit does.
    bool behindStop = false;
    if (!runner.valid() && police(u.type) && u.type != Type::Swat)
    {
      const Ped stoppedDriver = contacts::stoppedDriverNear(60.f);
      const Vehicle mine = contacts::lastVehicle();
      if (game::exists(stoppedDriver) && game::exists(mine) && mine != u.car &&
          game::dist(game::pos(mine), game::pos(self)) < 45.f)
      {
        goal = game::offset(mine, 0.f, -manner::stopGap(u.stopBay), 0.f);
        behindStop = true;
      }
    }
    const float d = game::dist(game::pos(u.car), goal);
    sirenUpkeep(u,now,!(behindStop && d<40.f && threats.empty()));
    if (u.brakingIn && (runner.valid() || !threats.empty() || d>55.f)) {
      game::unhalt(driver,u.car);u.brakingIn=false;u.nextTask=now;u.taskedAt=-1e9;
    }
    // Join a rolling patrol without first halting and unloading the crew.
    if (police(u.type) && !runner.valid() && !behindStop && threats.empty() &&
        game::inVehicle(self) && (game::speed(self)>2.f || u.following.valid()) && game::driverOf(u.car)==driver &&
        game::myVehicle()!=u.car && game::exists(game::myVehicle()) && game::has(0xF9D91C4903ABA560ull))
    {
      if (u.brakingIn) {game::unhalt(driver,u.car);game::ignoreWorld(driver,true);u.brakingIn=false;}
      followCruiser(u,driver,game::myVehicle(),d,now);
      if (d<55.f) {
        u.stage=Stage::OnScene; u.mounted=true; u.nextTask=now; u.nextSiren=0;
        reportArrival(u);
      }
      return;
    }
    if (u.following.valid()) {
      u.following=Vehicle{}; u.nextTask=now; u.taskedAt=-1e9;
      u.progressAt=now;u.best=d;u.dispatchedAt=now;u.deadline=now+30.0;
    }
    if (d < u.best - 8.f)
      u.best = d, u.progressAt = now;
    // Brought in close once already and still not there: the crew get out and walk the rest.
    const bool giveUpDriving = (u.broughtClose > 0 && now - u.progressAt > 20.0 && d < 120.f) || (now - u.progressAt > 45.0 && d < 80.f);
    // Under fire: they stop where they are once close and fight on foot.
    const bool fight = police(u.type) && !threats.empty() && d < 80.f;
    // Let a unit making progress finish its approach even after the recovery timer expires.
    const double age = now - u.dispatchedAt;
    const bool stuckClose = d < 70.f && age > 8.0 && now-u.progressAt>7.0 && game::speed(u.car) < 1.f;
    const bool movedNoGood = u.movedAt > 0 && now - u.movedAt > 10.0 && d < 110.f;
    const bool stillApproaching = police(u.type) && game::speed(u.car)>2.f && now-u.progressAt<10.0;
    const bool late = !chasingCar && !stillApproaching && ((!runner.valid() && age > 30.0) || stuckClose || movedNoGood);
    if (late && !giveUpDriving && d >= 28.f)
      core::log("backup: %s gets out %.0f m away after %.0f s (%s)", kNames[int(u.type)], d, age,
                age > 30.0 ? "30 s up" : stuckClose ? "can't get closer" : "still not through after being moved");
    // Only recover a stuck vehicle if both the move and the destination are out of view.
    if (late && !u.brakingIn && age>30.0 && d>60.f && !onScreen(u.car))
      relocateOutOfView(u.car, goal, 25.f, 100.f, 25.f);
    const bool closeEnough = behindStop ? (d < 4.5f || (d < 12.f && game::stopped(u.car) && age > 6.0))
                                        : (d < 28.f || (d < 45.f && game::stopped(u.car)));
    const bool arrived = !chasingCar && (u.brakingIn || closeEnough || giveUpDriving || fight || late);
    if (arrived)
    {
      const bool calm=police(u.type) && !runner.valid() && threats.empty() && u.type!=Type::Swat;
      if (!u.brakingIn || now>=u.brakeCheck) {
        game::haltVehicle(u.car,driver);
        u.brakeCheck=now+2.0;
      }
      if (calm && game::speed(u.car)>1.25f) {
        u.brakingIn=true;
        if(u.code3) fleet::lightsOnly(u.car);
        return;
      }
      u.brakingIn=false;
      u.chaseTarget = Ped{};
      if (u.code3)
        fleet::lightsOnly(u.car);
      for (Member& m : u.crew)
        if (game::exists(m.ped) && !game::dead(m.ped))
        {
          if (calm && m.seat>=0)
            m.nextTask=now+core::randFloat(.45f,1.15f)+.2*m.seat;
          else {
            game::leaveVehicle(m.ped);
            m.nextTask=now+2.5;
          }
        }
      u.mounted = false;
      u.retryBoard = now + 4.0;
      u.stage = Stage::OnScene;
      if(police(u.type)) reportArrival(u); else radio::say(core::fmt("%s on scene.", u.type == Type::Ems ? "Medic unit" : u.type == Type::Swat ? "SWAT" : "Backup unit"));
      if (!police(u.type) && u.type != Type::Ems)
        radio::react(driver, radio::Line::BackupOfficer);
      return;
    }
    if (runner.valid() && (!chasingCar || game::speed(u.car)<1.5f) && (now - u.progressAt > 25.0 || now >= u.deadline))
    {
      // A pursuit unit that can't get through: never dropped onto the chase. It's moved to a road well back
      // from the suspect, out of your view, and drives in from there (once in a while, and only when far).
      u.progressAt = now;
      u.best = 1e9f;
      u.deadline = now + 45.0;
      if (d > 300.f && repositionForPursuit(u.car, goal))
      {
        u.chaseTarget = Ped{}; // somewhere else now: the chase is given afresh
        ++u.broughtClose;
        u.nextTask = now;
      }
    }
    else if (!stillApproaching && !chasingCar && (now - u.progressAt > 15.0 || now >= u.deadline))
    {
      // Stuck, lost or just too slow: never dropped on the scene. Moved to a road out of your sight and it
      // drives in from there; each time it still doesn't get through, the road it's put on is closer
      // (120-200 m, then 70-120 m, then 45-75 m), so it always gets there in the end.
      static const float kLo[] = {80.f, 55.f, 40.f}, kHi[] = {130.f, 85.f, 60.f}, kFromMe[] = {70.f, 50.f, 35.f};
      // Closer each time, and by the time it's been 20 s straight to 40-60 m.
      const int step = std::max(std::min(u.broughtClose, 2), now - u.dispatchedAt > 18.0 ? 2 : 0);
      if (game::dist(game::pos(u.car), goal) > kHi[step] + 20.f &&
          relocateOutOfView(u.car, goal, kLo[step], kHi[step], kFromMe[step]))
      {
        ++u.broughtClose;
        u.movedAt = now;
        u.taskedAt = -1e9;
        u.chaseTarget = Ped{};
        core::log("backup: %s moved closer, out of sight (%d)", kNames[int(u.type)], u.broughtClose);
      }
      u.progressAt = now;
      u.best = 1e9f;
      u.deadline = now + 10.0;
      u.nextTask = now; // drive on at once
    }
    if (now >= u.nextTask)
    {
      if (chasingCar)
        chase(u, driver, runner, now);
      else
      {
        u.chaseTarget = Ped{};
        // Drive to the road beside the goal: the game finds no route to a point off the road (a car park, a
        // lawn, a station lot) and the car just sits there.
        if (behindStop)
        {
          // Behind your car: straight there (it's on the road already), easing in for the last stretch.
          u.roadGoal = goal;
          u.roadFor = goal;
          u.hasRoadGoal = true;
          const float desired=manner::approach(d,u.code3);
          if (u.taskedAt<0 || game::dist2d(u.taskedTo, goal)>4.f ||
              (now-u.taskedAt>9.0 && now-u.progressAt>8.0 && game::speed(u.car)<1.f))
          {
            game::driveTo(driver, u.car, goal, manner::approach(d,u.code3), game::drive::kNormal, 1.5f);
            u.approachSpeed=desired;
            u.taskedTo = goal;
            u.taskedAt = now;
          }
          else if (desired!=u.approachSpeed && game::has(0x82CE26F7A3647B42ull)) {
            TASK::SET_DRIVE_TASK_CRUISE_SPEED(driver,desired);
            u.approachSpeed=desired;
          }
          u.nextTask = now + 1.0;
          return;
        }
        if (!u.hasRoadGoal || game::dist2d(u.roadFor, goal) > 25.f)
        {
          Vector3 at;
          float h = 0.f;
          u.hasRoadGoal = fleet::curbNear(goal, &at) || fleet::roadAt(goal, &at, &h);
          u.roadGoal = u.hasRoadGoal ? at : goal;
          u.roadFor = goal;
        }
        // Not getting closer: try the other driving style (and say so once in the log).
        const bool stalled = now-u.progressAt>8.0 && now-u.taskedAt>9.0 && game::speed(u.car)<1.f;
        if (stalled)
          ++u.stalls;
        const bool alt = (u.stalls % 2) == 1;
        if (stalled && u.stalls <= 2)
          core::log("backup: %s isn't getting closer (%.0f m out, speed %.1f): driving style %s", kNames[int(u.type)],
                    d, game::speed(u.car), alt ? "normal" : "rushed");
        // The drive task is given again only when it's needed: every new task makes the driver work out the
        // route again from where it is, and given every few seconds it can keep a car going the wrong way.
        if (stalled || u.taskedAt<0 || game::dist2d(u.taskedTo, u.roadGoal) > 15.f)
        {
          game::driveTo(driver, u.car, u.roadGoal, alt ? 22.f : (u.code3 ? 30.f : 22.f),
                        alt ? game::drive::kNormal : game::drive::kRushed, 10.f);
          u.taskedTo = u.roadGoal;
          u.taskedAt = now;
        }
      }
      u.nextTask = now + 5.0;
    }
    return;
  }

  // ---- On scene ----
  for (size_t i = 0; i < u.crew.size();)
  {
    Member& m = u.crew[i];
    if (!game::exists(m.ped) || game::dead(m.ped))
    {
      game::noteCasualty(m.ped);
      game::unclaim(m.ped);
      if (game::exists(m.ped))
        game::release(m.ped);
      u.crew.erase(u.crew.begin() + long(i));
      core::notify("Officer down!");
      radio::say("All units, officer down! Officer down!");
      continue;
    }
    ++i;
  }
  if (u.crew.empty())
  {
    startLeaving(u, now);
    return;
  }

  // EMS: find the dead and the hurt around you, each medic treats one, then they leave.
  if (u.type == Type::Ems)
  {
    const Ped me = game::me();
    if (now >= u.nextScan)
    {
      u.nextScan = now + 3.0;
      auto add = [&](const Ped& p) {
        if (game::exists(p) && std::find(u.patients.begin(), u.patients.end(), p) == u.patients.end() &&
            std::find(u.treated.begin(), u.treated.end(), p) == u.treated.end() && !ours(p))
          u.patients.push_back(p);
      };
      if (ENTITY::GET_ENTITY_HEALTH(me) < ENTITY::GET_ENTITY_MAX_HEALTH(me, FALSE) * 8 / 10)
        add(me);
      const Vector3 here = game::pos(me);
      for (const Ped& p : game::casualties(here, 60.f))
        add(p);
      for (const Ped& p : game::nearbyPeds(50.f, 32))
      {
        if (!game::isHuman(p))
          continue;
        const bool hurt = !game::dead(p) && ENTITY::GET_ENTITY_HEALTH(p) < ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE) * 3 / 4;
        if (game::dead(p) || hurt)
          add(p);
      }
    }
    u.patients.erase(std::remove_if(u.patients.begin(), u.patients.end(), [](const Ped& p) { return !game::exists(p); }),
                     u.patients.end());
    bool busy = false;
    for (Member& m : u.crew)
    {
      if (!m.patient.valid() || !game::exists(m.patient))
      {
        m.patient = Ped{};
        m.working = false;
        // The nearest patient nobody else is on.
        float bestD = 1e9f;
        for (const Ped& p : u.patients)
        {
          bool taken = false;
          for (const Member& o : u.crew)
            taken = taken || o.patient == p;
          const float d = game::dist(game::pos(m.ped), game::pos(p));
          if (!taken && d < bestD)
            bestD = d, m.patient = p;
        }
        m.walkSince = now;
        m.nextTask = 0;
      }
      if (!m.patient.valid())
        continue;
      busy = true;
      const Ped patient = m.patient;
      const float d = game::dist(game::pos(m.ped), game::pos(patient));
      if (!m.working)
      {
        if (d < 2.0f)
        {
          m.working = true;
          m.workUntil = now + 6.0;
          game::clearTasks(m.ped, false);
          manner::face(m.ped, patient);
          game::standStill(m.ped, 6000);
          core::notify("EMS is treating %s.", patient == me ? "you" : persona::name(patient).c_str());
        }
        else if ((now - m.walkSince > 25.0 || (now - m.walkSince > 10.0 && game::speed(m.ped) < 0.3f)) &&
                 (d < 6.f || !onScreen(m.ped)))
        {
          // Couldn't get to them (a body is no walking target for the game): the medic is put beside them, but
          // only from close by or where you can't see it happen.
          game::teleport(m.ped, game::offset(patient, 0.9f, 0.f, 0.f));
          m.walkSince = now;
        }
        else if (now >= m.nextTask)
        {
          game::goTo(m.ped, patient, 0.8f, d > 10.f ? 2.f : 1.f);
          m.nextTask = now + 3.0;
        }
        continue;
      }
      if (now < m.workUntil)
        continue;
      // Treatment done.
      m.working = false;
      u.treated.push_back(patient);
      u.patients.erase(std::remove(u.patients.begin(), u.patients.end(), patient), u.patients.end());
      m.patient = Ped{};
      if (patient == me)
      {
        ENTITY::SET_ENTITY_HEALTH(me, ENTITY::GET_ENTITY_MAX_HEALTH(me, FALSE), Entity{}, FALSE, FALSE);
        core::notify("EMS patched you up.");
      }
      else if (game::dead(patient))
      {
        // Resuscitation: a fair chance soon after, none after about five minutes.
        const std::string who = persona::name(patient);
        const double t = game::deadFor(patient);
        const float odds = t <= 0.0 ? 0.35f : t < 60.0 ? 0.65f : t < 180.0 ? 0.4f : t < 300.0 ? 0.15f : 0.f;
        game::forgetCasualty(patient);
        if (core::chance(odds) && game::reviveOnFeet(patient))
        {
          game::wander(patient);
          if (!contacts::known(patient) && !game::claimed(patient))
            game::release(patient); // back to the game's people (not kept for good)
          core::notify("EMS brought %s back! They're on their feet.", who.c_str());
          radio::say("Medic unit: patient resuscitated, stable.");
        }
        else if (!contacts::known(patient) && !game::claimed(patient))
        {
          Ped body = patient;
          game::removePed(body);
          core::notify("EMS couldn't revive %s: pronounced dead at the scene, the body was taken away.", who.c_str());
        }
      }
      else
      {
        // Alive but down: healed and helped to their feet.
        game::reviveOnFeet(patient);
        game::wander(patient);
        core::notify("EMS treated %s. They're back on their feet.", persona::name(patient).c_str());
      }
    }
    if (busy || !u.patients.empty())
      u.idleSince = 0;
    else if (u.idleSince == 0)
      u.idleSince = now;
    else if (now - u.idleSince > 8.0)
    {
      core::notify("EMS is clearing the scene.");
      startLeaving(u, now);
    }
    return;
  }

  // Patrol and SWAT. A task to enter a cruiser is not a confirmed seat.
  const bool hasCar = game::exists(u.car) && !game::dead(u.car) && game::myVehicle()!=u.car;
  const bool driving = game::inVehicle(self);
  const float carD = hasCar ? game::distTo(u.car) : 1e9f;
  const Ped lead = driverOf(u);
  const Ped suspect = hasCar && pursuit::active() ? nearestRunner(game::pos(u.car),1500.f,u.chaseTarget) : Ped{};
  const bool chasing = game::exists(suspect) && game::inVehicle(suspect);
  const bool busy = std::any_of(u.crew.begin(),u.crew.end(),[](const Member& m){return m.arresting.valid();});
  auto nearby = [&](const std::vector<Ped>& people,float radius){
    for (const Ped& p : people)
      if (game::exists(p) && !game::dead(p) && p!=self && !ours(p) && !contacts::inCustody(p) &&
          game::dist(game::pos(p),game::pos(lead)) < radius) return true;
    return false;
  };
  const bool localThreat = nearby(threats,110.f);
  const bool onFoot = nearby(runners,140.f);
  // A nearby foot runner must not force a moving pursuit crew to bail out.
  const bool assist = busy || ((!chasing || game::speed(u.car)<1.5f) && (localThreat || onFoot));
  const bool wantCar = hasCar && !assist &&
    (chasing || (driving && carD>22.f) || ((u.mounted || u.boarding) && (driving || carD>35.f)));
  const bool driverReady = hasCar && game::driverOf(u.car)==lead;
  if ((u.boarding || u.mounted) && (!wantCar || (u.mounted && !driverReady)))
  {
    if (driverReady)
    {
      game::haltVehicle(u.car,lead);
      if(u.code3) fleet::lightsOnly(u.car);
    }
    u.mounted=false; u.boarding=false; u.chaseTarget=Ped{}; u.following=Vehicle{};
    u.retryBoard=now+3.0;
    for (Member& m:u.crew)
    {
      m.nextTask=0;
      if(game::inVehicle(m.ped)) {game::leaveVehicle(m.ped);m.nextTask=now+2.5;}
      else if (!m.arresting.valid()) game::clearTasks(m.ped,false);
    }
    core::log("backup: crew on foot (%s)",assist?"local assistance":"regroup");
  }
  if (!u.mounted && wantCar && (u.boarding || now>=u.retryBoard))
  {
    if (!u.boarding)
    {
      u.boarding=true; u.boardAt=now; u.nextBoardTask=now;
      u.crew.front().seat=-1;
      for(Member& m:u.crew)
      {
        if(!game::inVehicle(m.ped)) game::clearTasks(m.ped,false);
        m.target=Ped{};m.tasing=false;m.busyPlaying=false;m.busyWith=Ped{};
        m.busyUntil=m.pushUntil=m.blindSince=m.nextTask=0;
      }
    }
    bool together=true;
    for(Member& m:u.crew)
    {
      const bool seated = m.seat==-1 ? driverReady : game::inVehicle(m.ped) && game::vehicleOf(m.ped)==u.car;
      if(seated) continue;
      together=false;
      if(now>=u.nextBoardTask && game::seatFree(u.car,m.seat))
        game::enterVehicle(m.ped,u.car,m.seat,3.f);
    }
    if (now>=u.nextBoardTask) u.nextBoardTask=now+6.0;
    if (driverReady && together)
    {
      u.boarding=false; u.mounted=true; u.nextTask=0;u.nextSiren=0;
      game::unhalt(lead,u.car);
      game::ignoreWorld(lead,true);
      core::log("backup: crew seated, resuming %s",chasing?"pursuit":"escort");
    }
    else if (now-u.boardAt>=14.0)
    {
      u.boarding=false;u.retryBoard=now+12.0;
      for(Member& m:u.crew)
      {
        game::clearTasks(m.ped,false);
        m.nextTask=0;
      }
      core::log("backup: boarding timeout, regrouping on foot");
    }
    else return;
  }
  if (u.mounted)
  {
    if (chasing && u.chaseTarget!=suspect && (u.chaseTarget.valid() || u.following.valid())) {u.nextSiren=0;u.nextTask=0;}
    sirenUpkeep(u,now,chasing);
    if (now>=u.nextTask)
    {
      if (chasing)
      {
        chase(u,lead,suspect,now);
        u.nextTask=now+2.5;
      }
      else
      {
        u.chaseTarget=Ped{};
        if (driving && followCruiser(u,lead,game::myVehicle(),carD,now)) {
          u.nextTask=now+1.0;
          return;
        }
        u.following=Vehicle{};
        const float gap=13.f+u.stopBay*6.f;
        game::driveTo(lead,u.car,game::pos(self),manner::escort(carD,game::speed(self)),game::drive::kNormal,gap);
        u.nextTask=now+4.0;
      }
    }
    return;
  }
  for (Member& m : u.crew)
    onSceneMember(u, m, now, threats, runners);
}
}

bool lendForTransport(Vehicle* car, Ped* driver, std::vector<Ped>* partners)
{
  Unit* best = nullptr;
  float bestD = 150.f;
  for (Unit& u : g_units)
  {
    if (u.preparing || !police(u.type) || u.type == Type::Swat || u.stage == Stage::Leaving || !game::exists(u.car) || u.crew.empty())
      continue;
    bool busy = false;
    for (const Member& m : u.crew)
      busy = busy || m.arresting.valid() || !game::exists(m.ped) || game::dead(m.ped);
    const float d = game::distTo(u.car);
    if (!busy && d < bestD)
      bestD = d, best = &u;
  }
  if (!best)
    return false;
  Unit& u = *best;
  *car = u.car;
  *driver = u.crew.front().ped;
  partners->clear();
  for (size_t i = 1; i < u.crew.size(); ++i)
    partners->push_back(u.crew[i].ped);
  for (Member& m : u.crew)
  {
    game::clearTasks(m.ped, false);
    m.target = Ped{};
  }
  game::blipRemove(u.blip);
  elights::keep(u.car, false);
  core::log("backup: %s takes the prisoners (%.0f m away)", kNames[int(u.type)], bestD);
  // Off the backup list: the transport has them now (nothing removed here).
  g_units.erase(g_units.begin() + (&u - g_units.data()));
  return true;
}

void takeIntoCustody(const Ped& officer, const Ped& suspect)
{
  for (Unit& u : g_units)
    for (Member& m : u.crew)
      if (m.ped == officer)
      {
        if (u.stage == Stage::Leaving)
        {
          contacts::arrest(suspect, true); // the unit is going: the suspect is yours, cuffed
          return;
        }
        m.arresting = suspect;
        m.arrestAt = 0;
        m.arrestSince = core::now();
        m.nextTask = 0;
        core::notify("A backup officer caught %s.", persona::name(suspect).c_str());
        return;
      }
}

const char* typeName(Type t)
{
  return kNames[int(t)];
}

void request(Type t)
{
  if (!duty::on())
    return core::notify("Go on duty first.");
  if ((t==Type::Patrol2 || t==Type::Patrol3) && preparingPatrol())
    return core::notify("Dispatch is preparing a patrol car. Wait for it to be ready.");
  if (int(g_units.size()) + g_pursuitQueue >= kMaxUnits)
    return core::notify("Dispatch: %d units are already assigned to you. Release some first.", kMaxUnits);
  radio::chirp();
  const std::string where = radio::district(game::pos(game::me()));
  if (!spawn(t, false))
  {
    core::notify("Dispatch: no %s available right now.", kNames[int(t)]);
    radio::say(core::fmt("%s, negative, no units available at this time.", radio::callsignSpoken().c_str()));
    return;
  }
  core::notify("Dispatch: %s responding to you.", kNames[int(t)]);
  switch (t)
  {
  case Type::Patrol2:
    rp::respond(24,where);
    break;
  case Type::Patrol3:
    rp::respond(25,where);
    break;
  case Type::Swat:
    radio::say(core::fmt("Copy %s, SWAT is rolling to %s, code three.", radio::callsignSpoken().c_str(), where.c_str()));
    break;
  case Type::Air:
    radio::say(core::fmt("Copy %s, air one is en route to your location.", radio::callsignSpoken().c_str()));
    break;
  case Type::Ems:
    radio::say(core::fmt("Copy %s, medic unit responding to %s, code three.", radio::callsignSpoken().c_str(),
                         where.c_str()));
    break;
  case Type::Count:
    break;
  }
}

bool airPosition(Vector3* out)
{
  for (const Unit& u : g_units)
    if (u.type == Type::Air && u.stage != Stage::Leaving && game::exists(u.car))
    {
      *out = game::pos(u.car);
      return true;
    }
  return false;
}

bool airSees(const Ped& p, float range)
{
  if (!game::exists(p))
    return false;
  for (const Unit& u : g_units)
    if (u.type == Type::Air && u.stage != Stage::Leaving && game::exists(u.car) && !game::dead(u.car))
      return game::dist(game::pos(u.car), game::pos(p)) < range && game::clearLos(u.car, p);
  return false;
}

float nearestUnit(Vector3 at)
{
  float best = 1e9f;
  for (const Unit& u : g_units)
  {
    if (u.preparing || !police(u.type) || u.stage == Stage::Leaving)
      continue;
    if (game::exists(u.car))
      best = std::min(best, game::dist(game::pos(u.car), at));
    for (const Member& m : u.crew)
      if (game::exists(m.ped) && !game::dead(m.ped))
        best = std::min(best, game::dist(game::pos(m.ped), at));
  }
  return best;
}

bool requestAirSearch()
{
  Vector3 at;
  if (airPosition(&at))
    return true;
  if (int(g_units.size()) + g_pursuitQueue >= kMaxUnits || !spawn(Type::Air, true))
    return false;
  return true;
}

void request()
{
  request(Type::Patrol3);
}

void dispatchWaiting(double now)
{
  if (!g_pursuitQueue) return;
  if (!duty::on() || !pursuit::active()) {g_pursuitQueue=0;return;}
  if (now<g_nextPursuitCar || preparingPatrol() || int(g_units.size())>=kMaxUnits) return;
  --g_pursuitQueue;
  if (!spawn(Type::Patrol3,true))
  {
    core::notify("Dispatch could not send one of the pursuit units.");
    core::log("backup: pursuit vehicle unavailable");
  }
  g_nextPursuitCar=core::now()+4.0;
}

int requestPursuit(int cars)
{
  if (!duty::on() || !pursuit::active()) return 0;
  const int room=kMaxUnits-int(g_units.size())-g_pursuitQueue;
  const int accepted=std::min(cars,room);
  if (accepted<=0) return 0;
  g_pursuitQueue+=accepted;
  return accepted;
}

void dismiss()
{
  g_pursuitQueue=0;
  if (g_units.empty())
    return core::notify("You have no units with you.");
  const double now = core::now();
  for (Unit& u : g_units)
    if (u.stage != Stage::Leaving)
      startLeaving(u, now);
  core::notify("Units released back to patrol.");
  radio::say(core::fmt("Copy %s, units back in service.", radio::callsignSpoken().c_str()));
}

void roster(ui::Items& rows){
 for(auto& u:g_units)if(police(u.type)&&!u.preparing&&u.stage!=Stage::Leaving){
 for(auto& m:u.crew){
 int i=m.badge;
 std::string tag=unitName(u.stopBay);
 if(i)tag+=i==1?" Bravo":i==2?" Charlie":i==3?" Delta":" "+std::to_string(i+1);
 if(game::exists(m.ped)&&!game::dead(m.ped))rows.push_back(ui::section(tag+(u.stage==Stage::OnScene?" / on scene":" / assigned")));
 }
 }
}
std::vector<Vehicle> sirenUnits(){
  std::vector<Vehicle> result;
  for(const auto& u:g_units){
    if(!police(u.type)||!u.code3||u.preparing||u.stage==Stage::Leaving||!game::exists(u.car)||!game::sirenOn(u.car))continue;
    if(!game::has(0xC32047AEEAF9E21Bull)||!VEHICLE::IS_VEHICLE_SIREN_AUDIO_ON(u.car))continue;
    const Ped driver=game::driverOf(u.car);
    if(!game::exists(driver)||game::dead(driver)||game::isPlayer(driver))continue;
    for(const auto& m:u.crew)if(m.ped==driver){result.push_back(u.car);break;}
  }
  return result;
}
bool hasCover(){
 for(auto& u:g_units)if(police(u.type)&&u.stage!=Stage::Leaving)return true;
 return false;
}
int count()
{
  int n = 0;
  for (const Unit& u : g_units)
    n += u.stage != Stage::Leaving ? 1 : 0;
  return n + g_pursuitQueue;
}

std::vector<Ped> officers()
{
  std::vector<Ped> out;
  for (const Unit& u : g_units)
    if (police(u.type))
      for (const Member& m : u.crew)
        if (game::exists(m.ped) && !game::dead(m.ped))
          out.push_back(m.ped);
  return out;
}

void tick(double now)
{
  // A taser for each police officer, one every two seconds (the game hands it over through the inventory).
  static double s_nextTaser = 0;
  if (now >= s_nextTaser)
    for (Unit& u : g_units)
    {
      if (!police(u.type) || u.stage == Stage::Leaving)
        continue;
      Member* m = nullptr;
      for (Member& c : u.crew)
        if (c.taser == 0 && game::exists(c.ped) && !game::dead(c.ped))
          m = &c;
      if (!m)
        continue;
      s_nextTaser = now + 2.0;
      m->taserHash = armory::giveTaser(m->ped);
      m->taser = m->taserHash ? 1 : -1;
      if (m->taser > 0)
        game::armBasic(m->ped); // back to their gun in hand; the taser is drawn when it's needed
      core::log("backup: officer %s %s a taser", game::ref(m->ped).c_str(), m->taser > 0 ? "carries" : "couldn't be given");
      break;
    }
  std::vector<Ped> threats = callouts::hostiles();
  for (const Ped& p : pursuit::fighters())
    threats.push_back(p);
  // Anyone shooting at you or your backup: the officers fight them.
  for (const Ped& p : scene::attackers())
    if (std::find(threats.begin(), threats.end(), p) == threats.end())
      threats.push_back(p);
  const std::vector<Ped> runners = pursuit::runnersOnFoot();
  // The job they came for is over (no call, chase, stop or prisoner for 20 s): back to patrol, the K9 too.
  // Units called while nothing was going on stay until you release them.
  {
    static bool s_job = false;
    static double s_clearSince = 0;
    std::string t, w;
    float dd = 0;
    bool c3 = false;
    const bool busyNow = callouts::status(&t, &dd, &w, &c3) >= 2 || pursuit::active() || contacts::stoppedCount() > 0 ||
                         contacts::custodyCount() > 0 || transport::busy() || !threats.empty() || !runners.empty();
    if (count() == 0 && !k9::onScene())
      s_job = false, s_clearSince = 0;
    else if (busyNow)
      s_job = true, s_clearSince = 0;
    else if (s_job)
    {
      if (s_clearSince == 0)
        s_clearSince = now;
      else if (now - s_clearSince > 20.0)
      {
        s_job = false;
        s_clearSince = 0;
        if (count() > 0)
          dismiss();
        if (k9::onScene())
          k9::dismiss();
      }
    }
  }
  for (size_t i = 0; i < g_units.size();)
  {
    Unit& u = g_units[i];
    if (u.preparing)
    {
      const BuildState state=readiness(u,now);
      if (state==BuildState::Wait) {++i;continue;}
      if (state==BuildState::Cancel || !crewAndStart(u,u.roster,u.heading))
      {
        core::log("backup: cancelled patrol car before driving");
        if (u.stage!=Stage::Leaving && duty::on() && (!u.pursuitUnit || pursuit::active()))
          core::notify("Dispatch withdrew a patrol car that was not ready.");
        removeUnit(u);
        g_units.erase(g_units.begin()+long(i));
        continue;
      }
      u.roster.clear();
      u.preparing=false;
      u.progressAt=u.dispatchedAt=core::now();
      u.deadline=u.dispatchedAt+20.0;
      // Give the first unit time to drive clear before creating a second car.
      g_nextPursuitCar=std::max(g_nextPursuitCar,u.dispatchedAt+2.0);
      core::log("backup: patrol ready, crew and lights active");
      ++i;
      continue;
    }
    tickUnit(u, now, police(u.type) ? threats : std::vector<Ped>{}, police(u.type) ? runners : std::vector<Ped>{});
    // Gone once out of sight after leaving (or when there's nothing left of them).
    const bool away = u.stage == Stage::Leaving &&
                      (!game::exists(u.car) || game::distTo(u.car) > 160.f ||
                       (now - u.leaveAt > 45.0 && !game::inSight(u.car)) || now - u.leaveAt > 240.0);
    if (away || (u.crew.empty() && !game::exists(u.car)))
    {
      removeUnit(u);
      g_units.erase(g_units.begin() + long(i));
      continue;
    }
    ++i;
  }
  // Never append to the vector while a reference to a live unit is in use.
  dispatchWaiting(now);
}

void clear()
{
  g_pursuitQueue=0;
  g_nextPursuitCar=0;
  for (Unit& u : g_units)
    removeUnit(u);
  g_units.clear();
}
}
