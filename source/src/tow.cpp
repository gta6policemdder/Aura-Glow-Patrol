// Tow: a tow unit comes for a vehicle (the one you look at, or a stopped driver's), the driver gets out and
// loads it, and the unit takes it away. GTA VI (1.0.2.1) has no tow truck model ("towtruck" is the Yankee box
// truck), so the unit is a heavy-duty pickup pulling a car trailer, the vehicle carried on the trailer; with no
// trailer, the vehicle hangs behind the pickup, nose up. Models and placement are in lpdfr.ini. The unit is
// made out of sight on a road near the vehicle; every step has a time limit, so a tow always finishes.
#include "police.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include "radio.h"
#include "fleet.h"

namespace tow
{
namespace
{
enum class Stage
{
  None,
  Driving, // the truck is on its way
  Walking, // the driver walks round to the vehicle
  Hooking, // ... hooks it up
  Back,    // ... and gets back in
  Leaving  // tows it away
};

// "towtruck" is the Yankee, built as the look saved under Tow truck in the livery lab (else one of its presets).
const char* const kTruckDefault = "towtruck";
const char* const kTrailerDefault = "none";
const std::vector<std::string> kDrivers = {"s_m_x_aa_constructionworker_00", "s_m_x_aa_factoryworker_00",
                                           "s_m_x_aa_dockworker_00", "s_m_x_aa_construction_uniform_mixed_mid_00"};
constexpr double kDriveLimit = 100.0; // not there by then: brought in close

Stage g_stage = Stage::None;
Ped g_driver;
Vehicle g_truck, g_trailer, g_target;
int g_blip = 0, g_targetBlip = 0;
double g_deadline = 0, g_nextTask = 0, g_stageStart = 0, g_requestedAt = 0, g_progressAt = 0;
float g_bestDistance = 1e9f;
Vector3 g_leaveFrom{};

// lpdfr.ini: the models (comma lists, first that can be made; tow_trailer_model = none for no trailer), where the
// vehicle sits on the trailer (bed height adjust, metres) and, with no trailer, where it hangs behind the truck
// (gap and lift in metres, nose lift in degrees).
std::vector<std::string> g_truckModels, g_trailerModels;
float g_bed = 0.f, g_gap = 0.4f, g_lift = 0.35f, g_pitch = 7.f;

std::vector<std::string> splitList(const std::string& s)
{
  std::vector<std::string> out;
  std::string cur;
  for (char c : s + ",")
    if (c == ',')
    {
      const size_t a = cur.find_first_not_of(" \t"), b = cur.find_last_not_of(" \t");
      if (a != std::string::npos)
        out.push_back(cur.substr(a, b - a + 1));
      cur.clear();
    }
    else
      cur += c;
  return out;
}

void setStage(Stage s, double now, double limit)
{
  g_stage = s;
  g_stageStart = now;
  g_deadline = now + limit;
  g_nextTask = now;
}

void loadSettings()
{
  core::Ini ini;
  ini.load(core::iniPath());
  g_truckModels = splitList(ini.get("tow_truck_model", kTruckDefault));
  const std::string trailer = ini.get("tow_trailer_model", kTrailerDefault);
  g_trailerModels = trailer == "none" ? std::vector<std::string>{} : splitList(trailer);
  g_bed = float(std::atof(ini.get("tow_bed_adjust", "0").c_str()));
  g_gap = float(std::atof(ini.get("tow_gap", "0.4").c_str()));
  g_lift = float(std::atof(ini.get("tow_lift", "0.35").c_str()));
  g_pitch = float(std::atof(ini.get("tow_pitch", "7").c_str()));
}

void release()
{
  game::blipRemove(g_blip);
  game::blipRemove(g_targetBlip);
  game::unclaim(g_driver);
  const bool playerInTruck = game::exists(g_truck) && game::myVehicle() == g_truck;
  if (!playerInTruck)
  {
    if (game::attached(g_target))
      game::removeVehicle(g_target); // it went with the truck
    game::removePed(g_driver);
    game::removeVehicle(g_trailer);
    game::removeVehicle(g_truck);
  }
  else
  {
    game::detach(g_target);
    if (game::exists(g_driver))
    {
      game::ignoreWorld(g_driver, false);
      game::release(g_driver);
    }
    game::release(g_truck);
    if (game::exists(g_trailer))
      game::release(g_trailer);
  }
  if (game::exists(g_target))
    game::release(g_target);
  g_driver = Ped{};
  g_truck = Vehicle{};
  g_trailer = Vehicle{};
  g_target = Vehicle{};
  g_stage = Stage::None;
}

float backHeight(const Vehicle& truck);
bool g_flatbedFwd = false;

// On the trailer's bed (its wheels on the top of the trailer's box), on the flatbed's deck, else behind the truck,
// nose lifted.
void hookUp()
{
  if (g_flatbedFwd && game::exists(g_truck))
  {
    const float deck = backHeight(g_truck);
    if (deck > -50.f)
    {
      Vector3 cMin{}, cMax{};
      const float carBottom = game::modelBox(g_target, &cMin, &cMax) ? -cMin.z : 0.6f;
      const float truckHalf = game::halfLength(g_truck, 3.4f);
      const Vector3 off = game::vec(0.f, -truckHalf * 0.30f, deck + carBottom + 0.05f + g_bed);
      game::attach(g_target, g_truck, off, 0.f);
      core::log("tow: on the flatbed (deck %.2f m, vehicle bottom %.2f): %d", deck, carBottom,
                game::attached(g_target) ? 1 : 0);
      return;
    }
  }
  if (game::exists(g_trailer))
  {
    Vector3 tMin{}, tMax{}, cMin{}, cMax{};
    const float bedTop = game::modelBox(g_trailer, &tMin, &tMax) ? tMax.z : 0.9f;
    const float carBottom = game::modelBox(g_target, &cMin, &cMax) ? -cMin.z : 0.6f;
    const Vector3 off = game::vec(0.f, 0.f, bedTop + carBottom + g_bed);
    game::attach(g_target, g_trailer, off, 0.f);
    core::log("tow: on the trailer (bed top %.2f, vehicle bottom %.2f, adjust %.2f): %d", bedTop, carBottom, g_bed,
              game::attached(g_target) ? 1 : 0);
    return;
  }
  const float truckHalf = game::halfLength(g_truck, 3.4f), carHalf = game::halfLength(g_target, 2.4f);
  const Vector3 off = game::vec(0.f, -(truckHalf + carHalf + g_gap), g_lift);
  game::attach(g_target, g_truck, off, g_pitch);
  core::log("tow: attached (truck half %.2f, vehicle half %.2f, offset y %.2f z %.2f, pitch %.1f): %d", truckHalf,
            carHalf, off.y, off.z, g_pitch, game::attached(g_target) ? 1 : 0);
}

bool ownedByPlayer(const Vehicle& v)
{
  return v == game::myVehicle() || v == contacts::lastVehicle();
}

// Empty vehicles (or ones whose driver is out of the picture) near the middle of the screen, within 30 m.
Vehicle lookedAtVehicle()
{
  const Vector3 cam = game::camPos(), fwd = game::camForward();
  Vehicle best;
  float bestScore = 1e9f;
  for (const Vehicle& v : game::nearbyVehicles(30.f, 32))
  {
    if (ownedByPlayer(v))
      continue;
    const Vector3 at = game::pos(v);
    const float dx = at.x - cam.x, dy = at.y - cam.y, dz = at.z - cam.z;
    const float len = std::max(0.1f, std::sqrt(dx * dx + dy * dy + dz * dz));
    const float dot = std::max(-1.f, std::min(1.f, (dx * fwd.x + dy * fwd.y + dz * fwd.z) / len));
    const float angle = std::acos(dot) * 57.2958f;
    if (angle > 25.f)
      continue;
    const float score = angle + game::distTo(v) * 0.8f;
    if (score < bestScore)
      bestScore = score, best = v;
  }
  return best;
}

// The cars around you that a tow truck may take: no police car, not yours, no one at the wheel (unless in custody).
bool towable(const Vehicle& v)
{
  if (!game::exists(v) || !game::isVehicle(v) || ownedByPlayer(v) || v == duty::patrolCar())
    return false;
  if (elights::lightBar(v) == 1 || game::sirenOn(v))
    return false;
  const Ped d = game::driverOf(v);
  return !(game::exists(d) && !game::dead(d) && !contacts::inCustody(d));
}

std::vector<Vehicle> g_pick; // the cars on the "Tow which vehicle?" page, numbered on screen while it's open

// Where a car is from you, as you face: "ahead", "behind you", "on your left"...
std::string whereFromMe(const Vehicle& v)
{
  const Vector3 me = game::pos(game::me()), at = game::pos(v);
  const float h = game::heading(game::me()) * 0.0174533f;
  const float fx = -std::sin(h), fy = std::cos(h); // facing
  const float dx = at.x - me.x, dy = at.y - me.y;
  const float ahead = dx * fx + dy * fy, right = dx * fy - dy * fx;
  if (std::fabs(ahead) >= std::fabs(right))
    return ahead >= 0 ? "ahead" : "behind you";
  return right >= 0 ? "on your right" : "on your left";
}

// The screen box around a car (its model's corners projected). FALSE when it's behind you.
bool screenBox(const Vehicle& v, float* x0, float* y0, float* x1, float* y1)
{
  Vector3 mn, mx;
  if (!game::modelBox(v, &mn, &mx))
    mn = game::vec(-1.f, -2.4f, -0.5f), mx = game::vec(1.f, 2.4f, 1.f);
  *x0 = *y0 = 2.f, *x1 = *y1 = -1.f;
  int seen = 0;
  for (int i = 0; i < 8; ++i)
  {
    const Vector3 c = game::offset(v, (i & 1) ? mx.x : mn.x, (i & 2) ? mx.y : mn.y, (i & 4) ? mx.z : mn.z);
    float x = 0, y = 0;
    if (!game::screenPos(c, &x, &y))
      continue;
    ++seen;
    *x0 = std::min(*x0, x), *y0 = std::min(*y0, y), *x1 = std::max(*x1, x), *y1 = std::max(*y1, y);
  }
  return seen >= 4;
}

const char* const kPickTitle = "Tow which vehicle?";

void drawPicker()
{
  if (g_pick.empty())
    return;
  if (!ui::isOpen() || ui::pageTitle() != kPickTitle)
  {
    if (!ui::isOpen())
      g_pick.clear();
    return;
  }
  const int sel = ui::selectedRow();
  const float t = float(std::fmod(core::now(), 1.2) / 1.2);
  const float pulse = 0.5f + 0.5f * std::sin(t * 6.2832f);
  for (size_t i = 0; i < g_pick.size(); ++i)
  {
    const Vehicle v = g_pick[i];
    if (!game::exists(v))
      continue;
    if (int(i) != sel)
    {
      // The others: a small dim dot with the number, so you can see what else is on the list.
      Vector3 top = game::pos(v);
      top.z += 1.3f;
      float x = 0, y = 0;
      if (game::screenPos(top, &x, &y))
      {
        drawRect(x - 0.009f, y - 0.016f, 0.018f, 0.026f, 0x0B1220C0);
        drawText(core::fmt("%d", int(i) + 1).c_str(), x, y - 0.0145f, 0.018f, 0xC8D2E0FF, 1);
      }
      continue;
    }
    // The highlighted one: corner brackets round it that breathe, and a chip above it.
    float x0, y0, x1, y1;
    if (!screenBox(v, &x0, &y0, &x1, &y1))
      continue;
    const float pad = 0.006f + 0.003f * pulse;
    x0 -= pad, y0 -= pad, x1 += pad, y1 += pad;
    const float lx = std::min(0.035f, (x1 - x0) * 0.3f), ly = std::min(0.05f, (y1 - y0) * 0.3f);
    const uint32_t c = 0xFFB23D00u | uint32_t(170 + 85 * pulse);
    const float th = 0.0035f;
    drawLine(x0, y0, x0 + lx, y0, th, c), drawLine(x0, y0, x0, y0 + ly, th, c);
    drawLine(x1, y0, x1 - lx, y0, th, c), drawLine(x1, y0, x1, y0 + ly, th, c);
    drawLine(x0, y1, x0 + lx, y1, th, c), drawLine(x0, y1, x0, y1 - ly, th, c);
    drawLine(x1, y1, x1 - lx, y1, th, c), drawLine(x1, y1, x1, y1 - ly, th, c);
    const Ped owner = contacts::ownerOf(v);
    const std::string label = "TOW  \xC2\xB7  " + (owner.valid() ? persona::name(owner) + "'s car" : std::string("This vehicle")) +
                              core::fmt("  \xC2\xB7  %.0f m", game::distTo(v));
    const float cw = getTextWidth(label.c_str(), 0.016f) + 0.018f, cx = (x0 + x1) * 0.5f, cy = y0 - 0.036f;
    drawRect(cx - cw * 0.5f + 0.002f, cy + 0.003f, cw, 0.026f, 0x00000070);
    drawRect(cx - cw * 0.5f, cy, cw, 0.026f, 0x0B1220EE);
    drawRect(cx - cw * 0.5f, cy, 0.003f, 0.026f, 0xFFB23DFF);
    drawText(label.c_str(), cx, cy + 0.004f, 0.016f, 0xFFFFFFFF, 1);
  }
}

// The Yankee's presets build it as a box truck, a flatbed or a tow truck, and nothing says which is which. The
// first time, each preset is put on the truck in turn (while it's still far off) and a ray dropped onto its back
// measures how high it is: a box truck's roof is high, a flatbed's deck is low. The first low one is kept for good
// (lpdfr.ini tow_preset).
uint32_t g_towPreset = 0;   // known flatbed preset (0: not known yet)
bool g_flatbed = false;     // the truck on its way is the flatbed
bool g_towPresetLoaded = false;
struct Calibration
{
  bool on = false;
  size_t index = 0;
  double next = 0;
};
Calibration g_cal;

uint32_t towPreset()
{
  if (!g_towPresetLoaded)
  {
    g_towPresetLoaded = true;
    core::Ini ini;
    ini.load(core::iniPath());
    const std::string v = ini.get("tow_flatbed_preset"); // (tow_preset was a first guess, often the hook truck)
    g_towPreset = v.empty() ? 0 : uint32_t(std::strtoul(v.c_str(), nullptr, 16));
  }
  return g_towPreset;
}

// How high the truck's back is above its middle (m): a ray straight down onto it, vehicles only. -99: no hit.
float backHeight(const Vehicle& truck)
{
  constexpr uint64_t kProbe = 0x5CE1AA79C886F927ull;  // START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE
  constexpr uint64_t kResult = 0xAEF704E212175383ull; // GET_SHAPE_TEST_RESULT
  if (!game::has(kProbe) || !game::has(kResult))
    return -99.f;
  float best = -99.f;
  for (float back : {-1.6f, -2.6f})
  {
    const Vector3 from = game::offset(truck, 0.f, back, 6.f), to = game::offset(truck, 0.f, back, -2.f);
    const int h = int(vh::invoke<uint64_t>(kProbe, from, to, int32_t(2), Entity{}, int32_t(7)) & 0xFFFFFFFF);
    alignas(16) uint8_t hit[32] = {}, end[32] = {}, normal[32] = {}, ent[32] = {};
    const int st = int(vh::invoke<uint64_t>(kResult, int32_t(h), reinterpret_cast<Any>(hit), reinterpret_cast<Any>(end),
                                           reinterpret_cast<Any>(normal), reinterpret_cast<Any>(ent), FALSE) & 0xFF);
    if (st != 2 || !hit[0])
      continue;
    float z = 0.f;
    std::memcpy(&z, end + 8, 4);
    best = std::max(best, z - game::pos(truck).z);
  }
  return best;
}

// One downward ray at (x, y) on the truck: the height of what it hits above the truck's middle, -99 for nothing.
float rayAt(const Vehicle& truck, float x, float y)
{
  constexpr uint64_t kProbe = 0x5CE1AA79C886F927ull, kResult = 0xAEF704E212175383ull;
  const Vector3 from = game::offset(truck, x, y, 6.f), to = game::offset(truck, x, y, -2.f);
  const int h = int(vh::invoke<uint64_t>(kProbe, from, to, int32_t(2), Entity{}, int32_t(7)) & 0xFFFFFFFF);
  alignas(16) uint8_t hit[32] = {}, end[32] = {}, normal[32] = {}, ent[32] = {};
  const int st = int(vh::invoke<uint64_t>(kResult, int32_t(h), reinterpret_cast<Any>(hit), reinterpret_cast<Any>(end),
                                         reinterpret_cast<Any>(normal), reinterpret_cast<Any>(ent), FALSE) & 0xFF);
  if (st != 2 || !hit[0])
    return -99.f;
  float z = 0.f;
  std::memcpy(&z, end + 8, 4);
  return z - game::pos(truck).z;
}

// How much of the truck's back is one flat, low deck: a grid of rays behind the cab, the most that land within
// 12 cm of each other at 0.8-1.7 m (lower is the bare chassis). A flatbed scores high; a hook truck's back (boom, toolboxes, gaps) and a box
// truck (its roof is high) score low.
int deckScore(const Vehicle& truck, float* deckHeight)
{
  const float half = game::halfLength(truck, 3.3f);
  std::vector<float> hs;
  int rays = 0;
  for (float y = -0.4f; y > -half + 0.3f; y -= 0.45f)
    for (float x : {-0.8f, 0.f, 0.8f})
    {
      ++rays;
      const float z = rayAt(truck, x, y);
      if (z > 0.8f && z < 1.7f)
        hs.push_back(z);
    }
  int best = 0;
  float at = 0.f;
  for (float c : hs)
  {
    int n = 0;
    for (float z : hs)
      if (std::fabs(z - c) < 0.12f)
        ++n;
    if (n > best)
      best = n, at = c;
  }
  if (deckHeight)
    *deckHeight = at;
  return rays ? best * 100 / rays : 0; // percent of the back that is deck
}


// Presets found not to be the flatbed (lpdfr.ini tow_not_flatbed). The first ones were measured by switching one
// truck through its presets, which crashed the game: now each truck is made with one preset and measured once.
std::vector<uint32_t> g_notFlatbed;
bool g_notLoaded = false;
uint32_t g_trying = 0;

std::vector<uint32_t>& notFlatbed()
{
  if (!g_notLoaded)
  {
    g_notLoaded = true;
    core::Ini ini;
    ini.load(core::iniPath());
    std::string v = ini.get("tow_not_flatbed");
    if (v.empty())
      v = "C9BD063C,7CA87402,689467FE"; // the hook truck, and two with no deck at all
    for (char& c : v)
      if (c == ',')
        c = ' ';
    for (const char* c = v.c_str(); *c;)
    {
      char* end = nullptr;
      const unsigned long h = std::strtoul(c, &end, 16);
      if (end == c)
        break;
      g_notFlatbed.push_back(uint32_t(h));
      c = end;
    }
  }
  return g_notFlatbed;
}

void calibrateTick(double now)
{
  if (!g_cal.on || now < g_cal.next)
    return;
  g_cal.on = false;
  if (!game::exists(g_truck) || !g_trying)
    return;
  float deck = 0.f;
  const int score = deckScore(g_truck, &deck);
  core::log("tow: Yankee preset %08X: %d%% of the back is flat deck (at %.2f m)", g_trying, score, deck);
  core::Ini ini;
  ini.load(core::iniPath());
  if (score >= 45)
  {
    g_towPreset = g_trying;
    g_flatbed = true;
    ini.set("tow_flatbed_preset", core::fmt("%08X", g_trying));
    core::log("tow: the flatbed is preset %08X (kept)", g_trying);
  }
  else
  {
    notFlatbed().push_back(g_trying);
    std::string list;
    for (uint32_t h : notFlatbed())
      list += (list.empty() ? "" : ",") + core::fmt("%08X", h);
    ini.set("tow_not_flatbed", list);
  }
  ini.save(core::iniPath());
}

// Where the truck is made: on a road well away from the scene and from you (it drives in, never appears on top of
// the scene), out of sight if it can be, and not on top of another car. Best first: 90 m+ away and unseen, then
// 90 m+ seen, then 60 m+.
// close: for a truck that got stuck on the way, a spot 40-75 m from the scene instead.
bool truckSpot(Vector3 scene, Vector3* out, float* heading, bool close = false)
{
  const Vector3 me = game::pos(game::me());
  const std::vector<Vehicle> cars = game::nearbyVehicles(260.f, 48);
  const float start = core::randFloat(0.f, 360.f);
  for (int pass = 0; pass < 3; ++pass)
  {
    const float minAway = close ? (pass < 2 ? 40.f : 30.f) : (pass < 2 ? 90.f : 60.f);
    const std::vector<float> dists = close ? std::vector<float>{60.f, 50.f, 75.f, 45.f}
                                           : std::vector<float>{170.f, 140.f, 210.f, 120.f};
    for (float dist : dists)
      for (int k = 0; k < 12; ++k)
      {
        const float a = (start + 30.f * float(k)) * 0.0174533f;
        const Vector3 probe = game::vec(scene.x - std::sin(a) * dist, scene.y + std::cos(a) * dist, scene.z);
        Vector3 at;
        float h = 0.f;
        if (!fleet::roadAt(probe, &at, &h) || (at.x == 0.f && at.y == 0.f))
          continue;
        if (game::dist2d(at, scene) < minAway || game::dist2d(at, me) < minAway || fleet::onHighway(at))
          continue;
        float sx = 0, sy = 0;
        if (pass == 0 && game::screenPos(game::vec(at.x, at.y, at.z + 1.f), &sx, &sy) && sx > 0.f && sx < 1.f &&
            sy > 0.f && sy < 1.f)
          continue; // in view: try for one out of sight first
        if (std::any_of(cars.begin(), cars.end(), [&](const Vehicle& v) { return game::dist(game::pos(v), at) < 7.f; }))
          continue;
        // Facing the scene, so it drives in rather than off looking for somewhere to turn round.
        const float r = h * 0.0174533f;
        if (-std::sin(r) * (scene.x - at.x) + std::cos(r) * (scene.y - at.y) < 0.f)
          h = std::fmod(h + 180.f, 360.f);
        *out = at;
        *heading = h;
        core::log("tow: truck made %.0f m from the scene, %.0f m from you%s", game::dist2d(at, scene),
                  game::dist2d(at, me), pass == 0 ? ", out of sight" : "");
        return true;
      }
  }
  return false;
}

bool spawnTruck(const Vehicle& target)
{
  g_flatbed = false;
  g_trailer = Vehicle{};
  Vector3 at;
  float heading = 0.f;
  const Vector3 around = game::pos(target);
  if (!truckSpot(around, &at, &heading))
  {
    core::log("tow: no road found to bring a truck in on");
    return false;
  }
  Vehicle truck;
  for (const std::string& m : g_truckModels)
  {
    if (m == "towtruck")
    {
      // Made with one preset only, applied once: the flatbed if it's known, else the next one not yet ruled out.
      fleet::Model tm = fleet::towTruck();
      uint32_t pick = towPreset();
      g_trying = 0;
      if (!pick)
        for (uint32_t h : tm.presets)
          if (std::find(notFlatbed().begin(), notFlatbed().end(), h) == notFlatbed().end())
          {
            pick = g_trying = h;
            break;
          }
      if (pick)
        tm.presets = {pick};
      truck = fleet::spawnVehicle({tm}, at, heading, "Tow_Truck");
      if (game::exists(truck))
      {
        g_flatbed = towPreset() != 0;
        if (g_trying)
        {
          g_cal = Calibration{true, 0, core::now() + 6.0}; // measured once it's settled
          core::log("tow: trying Yankee preset %08X for the flatbed", g_trying);
        }
      }
    }
    else
      game::createVehicle(game::modelKey(m.c_str()), at, heading, &truck);
    if (game::exists(truck))
    {
      core::log("tow: truck %s%s", m.c_str(),
                m == "towtruck" && fleet::savedCount("Tow_Truck") == 0 ? "" : "");
      break;
    }
  }
  if (!game::exists(truck))
  {
    core::log("tow: no tow truck model could be made");
    return false;
  }
  // The trailer, made behind the truck and hitched; not hitched, it's taken away and the truck tows alone.
  for (const std::string& m : g_trailerModels)
  {
    Vehicle trailer;
    const float back = game::halfLength(truck, 3.f) + 4.5f;
    if (!game::createVehicle(game::modelKey(m.c_str()), game::offset(truck, 0.f, -back, 0.5f), heading, &trailer))
      continue;
    if (game::hitchTrailer(truck, trailer))
    {
      g_trailer = trailer;
      core::log("tow: trailer %s hitched", m.c_str());
      break;
    }
    core::log("tow: trailer %s would not hitch", m.c_str());
    game::removeVehicle(trailer);
  }
  Ped driver = fleet::spawnPed(kDrivers, game::offset(truck, -2.5f, 0.f, 0.f), heading);
  if (!game::exists(driver))
  {
    core::log("tow: no driver model could be made");
    if (game::exists(g_trailer))
      game::removeVehicle(g_trailer);
    g_trailer = Vehicle{};
    game::removeVehicle(truck);
    return false;
  }
  game::seatIn(driver, truck, -1);
  g_truck = truck;
  g_driver = driver;
  core::log("tow: truck made on the road %.0f m away", game::dist2d(at, around));
  return true;
}

Vector3 truckGoal()
{
  // Stop just in front of the vehicle (further with a trailer, so the trailer ends beside it).
  return game::offset(g_target, 0.f, game::exists(g_trailer) ? 4.f : 8.f, 0.f);
}
}

bool busy()
{
  return g_stage != Stage::None;
}

void request(const Vehicle& v)
{
  if (!duty::on())
    return core::notify("Go on duty first.");
  if (busy())
    return core::notify("A tow truck is already on its way.");
  if (!game::exists(v) || !game::isVehicle(v))
    return core::notify("Look at the vehicle to tow (within 30 m), then call the tow truck.");
  if (ownedByPlayer(v))
    return core::notify("That's your own vehicle.");
  // Police cars stay: yours, backup's and any with a light bar (the department's, not the tow yard's).
  if (v == duty::patrolCar() || elights::lightBar(v) == 1 || game::sirenOn(v))
    return core::notify("That's a police vehicle. The tow truck won't take it.");
  const Ped d = game::driverOf(v);
  if (game::exists(d) && !game::dead(d) && !contacts::inCustody(d))
    return core::notify("Someone is still at the wheel. Get them out first.");
  loadSettings();
  g_target = v;
  if (!spawnTruck(v))
  {
    g_target = Vehicle{};
    core::notify("Dispatch: no tow truck available right now.");
    radio::say(core::fmt("%s, negative, no tow available at this time.", radio::callsignSpoken().c_str()));
    return;
  }
  const double now = core::now();
  game::keep(g_target);
  game::keep(g_truck);
  if (game::exists(g_trailer))
    game::keep(g_trailer);
  game::keep(g_driver);
  game::claim(g_driver);
  game::ignoreWorld(g_driver, true);
  g_blip = game::blipAdd(game::pos(g_truck), "blip_style_friendly", "blip_car");
  game::blipColour(g_blip, {"color_orange", "color_yellow"}); // tow truck: orange
  game::blipScale(g_blip, 1.3f);
  g_targetBlip = game::blipAdd(game::pos(g_target), "blip_style_objective_minor", "blip_car");
  game::driveTo(g_driver, g_truck, truckGoal(), 20.f, game::drive::kNormal, 3.f);
  g_requestedAt = now;
  g_progressAt = now;
  g_bestDistance = 1e9f;
  setStage(Stage::Driving, now, 140.0);
  radio::chirp();
  const float dist = game::distTo(g_truck);
  core::notify("Dispatch: a tow truck is on its way, %.0f m out.", dist);
  const int minutes = std::max(1, int(dist / 600.f));
  radio::say(core::fmt("Copy %s, tow truck en route to %s, E T A %d minute%s.", radio::callsignSpoken().c_str(),
                       radio::district(game::pos(g_target)).c_str(), minutes, minutes == 1 ? "" : "s"));
}

void requestLooking()
{
  if (game::inVehicle(game::me()))
    return core::notify("Get out and look at the vehicle to tow.");
  request(lookedAtVehicle());
}

void openPicker()
{
  if (game::inVehicle(game::me()))
    return core::notify("Get out of your car first, then call the tow truck.");
  if (busy())
    return core::notify("A tow truck is already on its way.");
  const Vehicle looked = lookedAtVehicle();
  std::vector<std::pair<float, Vehicle>> found;
  for (const Vehicle& v : game::nearbyVehicles(45.f, 32))
    if (towable(v))
    {
      // The one you're looking at first, then the cars of people you stopped, then the nearest.
      float key = game::distTo(v);
      if (v == looked)
        key -= 1000.f;
      else if (contacts::ownerOf(v).valid())
        key -= 500.f;
      found.push_back({key, v});
    }
  std::sort(found.begin(), found.end(), [](const std::pair<float, Vehicle>& a, const std::pair<float, Vehicle>& b) {
    return a.first < b.first;
  });
  if (found.size() > 9)
    found.resize(9);
  if (found.empty())
    return core::notify("No vehicle to tow within 45 m (police cars and your own can't be towed).");
  g_pick.clear();
  for (const auto& f : found)
    g_pick.push_back(f.second);
  ui::push({kPickTitle, [](ui::Items& items) {
              // One row per car (no headers, so the highlighted row is the car marked on screen), its distance and
              // where it is on the right.
              for (size_t i = 0; i < g_pick.size(); ++i)
              {
                const Vehicle v = g_pick[i];
                const Ped owner = contacts::ownerOf(v);
                const std::string label = core::fmt("%d   ", int(i) + 1) +
                                          (owner.valid() ? persona::name(owner) + "'s car" : std::string("Vehicle"));
                ui::Item it = ui::action(label, "The highlighted car is marked on screen. Select it and a tow truck "
                                                "comes and takes it away.",
                                         [v] {
                                           g_pick.clear();
                                           ui::close();
                                           request(v);
                                         });
                it.value = [v] { return core::fmt("%.0f m  %s", game::distTo(v), whereFromMe(v).c_str()); };
                items.push_back(it);
              }
            }});
}

void tick(double now)
{
  drawPicker();
  calibrateTick(now);
  g_flatbedFwd = g_flatbed && !g_cal.on;
  if (g_stage == Stage::None)
    return;
  if (!game::exists(g_truck) || !game::exists(g_driver) || game::dead(g_driver))
  {
    if (g_stage != Stage::Leaving)
      core::notify("Dispatch: the tow truck can't make it.");
    release();
    return;
  }
  // (Once it's leaving, the car is its business: the game may well delete it on the way.)
  if (g_stage != Stage::Leaving && (!game::exists(g_target) || game::myVehicle() == g_target))
  {
    core::notify(game::exists(g_target) ? "Tow cancelled: you took the vehicle." : "Tow cancelled: the vehicle is gone.");
    game::resumeDriving(g_driver, g_truck);
    // Already hooked up (the truck was pulling away): let it go first, or you'd ride off on the truck.
    if (game::exists(g_target))
    {
      if (game::attached(g_target))
        game::detach(g_target);
      game::release(g_target);
    }
    g_target = Vehicle{};
    setStage(Stage::Leaving, now, 40.0);
    g_leaveFrom = game::pos(g_truck);
  }
  game::blipMove(g_blip, game::pos(g_truck));
  const Ped driver = g_driver;

  switch (g_stage)
  {
  case Stage::Driving:
  {
    const float d = game::dist(game::pos(g_truck), truckGoal());
    if (d < g_bestDistance - 8.f)
      g_bestDistance = d, g_progressAt = now;
    if (d < 6.f || (game::dist(game::pos(g_truck), game::pos(g_target)) < 18.f && game::stopped(g_truck)))
    {
      game::haltVehicle(g_truck, driver);
      game::indicators(g_truck, true, true); // hazards while working
      game::leaveVehicle(driver);
      setStage(Stage::Walking, now, 15.0);
      core::notify("The tow truck has arrived.");
    }
    else if (now - g_requestedAt > kDriveLimit || now - g_progressAt > 30.0 || now >= g_deadline)
    {
      // Stuck or lost: brought in closer (still a road 40 m+ from the scene, out of sight if it can be, so it
      // drives the last bit), never cancelled.
      Vector3 spot;
      float h = 0.f;
      if (truckSpot(game::pos(g_target), &spot, &h, true))
      {
        game::teleport(g_truck, game::vec(spot.x, spot.y, spot.z + 0.5f));
        game::setHeading(g_truck, h);
      }
      else
        fleet::bringClose(g_truck, game::pos(g_target));
      g_requestedAt = now;
      g_progressAt = now;
      g_bestDistance = 1e9f;
      g_deadline = now + 60.0;
      game::driveTo(driver, g_truck, truckGoal(), 10.f, game::drive::kNormal, 3.f);
    }
    else if (now >= g_nextTask)
    {
      game::driveTo(driver, g_truck, truckGoal(), d > 60.f ? 20.f : 7.f, game::drive::kNormal, 3.f);
      g_nextTask = now + (d > 60.f ? 6.0 : 3.0);
    }
    break;
  }
  case Stage::Walking:
    if (now >= g_nextTask && !game::inVehicle(driver))
    {
      game::goTo(driver, g_target, 2.0f, 1.f);
      g_nextTask = now + 3.0;
    }
    if ((!game::inVehicle(driver) && game::dist(game::pos(driver), game::pos(g_target)) < 3.5f) || now >= g_deadline)
    {
      game::clearTasks(driver, false);
      setStage(Stage::Hooking, now, 5.0);
    }
    break;
  case Stage::Hooking:
    if (now >= g_deadline)
    {
      // The vehicle's people (none at the wheel by now) get out before it goes up.
      // (Looked for round the car, not you: you may be 40 m off.)
      for (const Ped& p : game::nearbyPeds(game::distTo(g_target) + 8.f, 48))
        if (game::inVehicle(p) && game::vehicleOf(p) == g_target && !game::isPlayer(p))
          game::leaveVehicle(p);
      hookUp();
      game::enterVehicle(driver, g_truck, -1, 1.f);
      setStage(Stage::Back, now, 12.0);
    }
    break;
  case Stage::Back:
    if ((game::inVehicle(driver) && game::vehicleOf(driver) == g_truck) || now >= g_deadline)
    {
      if (!game::inVehicle(driver))
        game::seatIn(driver, g_truck, -1);
      game::indicators(g_truck, false, false);
      game::resumeDriving(driver, g_truck);
      g_leaveFrom = game::pos(g_truck);
      game::blipRemove(g_targetBlip);
      setStage(Stage::Leaving, now, 60.0);
      core::notify("The tow truck is taking the vehicle away.");
      radio::say(core::fmt("%s, tow is clear with the vehicle.", radio::callsignSpoken().c_str()));
    }
    break;
  case Stage::Leaving:
  {
    const bool away = game::dist(game::pos(g_truck), g_leaveFrom) > 150.f || game::distTo(g_truck) > 170.f;
    if (away || (now >= g_deadline && !game::inSight(g_truck)) || now >= g_deadline + 120.0)
      release();
    else if (now >= g_nextTask && game::speed(g_truck) < 1.f && now - g_stageStart > 3.0)
    {
      if (!(game::inVehicle(driver) && game::vehicleOf(driver) == g_truck))
        game::seatIn(driver, g_truck, -1);
      game::resumeDriving(driver, g_truck);
      g_nextTask = now + 4.0;
    }
    break;
  }
  case Stage::None:
    break;
  }
}

void clear()
{
  if (g_stage == Stage::None)
    return;
  game::detach(g_target);
  release();
}

std::string hudLine()
{
  switch (g_stage)
  {
  case Stage::Driving:
    return core::fmt("Tow truck en route  %.0f m", game::exists(g_truck) ? game::distTo(g_truck) : 0.f);
  case Stage::Walking:
  case Stage::Hooking:
  case Stage::Back:
    return "Tow truck hooking up";
  case Stage::Leaving:
    return "Tow truck leaving";
  case Stage::None:
    break;
  }
  return std::string();
}
}
