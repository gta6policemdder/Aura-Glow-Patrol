// Duty holster: while you are on duty, drawing and holstering a pistol or revolver uses the game's own
// right-hip police holster animations instead of the civilian draw from the waistband.
//
// How it works: when you press the holster/draw control with your sidearm in the right holster (or in
// your hand), the game's own action is blocked for that frame and the police clip plays on the upper body
// (you can keep walking or running). Part-way through the clip the weapon is moved: into your hand on a
// draw, back to the holster on a holster. Anything unusual (a ragdoll, a vehicle, another weapon, a
// missing clip) leaves the game's own behaviour in place.
//
// Idea from CopHolster by DutchxArms (a VISE script): https://github.com/dutchxarms/GTA6-Copholster
// This is an independent implementation for LPDFR. lpdfr.ini: duty_holster = 0 turns it off.

#include "police.h"

#include <cstring>
#include <optional>

namespace holster
{
namespace
{
// Natives (names from the ViceHook SDK).
constexpr uint64_t kPlayScriptedAnim = 0xB818030E885E113Aull; // PLAY_ENTITY_SCRIPTED_ANIM
constexpr uint64_t kIsPlayingAnim = 0x593B6EB7211B62A3ull;    // IS_ENTITY_PLAYING_ANIM
constexpr uint64_t kStopAnim = 0x2BF15FF56800C95Eull;         // STOP_ANIM_TASK
constexpr uint64_t kAnimTime = 0x61D7758C9D8ADFC7ull;         // GET_ENTITY_ANIM_CURRENT_TIME
constexpr uint64_t kRequestDict = 0xCDE06B4B579D5D52ull;      // REQUEST_ANIM_DICT
constexpr uint64_t kDictLoaded = 0xFF64BF35D8009017ull;       // HAS_ANIM_DICT_LOADED
constexpr uint64_t kHeldWeapon = 0xA8FED2547BDA3A0Full;       // _GET_PED_CURRENT_HELD_WEAPON
constexpr uint64_t kWeaponAt = 0x465FE2ABC5781BB4ull;         // GET_CURRENT_PED_WEAPON (by attach point)
constexpr uint64_t kSetWeapon = 0xAB6883F352096D4Dull;        // SET_CURRENT_PED_WEAPON
constexpr uint64_t kHideWeapons = 0x21C39C1303337791ull;      // _HIDE_PED_WEAPONS
constexpr uint64_t kIsPistol = 0xCE1125492239B0A1ull;         // IS_WEAPON_PISTOL
constexpr uint64_t kIsRevolver = 0xA57DCD443DED0E2Full;       // IS_WEAPON_REVOLVER
constexpr uint64_t kJustPressed = 0xE224B6D0A7FBE8EFull;      // IS_CONTROL_JUST_PRESSED
constexpr uint64_t kDisableControl = 0xF863094301664992ull;   // DISABLE_CONTROL_ACTION
constexpr uint64_t kRagdoll = 0xA7E3A4AAB81B1688ull;          // IS_PED_RAGDOLL
constexpr uint64_t kClearSecondary = 0x06DF28F8E8931309ull;   // CLEAR_PED_SECONDARY_TASK

constexpr uint32_t kUnarmed = 0xA2719263u;
constexpr uint32_t kHolsterControl = 0xB238FE0Bu; // the holster / draw action
// The game's right-belt police sidearm clips: one dictionary each for the draw and the holster, the same
// "on the spot" clip name in both, and the upper-body bone filter.
constexpr uint32_t kDrawDict = 0xA354E861u, kHolsterDict = 0x845B5F0Fu, kClip = 0x2FC5A238u;
constexpr uint32_t kUpperBody = 0xA2D3A818u;
constexpr uint32_t kAnimFlags = 16 | 32; // upper body only, as a secondary task (keeps you moving)

enum class Kind
{
  Draw,
  Holster
};

struct Move
{
  Kind kind;
  uint32_t weapon = 0, dict = 0;
  double started = 0;
  bool moved = false, seen = false;
};

bool g_enabled = true, g_loaded = false;
bool g_ready[2] = {}, g_missing = false;
double g_requestUntil = 0;
std::optional<Move> g_move;

bool yes(uint64_t r)
{
  return (r & 0xFF) != 0;
}

bool available()
{
  static int ok = -1;
  if (ok < 0)
  {
    ok = 1;
    for (uint64_t h : {kPlayScriptedAnim, kIsPlayingAnim, kStopAnim, kRequestDict, kDictLoaded, kHeldWeapon,
                       kWeaponAt, kSetWeapon, kHideWeapons, kIsPistol, kJustPressed, kDisableControl})
      if (!game::has(h))
        ok = 0;
    if (!ok)
      core::log("holster: a game function is missing; the duty holster is off");
  }
  return ok == 1;
}

uint32_t weaponAt(const Ped& p, int point)
{
  alignas(16) uint64_t buf[4] = {};
  if (!yes(vh::invoke<uint64_t>(kWeaponAt, p, reinterpret_cast<Any>(buf), int32_t(point), FALSE)))
    return 0;
  return uint32_t(buf[0]);
}

bool sidearm(uint32_t w)
{
  if (w == 0 || w == kUnarmed)
    return false;
  if (yes(vh::invoke<uint64_t>(kIsPistol, w)))
    return true;
  return game::has(kIsRevolver) && yes(vh::invoke<uint64_t>(kIsRevolver, w));
}

// Keep both dictionaries in memory while on duty.
bool streamed(double now)
{
  if (g_missing)
    return false;
  const uint32_t dicts[2] = {kDrawDict, kHolsterDict};
  bool all = true;
  for (int i = 0; i < 2; ++i)
  {
    if (g_ready[i] && yes(vh::invoke<uint64_t>(kDictLoaded, dicts[i])))
      continue;
    g_ready[i] = false;
    all = false;
    if (g_requestUntil == 0)
      g_requestUntil = now + 15.0;
    vh::invoke<void>(kRequestDict, dicts[i]);
    if (yes(vh::invoke<uint64_t>(kDictLoaded, dicts[i])))
      g_ready[i] = true;
  }
  if (all)
  {
    g_requestUntil = 0;
    return true;
  }
  if (g_requestUntil > 0 && now > g_requestUntil)
  {
    g_missing = true;
    core::log("holster: the police holster animations would not load; the game's own draw is used");
  }
  return false;
}

bool playing(const Ped& p, const Move& m)
{
  return yes(vh::invoke<uint64_t>(kIsPlayingAnim, p, int32_t(m.dict), int32_t(kClip), int32_t(3)));
}

void stopClip(const Ped& p, const Move& m)
{
  if (playing(p, m))
    vh::invoke<void>(kStopAnim, p, int32_t(m.dict), int32_t(kClip), -4.0f);
}

// The weapon changes place part-way through the clip, when the hand reaches the holster.
void moveWeapon(const Ped& p, Move& m)
{
  if (m.moved)
    return;
  m.moved = true;
  if (m.kind == Kind::Draw)
    vh::invoke<void>(kSetWeapon, p, m.weapon, TRUE, int32_t(0), FALSE, FALSE, int32_t(0));
  else
    vh::invoke<void>(kHideWeapons, p, int32_t(0), TRUE);
}

bool posing=false;
void start(const Ped& p, Kind kind, uint32_t weapon, double now,bool pose=false)
{
  Move m;
  m.kind = kind;
  m.weapon = weapon;
  m.dict = kind == Kind::Draw ? kDrawDict : kHolsterDict;
  m.started = now;

  // Block the game's own draw or holster for this press.
  vh::invoke<void>(kDisableControl, int32_t(0), kHolsterControl, TRUE);
  if (kind == Kind::Holster && game::has(kClearSecondary))
    vh::invoke<void>(kClearSecondary, p);

  // PLAY_ENTITY_SCRIPTED_ANIM takes one parameter block (0x90 bytes in build 1.0.2.1).
  alignas(16) uint8_t params[0x90] = {};
  auto put32 = [&](int at, uint32_t v) { std::memcpy(params + at, &v, 4); };
  auto putF = [&](int at, float v) { std::memcpy(params + at, &v, 4); };
  const bool draw = kind == Kind::Draw;
  put32(0x08, m.dict);
  put32(0x0C, kClip);
  putF(0x10, pose ? 0.21f : draw ? 0.0f : 0.33f);  // start phase (the holster clip opens with a long reach)
  putF(0x14, pose ? 0.006f : 1.25f);                // playback rate
  putF(0x18, 1.0f);                 // weight
  put32(0x1C, kUpperBody);          // bone filter
  putF(0x20, draw ? 0.08f : 0.01f); // blend in (seconds)
  putF(0x24, 0.15f);                // blend out (seconds)
  put32(0x28, pose ? 7000 : draw ? 720 : 850);    // duration (ms): trims the two-handed end of the clip
  put32(0x38, kAnimFlags);
  put32(0x40, 1);
  putF(0x50, -1.0f);
  vh::invoke<void>(kPlayScriptedAnim, p, reinterpret_cast<Any>(params));
  posing=pose;
  g_move = m;
}

void finish(const Ped& p, bool commit)
{
  if (!g_move)
    return;
  Move m = *g_move;
  g_move.reset();
  if (commit && !posing)
    moveWeapon(p, m);
  stopClip(p, m);
}

void loadSettings()
{
  core::Ini ini;
  ini.load(core::iniPath());
  g_enabled = std::atoi(ini.get("duty_holster", "1").c_str()) != 0;
  g_loaded = true;
}
} // namespace

void readyPose() {
  const Ped p=game::me();
  if (!duty::on() || !g_enabled || !available() || !game::exists(p) || game::dead(p) ||
      game::inVehicle(p) || g_move || !streamed(core::now()) || game::speed(p)>2.5f)
    return core::notify("Stand on foot with your pistol holstered.");
  auto hip=weaponAt(p,2);
  auto held=uint32_t(vh::invoke<uint64_t>(kHeldWeapon,p));
  if(!sidearm(hip) || (held && held!=kUnarmed))return core::notify("Holster your sidearm first.");
  start(p,Kind::Draw,hip,core::now(),true);
}
void tick(double now)
{
  if (!g_loaded)
    loadSettings();
  const Ped p = game::me();
  if (!g_enabled || !duty::on() || !available() || !game::exists(p))
  {
    if (g_move && game::exists(p))
      finish(p, true);
    return;
  }
  if (game::dead(p) || game::inVehicle(p) || (game::has(kRagdoll) && yes(vh::invoke<uint64_t>(kRagdoll, p))))
  {
    finish(p, true);
    return;
  }
  if (!streamed(now))
    return;

  const uint32_t held = uint32_t(vh::invoke<uint64_t>(kHeldWeapon, p));
  const uint32_t hand = weaponAt(p, 0), hip = weaponAt(p, 2);
  const bool empty = held == 0 || held == kUnarmed;

  if (g_move)
  {
    Move& m = *g_move;
    const double age = now - m.started;
    if(posing) {
      bool draw=yes(vh::invoke<uint64_t>(kJustPressed,int32_t(0),kHolsterControl));
      if(draw || age>6.8 || !empty || game::speed(p)>3.f || hip!=m.weapon) {
        finish(p,false);
        if(draw && empty && sidearm(hip))start(p,Kind::Draw,hip,now);
      }
      return;
    }
    // Another weapon picked from the wheel: let the game have it.
    if (!empty && held != m.weapon)
    {
      g_move.reset();
      stopClip(p, m);
      return;
    }
    const bool on = playing(p, m);
    m.seen = m.seen || on;
    if (!m.moved)
    {
      const float phase = on ? vh::invoke<float>(kAnimTime, p, int32_t(m.dict), int32_t(kClip)) : -1.0f;
      const bool draw = m.kind == Kind::Draw;
      if ((phase >= 0 && phase >= (draw ? 0.30f : 0.60f)) || age >= (draw ? 0.36 : 0.30) || (m.seen && !on))
        moveWeapon(p, m);
      return;
    }
    if (age > 1.3 || (!on && (m.seen || age > 0.7)))
      finish(p, false);
    return;
  }

  // Sprinting hard: the game's own draw is quicker and looks right at speed.
  if (game::speed(p) > 12.0f)
    return;
  if (!yes(vh::invoke<uint64_t>(kJustPressed, int32_t(0), kHolsterControl)))
    return;

  if (empty && sidearm(hip) && hand != hip)
    start(p, Kind::Draw, hip, now);
  else if (!empty && sidearm(held) && hand == held)
    start(p, Kind::Holster, held, now);
}

void clear()
{
  const Ped p = game::me();
  if (game::exists(p))
    finish(p, true);
  g_move.reset();
}

void reload()
{
  g_loaded = false;
}
} // namespace holster
