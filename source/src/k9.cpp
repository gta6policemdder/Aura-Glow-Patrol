// K9 unit: a handler and a Belgian Malinois. Called from the radio page, they drive in, the dog jumps out and
// stays with its handler beside you. Two jobs:
//   - Sniff a car: the dog works round the car you stopped. An alert (it sits by the car) means drugs or
//     contraband inside: probable cause to search it.
//   - Track a runner: in a foot chase the dog runs the suspect down and holds them until you get there.
#include "police.h"
#include "radio.h"
#include "fleet.h"

#include <algorithm>

namespace k9
{
namespace
{
enum class Stage
{
  None,
  Driving,
  OnScene,
  Sniffing,
  Tracking,
  Leaving
};
Stage g_stage = Stage::None;
Vehicle g_car, g_sniffed;
Ped g_handler, g_dog, g_runner;
int g_blip = 0;
double g_until = 0, g_next = 0, g_progressAt = 0;
Vector3 g_routeGoal{};
Vehicle g_following{};
double g_lastRolling=-1e9;
double g_blockedAt = -1;
float g_routeSpeed = 22.f;
float g_best = 1e9f;
// Who the handler is fighting (none: not fighting), when to give the order again, the last tick of the fight.
Ped g_fightTarget;
double g_fightRetask = 0, g_fightClock = 0;

const char* const kDogs[] = {"crm_dog_malinoisbelgian_m_00", "crm_dog_malinoisbelgian_f_00", "crm_dog_boxer_m_00"};

void say(const std::string& s)
{
  radio::say(s);
}

void removeAll()
{
  game::blipRemove(g_blip);
  for (Ped* p : {&g_dog, &g_handler})
    if (game::exists(*p))
    {
      game::unclaim(*p);
      game::removePed(*p);
    }
  if (game::exists(g_car))
  {
    elights::keep(g_car, false);
    game::removeVehicle(g_car);
  }
  g_car = g_sniffed = Vehicle{};
  g_handler = g_dog = g_runner = g_fightTarget = Ped{};
  g_stage = Stage::None;
}

bool makeDog()
{
  for (const char* m : kDogs)
  {
    const uint64_t key = game::modelKey(m);
    if (!game::loadModel(key, 3000))
      continue;
    Ped d;
    const bool ok = game::createPed(key, game::offset(g_car, 1.4f, -3.2f, 0.f), game::heading(g_car), &d);
    game::releaseModel(key);
    if (ok && game::exists(d))
    {
      g_dog = d;
      game::keep(d);
      game::claim(d);
      game::ignoreWorld(d, true);
      game::setInvincible(d, true);
      core::log("k9: dog %s out of the car", m);
      return true;
    }
  }
  core::log("k9: no dog model could be made");
  return false;
}

// The car of someone you stopped, close by (the one to sniff).
Vehicle carToSniff()
{
  Vehicle car;
  if (contacts::vehicleToSearch(&car).valid())
    return car;
  const Ped d = contacts::stoppedDriverNear(30.f);
  if (d.valid() && game::inVehicle(d))
    return game::vehicleOf(d);
  return Vehicle{};
}

// Someone armed within 45 m of the handler who is shooting, or fighting you or the handler: the same people your
// partner takes on (the shared attacker lists, plus anyone close by the game says is firing or in combat with you).
Ped threatNear(float within)
{
  std::vector<Ped> all = callouts::hostiles();
  for (const Ped& p : pursuit::fighters())
    all.push_back(p);
  for (const Ped& p : scene::attackers())
    all.push_back(p);
  constexpr uint64_t kIsShooting = 0x32F80E5ECB9E97D7ull, kInCombatWith = 0x9959D871B7A60E03ull;
  const Ped me = game::me();
  for (const Ped& p : game::nearbyPeds(within + 20.f, 32))
  {
    if (!game::exists(p) || game::dead(p) || p == me || p == g_handler || p == g_dog || game::isPlayer(p) ||
        !game::isHuman(p) || game::isCop(p) || contacts::inCustody(p) || !game::armed(p))
      continue;
    const bool firing = game::has(kIsShooting) && (vh::invoke<uint64_t>(kIsShooting, p) & 0xFF);
    const bool fighting = game::has(kInCombatWith) && ((vh::invoke<uint64_t>(kInCombatWith, p, me) & 0xFF) ||
                                                       (vh::invoke<uint64_t>(kInCombatWith, p, g_handler) & 0xFF));
    if (firing || fighting)
      all.push_back(p);
  }
  Ped best;
  float bestD = within;
  for (const Ped& p : all)
    if (game::exists(p) && !game::dead(p) && !contacts::inCustody(p))
    {
      const float d = game::dist(game::pos(p), game::pos(g_handler));
      if (d < bestD)
        bestD = d, best = p;
    }
  return best;
}

// The handler takes on anyone shooting or fighting near you (out of the car first). TRUE while they are at it:
// the stage's own orders for the handler wait. The dog keeps to the handler's side (or stays on its runner).
bool handlerFights(double now, bool dogFree)
{
  const Ped threat = threatNear(45.f);
  if (!threat.valid())
  {
    if (g_fightTarget.valid())
    {
      // Over: back to the stage's own task at once (following you, the car to sniff).
      g_fightTarget = Ped{};
      g_next = 0;
    }
    return false;
  }
  if (game::inVehicle(g_handler))
  {
    if (!g_fightTarget.valid())
      game::leaveVehicle(g_handler);
    g_fightTarget = threat, g_fightRetask = now + 1.5;
    return true;
  }
  if (threat != g_fightTarget || now >= g_fightRetask)
  {
    // This build's combat attributes (VISE): 7 always fight, 17 chase on foot, 43 never flee, 102 use cover.
    if (game::has(0xF86A1FE660886B8Cull))
      for (int a : {7, 17, 43})
        PED::SET_PED_COMBAT_ATTRIBUTES(g_handler, a, TRUE);
    game::fight(g_handler, threat);
    if (!g_fightTarget.valid())
      core::log("k9: handler engaging %s", game::ref(threat).c_str());
    g_fightTarget = threat, g_fightRetask = now + 5.0;
    if (dogFree && game::exists(g_dog))
      game::follow(g_dog, g_handler, game::vec(0.8f, -0.6f, 0.f), 2.f);
  }
  return true;
}

Ped runnerOnFoot()
{
  Ped best;
  float bestD = 220.f;
  for (const Ped& p : pursuit::runnersOnFoot())
    if (game::exists(p) && !game::dead(p) && game::distTo(p) < bestD)
      bestD = game::distTo(p), best = p;
  return best;
}
} // namespace

bool onScene()
{
  return g_stage == Stage::OnScene || g_stage == Stage::Sniffing || g_stage == Stage::Tracking;
}

bool busy()
{
  return g_stage != Stage::None;
}

void request()
{
  if (!duty::on())
    return core::notify("Go on duty first.");
  if (g_stage != Stage::None && g_stage != Stage::Leaving)
    return core::notify("The K9 unit is already with you.");
  if (g_stage == Stage::Leaving)
    removeAll();
  Vector3 at;
  float h = 0.f;
  const Vector3 here = game::pos(game::me());
  if (!fleet::awaySpot(here, 120.f, 180.f, 80.f, &at, &h) && !fleet::roadNear(here, 160.f, &at, &h) &&
      !fleet::roadNear(here, 90.f, &at, &h))
    return core::notify("Dispatch: no K9 unit can get to you right now.");
  const std::string code = duty::departmentCode();
  const bool sheriff = duty::department().find("Sheriff") != std::string::npos;
  g_car = fleet::spawnVehicle(fleet::forDepartment(duty::departmentKey(), code, sheriff), at, h, duty::departmentKey(), code);
  if (!game::exists(g_car))
    return core::notify("Dispatch: no K9 unit available.");
  game::keep(g_car);
  g_handler = fleet::spawnPed(duty::streetOfficers(code, core::chance(0.35f)), game::offset(g_car, -3.f, 0.f, 0.f), h);
  if (!game::exists(g_handler))
  {
    removeAll();
    return core::notify("Dispatch: no K9 unit available.");
  }
  game::keep(g_handler);
  game::claim(g_handler);
  game::ignoreWorld(g_handler, true);
  game::armBasic(g_handler);
  game::seatIn(g_handler, g_car, -1);
  game::engine(g_car, true);
  elights::keep(g_car, true);
  g_following=Vehicle{}; g_routeGoal=here; g_blockedAt=-1; g_routeSpeed=22.f; g_next=core::now()+1.0;
  game::driveTo(g_handler, g_car, here, 22.f, game::drive::kRushed, 10.f);
  g_blip = game::blipAdd(game::pos(g_car), "blip_style_friendly", "blip_car");
  game::blipColour(g_blip, {"color_blue"});
  g_stage = Stage::Driving;
  g_until = core::now() + 120.0;
  g_progressAt = core::now();
  g_best = 1e9f;
  radio::chirp();
  core::notify("Dispatch: a K9 unit is on its way, %.0f m out.", game::distTo(g_car));
  say(core::fmt("Copy %s, K9 unit en route to your location.", radio::callsignSpoken().c_str()));
}

void sniff()
{
  if (!onScene())
    return core::notify("Call a K9 unit first (radio page).");
  const Vehicle v = carToSniff();
  if (!game::exists(v))
    return core::notify("The K9 sniffs the car of someone you stopped: stand by it.");
  g_sniffed = v;
  g_stage = Stage::Sniffing;
  g_until = core::now() + 14.0;
  g_next = 0;
  core::notify("The handler walks the dog round the car.");
  say(core::fmt("%s, K9 is running the vehicle.", radio::callsignSpoken().c_str()));
}

void track()
{
  if (!onScene())
    return core::notify("Call a K9 unit first (radio page).");
  const Ped r = runnerOnFoot();
  if (!r.valid())
    return core::notify("No suspect on foot for the dog to track.");
  g_runner = r;
  g_stage = Stage::Tracking;
  g_until = core::now() + 75.0;
  g_next = 0;
  core::notify("K9 released! The dog is after %s.", persona::name(r).c_str());
  say(core::fmt("%s, K9 has been deployed on the suspect.", radio::callsignSpoken().c_str()));
}

void dismiss()
{
  if (g_stage == Stage::None || g_stage == Stage::Leaving)
    return;
  // The dog goes back to the car with its handler (it's put in once it's there or out of sight), the handler drives
  // off.
  if (game::exists(g_dog) && game::exists(g_car))
    game::goTo(g_dog, g_car, 1.5f, 2.f);
  if (game::exists(g_handler) && game::exists(g_car))
    game::enterVehicle(g_handler, g_car, -1, 1.f);
  g_stage = Stage::Leaving;
  g_until = core::now() + 60.0;
  g_next = core::now() + 2.0;
  core::notify("The K9 unit is back in service.");
}

void addRows(ui::Items& items)
{
  if (!onScene())
    return;
  items.push_back(ui::section("K9 unit"));
  if (game::exists(carToSniff()))
    items.push_back(ui::colored(ui::action("K9: sniff the car", "The dog works round the car you stopped. An alert "
                                                                "means drugs or contraband inside.",
                                           [] {
                                             ui::close();
                                             sniff();
                                           }),
                                ui::kAmber));
  if (runnerOnFoot().valid())
    items.push_back(ui::colored(ui::action("K9: send the dog after the suspect", "It runs them down and holds them.",
                                           [] {
                                             ui::close();
                                             track();
                                           }),
                                ui::kRed));
  items.push_back(ui::action("Release the K9 unit", "Back in service.", [] { dismiss(); }));
}

void tick(double now)
{
  if (g_stage == Stage::None)
    return;
  if (!duty::on())
    return removeAll();
  if (!game::exists(g_handler) || game::dead(g_handler))
  {
    core::notify("The K9 unit can't continue.");
    return removeAll();
  }
  if (game::exists(g_car))
    game::blipMove(g_blip, game::pos(g_car));
  const Ped self = game::me();
  // Gunfire or a fight near you on scene: the handler joins in. Sniffing waits (its time doesn't run out meanwhile);
  // a dog after a runner stays on them.
  if (onScene() && handlerFights(now, g_stage != Stage::Tracking))
  {
    if (g_stage == Stage::Sniffing)
      g_until += now - std::max(g_fightClock, now - 1.0);
    g_fightClock = now;
    if (g_stage != Stage::Tracking)
      return;
  }
  else
    g_fightClock = 0;
  switch (g_stage)
  {
  case Stage::Driving:
  {
    const float d = game::distTo(g_car);
    const Vehicle target=game::myVehicle();
    if (game::exists(target) && game::speed(target)>2.f) g_lastRolling=now;
    if (game::exists(target) && target!=g_car && (game::speed(target)>2.f ||
        (g_following==target && now-g_lastRolling<6.0)) &&
        game::has(0xF9D91C4903ABA560ull)) {
      if (game::speed(g_car)>1.f || d<45.f) g_blockedAt=-1;
      else if (g_blockedAt<0) g_blockedAt=now;
      if (g_following!=target || (g_blockedAt>=0 && now-g_blockedAt>=10.0)) {
        TASK::TASK_VEHICLE_FOLLOW(g_handler,g_car,target,30.f,Hash(game::drive::kNormal),15,FALSE);
        g_following=target; g_blockedAt=-1;
      }
      g_progressAt=now; g_until=now+120.0;
      break;
    }
    if (g_following.valid()) {
      g_following=Vehicle{}; g_best=1e9f; g_blockedAt=-1;
      g_routeGoal=game::pos(self); g_routeSpeed=12.f; g_next=now+1.0;
      if (d>=25.f || (d>=12.f && !game::stopped(g_car)))
        game::driveTo(g_handler,g_car,g_routeGoal,12.f,game::drive::kNormal,10.f);
    }
    if (d < g_best - 8.f)
      g_best = d, g_progressAt = now;
    if (d < 25.f && (game::stopped(g_car) || d < 12.f))
    {
      game::haltVehicle(g_car, g_handler);
      game::leaveVehicle(g_handler);
      if (!makeDog())
      {
        core::notify("The K9 unit arrived without its dog. Releasing it.");
        dismiss();
        return;
      }
      g_stage = Stage::OnScene;
      g_next = now + 2.0;
      core::notify("The K9 unit is here. Use the police menu to have the dog sniff a car or chase a suspect.");
      say(core::fmt("%s, K9 unit on scene.", radio::callsignSpoken().c_str()));
    }
    else if (now - g_progressAt > 30.0 || now > g_until)
    {
      fleet::bringClose(g_car, game::pos(self));
      g_progressAt = now, g_best = 1e9f, g_until = now + 60.0;
      g_routeGoal=game::pos(self); g_routeSpeed=12.f; g_blockedAt=-1; g_next=now+1.0;
      game::driveTo(g_handler, g_car, g_routeGoal, 12.f, game::drive::kNormal, 10.f);
    }
    else if (now >= g_next)
    {
      g_next=now+1.0;
      if (game::speed(g_car)>1.f) g_blockedAt=-1;
      else if (g_blockedAt<0) g_blockedAt=now;
      const float speed=d<42.f?9.f:22.f;
      const auto goal=game::pos(self);
      if (game::dist(goal,g_routeGoal)>15.f || (g_blockedAt>=0 && now-g_blockedAt>=10.0)) {
        g_routeGoal=goal; g_blockedAt=-1; g_routeSpeed=speed;
        game::driveTo(g_handler,g_car,goal,speed,game::drive::kRushed,10.f);
      } else if (g_routeSpeed!=speed && game::has(0x82CE26F7A3647B42ull)) {
        TASK::SET_DRIVE_TASK_CRUISE_SPEED(g_handler,speed);
        g_routeSpeed=speed;
      }
    }
    break;
  }
  case Stage::OnScene:
    // You drove off: the unit goes back in service rather than run after your car.
    if (game::inVehicle(self) && game::distTo(g_handler) > 60.f)
    {
      dismiss();
      break;
    }
    if (now < g_next)
      break;
    g_next = now + 2.5;
    // The handler stays a few steps behind you, the dog at the handler's side.
    if (game::distTo(g_handler) > 6.f)
      game::follow(g_handler, self, game::vec(-1.8f, -2.2f, 0.f), game::distTo(g_handler) > 20.f ? 3.f : 1.f);
    if (game::exists(g_dog) && game::dist(game::pos(g_dog), game::pos(g_handler)) > 3.f)
      game::follow(g_dog, g_handler, game::vec(0.8f, -0.6f, 0.f), 2.f);
    break;
  case Stage::Sniffing:
  {
    if (!game::exists(g_sniffed) || !game::exists(g_dog))
    {
      g_stage = Stage::OnScene;
      break;
    }
    if (now >= g_next)
    {
      g_next = now + 3.0;
      game::goTo(g_dog, g_sniffed, 1.2f, 1.f);
      game::goTo(g_handler, g_sniffed, 2.5f, 1.f);
    }
    if (now >= g_until)
    {
      Ped owner = contacts::ownerOf(g_sniffed);
      if (!owner.valid())
        owner = game::driverOf(g_sniffed);
      const persona::VehicleRecord r = persona::vehicle(g_sniffed, owner);
      const bool hit = r.contraband || (owner.valid() && persona::of(owner).contraband);
      if (hit)
      {
        game::standStill(g_dog, 6000);
        ui::toast("K9: positive alert", {"The dog sat down by the car: it smells drugs or contraband inside.",
                                         "Probable cause: search the vehicle."},
                  9.0);
        say(core::fmt("%s, K9 has a positive alert on the vehicle.", radio::callsignSpoken().c_str()));
      }
      else
      {
        ui::toast("K9: no alert", {"The dog worked the whole car and showed no interest."}, 7.0);
        say(core::fmt("%s, K9 negative on the vehicle.", radio::callsignSpoken().c_str()));
      }
      core::log("k9: sniffed %s, %s", game::ref(g_sniffed).c_str(), hit ? "alert" : "no alert");
      g_stage = Stage::OnScene;
      g_next = now + 3.0;
    }
    break;
  }
  case Stage::Tracking:
  {
    if (!game::exists(g_dog) || !game::exists(g_runner) || game::dead(g_runner) || !pursuit::involves(g_runner))
    {
      g_stage = Stage::OnScene;
      break;
    }
    const float d = game::dist(game::pos(g_dog), game::pos(g_runner));
    if (d < 2.5f)
    {
      pursuit::forceSurrender(g_runner);
      core::notify("The K9 brought %s down! Go and cuff them.", persona::name(g_runner).c_str());
      say(core::fmt("%s, K9 has the suspect detained.", radio::callsignSpoken().c_str()));
      game::standStill(g_dog, 8000);
      g_stage = Stage::OnScene;
      g_next = now + 8.0;
      break;
    }
    if (now > g_until || game::distTo(g_runner) > 260.f)
    {
      core::notify("The dog lost the track.");
      g_stage = Stage::OnScene;
      break;
    }
    if (now >= g_next)
    {
      g_next = now + 1.0;
      game::goTo(g_dog, g_runner, 0.8f, 3.f);
      game::sprint(g_dog);
    }
    break;
  }
  case Stage::Leaving:
    // The dog: in the back once it's at the car or you can't see it (never vanishing at your feet).
    if (game::exists(g_dog) && !game::inVehicle(g_dog) && game::exists(g_car) &&
        (game::dist(game::pos(g_dog), game::pos(g_car)) < 3.f || !game::inSight(g_dog)))
    {
      if (!game::seatIn(g_dog, g_car, 1))
      {
        if (!game::inSight(g_dog))
        {
          game::unclaim(g_dog);
          game::removePed(g_dog);
          g_dog = Ped{};
        }
      }
    }
    if (now >= g_next)
    {
      g_next = now + 3.0;
      if (game::exists(g_car) && game::inVehicle(g_handler))
        game::driveWander(g_handler, g_car, 14.f, game::drive::kNormal);
    }
    if ((now > g_until && !game::inSight(g_car)) || (game::exists(g_car) && game::distTo(g_car) > 150.f) ||
        now > g_until + 120.0)
      removeAll();
    break;
  default:
    break;
  }
}

void clear()
{
  removeAll();
}
} // namespace k9
