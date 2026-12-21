// Light bar stages: in an emergency vehicle you drive, the game's own siren button goes
//   1st tap: lights only, siren silent
//   2nd tap: lights and siren
//   3rd tap: both off
// From lights only, a quick double tap (lightbar_quick_off seconds) switches the lights off without the
// siren, and a keyboard key (lightbar_off_key, O) switches everything off from any stage. Pushing the left
// stick up while driving no longer blips the siren (lightbar_stick_blip = 1 brings the blip back).
//
// Ported to C++ for LPDFR from Lightbar by keiranross, https://github.com/keiranross/lightbar
// (a Luau script for VISE), licensed GPL-3.0 like LPDFR. Changes: settings are read from lpdfr.ini, the
// off key is read through LPDFR's keyboard helpers and ignored while an LPDFR menu is open, and LPDFR's
// own "keep the light bar on when you get out" leaves the mute to this module.
//
// How it works (game build 1.0.2.1, from Lightbar's notes): a tap of the siren button runs the game's
// toggle, which switches the lights (and with them the siren) on or off. The sound is a separate "muted
// sirens" flag on the car. So: while the lights are off the car is muted ahead of time, so the next "on"
// is lights only; at the 2nd tap the game switches the lights off, and this unmutes the car and puts the
// lights straight back on (_SET_VEHICLE_SPECIAL_LIGHTS, the same switch the tap uses), now with the siren;
// the 3rd tap's "off" is left alone and the car is muted again.
//
// The stick blip: pushing the left stick up while driving sounds the siren briefly. Every tick in the
// vehicle the stick's up/down action is switched off (unless its down-only half reads a push down, left to
// the game), and while the up-only half reads a push the action is debounced, which the game holds until
// the stick is back at the centre, also on frames between ticks.

#include "police.h"
#include "fleet.h"

#include <cctype>

namespace lightbar
{
namespace
{
constexpr uint64_t kVehicleClass = 0xB9A1D69F41F0839Eull;   // GET_VEHICLE_CLASS
constexpr uint64_t kLawVehicle = 0x1A222320871FDED3ull;     // _IS_LAW_ENFORCEMENT_VEHICLE
constexpr uint64_t kSeatPed = 0x8F49AC9944BF22DDull;        // GET_PED_IN_VEHICLE_SEAT
constexpr uint64_t kSirenOn = 0x2BD8340A7E0612F6ull;        // IS_VEHICLE_SIREN_ON
constexpr uint64_t kSirenAudioOn = 0xC32047AEEAF9E21Bull;   // IS_VEHICLE_SIREN_AUDIO_ON
constexpr uint64_t kMutedSirens = 0xA8F21F3C1960BF50ull;    // SET_VEHICLE_HAS_MUTED_SIRENS
constexpr uint64_t kSpecialLights = 0x1B9107B9A2DDFF65ull;  // _SET_VEHICLE_SPECIAL_LIGHTS
constexpr uint64_t kControlNormal = 0xACD84A9C13C36472ull;  // GET_CONTROL_NORMAL
constexpr uint64_t kDisableControl = 0xF863094301664992ull; // DISABLE_CONTROL_ACTION
constexpr uint64_t kDebounce = 0xDD8467BEF78551EAull;       // _DEBOUNCE_CONTROL_ACTION

constexpr int kEmergencyClass = 18;
constexpr int kRestoreTicks = 3;      // ticks to wait for the lights to come back on at the 2nd tap
constexpr int kAudioCheckTicks = 30;  // how often lights only checks that the siren is still silent
constexpr uint32_t kStickUD = 0x8A81C00Cu;   // left stick up/down in a vehicle: the siren blip reads this
constexpr uint32_t kStickUp = 0xDEBD7EF6u;   // its up half alone
constexpr uint32_t kStickDown = 0x16D73E1Du; // its down half alone
constexpr float kStickPushed = 0.3f, kStickLeaving = 0.1f;

const char* const kNames[] = {"off", "lights only", "lights and siren"};

struct Settings
{
  bool enabled = true, stickBlip = false, lightsOnly = true, policeOnly = false;
  double quickOff = 0.4;
  int offKey = 'O';
};

Settings g_set;
bool g_loaded = false;

Vehicle g_car;
bool g_inCar = false;
int g_stage = 0;
int g_restoring = 0;
double g_sirenAt = -1;
unsigned g_ticks = 0;
bool g_offWasDown = false;

struct Known
{
  Vehicle v;
  bool emergency;
};
std::vector<Known> g_known; // emergency check per vehicle handle (handles are reused: kept small)

bool yes(uint64_t r)
{
  return (r & 0xFF) != 0;
}

int keyCode(std::string s)
{
  for (char& c : s)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  if (s.empty() || s == "NONE")
    return 0;
  if (s.size() == 1 && (std::isalnum(static_cast<unsigned char>(s[0]))))
    return s[0];
  if (s.size() >= 2 && s[0] == 'F')
  {
    const int n = std::atoi(s.c_str() + 1);
    if (n >= 1 && n <= 12)
      return VK_F1 + n - 1;
  }
  core::log("lightbar: lightbar_off_key \"%s\" is not a letter, digit or F1-F12: using O", s.c_str());
  return 'O';
}

void loadSettings()
{
  core::Ini ini;
  ini.load(core::iniPath());
  auto flag = [&](const char* k, const char* d) { return std::atoi(ini.get(k, d).c_str()) != 0; };
  g_set.enabled = flag("lightbar", "1");
  g_set.stickBlip = flag("lightbar_stick_blip", "0");
  g_set.lightsOnly = flag("lightbar_lights_only", "1");
  g_set.policeOnly = flag("lightbar_police_only", "0");
  g_set.quickOff = std::atof(ini.get("lightbar_quick_off", "0.4").c_str());
  if (!(g_set.quickOff >= 0 && g_set.quickOff <= 3))
    g_set.quickOff = 0.4;
  g_set.offKey = keyCode(ini.get("lightbar_off_key", "O"));
  g_loaded = true;
}

bool isEmergency(const Vehicle& v)
{
  for (const Known& k : g_known)
    if (k.v == v)
      return k.emergency;
  if (g_known.size() >= 64)
    g_known.clear();
  // The game's police flag, or a police car LPDFR built (built on the model's own kit, the game calls it a plain SUV).
  bool e = (game::has(kLawVehicle) && yes(vh::invoke<uint64_t>(kLawVehicle, v))) || fleet::madeHere(v);
  if (!e && !g_set.policeOnly && game::has(kVehicleClass))
    e = int(vh::invoke<uint64_t>(kVehicleClass, v) & 0xFFFFFFFF) == kEmergencyClass;
  g_known.push_back({v, e});
  return e;
}

// The emergency vehicle you're driving, or an empty handle.
Vehicle drivenEmergencyVehicle()
{
  const Ped me = game::me();
  const Vehicle v = game::myVehicle();
  if (!game::exists(v))
    return {};
  const Ped driver = vh::invoke<Entity>(kSeatPed, v, int32_t(-1));
  if (driver != me)
    return {};
  return isEmergency(v) ? v : Vehicle{};
}

bool lightsOn(const Vehicle& v)
{
  return yes(vh::invoke<uint64_t>(kSirenOn, v));
}

bool soundOn(const Vehicle& v)
{
  return game::has(kSirenAudioOn) && yes(vh::invoke<uint64_t>(kSirenAudioOn, v));
}

void mute(const Vehicle& v, bool muted)
{
  vh::invoke<void>(kMutedSirens, v, muted ? TRUE : FALSE);
}

void setLights(const Vehicle& v, bool on)
{
  vh::invoke<void>(kSpecialLights, v, on ? TRUE : FALSE);
}

void setStage(int n, const char* why)
{
  g_stage = n;
  core::log("lightbar: stage %d, %s (%s)", n, kNames[n], why);
}

// Each tick in the vehicle: the game reads the stick's up/down as centred, unless the down-only half reads a
// push down (that reaches the game); the up half is debounced as soon as it leaves the centre.
void holdStick()
{
  const float down = vh::invoke<float>(kControlNormal, int32_t(0), kStickDown);
  if (!(down > kStickPushed))
    vh::invoke<void>(kDisableControl, int32_t(0), kStickUD, FALSE);
  if (game::has(kDebounce))
  {
    const float up = vh::invoke<float>(kControlNormal, int32_t(0), kStickUp);
    if (up > kStickLeaving)
      vh::invoke<void>(kDebounce, int32_t(0), kStickUD);
  }
}

void getIn(const Vehicle& v)
{
  g_car = v;
  g_inCar = true;
  g_restoring = 0;
  g_sirenAt = -1;
  const bool on = lightsOn(v);
  if (!g_set.lightsOnly)
  {
    mute(v, false);
    g_stage = on ? 2 : 0;
  }
  else if (on)
    g_stage = soundOn(v) ? 2 : 1;
  else
  {
    g_stage = 0;
    mute(v, true); // the next tap is lights only
  }
  core::log("lightbar: driving an emergency vehicle, %s", kNames[g_stage]);
}

void getOut()
{
  // Lights off: the car gets its siren back for whoever drives it next. Lights only stays muted.
  if (g_set.lightsOnly && game::exists(g_car) && g_stage == 0)
    mute(g_car, false);
  core::log("lightbar: out of the emergency vehicle, %s", kNames[g_stage]);
  g_car = {};
  g_inCar = false;
  g_restoring = 0;
  g_sirenAt = -1;
}

bool offKeyPressed()
{
  if (!g_set.offKey)
    return false;
  const bool down = game::keyDown(g_set.offKey) && game::gameFocused() && !ui::isOpen();
  const bool pressed = down && !g_offWasDown;
  g_offWasDown = down;
  return pressed;
}

bool ready()
{
  static int ok = -1;
  if (ok < 0)
  {
    ok = 1;
    for (uint64_t h : {kSeatPed, kSirenOn, kMutedSirens, kSpecialLights, kControlNormal, kDisableControl})
      if (!game::has(h))
        ok = 0;
    if (!game::has(kLawVehicle) && !game::has(kVehicleClass))
      ok = 0;
    core::log(ok ? "lightbar: ready (tap the siren button for lights, again for the siren, again for off)"
                 : "lightbar: a game function is missing; the siren button works as in the game");
  }
  return ok == 1;
}
} // namespace

bool panelReady(){
 return g_inCar && game::exists(g_car) && game::myVehicle()==g_car && game::driverOf(g_car)==game::me();
}
int responseStage(const Vehicle& v){
  return g_inCar && v==g_car ? g_stage : 0;
}
bool active()
{
  if (!g_loaded)
    loadSettings();
  return g_set.enabled && g_set.lightsOnly && ready();
}

void tick(double now)
{
  if (!g_loaded)
    loadSettings();
  if (!g_set.enabled || !ready())
    return;
  ++g_ticks;
  const Vehicle v = drivenEmergencyVehicle();
  if (g_inCar && v != g_car)
    getOut();
  if (game::exists(v) && !g_set.stickBlip)
    holdStick();
  if (game::exists(v) && !g_inCar)
  {
    getIn(v);
    return;
  }
  if (!g_inCar)
    return;
  const Vehicle& h = g_car;
  const bool on = lightsOn(h);

  if (offKeyPressed())
  {
    if (on || g_stage != 0)
    {
      setLights(h, false);
      if (g_set.lightsOnly)
        mute(h, true);
      g_restoring = 0;
      g_sirenAt = -1;
      setStage(0, "off key");
    }
    return;
  }
  if (!g_set.lightsOnly)
  {
    const int s = on ? 2 : 0;
    if (s != g_stage)
      setStage(s, "siren button");
    return;
  }
  if (g_restoring > 0)
  {
    if (on)
      g_restoring = 0;
    else if (--g_restoring == 0)
    {
      mute(h, true);
      g_sirenAt = -1;
      setStage(0, "the lights didn't come back on");
    }
    return;
  }
  if (g_stage == 0)
  {
    if (on)
    {
      mute(h, true);
      setStage(1, "tap 1");
    }
  }
  else if (g_stage == 1)
  {
    if (!on)
    {
      // 2nd tap: the game switched the lights off. Sound first, then the lights back on with it; with
      // quick off the sound waits for a possible 3rd tap.
      if (g_set.quickOff > 0)
        g_sirenAt = now + g_set.quickOff;
      else
        mute(h, false);
      setLights(h, true);
      g_restoring = lightsOn(h) ? 0 : kRestoreTicks;
      setStage(2, "tap 2");
    }
    else if (g_ticks % kAudioCheckTicks == 0 && soundOn(h))
    {
      mute(h, true);
      core::log("lightbar: lights only had its siren sound back, muted again");
    }
  }
  else if (!on)
  {
    // 3rd tap (or anything else that switched them off). A tap before the siren sounded is a quick double
    // tap: off, never a siren.
    const bool quick = g_sirenAt >= 0;
    g_sirenAt = -1;
    mute(h, true);
    setStage(0, quick ? "quick double tap, no siren" : "tap 3");
  }
  else if (g_sirenAt >= 0 && now >= g_sirenAt)
  {
    g_sirenAt = -1;
    mute(h, false);
  }
}

void reload()
{
  g_loaded = false;
}
} // namespace lightbar
