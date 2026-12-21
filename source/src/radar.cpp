// Traffic radar, as on a patrol car: a front and a rear antenna, each reading the strongest target in its beam (the
// nearest car in a narrow cone) and the fastest one, your own patrol speed, a lock that freezes the front target, and
// a tone when something goes past your alert speed.
//
// Speed limits come from the road itself (each road node carries its limit: _GET_ROAD_NODE_SPEED_LIMIT, VISE). A car
// going more than radar_tolerance over the limit of the road it's on is speeding: its window flashes red, a tone
// sounds, and a blinking SPEEDING marker sits over it.
//
// On while you're on duty and driving. Turn it on and off from the radio page, with J (radar_key) or by voice
// ("radar on"); L (radar_lock_key) or "lock it" locks the front target. lpdfr.ini: radar_units (mph or kmh),
// radar_alert (the alert speed, in those units; 0: no alert), radar_range (m).
#include "police.h"
#include "radio.h"
#include "ui.h"

#include <cstring>

namespace radar
{
namespace
{
bool g_loaded = false, g_on = false;
int g_key = 'J', g_lockKey = 'L';
bool g_kmh = false;
float g_alert = 0.f, g_range = 160.f, g_tolerance = 5.f, g_defaultLimit = 45.f;
bool g_keyWas = false, g_lockWas = false;

struct Reading
{
  Vehicle target; // the strongest target: the nearest car in the beam
  float speed = -1.f, fast = -1.f;
  bool closing = false; // coming towards you
  float limit = -1.f;   // the speed limit where the target is
  bool speeding() const { return speed >= 0.f && limit > 0.f && speed > limit + g_tolerance; }
};
float g_myLimit = -1.f; // the limit of the road you're on
Reading g_front, g_rear;
float g_patrol = 0.f;
double g_nextScan = 0;

// The lock: the front target and its speed when you locked it.
Vehicle g_locked;
float g_lockedSpeed = 0.f;
bool g_lockedClosing = false;

std::vector<Vehicle> g_alerted; // cars the alert already sounded for
double g_nextAlert = 0;

float units(float ms)
{
  return ms * (g_kmh ? 3.6f : 2.23694f);
}

const char* unitName()
{
  return g_kmh ? "km/h" : "mph";
}

int keyOf(const std::string& s, int def)
{
  if (s.size() == 1 && std::isalnum(static_cast<unsigned char>(s[0])))
    return std::toupper(static_cast<unsigned char>(s[0]));
  return s == "none" ? 0 : def;
}

void load()
{
  core::Ini ini;
  ini.load(core::iniPath());
  g_key = keyOf(ini.get("radar_key", "J"), 'J');
  g_lockKey = keyOf(ini.get("radar_lock_key", "L"), 'L');
  g_kmh = ini.get("radar_units", "mph") == "kmh";
  g_alert = std::max(0.f, ini.getf("radar_alert", 0.f));
  g_tolerance = std::max(0.f, ini.getf("radar_tolerance", g_kmh ? 8.f : 5.f));
  g_defaultLimit = std::max(0.f, ini.getf("radar_default_limit", g_kmh ? 70.f : 45.f));
  g_range = std::min(300.f, std::max(40.f, ini.getf("radar_range", 160.f)));
  g_loaded = true;
}

// The speed limit of the road at a place (in the radar's units, rounded to 5), from its nearest road node; the
// default limit when the road has none.
float limitAt(Vector3 at)
{
  constexpr uint64_t kNodeId = 0x58088992BEEB1557ull;   // GET_NTH_CLOSEST_VEHICLE_NODE_ID_WITH_HEADING
  constexpr uint64_t kNodeLimit = 0x59394921903842F9ull; // _GET_ROAD_NODE_SPEED_LIMIT(node, in mph)
  if (!game::has(kNodeId) || !game::has(kNodeLimit))
    return g_defaultLimit;
  alignas(16) float heading[4] = {};
  alignas(16) int32_t lanes[4] = {};
  const int32_t node = int32_t(vh::invoke<uint64_t>(kNodeId, at, int32_t(1), reinterpret_cast<Any>(heading),
                                                     reinterpret_cast<Any>(lanes), int32_t(1), 3.f, FALSE));
  if (node == 0 || node == -1)
    return g_defaultLimit;
  const float ms = vh::invoke<float>(kNodeLimit, node, FALSE);
  if (!(ms > 1.f) || ms > 80.f)
    return g_defaultLimit;
  return std::round(units(ms) / 5.f) * 5.f;
}

// A unit vector: the way an entity faces, from its own position and orientation (no heading convention to get wrong).
Vector3 facing(const Entity& e)
{
  const Vector3 a = game::pos(e), b = game::offset(e, 0.f, 1.f, 0.f);
  float x = b.x - a.x, y = b.y - a.y;
  const float l = std::sqrt(x * x + y * y);
  if (l < 1e-4f)
    return game::vec(0.f, 1.f, 0.f);
  return game::vec(x / l, y / l, 0.f);
}

// A target the beam can read: a car someone is driving, moving (a moving radar reads movement, not parked cars).
bool readable(const Vehicle& v, const Vehicle& mine)
{
  return v != mine && game::exists(v) && game::isVehicle(v) && game::speed(v) >= 0.9f &&
         game::exists(game::driverOf(v));
}

// ---- The beam: a swept sphere along each antenna that hits vehicles only, as a radar's beam returns off the
// first car in it. Started one scan, read the next (the game answers asynchronously).
constexpr uint64_t kSweptSphere = 0xF608CDCF55A4837Cull; // START_SHAPE_TEST_SWEPT_SPHERE(from, to, r, flags, ignore, 7)
constexpr uint64_t kShapeResult = 0xAEF704E212175383ull; // GET_SHAPE_TEST_RESULT(handle, hit*, end*, normal*, entity*)
constexpr int kVehiclesOnly = 2;
int g_probe[2] = {0, 0}; // front, rear
Vehicle g_beamHit[2];
int g_beamState = 0; // 0 unknown, 1 working, -1 off (the game didn't answer)
int g_beamTries = 0, g_beamAnswers = 0;

void beamRead(int side, const Vehicle& mine)
{
  g_beamHit[side] = Vehicle{};
  if (!g_probe[side] || !game::has(kShapeResult))
    return;
  alignas(16) uint8_t hit[32] = {}, end[32] = {}, normal[32] = {}, ent[32] = {};
  const int status = int(vh::invoke<uint64_t>(kShapeResult, int32_t(g_probe[side]), reinterpret_cast<Any>(hit),
                                              reinterpret_cast<Any>(end), reinterpret_cast<Any>(normal),
                                              reinterpret_cast<Any>(ent), FALSE) & 0xFF);
  if (status == 1)
    return; // not ready yet: read again next scan
  g_probe[side] = 0;
  if (status != 2)
    return;
  ++g_beamAnswers;
  Entity e;
  std::memcpy(&e, ent, sizeof(e));
  if (hit[0] && e.valid() && readable(e, mine))
    g_beamHit[side] = e;
}

void beamStart(int side, const Vehicle& mine)
{
  if (g_probe[side] || g_beamState < 0 || !game::has(kSweptSphere))
    return;
  const float dir = side == 0 ? 1.f : -1.f;
  const Vector3 from = game::offset(mine, 0.f, dir * 3.2f, 0.6f), to = game::offset(mine, 0.f, dir * g_range, 0.6f);
  g_probe[side] = int(vh::invoke<uint64_t>(kSweptSphere, from, to, 2.0f, int32_t(kVehiclesOnly), mine, int32_t(7)) &
                      0xFFFFFFFF);
  ++g_beamTries;
  // Forty beams sent and the game never answered: the beam is left off, the car list alone reads the road.
  if (g_beamState == 0 && g_beamTries >= 40)
  {
    g_beamState = g_beamAnswers > 0 ? 1 : -1;
    core::log("radar: the beam %s (%d of %d answered)", g_beamState > 0 ? "works" : "gets no answer from the game: off",
              g_beamAnswers, g_beamTries);
  }
}

// Reads both antennas. The strongest target of each is the first car its beam hits (else the nearest car in its
// cone); the fastest is the quickest car in the cone. The cone: 7 degrees either side, never wider than about a
// lane up close, on your level.
void scan(const Vehicle& mine)
{
  g_front = Reading{};
  g_rear = Reading{};
  for (int side = 0; side < 2; ++side)
    beamRead(side, mine);
  const Vector3 me = game::pos(mine), f = facing(mine);
  const float spread = std::tan(7.f * 0.0174533f);
  float best[2] = {1e9f, 1e9f};
  auto consider = [&](const Vehicle& v, bool fromBeam) {
    const Vector3 at = game::pos(v);
    const float dx = at.x - me.x, dy = at.y - me.y;
    const float along = dx * f.x + dy * f.y, sideOff = std::fabs(dx * f.y - dy * f.x), dist = std::fabs(along);
    if (dist < 3.f || dist > g_range + 10.f || std::fabs(at.z - me.z) > 6.f)
      return;
    if (!fromBeam && sideOff > std::max(2.4f, dist * spread))
      return;
    const int side = along > 0.f ? 0 : 1;
    Reading& r = side == 0 ? g_front : g_rear;
    const float speed = units(game::speed(v));
    r.fast = std::max(r.fast, speed);
    // The beam's hit is the strongest target; otherwise the nearest in the cone.
    const float rank = fromBeam ? -1.f : dist;
    if (rank < best[side])
    {
      best[side] = rank;
      r.target = v;
      r.speed = speed;
      // Ahead of you and coming your way, or behind you and going your way: closing in.
      const Vector3 tf = facing(v);
      const bool sameWay = tf.x * f.x + tf.y * f.y > 0.f;
      r.closing = side == 0 ? !sameWay : sameWay;
    }
  };
  for (int side = 0; side < 2; ++side)
    if (game::exists(g_beamHit[side]))
      consider(g_beamHit[side], true);
  for (const Vehicle& v : game::nearbyVehicles(g_range, 64))
    if (readable(v, mine) && v != g_beamHit[0] && v != g_beamHit[1])
      consider(v, false);
  for (int side = 0; side < 2; ++side)
    beamStart(side, mine);

  // Now and then: what the antennas are reading, for the log (a hunt for a dead antenna).
  static double s_nextLog = 0;
  const double now = core::now();
  if (now >= s_nextLog)
  {
    s_nextLog = now + 10.0;
    core::log("radar: front %s%s %.0f, rear %s %.0f (beam %d)", game::exists(g_front.target) ? game::ref(g_front.target).c_str() : "none",
              game::exists(g_beamHit[0]) && g_beamHit[0] == g_front.target ? " (beam)" : "", g_front.speed,
              game::exists(g_rear.target) ? game::ref(g_rear.target).c_str() : "none", g_rear.speed, g_beamState);
  }
}

void alertCheck(double now, const Reading& r)
{
  const bool over = r.speeding() || (g_alert > 0.f && r.speed >= g_alert);
  if (!over || !game::exists(r.target))
    return;
  if (std::find(g_alerted.begin(), g_alerted.end(), r.target) != g_alerted.end() || now < g_nextAlert)
    return;
  g_alerted.push_back(r.target);
  if (g_alerted.size() > 32)
    g_alerted.erase(g_alerted.begin());
  g_nextAlert = now + 1.0;
  // The radar's tone, then two short beeps.
  radio::sfx(radio::Sfx::Alert);
  radio::later(0.35, [] { radio::sfx(radio::Sfx::Select); });
  radio::later(0.6, [] { radio::sfx(radio::Sfx::Select); });
  core::log("radar: %s doing %.0f %s in a %.0f", game::ref(r.target).c_str(), r.speed, unitName(), r.limit);
}

std::string speedText(float s)
{
  return s < 0.f ? std::string("--") : core::fmt("%.0f", s);
}

// The radar's display, bottom right: a header like the menu's, then front, patrol and rear windows.
void draw()
{
  constexpr float w = 0.235f, x = 0.985f - 0.235f, headH = 0.030f, winH = 0.082f, lockH = 0.030f;
  const float y = 0.60f;
  const float h = headH + winH + lockH;
  const bool blink = std::fmod(core::now(), 0.5) < 0.25;
  const bool frontSpeeding = g_front.speeding() || (g_alert > 0.f && g_front.speed >= g_alert);
  const bool rearSpeeding = g_rear.speeding() || (g_alert > 0.f && g_rear.speed >= g_alert);
  drawRect(x + 0.003f, y + 0.005f, w, h, 0x00000060);

  // The speed limit of your road: a sign left of the panel (a US sign in mph, a red ring in km/h).
  {
    const float sw = 0.046f, sh = h - 0.010f, sx = x - sw - 0.008f, sy = y + 0.005f;
    const std::string lim = g_myLimit > 0.f ? core::fmt("%.0f", g_myLimit) : std::string("--");
    drawRect(sx + 0.002f, sy + 0.004f, sw, sh, 0x00000060);
    if (!g_kmh)
    {
      drawRect(sx, sy, sw, sh, 0x111111FF);
      drawRect(sx + 0.002f, sy + 0.0035f, sw - 0.004f, sh - 0.007f, 0xF4F4F0FF);
      drawText("SPEED", sx + sw * 0.5f, sy + 0.010f, 0.0115f, 0x111111FF, 1);
      drawText("LIMIT", sx + sw * 0.5f, sy + 0.025f, 0.0115f, 0x111111FF, 1);
      drawTextFont(lim.c_str(), sx + sw * 0.5f, sy + 0.045f, 0.052f, 0x111111FF, 1, 2);
    }
    else
    {
      const float cx = sx + sw * 0.5f, cy = sy + sh * 0.5f, r = sh * 0.42f;
      float ring[48], inner[48];
      const float aspect = 9.f / 16.f;
      for (int i = 0; i < 24; ++i)
      {
        const float a = 6.2831853f * float(i) / 24.f;
        ring[i * 2] = cx + std::cos(a) * r * aspect, ring[i * 2 + 1] = cy + std::sin(a) * r;
        inner[i * 2] = cx + std::cos(a) * r * 0.78f * aspect, inner[i * 2 + 1] = cy + std::sin(a) * r * 0.78f;
      }
      drawPoly(ring, 24, 0xD8262BFF);
      drawPoly(inner, 24, 0xF4F4F0FF);
      drawTextFont(lim.c_str(), cx, cy - 0.020f, 0.040f, 0x111111FF, 1, 2);
    }
  }
  // header
  for (int i = 0; i < 6; ++i)
  {
    const float t = float(i) / 5.f;
    const uint32_t r = uint32_t(0x1A + (0x08 - 0x1A) * t), g = uint32_t(0x3A + (0x15 - 0x3A) * t),
                   b = uint32_t(0x78 + (0x30 - 0x78) * t);
    drawRect(x, y + headH * float(i) / 6.f, w, headH / 6.f + 0.0005f, (r << 24) | (g << 16) | (b << 8) | 0xF0);
  }
  if (frontSpeeding || rearSpeeding)
    drawRect(x, y, w, headH - 0.003f, blink ? 0xC8202AE0 : 0x5A0F15E0);
  drawText(frontSpeeding || rearSpeeding ? "RADAR  ·  SPEEDING" : "RADAR", x + 0.010f, y + 0.006f, 0.017f,
           0xFFFFFFFF, 0);
  drawText(core::fmt("%s  ·  %s", g_kmh ? "KM/H" : "MPH", g_locked.valid() ? "LOCKED" : "MOVING").c_str(), x + w - 0.010f,
           y + 0.0085f, 0.0125f, g_locked.valid() ? 0xFFC43DFF : 0xC9D6EAFF, 2);
  const bool phase = std::fmod(core::now(), 0.9) < 0.45;
  drawRect(x, y + headH - 0.003f, w * 0.5f, 0.003f, phase ? 0xFF3B3BFF : 0x7A1C1CFF);
  drawRect(x + w * 0.5f, y + headH - 0.003f, w * 0.5f, 0.003f, phase ? 0x24408CFF : 0x3D7BFFFF);

  // windows: FRONT | PATROL | REAR, digits in the radar's own colours
  const float wy = y + headH, cw = w / 3.f;
  drawRect(x, wy, w, winH, 0x070B16F0);
  auto window = [&](int col, const char* label, const std::string& big, uint32_t bigColor, const std::string& small,
                    const char* arrow, bool flash = false) {
    const float cx = x + cw * (float(col) + 0.5f);
    drawRect(x + cw * float(col) + 0.004f, wy + 0.022f, cw - 0.008f, 0.042f,
             flash ? (blink ? 0x8A1018E0 : 0x2A0508E0) : 0x000000C0);
    drawText(label, cx, wy + 0.004f, 0.012f, 0x9FB0C8FF, 1);
    drawTextFont(big.c_str(), cx, wy + 0.020f, 0.040f, bigColor, 1, 2);
    if (!small.empty())
      drawText(small.c_str(), cx, wy + 0.066f, 0.0115f, 0xFFC43DFF, 1);
    if (arrow)
      drawText(arrow, x + cw * float(col) + 0.010f, wy + 0.004f, 0.012f, 0x9FB0C8FF, 0);
  };
  const Reading& f = g_front;
  const bool frontLocked = g_locked.valid() && game::exists(g_locked);
  const float frontSpeed = frontLocked ? g_lockedSpeed : f.speed;
  const bool frontHot = frontSpeeding && !frontLocked;
  const std::string frontSmall = frontSpeeding && f.limit > 0.f ? core::fmt("+%.0f OVER", f.speed - f.limit)
                                 : f.fast > f.speed + 1.f      ? "FAST " + speedText(f.fast)
                                                               : std::string();
  window(0, "FRONT", speedText(frontSpeed), frontHot && blink ? 0xFFFFFFFF : (frontSpeeding ? 0xFF4B4BFF : 0xFF6A4DFF),
         frontSmall, (frontLocked ? g_lockedClosing : f.closing) ? "v" : "^", frontHot);
  window(1, "PATROL", speedText(g_patrol), 0x4BE38AFF, std::string(), nullptr);
  const std::string rearSmall = rearSpeeding && g_rear.limit > 0.f ? core::fmt("+%.0f OVER", g_rear.speed - g_rear.limit)
                                : g_rear.fast > g_rear.speed + 1.f ? "FAST " + speedText(g_rear.fast)
                                                                   : std::string();
  window(2, "REAR", speedText(g_rear.speed), rearSpeeding && blink ? 0xFFFFFFFF : (rearSpeeding ? 0xFF4B4BFF : 0xFF6A4DFF),
         rearSmall, g_rear.closing ? "^" : "v", rearSpeeding);

  // lock line: the key to lock, or what's locked
  const float ly = wy + winH;
  drawRect(x, ly, w, lockH, 0x0B1220F0);
  drawRect(x, ly, w, 0.0012f, 0xFFFFFF14);
  const std::string key = g_lockKey ? std::string(1, char(g_lockKey)) : std::string();
  float tx = x + 0.010f;
  if (!key.empty())
    tx += ui::buttonIcons(key, tx, ly + 0.006f, 0.018f, true) + 0.005f;
  const std::string what = frontLocked ? core::fmt("Unlock  ·  locked at %.0f %s", g_lockedSpeed, unitName())
                                       : std::string(game::exists(f.target) ? "Lock the front target" : "No target ahead");
  drawText(what.c_str(), tx, ly + 0.008f, 0.0135f, frontLocked ? 0xFFC43DFF : 0xFFFFFFFF, 0);
}

// Markers over cars: the one the front antenna reads (or the locked one), and any target that's speeding, with a
// blinking red SPEEDING tag and its speed against the limit.
void markCar(const Vehicle& v, float speed, float limit, bool locked)
{
  if (!game::exists(v))
    return;
  float sx = 0, sy = 0;
  if (!game::screenPos(game::offset(v, 0.f, 0.f, 1.6f), &sx, &sy))
    return;
  const bool speeding = (limit > 0.f && speed > limit + g_tolerance) || (g_alert > 0.f && speed >= g_alert);
  const bool blink = std::fmod(core::now(), 0.5) < 0.25;
  ui::Plate pl;
  pl.name = core::fmt("%.0f %s", speed, unitName());
  pl.distance = game::distTo(v);
  if (speeding)
  {
    pl.tag = locked ? "LOCKED" : "SPEEDING";
    pl.sub = limit > 0.f ? core::fmt("in a %.0f  ·  %.0f over", limit, speed - limit) : std::string("over the alert speed");
    pl.accent = blink ? ui::kRed : 0x8A1018FFu;
    pl.focus = true;
  }
  else
  {
    pl.tag = locked ? "LOCKED" : "RADAR";
    pl.sub = limit > 0.f ? core::fmt("limit %.0f", limit) : std::string();
    pl.accent = locked ? ui::kAmber : ui::kBlue;
  }
  ui::nameplate(sx, sy, pl);
}

void markTargets()
{
  const bool lockedOk = g_locked.valid() && game::exists(g_locked);
  if (lockedOk)
    markCar(g_locked, g_lockedSpeed, g_front.target == g_locked ? g_front.limit : g_myLimit, true);
  else if (game::exists(g_front.target))
    markCar(g_front.target, g_front.speed, g_front.limit, false);
  if (game::exists(g_rear.target) && g_rear.speeding() && g_rear.target != g_locked)
    markCar(g_rear.target, g_rear.speed, g_rear.limit, false);
}
} // namespace

bool on()
{
  return g_on;
}

void toggle()
{
  if (!g_loaded)
    load();
  g_on = !g_on;
  if (!g_on)
    g_locked = Vehicle{};
  radio::sfx(g_on ? radio::Sfx::Open : radio::Sfx::Close);
  core::notify(g_on ? "Radar on." : "Radar off.");
}

void lock()
{
  if (!g_on)
    return core::notify("The radar is off.");
  if (g_locked.valid())
  {
    g_locked = Vehicle{};
    radio::sfx(radio::Sfx::Back);
    return;
  }
  if (!game::exists(g_front.target))
    return core::notify("Radar: no target ahead to lock.");
  g_locked = g_front.target;
  g_lockedSpeed = g_front.speed;
  g_lockedClosing = g_front.closing;
  radio::sfx(radio::Sfx::Select);
  core::log("radar: locked %s at %.0f %s", game::ref(g_locked).c_str(), g_lockedSpeed, unitName());
}

bool metricDisplay(){return g_kmh;}
Vehicle scanAhead(const Vehicle& mine){
  if(g_on&&game::exists(g_locked)&&game::distTo(g_locked)<100.f&&game::inSight(g_locked))return g_locked;
  const auto origin=game::pos(mine),f=facing(mine);
  Vehicle best{};float nearest=80.f;
  for(auto v:game::nearbyVehicles(80.f,32)){
    if(v==mine||!game::exists(v)||!game::isVehicle(v))continue;
    const auto pos=game::pos(v);
    float dx=pos.x-origin.x,dy=pos.y-origin.y;
    float ahead=dx*f.x+dy*f.y;
    if(ahead<2||ahead>=nearest||std::fabs(pos.z-origin.z)>3.5f||
       std::fabs(dx*f.y-dy*f.x)>std::max(2.3f,.10f*ahead))continue;
    if(!game::exists(game::driverOf(v))||!game::inSight(v))continue;
    best=v;nearest=ahead;
  }
  return best;
}
Vehicle locked()
{
  return g_locked.valid() && game::exists(g_locked) ? g_locked : Vehicle{};
}

void tick(double now)
{
  if (!g_loaded)
    load();
  const Ped self = game::me();
  const Vehicle mine = game::myVehicle();
  const bool driving = duty::on() && game::exists(mine) && game::exists(self) && !ui::isOpen();
  // Keys (keyboard only: on a controller, the radio page or your voice).
  const bool k = g_key && game::keyDown(g_key), l = g_lockKey && game::keyDown(g_lockKey);
  if (duty::on() && game::exists(mine) && k && !g_keyWas)
    toggle();
  if (driving && l && !g_lockWas)
    lock();
  g_keyWas = k;
  g_lockWas = l;
  if (!g_on || !driving)
    return;
  if (g_locked.valid() && !game::exists(g_locked))
    g_locked = Vehicle{};
  if (now >= g_nextScan)
  {
    g_nextScan = now + 0.1;
    g_patrol = units(game::speed(mine));
    scan(mine);
    // The limits: of your road (every half second) and where each target is.
    static double s_nextLimit = 0;
    if (now >= s_nextLimit)
    {
      s_nextLimit = now + 0.5;
      g_myLimit = limitAt(game::pos(mine));
    }
    if (game::exists(g_front.target))
      g_front.limit = limitAt(game::pos(g_front.target));
    if (game::exists(g_rear.target))
      g_rear.limit = limitAt(game::pos(g_rear.target));
    alertCheck(now, g_front);
    alertCheck(now, g_rear);
  }
  draw();
  markTargets();
}

void clear()
{
  g_on = false;
  g_locked = Vehicle{};
  g_alerted.clear();
}

void reload()
{
  g_loaded = false;
}
} // namespace radar
