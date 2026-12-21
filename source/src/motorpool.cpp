// Motor pool: an officer outside the station assigns you a patrol car from the lot while you are on duty.
// GTA VI's police car model names are not known, so you show the mod one: sit in a police car and
// pick Settings, Use this vehicle as patrol car.
#include "police.h"

namespace motorpool
{
namespace
{
const char* const kClerkModel = "s_m_x_vb_policeambient_00";
constexpr float kRange = 2.5f;

Vector3 g_clerkAt{-2614.3f, -3537.4f, 9.3f};
Ped g_clerk;
Vehicle g_car;
double g_nextSpawn = 0, g_nextTask = 0;
bool g_facing = false;
// A patrol car on file: the model and the look (extras and colours) of the car you showed.
struct Pattern
{
  uint64_t model = 0, look = 0;
  bool hasLook = false;
};
std::vector<Pattern> g_models;
constexpr float kLotRange = 60.f;
int g_carBlip = 0;

std::wstring iniPath()
{
  return core::iniPath();
}

void saveModels()
{
  core::Ini ini;
  ini.load(iniPath());
  std::string list;
  for (const Pattern& m : g_models)
    list += (list.empty() ? "" : ",") +
            (m.hasLook ? core::fmt("%016llX:%016llX", (unsigned long long)m.model, (unsigned long long)m.look)
                       : core::fmt("%016llX", (unsigned long long)m.model));
  ini.set("patrol_car_models", list);
  ini.save(iniPath());
}

bool addModel(uint64_t m, uint64_t look)
{
  if (!m || g_models.size() >= 8)
    return false;
  for (Pattern& p : g_models)
    if (p.model == m && (!p.hasLook || p.look == look))
    {
      p.look = look, p.hasLook = true;
      saveModels();
      return false;
    }
  g_models.push_back({m, look, true});
  saveModels();
  core::log("motor pool: patrol car on file: model %016llX look %016llX", (unsigned long long)m,
            (unsigned long long)look);
  return true;
}

void keepClerk(double now)
{
  const float d = game::dist(game::pos(game::me()), g_clerkAt);
  if (game::exists(g_clerk) && !game::dead(g_clerk))
  {
    if (now < g_nextTask)
      return;
    g_nextTask = now + 1.0;
    if (!game::visible(g_clerk))
      game::show(g_clerk);
    if (game::distTo(g_clerk) < 10.f)
    {
      if (!g_facing)
      {
        game::clearTasks(g_clerk, true);
        g_facing = true;
      }
      game::turnToFace(g_clerk, game::me());
      g_nextTask = now + 3.0;
      return;
    }
    g_facing = false;
    game::standStill(g_clerk, 6000); // stands by (no game scenario: some look like gym moves)
    g_nextTask = now + 5.0;
    return;
  }
  if (d > 80.f || d < 4.f || now < g_nextSpawn)
    return;
  g_nextSpawn = now + 60.0;
  const uint64_t key = game::modelKey(kClerkModel);
  for (const Ped& p : game::nearbyPeds(90.f, 64))
    if (game::model(p) == key && game::dist(game::pos(p), g_clerkAt) < 2.f)
    {
      g_clerk = p;
      core::log("motor pool: found the officer from an earlier copy");
      break;
    }
  if (!game::exists(g_clerk))
  {
    const bool loaded = game::loadModel(key, 3000);
    Ped p;
    const bool made = loaded && game::createPed(key, g_clerkAt, 0.f, &p);
    game::releaseModel(key);
    core::log("motor pool: officer model loaded %d, spawned %d", loaded ? 1 : 0, made ? 1 : 0);
    if (!made)
      return;
    g_clerk = p;
  }
  game::keep(g_clerk);
  game::ignoreWorld(g_clerk, true);
  game::setInvincible(g_clerk, true);
  g_nextTask = now;
}

bool carInUse()
{
  return game::exists(g_car) && (game::exists(game::driverOf(g_car)) || game::vehicleOf(game::me()) == g_car);
}

// The game picks civilian or police trim when it makes a car and gives scripts no say in it, so the
// motor pool assigns one of the police cars parked on the station's lot instead of making one.
void issueCar()
{
  if (g_models.empty())
  {
    core::notify("Motor pool: no patrol car on file yet. Sit in a police car and pick Settings > Use this vehicle "
                 "as patrol car.");
    return;
  }
  if (carInUse())
  {
    core::notify("Motor pool: your patrol car is still out.");
    return;
  }
  Vehicle best;
  float bestD = kLotRange;
  for (const Vehicle& v : game::nearbyVehicles(kLotRange + 40.f, 64))
  {
    if (game::exists(game::driverOf(v)) || game::dead(v))
      continue;
    const uint64_t m = game::model(v);
    bool known = false;
    for (const Pattern& p : g_models)
      known = known || p.model == m;
    if (!known)
      continue;
    const float d = game::dist(game::pos(v), g_clerkAt);
    if (d < bestD)
      bestD = d, best = v;
  }
  if (!game::exists(best))
  {
    // None parked: one is built for you, as your department's cars are (the real car's look, light bar, sirens).
    core::log("motor pool: no patrol car parked within %.0f m: one is built", kLotRange);
    duty::newPatrolCar();
    if (!game::exists(duty::patrolCar()))
      core::notify("Motor pool: no patrol car on the lot right now. Try again later.");
    return;
  }
  if (game::exists(g_car) && g_car != best)
    game::release(g_car);
  g_car = best;
  game::keep(g_car);
  VEHICLE::SET_VEHICLE_DOORS_LOCKED(g_car, 1);
  game::blipRemove(g_carBlip);
  g_carBlip = game::blipAdd(game::pos(g_car), "blip_style_personal_vehicle", "blip_car");
  core::log("motor pool: assigned parked car %s, %.0f m from the desk", game::ref(g_car).c_str(), bestD);
  core::notify("Motor pool: your patrol car is the one parked %.0f m away (marked on the map).", bestD);
}
}

void load()
{
  core::Ini ini;
  ini.load(iniPath());
  g_clerkAt = game::vec(ini.getf("motorpool_x", -2614.3f), ini.getf("motorpool_y", -3537.4f),
                        ini.getf("motorpool_z", 9.3f));
  g_models.clear();
  const std::string list = ini.get("patrol_car_models", "");
  size_t at = 0;
  while (at < list.size())
  {
    size_t end = list.find(',', at);
    if (end == std::string::npos)
      end = list.size();
    const std::string item = list.substr(at, end - at);
    Pattern p;
    p.model = std::strtoull(item.c_str(), nullptr, 16);
    const size_t colon = item.find(':');
    if (colon != std::string::npos)
      p.look = std::strtoull(item.c_str() + colon + 1, nullptr, 16), p.hasLook = true;
    if (p.model)
      g_models.push_back(p);
    at = end + 1;
  }
}

void useCurrentVehicle()
{
  const Vehicle v = game::myVehicle();
  if (!game::exists(v))
  {
    core::notify("Sit in the police car you want first.");
    return;
  }
  if (g_models.size() >= 8)
  {
    core::notify("Motor pool: the list is full (Forget patrol cars clears it).");
    return;
  }
  addModel(game::model(v), game::vehicleLook(v));
  core::notify("Motor pool: this vehicle and its look are on file as a patrol car.");
}

void forgetModels()
{
  g_models.clear();
  saveModels();
  core::notify("Motor pool: patrol car list cleared.");
}

std::vector<uint64_t> patrolModels()
{
  std::vector<uint64_t> out;
  for (const Pattern& p : g_models)
    out.push_back(p.model);
  return out;
}

int modelCount()
{
  return int(g_models.size());
}

void tick(double now)
{
  keepClerk(now);
  if (g_carBlip && (!game::exists(g_car) || game::vehicleOf(game::me()) == g_car))
    game::blipRemove(g_carBlip);
  if (!game::exists(g_clerk) || game::dead(g_clerk) || game::inVehicle(game::me()) ||
      game::distTo(g_clerk) > kRange)
    return;
  if (!duty::on())
  {
    ui::hintRaw("Motor pool", "Go on duty to get a patrol car");
    return;
  }
  ui::hint(input::Action::Context, "Get a patrol car");
  if (input::pressed(input::Action::Context) && !ui::isOpen())
    issueCar();
}

void shutdown()
{
  game::removePed(g_clerk);
  // The car belongs to the world: hand it back, never delete it.
  game::blipRemove(g_carBlip);
  if (game::exists(g_car))
    game::release(g_car);
  g_car = Vehicle{};
}
}
