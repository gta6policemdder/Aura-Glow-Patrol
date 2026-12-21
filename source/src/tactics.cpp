// Pursuit tactics: what you can do about a fleeing car besides follow it.
//   - Spike strips: a unit lays one across the road ahead of the suspect (or you lay one where you stand). A car
//     that crosses it loses its tyres. The strip is drawn on the road, with the unit's car beside it.
//   - PIT: ask for authorisation; once given, nudging the rear of the suspect's car spins it out.
//   - Roadblock: two patrol cars across the road ahead, lights on, officers behind them.
//   - Radio updates: Air One (or dispatch) calls out where the suspect is heading and how fast.
#include "police.h"
#include "radio.h"
#include "fleet.h"

#include <algorithm>
#include <cmath>

namespace tactics
{
namespace
{
constexpr uint64_t kTyreBurst = 0x7EBEF0D1E7E88C8Dull, kAngular = 0x6C024422F1CAC1EAull,
                   kClearDamage = 0xB23102F044E65382ull, kEngineHealth = 0x74B9AB107423A466ull;

struct Strip
{
  Vector3 a{}, b{};
  double until = 0;
  int blip = 0;
};
std::vector<Strip> g_strips;

// Cars and officers made for spikes and roadblocks: taken away once the chase has moved on.
struct Made
{
  Entity e;
  bool ped = false;
  double madeAt = 0;
};
std::vector<Made> g_made;
std::vector<int> g_blockBlips;

bool g_pit = false; // PIT authorised for this pursuit
double g_nextPit = 0, g_nextUpdate = 0;
bool g_wasActive = false;

// The suspect's car: the nearest runner still in a vehicle.
Vehicle suspectCar(Ped* driver = nullptr)
{
  Vehicle best;
  float bestD = 1e9f;
  for (const Ped& p : pursuit::runnersAll())
    if (game::exists(p) && game::inVehicle(p))
    {
      const float d = game::distTo(p);
      if (d < bestD)
      {
        bestD = d, best = game::vehicleOf(p);
        if (driver)
          *driver = p;
      }
    }
  return best;
}

const char* compass(float heading)
{
  // Game headings: 0 north, 90 west.
  static const char* names[] = {"north", "northwest", "west", "southwest", "south", "southeast", "east", "northeast"};
  int i = int(std::floor((std::fmod(heading + 360.f, 360.f) + 22.5f) / 45.f)) % 8;
  return names[i];
}

// A road point about `ahead` metres in front of the car, with the road's heading.
bool roadAhead(const Vehicle& v, float ahead, Vector3* at, float* roadHeading)
{
  for (float d : {ahead, ahead * 0.8f, ahead * 1.25f, ahead * 0.6f})
  {
    const Vector3 probe = game::offset(v, 0.f, d, 0.f);
    if (fleet::roadAt(probe, at, roadHeading) && game::dist2d(*at, probe) < 40.f &&
        game::dist2d(*at, game::pos(v)) > ahead * 0.4f)
      return true;
  }
  return false;
}

// Right of the road (unit vector across it), from its heading.
void across(float heading, float* rx, float* ry)
{
  const float r = heading * 0.0174533f;
  *rx = std::cos(r);
  *ry = std::sin(r);
}

Vehicle makeCar(Vector3 at, float heading)
{
  const std::string code = duty::departmentCode();
  const bool sheriff = duty::department().find("Sheriff") != std::string::npos;
  const Vehicle car = fleet::spawnVehicle(fleet::forDepartment(duty::departmentKey(), code, sheriff), at, heading,
                                          duty::departmentKey(), code);
  if (game::exists(car))
  {
    game::keep(car);
    elights::keep(car, true);
    g_made.push_back({car, false, core::now()});
  }
  return car;
}

Ped makeOfficer(Vector3 at, float heading, bool armed)
{
  const std::string code = duty::departmentCode();
  Ped p = fleet::spawnPed(duty::streetOfficers(code, core::chance(0.3f)), at, heading);
  if (game::exists(p))
  {
    game::keep(p);
    game::claim(p);
    game::ignoreWorld(p, true);
    if (armed)
    {
      game::armBasic(p);
      game::setAccuracy(p, 40);
    }
    game::standStill(p, 120000);
    g_made.push_back({p, true, core::now()});
  }
  return p;
}

void addStrip(Vector3 mid, float roadHeading, double seconds)
{
  float rx = 0, ry = 0;
  across(roadHeading, &rx, &ry);
  Strip s;
  s.a = game::vec(mid.x - rx * 4.f, mid.y - ry * 4.f, mid.z);
  s.b = game::vec(mid.x + rx * 4.f, mid.y + ry * 4.f, mid.z);
  s.until = core::now() + seconds;
  s.blip = game::blipAdd(mid, "blip_style_objective_minor", "blip_npc_target");
  game::blipColour(s.blip, {"color_yellow"});
  g_strips.push_back(s);
}

float segDist(Vector3 p, Vector3 a, Vector3 b)
{
  const float vx = b.x - a.x, vy = b.y - a.y, wx = p.x - a.x, wy = p.y - a.y;
  const float len2 = vx * vx + vy * vy;
  const float t = len2 > 0.f ? std::max(0.f, std::min(1.f, (wx * vx + wy * vy) / len2)) : 0.f;
  const float dx = a.x + vx * t - p.x, dy = a.y + vy * t - p.y;
  return std::sqrt(dx * dx + dy * dy);
}

void burst(const Vehicle& v)
{
  if (!game::has(kTyreBurst))
    return;
  for (int w : {0, 1, 2, 3, 4, 5})
    VEHICLE::SET_VEHICLE_TYRE_BURST(v, w, TRUE, 1000.f);
}

void drawStrip(const Strip& s)
{
  if (game::dist2d(game::pos(game::me()), s.a) > 160.f)
    return;
  // Drawn on the road: a dark band with yellow spikes along it.
  const int n = 8;
  float px = 0, py = 0;
  bool have = false;
  for (int i = 0; i <= n; ++i)
  {
    const float t = float(i) / float(n);
    const Vector3 p = game::vec(s.a.x + (s.b.x - s.a.x) * t, s.a.y + (s.b.y - s.a.y) * t, s.a.z + 0.05f);
    float x = 0, y = 0;
    if (!game::screenPos(p, &x, &y))
    {
      have = false;
      continue;
    }
    if (have)
    {
      drawLine(px, py, x, y, 0.006f, 0x1A1A1AE0);
      drawLine(px, py, x, y, 0.002f, 0xF2C230FF);
    }
    px = x, py = y, have = true;
  }
}
} // namespace

void spikesAhead()
{
  Ped driver;
  const Vehicle v = suspectCar(&driver);
  if (!game::exists(v))
    return core::notify("Spikes are for a suspect in a vehicle.");
  const float kmh = game::speed(v) * 3.6f;
  Vector3 at;
  float h = 0.f;
  if (!roadAhead(v, std::max(140.f, std::min(280.f, kmh * 2.2f)), &at, &h))
    return core::notify("Dispatch: no unit can get ahead of the suspect right now. Try again in a moment.");
  addStrip(at, h, 150.0);
  // The unit that laid them, on the shoulder beside the strip, lights on, an officer standing back.
  float rx = 0, ry = 0;
  across(h, &rx, &ry);
  const Vector3 carAt = game::vec(at.x + rx * 8.f, at.y + ry * 8.f, at.z);
  const Vehicle car = makeCar(carAt, h);
  if (game::exists(car))
    makeOfficer(game::offset(car, 2.5f, -1.f, 0.f), h + 90.f, false);
  radio::chirp();
  core::notify("Spike strip going down %.0f m ahead of the suspect (yellow on the map). Stay off it.",
               game::dist2d(at, game::pos(v)));
  radio::say(core::fmt("%s, unit is deploying spikes ahead of the suspect in %s.", radio::callsignSpoken().c_str(),
                       radio::district(at).c_str()));
  core::log("tactics: spikes ahead at %.0f, %.0f", at.x, at.y);
}

void spikesHere()
{
  if (game::inVehicle(game::me()))
    return core::notify("Get out to lay a spike strip.");
  Vector3 at;
  float h = 0.f;
  const Vector3 me = game::pos(game::me());
  if (!fleet::roadAt(me, &at, &h) || game::dist2d(at, me) > 10.f)
    return core::notify("Stand at the road to lay a spike strip across it.");
  addStrip(at, h, 120.0);
  core::notify("Spike strip laid across the road. Step back.");
  radio::say(core::fmt("%s, spikes deployed at my location.", radio::callsignSpoken().c_str()));
}

void requestPit()
{
  Ped driver;
  const Vehicle v = suspectCar(&driver);
  if (!game::exists(v))
    return core::notify("PIT is for a suspect in a vehicle.");
  radio::chirp();
  const float kmh = game::speed(v) * 3.6f;
  radio::say(core::fmt("%s, requesting PIT authorization.", radio::callsignSpoken().c_str()));
  if (kmh > 140.f)
  {
    core::notify("Dispatch: PIT denied, speeds too high (%.0f km/h). Ask again when they slow down.", kmh);
    radio::say(core::fmt("%s, negative on the PIT, speeds are too high.", radio::callsignSpoken().c_str()));
    return;
  }
  g_pit = true;
  core::notify("Dispatch: PIT authorized. Match their speed and nudge a rear corner of their car.");
  radio::say(core::fmt("%s, PIT is authorized, use caution.", radio::callsignSpoken().c_str()));
}

void roadblock()
{
  Ped driver;
  const Vehicle v = suspectCar(&driver);
  if (!game::exists(v))
    return core::notify("A roadblock is for a suspect in a vehicle.");
  Vector3 at;
  float h = 0.f;
  if (!roadAhead(v, std::max(220.f, std::min(380.f, game::speed(v) * 3.6f * 3.f)), &at, &h))
    return core::notify("Dispatch: no unit can get ahead of the suspect right now.");
  float rx = 0, ry = 0;
  across(h, &rx, &ry);
  // Two cars nose to nose across the road, an officer behind each.
  for (int side : {-1, 1})
  {
    const Vector3 c = game::vec(at.x + rx * 2.6f * float(side), at.y + ry * 2.6f * float(side), at.z);
    const Vehicle car = makeCar(c, h + 90.f * float(side));
    if (game::exists(car))
      makeOfficer(game::offset(car, 0.f, -3.2f, 0.f), h + 180.f, true);
  }
  const int blip = game::blipAdd(at, "blip_style_objective_minor", "blip_car");
  game::blipColour(blip, {"color_blue"});
  g_blockBlips.push_back(blip);
  radio::chirp();
  core::notify("Roadblock set up %.0f m ahead of the suspect.", game::dist2d(at, game::pos(v)));
  radio::say(core::fmt("%s, units have a roadblock up ahead of the suspect in %s.", radio::callsignSpoken().c_str(),
                       radio::district(at).c_str()));
  core::log("tactics: roadblock at %.0f, %.0f", at.x, at.y);
}

void addRows(ui::Items& items)
{
  if (!game::exists(suspectCar()))
  {
    if (!g_strips.empty() || !game::inVehicle(game::me()))
      items.push_back(ui::action("Lay a spike strip here", "Stand at the road: a strip across it, for a car coming "
                                                           "your way.",
                                 [] {
                                   ui::close();
                                   spikesHere();
                                 }));
    return;
  }
  items.push_back(ui::action("Spike strip ahead", "A unit lays spikes across the road ahead of the suspect.", [] {
    ui::close();
    spikesAhead();
  }));
  items.push_back(ui::action("Roadblock ahead", "Two units block the road ahead of the suspect.", [] {
    ui::close();
    roadblock();
  }));
  if (!g_pit)
    items.push_back(ui::action("Request PIT authorization", "Dispatch decides; at lower speeds they usually say yes.",
                               [] {
                                 ui::close();
                                 requestPit();
                               }));
  else
    items.push_back(ui::colored(ui::info("PIT authorized", [] { return std::string(); },
                                         "Nudge a rear corner of their car to spin it out."),
                                ui::kGreen));
  if (!game::inVehicle(game::me()))
    items.push_back(ui::action("Lay a spike strip here", "A strip across the road where you stand.", [] {
      ui::close();
      spikesHere();
    }));
}

void tick(double now)
{
  const bool active = pursuit::active();
  if (g_wasActive && !active)
    g_pit = false;
  g_wasActive = active;

  // Strips: drawn, and any fleeing car crossing one loses its tyres.
  for (size_t i = 0; i < g_strips.size();)
  {
    Strip& s = g_strips[i];
    if (now > s.until)
    {
      game::blipRemove(s.blip);
      g_strips.erase(g_strips.begin() + long(i));
      continue;
    }
    drawStrip(s);
    for (const Ped& p : pursuit::runnersAll())
      if (game::exists(p) && game::inVehicle(p))
      {
        const Vehicle v = game::vehicleOf(p);
        if (segDist(game::pos(v), s.a, s.b) < 2.2f)
        {
          burst(v);
          s.until = now; // used up
          core::notify("Spikes hit! The suspect's tyres are shredded.");
          radio::say(core::fmt("%s, spikes were effective, suspect is on the rims.", radio::callsignSpoken().c_str()));
          core::log("tactics: spikes hit %s", game::ref(v).c_str());
          break;
        }
      }
    ++i;
  }

  if (active)
  {
    Ped driver;
    const Vehicle v = suspectCar(&driver);
    const Vehicle mine = game::myVehicle();
    // PIT: your car touched a rear corner of theirs.
    if (g_pit && game::exists(v) && game::exists(mine) && now >= g_nextPit && game::dist(game::pos(v), game::pos(mine)) < 7.f &&
        game::damagedBy(v, mine))
    {
      g_nextPit = now + 4.0;
      if (game::has(kClearDamage))
        ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(v);
      // Where you hit them: behind their middle, on one side.
      const Vector3 me = game::pos(mine), at = game::pos(v);
      const float h = game::heading(v) * 0.0174533f;
      const float fx = -std::sin(h), fy = std::cos(h), dx = me.x - at.x, dy = me.y - at.y;
      const float along = dx * fx + dy * fy, side = dx * fy - dy * fx;
      if (along < 1.0f && game::has(kAngular))
      {
        ENTITY::SET_ENTITY_ANGULAR_VELOCITY(v, game::vec(0.f, 0.f, side > 0.f ? 2.6f : -2.6f));
        if (game::has(kEngineHealth))
          VEHICLE::SET_VEHICLE_ENGINE_HEALTH(v, 0.15f); // 0..1 in this build (200 meant "like new")
        core::notify("PIT! The suspect's car spins out.");
        radio::say(core::fmt("%s, PIT successful.", radio::callsignSpoken().c_str()));
        core::log("tactics: PIT on %s", game::ref(v).c_str());
      }
    }
    // Where they're going, every half minute or so.
    if (game::exists(v) && now >= g_nextUpdate)
    {
      g_nextUpdate = now + core::randFloat(22.f, 34.f);
      Vector3 air;
      const bool heli = backup::airPosition(&air);
      const float kmh = game::speed(v) * 3.6f;
      if (kmh > 15.f)
        radio::say(core::fmt("%s, suspect vehicle %sbound in %s, speed %d.", heli ? "Air One to all units" : "All units",
                             compass(game::heading(v)), radio::district(game::pos(v)).c_str(), int(kmh / 5.f) * 5));
      else
        radio::say(core::fmt("%s, suspect vehicle has slowed in %s.", heli ? "Air One to all units" : "All units",
                             radio::district(game::pos(v)).c_str()));
    }
  }
  else
    g_nextUpdate = now + 15.0;

  // Spike and roadblock units are taken away once the chase is over and you're well clear (or after 4 minutes
  // and out of sight).
  for (size_t i = 0; i < g_made.size();)
  {
    Made& m = g_made[i];
    const bool gone = !game::exists(m.e);
    const float d = gone ? 0.f : game::distTo(m.e);
    if (gone || (!active && d > 90.f) || (now - m.madeAt > 240.0 && d > 150.f))
    {
      if (!gone)
      {
        if (m.ped)
        {
          game::unclaim(m.e);
          game::removePed(m.e);
        }
        else
        {
          Vehicle v(m.e);
          elights::keep(v, false);
          game::removeVehicle(v);
        }
      }
      g_made.erase(g_made.begin() + long(i));
      continue;
    }
    ++i;
  }
  // The roadblock's blip goes with its cars (or at once if none could be made).
  if (g_made.empty())
  {
    for (int& b : g_blockBlips)
      game::blipRemove(b);
    g_blockBlips.clear();
  }
}

void clear()
{
  for (Strip& s : g_strips)
    game::blipRemove(s.blip);
  g_strips.clear();
  for (int& b : g_blockBlips)
    game::blipRemove(b);
  g_blockBlips.clear();
  for (Made& m : g_made)
    if (game::exists(m.e))
    {
      if (m.ped)
      {
        game::unclaim(m.e);
        game::removePed(m.e);
      }
      else
      {
        Vehicle v(m.e);
        elights::keep(v, false);
        game::removeVehicle(v);
      }
    }
  g_made.clear();
  g_pit = false;
}
} // namespace tactics
