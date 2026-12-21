// Transport: an officer drives to you, walks each suspect in your custody to the car, puts them in the back
// and drives them to jail. A police car on patrol nearby is sent when there is one; otherwise one is made on
// a road out of sight (an officer of your department in a patrol car). Every step has a time limit: a step
// that doesn't happen in game (a blocked door, a ped that won't walk) is done for them, so a transport
// always finishes.
#include "police.h"
#include "radio.h"
#include "fleet.h"

namespace transport
{
namespace
{
enum class Stage
{
  None,
  Driving,   // the car is on its way to you
  Exiting,   // the officer gets out
  ToSuspect, // the officer walks up to the next suspect
  Escort,    // the suspect walks with the officer to the car
  Boarding,  // the suspect gets in the back
  Return,    // the officer gets back in
  Leaving    // drives off
};

constexpr uint64_t kMaxPassengers = 0xEA19D1F9563AA0E3ull;
constexpr uint64_t kDoorOpen = 0x5B98DBEDAAF31C6Dull, kDoorShut = 0xE02F15F695C3DB46ull;
constexpr double kDriveLimit = 120.0; // not there by then: brought in close to you
// Code 3: lights and siren, expedited. Fast and pushing through traffic, slowing only for the last stretch.
constexpr float kCode3Speed = 36.f;

Stage g_stage = Stage::None;
Ped g_driver;
Vehicle g_car;
bool g_spawned = false;
bool g_fromBackup = false;   // a backup unit on scene took the job
std::vector<Ped> g_partners; // that unit's other officers (they ride along)
int g_blip = 0;
std::vector<Ped> g_load;
std::vector<Ped> g_boarded; // seated in the transport car: only these go to jail
double g_requestedAt = 0;
size_t g_next = 0; // the suspect being escorted
double g_deadline = 0, g_nextTask = 0, g_stageStart = 0;
Vector3 g_leaveFrom{};
float g_bestDistance = 1e9f;
double g_progressAt = 0;
Vector3 g_routeGoal{};
float g_routeSpeed=0;
void sendTransport(const Ped& officer, Vector3 goal, float speed, int style) {
  g_routeGoal=goal;
  g_routeSpeed=game::driveTo(officer,g_car,goal,speed,style,4.f)?speed:0.f;
}
Vector3 g_parkAt{};        // the curb beside you where the car stops
bool g_hasPark = false;
double g_slowSince = 0;    // the car has been (nearly) still since
bool g_altStyle = false;   // switched to the more aggressive driving style after getting stuck

void setStage(Stage s, double now, double limit)
{
  g_stage = s;
  g_stageStart = now;
  g_deadline = now + limit;
  g_nextTask = now;
}

void collect(const char* how)
{
  int n = 0;
  for (Ped p : g_boarded)
  {
    if (!game::exists(p) || game::dead(p) || !contacts::inCustody(p))
      continue;
    persona::identify(p); // fingerprinted at the jail
    const std::string who = persona::name(p);
    core::log("transport: %s collected (%s), %d charge(s)", who.c_str(), how, int(persona::charges(p).size()));
    auto charges=persona::charges(p);
    court::file(who, charges, persona::of(p).priorArrests);
    contacts::handOver(p);
    game::removePed(p);
    duty::countArrest(!charges.empty() && charges.front().rfind("No charges",0)!=0);
    ++n;
  }
  if (n)
    core::notify(n == 1 ? "Transport: %d suspect booked into jail. Arrest counted."
                        : "Transport: %d suspects booked into jail. Arrests counted.",
                 n);
  g_load.clear();
  g_boarded.clear();
}

void releaseCar()
{
  game::blipRemove(g_blip);
  game::siren(g_car, false);
  game::unclaim(g_driver);
  const bool playerInside = game::exists(g_car) && game::myVehicle() == g_car;
  for (Ped p : g_partners)
  {
    game::unclaim(p);
    if (!game::exists(p))
      continue;
    if (g_spawned && !playerInside && !game::dead(p))
      game::removePed(p);
    else
      game::release(p);
  }
  g_partners.clear();
  g_fromBackup = false;
  if (g_spawned && !playerInside)
  {
    // Ours: take them out of the world (out of sight by now).
    game::removePed(g_driver);
    game::removeVehicle(g_car);
  }
  else if (g_spawned)
  {
    // You took the car: it's yours now, the officer stays a person in the world.
    if (game::exists(g_driver))
    {
      game::ignoreWorld(g_driver, false);
      game::release(g_driver);
    }
    game::release(g_car);
  }
  else
  {
    if (game::exists(g_driver))
    {
      game::ignoreWorld(g_driver, false);
      game::release(g_driver);
    }
    if (game::exists(g_car))
      game::release(g_car);
  }
  g_driver = Ped{};
  g_car = Vehicle{};
  g_spawned = false;
}

Vector3 loadCentre()
{
  for (const Ped& p : g_load)
    if (game::exists(p))
      return game::pos(p);
  return game::pos(game::me());
}

bool roadNear(Vector3 around, float distance, Vector3* out, float* heading)
{
  return fleet::roadNear(around, distance, out, heading);
}

bool curbNear(Vector3 around, Vector3* out)
{
  return fleet::curbNear(around, out);
}

Vector3 parkTarget()
{
  return g_hasPark ? g_parkAt : loadCentre();
}

void openRearDoor(bool open)
{
  if (!game::exists(g_car))
    return;
  // Doors 2 and 3 are the rear left and right.
  for (int door : {3, 2})
    if (open && game::has(kDoorOpen))
      VEHICLE::SET_VEHICLE_DOOR_OPEN(g_car, door, FALSE, FALSE);
    else if (!open && game::has(kDoorShut))
      VEHICLE::SET_VEHICLE_DOOR_SHUT(g_car, door, FALSE);
}

// An officer of your department in a patrol car, out of sight on a road near you.
bool spawnUnit(Vector3 around)
{
  Vector3 at;
  float heading = 0.f;
  if (!fleet::awaySpot(around, 110.f, 170.f, 70.f, &at, &heading) && !roadNear(around, 110.f, &at, &heading) &&
      !roadNear(around, 60.f, &at, &heading))
  {
    core::log("transport: no road found to bring a car in on");
    return false;
  }
  // A real patrol car: the model with one of its police presets (light bar, sirens, livery).
  Vehicle car =
      fleet::spawnVehicle(fleet::forDepartment(duty::departmentKey(), duty::departmentCode(),
                                               duty::department().find("Sheriff") != std::string::npos),
                          at, heading, duty::departmentKey(), duty::departmentCode());
  if (!game::exists(car))
  {
    core::log("transport: no patrol car model could be made");
    return false;
  }
  // Hidden and held where it was made until its parts are all on: it doesn't drive off half built.
  fleet::holdUntilBuilt(car);
  Ped officer = fleet::spawnPed(duty::streetOfficers(duty::departmentCode(), false),
                                      game::offset(car, -2.5f, 0.f, 0.f), heading);
  if (!game::exists(officer))
  {
    core::log("transport: no officer model could be made");
    game::removeVehicle(car);
    return false;
  }
  game::seatIn(officer, car, -1);
  g_car = car;
  g_driver = officer;
  g_spawned = true;
  core::log("transport: unit made on the road %.0f m away", game::dist2d(at, around));
  return true;
}

bool recruitUnit()
{
  const Vehicle mine = game::myVehicle();
  Vehicle best;
  float bestD = 400.f;
  for (const Vehicle& v : game::nearbyVehicles(400.f, 64))
  {
    if (v == mine || v == contacts::lastVehicle())
      continue;
    const Ped d = game::driverOf(v);
    if (!game::exists(d) || !game::isCop(d) || game::dead(d) || contacts::known(d) || game::claimed(d))
      continue;
    // A car with a back seat (not a bike, boat or helicopter with no room).
    if (game::has(kMaxPassengers) && VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(v) < 3)
      continue;
    const float dist = game::distTo(v);
    if (dist < bestD)
      bestD = dist, best = v;
  }
  if (!game::exists(best))
    return false;
  g_car = best;
  g_driver = game::driverOf(best);
  g_spawned = false;
  return true;
}

int rearSeat(size_t index)
{
  static const int seats[] = {2, 1}; // the curb side (rear right) first
  for (size_t i = 0; i < 2; ++i)
  {
    const int s = seats[(index + i) % 2];
    if (game::seatFree(g_car, s))
      return s;
  }
  return -1;
}

void finishAll(const char* how)
{
  collect(how);
  releaseCar();
  g_stage = Stage::None;
}

void depart(double now)
{
  openRearDoor(false);
  game::indicators(g_car, true, false); // signal out of the curb
  const Vehicle car = g_car;
  radio::later(4.0, [car] {
    game::indicators(car, false, false);
  });
  // Lift the roadside halt it was parked with, engine on, drive on (kept after it's no longer ours).
  // The backup unit's partner rides along in front.
  for (const Ped& p : g_partners)
    if (game::exists(p) && !game::dead(p) && !(game::inVehicle(p) && game::vehicleOf(p) == g_car))
      game::seatIn(p, g_car, 0);
  game::resumeDriving(g_driver, g_car);
  g_leaveFrom = game::pos(g_car);
  setStage(Stage::Leaving, now, 45.0);
  core::notify("The transport unit is leaving with %d suspect%s.", int(g_boarded.size()), g_boarded.size() == 1 ? "" : "s");
  radio::say(core::fmt("Transport unit en route to county jail with %d.", int(g_boarded.size())));
}
}

void request()
{
  if (!duty::on())
    return core::notify("Go on duty first.");
  if (g_stage != Stage::None)
    return core::notify("A transport unit is already on its way.");
  g_load = contacts::custodyOnFoot();
  if (g_load.empty())
    return core::notify(contacts::custodyCount() ? "Take the suspects out of your car first: transport picks up "
                                                   "people standing with you."
                                                 : "Nobody is in custody.");
  const double now = core::now();
  radio::chirp();
  // A backup unit already on scene takes them: no car has to come.
  g_fromBackup = backup::lendForTransport(&g_car, &g_driver, &g_partners);
  if (g_fromBackup)
  {
    g_spawned = true; // made by LPDFR: taken out of the world once it's gone
    if (game::inVehicle(g_driver) && game::vehicleOf(g_driver) != g_car)
      game::leaveVehicle(g_driver);
    else if (!game::inVehicle(g_driver) && game::distTo(g_car) > 35.f)
      game::enterVehicle(g_driver, g_car, -1, 2.f);
  }
  if (!g_fromBackup && !recruitUnit() && !spawnUnit(loadCentre()))
  {
    core::notify("Dispatch: no transport unit available right now. Book the suspects yourself.");
    radio::say(core::fmt("%s, negative, no transport available at this time.", radio::callsignSpoken().c_str()));
    g_load.clear();
    return;
  }
  // As many as the back seat holds; the rest wait with you for the next transport.
  int room = 0;
  for (int s : {1, 2})
    room += game::seatFree(g_car, s) ? 1 : 0;
  room = std::max(1, room);
  if (int(g_load.size()) > room)
  {
    g_load.resize(size_t(room));
    core::notify("The transport car takes %d; call another for the rest.", room);
  }
  g_boarded.clear();
  g_requestedAt = now;
  game::claim(g_driver);
  game::keep(g_car);
  game::keep(g_driver);
  game::ignoreWorld(g_driver, true);
  for (const Ped& p : g_load)
  {
    game::clearTasks(p, false);
    game::standStill(p, -1); // wait where they are for the car
  }
  g_hasPark = curbNear(loadCentre(), &g_parkAt);
  g_routeSpeed=0;
  g_slowSince = 0;
  g_altStyle = false;
  g_blip = game::blipAdd(game::pos(g_car), "blip_style_cop_persistent", "blip_car");
  game::blipColour(g_blip, {"color_white"}); // prisoner transport: white
  game::blipScale(g_blip, 1.3f);
  if (g_fromBackup)
  {
    g_next = 0;
    g_bestDistance = 1e9f;
    g_progressAt = now;
    // On scene already: the officer goes straight to the prisoners (the car comes to them first if it's far).
    if (game::inVehicle(g_driver))
    {
      sendTransport(g_driver,parkTarget(),12.f,game::drive::kNormal);
      setStage(Stage::Driving, now, 60.0);
    }
    else
      setStage(Stage::ToSuspect, now, 25.0);
    core::notify("Backup will transport: the officers put your prisoner%s in their car.", g_load.size() == 1 ? "" : "s");
    radio::say(core::fmt("Copy %s, the unit on scene will transport.", radio::callsignSpoken().c_str()));
    return;
  }
  game::siren(g_car, true);
  elights::keep(g_car, true);
  if (!fleet::held(g_car)) // a car still being built gets its drive once it's whole (the Driving stage)
    sendTransport(g_driver,parkTarget(),kCode3Speed,game::drive::kRushed);
  g_next = 0;
  g_bestDistance = 1e9f;
  g_progressAt = now;
  setStage(Stage::Driving, now, 120.0);
  const float d = game::distTo(g_car);
  core::notify("Dispatch: a transport unit is responding Code 3, lights and siren, %.0f m away.", d);
  const int minutes = std::max(1, int(d / 750.f));
  radio::say(core::fmt("Copy %s, transport unit responding code three to your location in %s, E T A %d minute%s.",
                       radio::callsignSpoken().c_str(), radio::district(loadCentre()).c_str(), minutes,
                       minutes == 1 ? "" : "s"));
}

bool busy()
{
  return g_stage != Stage::None;
}

bool carrying(const Ped& p)
{
  if (g_stage == Stage::None)
    return false;
  if (std::find(g_boarded.begin(), g_boarded.end(), p) != g_boarded.end())
    return true;
  // Still waiting for (or being walked by) the officer.
  for (size_t i = g_next; i < g_load.size(); ++i)
    if (g_load[i] == p)
      return g_stage != Stage::Leaving;
  return false;
}

void tick(double now)
{
  if (g_stage == Stage::None)
    return;
  for (size_t i = 0; i < g_load.size();)
  {
    const Ped p = g_load[i];
    if (game::exists(p) && !game::dead(p) && contacts::inCustody(p))
    {
      ++i;
      continue;
    }
    g_load.erase(g_load.begin() + long(i));
    g_boarded.erase(std::remove(g_boarded.begin(), g_boarded.end(), p), g_boarded.end());
    if (i < g_next)
      --g_next; // someone already seated: the next one keeps their place
    else if (i == g_next && (g_stage == Stage::Escort || g_stage == Stage::Boarding))
      setStage(Stage::ToSuspect, now, 25.0); // the one being escorted is gone: on to the next
  }
  if (g_load.empty() && g_stage != Stage::Leaving)
  {
    core::notify("Transport cancelled: nobody left to pick up.");
    clear();
    return;
  }
  if (!game::exists(g_car) || !game::exists(g_driver) || game::dead(g_driver))
  {
    if (g_stage == Stage::Leaving)
      finishAll("transport car");
    else
    {
      core::notify("Dispatch: the transport unit can't make it. Book the suspects yourself.");
      clear();
    }
    return;
  }
  game::blipMove(g_blip, game::pos(g_car));
  const Ped officer = g_driver;
  if (g_next > g_load.size())
    g_next = g_load.size();

  switch (g_stage)
  {
  case Stage::Driving:
  {
    if (fleet::held(g_car))
    {
      // Still being built out of sight: no drive task yet, and the time it takes isn't counted against it.
      g_requestedAt = now;
      g_progressAt = now;
      g_deadline = std::max(g_deadline, now + 40.0);
      g_nextTask = now;
      g_slowSince = 0;
      break;
    }
    const float d = game::dist(game::pos(g_car), parkTarget());
    const float dSuspects = game::dist(game::pos(g_car), loadCentre());
    if (d < g_bestDistance - 8.f)
      g_bestDistance = d, g_progressAt = now;
    if (game::speed(g_car) < 1.f)
    {
      if (g_slowSince == 0)
        g_slowSince = now;
    }
    else
      g_slowSince = 0;
    if (d < 7.f || (dSuspects < 30.f && game::stopped(g_car)))
    {
      game::haltVehicle(g_car, officer);
      game::siren(g_car, false);
      elights::keep(g_car, false);
      game::indicators(g_car, true, true); // hazards while parked
      game::leaveVehicle(officer);
      setStage(Stage::Exiting, now, 8.0);
      core::notify("The transport unit has arrived.");
      radio::say("Transport unit on scene.");
    }
    else if (now - g_requestedAt > kDriveLimit)
    {
      // Too slow: brought in close to you, never cancelled.
      fleet::bringClose(g_car, parkTarget());
      g_requestedAt = now;
      g_routeSpeed=0;
      g_progressAt = now;
      g_bestDistance = 1e9f;
      g_nextTask = now;
    }
    else if (g_slowSince != 0 && now - g_slowSince > 6.0 && d > 40.f && !g_altStyle)
    {
      // Sitting still in traffic: push through harder.
      g_altStyle = true;
      g_slowSince = 0;
      sendTransport(officer,parkTarget(),kCode3Speed,game::drive::kReckless);
      core::log("transport: stuck, more aggressive driving");
    }
    else if (now >= g_deadline || now - g_progressAt > 25.0)
    {
      // Stuck in traffic or lost: brought in close to you.
      fleet::bringClose(g_car, parkTarget());
      g_progressAt = now;
      g_bestDistance = 1e9f;
      g_deadline = now + 40.0;
      g_altStyle = false;
      sendTransport(officer,parkTarget(),12.f,game::drive::kNormal);
    }
    else if (now >= g_nextTask)
    {
      // Full speed until the last 80 m, then ease in to stop beside you.
      // Re-aim at the curb if the suspects moved.
      if (game::dist(loadCentre(), g_parkAt) > 45.f)
        g_hasPark = curbNear(loadCentre(), &g_parkAt);
      const auto goal=parkTarget();
      const float speed=d>80.f ? kCode3Speed : 10.f;
      if (!g_routeSpeed || game::dist(goal,g_routeGoal)>6.f)
        sendTransport(officer,goal,speed,g_altStyle ? game::drive::kReckless : game::drive::kRushed);
      else if (speed!=g_routeSpeed && game::has(0x82CE26F7A3647B42ull)) {
        TASK::SET_DRIVE_TASK_CRUISE_SPEED(officer,speed);
        g_routeSpeed=speed;
      }
      g_nextTask=now+1.0;
    }
    break;
  }
  case Stage::Exiting:
    if (!game::inVehicle(officer) || now >= g_deadline)
    {
      if (game::inVehicle(officer))
        game::teleport(officer, game::offset(g_car, -2.2f, 0.f, 0.f));
      radio::react(officer, radio::Line::TransportArrive);
      openRearDoor(true);
      g_next = 0;
      setStage(Stage::ToSuspect, now, 25.0);
    }
    break;
  case Stage::ToSuspect:
  {
    if (g_next >= g_load.size())
    {
      game::enterVehicle(officer, g_car, -1, 1.f);
      setStage(Stage::Return, now, 12.0);
      break;
    }
    const Ped s = g_load[g_next];
    const float d = game::dist(game::pos(officer), game::pos(s));
    if (d < 2.2f || now >= g_deadline)
    {
      if (d >= 2.2f)
        game::teleport(officer, game::offset(s, 0.8f, -0.8f, 0.f));
      // The officer takes the suspect by the arm and walks them to the car.
      radio::react(officer, radio::Line::TransportOfficer);
      game::follow(s, officer, game::vec(0.5f, -0.7f, 0.f), 1.f);
      game::goTo(officer, g_car, 2.5f, 1.f);
      setStage(Stage::Escort, now, 30.0);
    }
    else if (now >= g_nextTask)
    {
      game::goTo(officer, s, 1.2f, d > 12.f ? 2.f : 1.f);
      g_nextTask = now + 4.0;
    }
    break;
  }
  case Stage::Escort:
  {
    if (g_next >= g_load.size())
    {
      setStage(Stage::ToSuspect, now, 25.0);
      break;
    }
    const Ped s = g_load[g_next];
    const bool there = game::dist(game::pos(officer), game::pos(g_car)) < 4.f &&
                       game::dist(game::pos(s), game::pos(g_car)) < 5.f;
    if (there || now >= g_deadline)
    {
      const int seat = rearSeat(g_next);
      if (seat < 0)
      {
        core::notify("No room for %s in the transport car: they stay with you.", persona::name(s).c_str());
        game::clearTasks(s, false);
        ++g_next;
        setStage(Stage::ToSuspect, now, 25.0);
        break;
      }
      if (!there || !game::enterVehicle(s, g_car, seat, 1.f))
        game::seatIn(s, g_car, seat);
      setStage(Stage::Boarding, now, 12.0);
    }
    else if (now >= g_nextTask)
    {
      game::goTo(officer, g_car, 2.5f, 1.f);
      if (game::dist(game::pos(s), game::pos(officer)) > 3.f)
        game::follow(s, officer, game::vec(0.5f, -0.7f, 0.f), 1.f);
      g_nextTask = now + 4.0;
    }
    break;
  }
  case Stage::Boarding:
  {
    if (g_next >= g_load.size())
    {
      setStage(Stage::ToSuspect, now, 25.0);
      break;
    }
    const Ped s = g_load[g_next];
    bool in = game::inVehicle(s) && game::vehicleOf(s) == g_car;
    if (in || now >= g_deadline)
    {
      const int seat = rearSeat(g_next);
      if (!in && seat >= 0)
        in = game::seatIn(s, g_car, seat);
      if (in)
      {
        g_boarded.push_back(s);
        core::notify("%s is in the transport car.", persona::name(s).c_str());
      }
      else
      {
        game::clearTasks(s, false);
        core::notify("%s couldn't be put in the transport car: they stay with you.", persona::name(s).c_str());
      }
      ++g_next;
      setStage(Stage::ToSuspect, now, 25.0);
    }
    break;
  }
  case Stage::Return:
  {
    const bool in = game::inVehicle(officer) && game::vehicleOf(officer) == g_car;
    if (in || now >= g_deadline)
    {
      if (!in)
        game::seatIn(officer, g_car, -1);
      depart(now);
    }
    break;
  }
  case Stage::Leaving:
  {
    const bool away = game::dist(game::pos(g_car), g_leaveFrom) > 140.f || game::distTo(g_car) > 160.f;
    // Out of sight before it goes (it never vanishes in front of you), or after two minutes more regardless.
    if (away || (now >= g_deadline && !game::inSight(g_car)) || now >= g_deadline + 120.0)
      finishAll("transport car");
    else if (now >= g_nextTask && game::speed(g_car) < 1.f && now - g_stageStart > 3.0)
    {
      // Still standing: release it again (the halt or the boarding can hold it).
      if (!(game::inVehicle(officer) && game::vehicleOf(officer) == g_car))
        game::seatIn(officer, g_car, -1);
      game::resumeDriving(officer, g_car);
      g_nextTask = now + 4.0;
      core::log("transport: not moving, sent off again");
    }
    break;
  }
  case Stage::None:
    break;
  }
}

void clear()
{
  // Anyone already sitting in the transport car stays in your custody: put them beside it before the car
  // is released or removed.
  int moved = 0;
  for (const Ped& p : g_load)
    if (game::exists(p) && game::exists(g_car) && game::inVehicle(p) && game::vehicleOf(p) == g_car)
    {
      game::teleport(p, game::offset(g_car, -2.5f, -1.f - float(moved), 0.f));
      ++moved;
    }
  if (moved && g_stage != Stage::None)
    core::notify("Transport cancelled: %d suspect%s taken back out of the car.", moved, moved == 1 ? "" : "s");
  releaseCar();
  g_load.clear();
  g_boarded.clear();
  g_stage = Stage::None;
}

std::string hudLine()
{
  switch (g_stage)
  {
  case Stage::Driving:
    return core::fmt("Transport unit en route  %.0f m", game::exists(g_car) ? game::distTo(g_car) : 0.f);
  case Stage::Exiting:
  case Stage::ToSuspect:
  case Stage::Escort:
  case Stage::Boarding:
  case Stage::Return:
    return core::fmt("Transport officer loading suspects  %d / %d", int(std::min(g_next, g_load.size())),
                     int(g_load.size()));
  case Stage::Leaving:
    return "Transport unit leaving";
  case Stage::None:
    break;
  }
  return std::string();
}
}
