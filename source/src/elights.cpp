// Emergency lights on cars an AI drives (backup, EMS, transport, tow).
//
// Why: a police car's light bar only shows when its emergency component has a light pattern's flag on. The AI
// locks the flags it sets (+0x28), and _SET_VEHICLE_SPECIAL_LIGHTS can't change a locked one: the siren reads on
// but the bar stays dark. The locked flags are turned off one by one through the game's own flag call with the
// player's say (which unlocks them), then the lights go on again with _SET_VEHICLE_SPECIAL_LIGHTS.
//
// The component reading and the unlock are ported from ViceNativeELS by paulohenriquekavasouza (MIT License,
// https://github.com/paulohenriquekavasouza/vicenativeels; licenses/ViceNativeELS-LICENSE.txt). They use fixed
// addresses of game build 1.0.2.1 (PE stamp 1794606036): on any other build, or when the code there doesn't look
// like code, nothing is called.
#include "police.h"

#include <cstring>

namespace elights
{
namespace
{
constexpr uint32_t kBuild = 1794606036u;
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint64_t kHandleToEntity = 0x140d35050; // (const Vehicle*) -> entity
constexpr uint64_t kEmergencyOf = 0x144e9dbe0;    // (entity +0x9c) -> emergency component
constexpr uint64_t kSetFlag = 0x14006c4f0;        // (comp, &hash, reason, on, player, unlock, 0, 0, request, override)
constexpr uint64_t kSpecialLights = 0x1B9107B9A2DDFF65ull; // _SET_VEHICLE_SPECIAL_LIGHTS
constexpr uint64_t kPattern = 0x23E82748BCEE97B8ull;       // the light pattern (v, n, 0, 0)

// The light pattern flags' hashes (pattern 1 to 5, from the game's pattern table).
constexpr uint32_t kPatterns[6] = {0, 0x4033CB99u, 0xD3E033B7u, 0x30A142F2u, 0x4B149EA1u, 0x27C96086u};

int g_state = 0; // 0 not checked, 1 usable, -1 not
uint64_t g_base = 0;

bool readable(uint64_t p, size_t n)
{
  // The emergency component and its light set sit in a few heap regions: remembered for a few seconds, so the
  // lights check each second costs no VirtualQuery most of the time.
  static uint64_t s_lo[8] = {}, s_hi[8] = {};
  static int s_next = 0;
  static double s_at = 0;
  const double now = core::now();
  if (now - s_at > 5.0)
  {
    for (int i = 0; i < 8; ++i)
      s_lo[i] = s_hi[i] = 0;
    s_at = now;
  }
  for (int i = 0; i < 8; ++i)
    if (p >= s_lo[i] && p + n <= s_hi[i])
      return true;
  if (p >= 0x10000 && p + n >= p)
  {
    MEMORY_BASIC_INFORMATION one;
    if (VirtualQuery(reinterpret_cast<void*>(p), &one, sizeof(one)) && one.State == MEM_COMMIT &&
        !(one.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && (one.Protect & 0xEE))
    {
      const uint64_t lo = reinterpret_cast<uint64_t>(one.BaseAddress), hi = lo + one.RegionSize;
      s_lo[s_next] = lo, s_hi[s_next] = hi, s_next = (s_next + 1) % 8;
      if (p + n <= hi)
        return true;
    }
  }
  if (p < 0x10000 || p + n < p)
    return false;
  MEMORY_BASIC_INFORMATION mi;
  for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
    if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
        (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
      return false;
  return true;
}

bool executable(uint64_t p)
{
  MEMORY_BASIC_INFORMATION mi;
  return VirtualQuery(reinterpret_cast<void*>(p), &mi, sizeof(mi)) && mi.State == MEM_COMMIT &&
         (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

uint64_t at(uint64_t va)
{
  return g_base + (va - 0x140000000ull);
}

bool usable()
{
  if (g_state)
    return g_state > 0;
  g_state = -1;
  g_base = reinterpret_cast<uint64_t>(getGameBase());
  uint32_t pe = 0, stamp = 0, size = 0;
  if (!g_base || !readable(g_base + 0x3C, 4))
    return false;
  std::memcpy(&pe, reinterpret_cast<void*>(g_base + 0x3C), 4);
  if (pe < 0x40 || pe > 0x1000 || !readable(g_base + pe, 0x60))
    return false;
  std::memcpy(&stamp, reinterpret_cast<void*>(g_base + pe + 8), 4);
  std::memcpy(&size, reinterpret_cast<void*>(g_base + pe + 0x18 + 0x38), 4);
  if (stamp != kBuild || size != kImageSize)
  {
    core::log("lights: AI light fix off (only game build 1.0.2.1 is known)");
    return false;
  }
  // Each function: in executable memory, and not padding.
  for (uint64_t f : {kHandleToEntity, kEmergencyOf, kSetFlag})
  {
    const uint64_t p = at(f);
    uint8_t b[12] = {};
    if (!executable(p) || !readable(p, sizeof(b)))
    {
      core::log("lights: AI light fix off (%llX isn't code)", (unsigned long long)f);
      return false;
    }
    std::memcpy(b, reinterpret_cast<void*>(p), sizeof(b));
    if (b[0] == 0xCC || b[0] == 0x00)
    {
      core::log("lights: AI light fix off (%llX is padding)", (unsigned long long)f);
      return false;
    }
    core::log("lights: %llX starts %02X %02X %02X %02X %02X %02X %02X %02X", (unsigned long long)f, b[0], b[1], b[2],
              b[3], b[4], b[5], b[6], b[7]);
  }
  g_state = 1;
  return true;
}

char* emergencyOf(const Vehicle& v)
{
  if (!usable() || !game::exists(v))
    return nullptr;
  alignas(16) Vehicle cell = v;
  char* e = reinterpret_cast<char* (*)(const Vehicle*)>(at(kHandleToEntity))(&cell);
  if (!e || !readable(reinterpret_cast<uint64_t>(e) + 0x9c, 4))
    return nullptr;
  char* comp = reinterpret_cast<char* (*)(unsigned)>(at(kEmergencyOf))(*reinterpret_cast<unsigned*>(e + 0x9c));
  return comp && readable(reinterpret_cast<uint64_t>(comp), 0x78) ? comp : nullptr;
}

// The car's light flags: +0x20 the bits on now, +0x28 the locked ones, +0x6C the count and +0x70 the entries
// (0x28 bytes each: +0 the bits the flag brings along, +8 its definition with the hash at +0x10, +0x24 its bit).
struct LightSet
{
  char* e = nullptr;
  unsigned n = 0;
  char* set = nullptr;
  unsigned long long mask = 0; // every bit a pattern brings along
  unsigned long long on() const { return e ? *reinterpret_cast<unsigned long long*>(e + 0x20) : 0; }
  unsigned long long locks() const { return e ? *reinterpret_cast<unsigned long long*>(e + 0x28) : 0; }
  const char* def(unsigned i) const { return *reinterpret_cast<char* const*>(set + i * 0x28 + 8); }
};

LightSet lightSet(const Vehicle& v)
{
  LightSet l;
  l.e = emergencyOf(v);
  if (!l.e)
    return l;
  l.n = std::min(*reinterpret_cast<unsigned*>(l.e + 0x6c), 64u);
  l.set = *reinterpret_cast<char**>(l.e + 0x70);
  if (!l.set || !readable(reinterpret_cast<uint64_t>(l.set), size_t(l.n) * 0x28))
  {
    l.n = 0;
    return l;
  }
  for (unsigned i = 0; i < l.n; ++i)
  {
    const char* d = l.def(i);
    if (!d || !readable(reinterpret_cast<uint64_t>(d) + 0x10, 4))
      continue;
    for (int p = 1; p <= 5; ++p)
      if (*reinterpret_cast<const unsigned*>(d + 0x10) == kPatterns[p])
        l.mask |= *reinterpret_cast<unsigned long long*>(l.set + i * 0x28);
  }
  l.mask &= ~(1ull << 5); // on in every lights-off reading of every car: not a light
  return l;
}

// The flags the AI left on or locked go off, each as itself, with the player's say (unlocked).
void unlock(const LightSet& l)
{
  const unsigned long long stuck = (l.on() | l.locks()) & l.mask;
  if (!stuck)
    return;
  for (unsigned i = 0; i < l.n; ++i)
  {
    const char* it = l.set + i * 0x28;
    const unsigned bit = static_cast<unsigned char>(it[0x24]);
    const char* d = l.def(i);
    if (!d || bit > 63 || !((stuck >> bit) & 1) || !readable(reinterpret_cast<uint64_t>(d) + 0x10, 4))
      continue;
    alignas(16) char request[0x80] = {};
    reinterpret_cast<void (*)(char*, const unsigned*, unsigned char, bool, bool, bool, int, int, char*, bool)>(
        at(kSetFlag))(l.e, reinterpret_cast<const unsigned*>(d + 0x10), 3, false, true, false, 0, 0, request, true);
  }
}

struct Tracked
{
  Vehicle v;
  int tries = 0;
  bool logged = false;
};
std::vector<Tracked> g_cars;
} // namespace

bool ensureLit(const Vehicle& v);

namespace
{
std::vector<Vehicle> g_keep; // cars whose lights stay on (Code 3 units)
double g_next = 0;
}

void keep(const Vehicle& v, bool on)
{
  g_keep.erase(std::remove_if(g_keep.begin(), g_keep.end(), [&](const Vehicle& k) { return k == v || !game::exists(k); }),
               g_keep.end());
  if (on && game::exists(v))
    g_keep.push_back(v);
}

// Emergency lights drawn into the world each frame on Code 3 units near you (DRAW_LIGHT_WITH_RANGE: red and blue
// light that flashes on the car and the street around it, as TenEight does it), whatever the car's own parts show.
// lpdfr.ini drawn_unit_lights = 0 turns it off.
void drawLights(const Vehicle& v, double now)
{
  constexpr uint64_t kDrawLight = 0xF206D80B2D261FB3ull; // DRAW_LIGHT_WITH_RANGE(pos, r, g, b, range, intensity)
  if (!game::has(kDrawLight) || game::distTo(v) > 180.f)
    return;
  // Left red, right blue: a double flash on each side in turn (8 steps of 75 ms).
  const int step = int(now * 1000.0 / 75.0) % 8;
  const bool left = step == 0 || step == 2, right = step == 4 || step == 6;
  auto light = [&](float x, float y, float z, bool red, float range, float bright) {
    const Vector3 at = game::offset(v, x, y, z);
    vh::invoke<void>(kDrawLight, at, int32_t(red ? 255 : 30), int32_t(red ? 25 : 70), int32_t(red ? 20 : 255), range,
                     bright);
  };
  if (left)
  {
    light(-0.55f, 0.4f, 1.05f, true, 14.f, 7.f);  // windscreen / roof, front left
    light(-0.5f, 2.3f, 0.2f, true, 12.f, 6.f);    // grille
    light(-0.6f, -2.4f, 0.5f, true, 10.f, 5.f);   // rear
  }
  if (right)
  {
    light(0.55f, 0.4f, 1.05f, false, 14.f, 7.f);
    light(0.5f, 2.3f, 0.2f, false, 12.f, 6.f);
    light(0.6f, -2.4f, 0.5f, false, 10.f, 5.f);
  }
}

int g_drawn = -1; // lpdfr.ini drawn_unit_lights, read once
std::vector<Vehicle> g_ownLights; // kept cars whose own light set has a pattern
int lightBar(const Vehicle& v);

void tick(double now)
{
  if (g_keep.empty())
    return;
  if (g_drawn < 0)
  {
    core::Ini ini;
    ini.load(core::iniPath());
    g_drawn = ini.geti("drawn_unit_lights", 1) != 0 ? 1 : 0;
  }
  // Drawn only on a car with no light set of its own (its lights would be the real ones, and drawn ones beside
  // them looked off): checked each second.
  if (g_drawn)
    for (const Vehicle& v : g_keep)
      if (game::exists(v) && std::find(g_ownLights.begin(), g_ownLights.end(), v) == g_ownLights.end())
        drawLights(v, now);
  if (now < g_next)
    return;
  g_next = now + 1.0;
  for (const Vehicle& v : g_keep)
    if (game::exists(v))
    {
      ensureLit(v);
      const bool own = lightBar(v) == 1;
      const bool listed = std::find(g_ownLights.begin(), g_ownLights.end(), v) != g_ownLights.end();
      if (own && !listed)
        g_ownLights.push_back(v);
      else if (!own && listed)
        g_ownLights.erase(std::remove(g_ownLights.begin(), g_ownLights.end(), v), g_ownLights.end());
    }
}

void clear()
{
  g_keep.clear();
  g_cars.clear();
}

int lightBar(const Vehicle& v)
{
  const LightSet l = lightSet(v);
  if (!l.e)
    return -1;
  return l.mask != 0 ? 1 : 0;
}

bool lit(const Vehicle& v)
{
  const LightSet l = lightSet(v);
  return (l.on() & l.mask) != 0;
}

bool ensureLit(const Vehicle& v)
{
  if (!game::exists(v) || !game::has(kSpecialLights))
    return false;
  auto it = std::find_if(g_cars.begin(), g_cars.end(), [&](const Tracked& t) { return t.v == v; });
  if (it == g_cars.end())
  {
    g_cars.erase(std::remove_if(g_cars.begin(), g_cars.end(), [](const Tracked& t) { return !game::exists(t.v); }),
                 g_cars.end());
    g_cars.push_back({v});
    it = g_cars.end() - 1;
  }
  const LightSet before = lightSet(v);
  if (!before.e)
  {
    // Not readable here (another build): the plain switch only.
    vh::invoke<void>(kSpecialLights, v, TRUE);
    return false;
  }
  if (before.mask == 0)
  {
    // No pattern in the car's light set: it has no light bar (yet: a preset's parts still going on).
    if (!it->logged && ++it->tries > 5)
    {
      it->logged = true;
      core::log("lights: %s has no light pattern in its light set (%u entries): no light bar on this car",
                game::ref(v).c_str(), before.n);
    }
    return false;
  }
  if (before.on() & before.mask)
    return true;
  const unsigned long long locks = before.locks() & before.mask;
  unlock(before);
  vh::invoke<void>(kSpecialLights, v, TRUE);
  const LightSet after = lightSet(v);
  const bool ok = (after.on() & after.mask) != 0;
  if (!it->logged || ok != (it->tries >= 0))
    core::log("lights: %s was dark (locks %016llX): lit %d (bits now %016llX)", game::ref(v).c_str(), locks, ok ? 1 : 0,
              after.on() & after.mask);
  it->logged = true;
  it->tries = ok ? 0 : -1;
  return ok;
}
} // namespace elights
