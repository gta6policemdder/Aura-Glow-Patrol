// Duty weapons. The player's ped only takes weapons through the game's inventory system, which is
// reached through VI_GIVE_ITEM_TO_PED_ASYNC and a few engine internals of build 1794606036.
// The item-give path below is taken from MenyooVI (src/features/spawn.cpp, weapons.cpp).
#include "police.h"

#include <intrin.h>

namespace armory
{
namespace
{
constexpr uint32_t kBuild = 1794606036u;
constexpr uint64_t kPinRva = 0x381A110, kUnpinRva = 0x205D410;
constexpr uint64_t kTaskType = 0xB160382E3F59FF92ull;
constexpr uint64_t kGiveItem = 0xF6B90B9A3B4F8493ull;
constexpr int kGiveFrames = 90;
constexpr uint64_t kCountOne = 1ull | (0xFFFFFFFFull << 32);
constexpr uint64_t kReason = 0xE4DF46D5ull << 32;
constexpr uint64_t kFitKeep = 0, kFitSwapRemove = 1ull | (2ull << 32);

uint64_t g_imgLo = 0, g_imgHi = 0;
int g_slot = -1;

bool readable(uint64_t p, size_t n)
{
  if (p < 0x10000 || p + n < p)
    return false;
  MEMORY_BASIC_INFORMATION mi;
  for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
  {
    if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
        (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
      return false;
  }
  return true;
}
uint64_t rd64(uint64_t p)
{
  return readable(p, 8) ? *reinterpret_cast<uint64_t*>(p) : 0;
}
uint32_t rd32(uint64_t p)
{
  return readable(p, 4) ? *reinterpret_cast<uint32_t*>(p) : 0;
}

bool imageRange()
{
  if (g_imgHi)
    return true;
  const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
  if (!readable(base, 0x400))
    return false;
  const uint32_t pe = rd32(base + 0x3C);
  const uint32_t size = rd32(base + pe + 0x18 + 0x38);
  if (!size)
    return false;
  g_imgLo = base;
  g_imgHi = base + size;
  return true;
}
bool inImage(uint64_t p)
{
  return p >= g_imgLo && p < g_imgHi;
}

uint64_t blockAt(int slot)
{
  return rd64(__readgsqword(0x58) + uint64_t(slot) * 8);
}

uint64_t programVia(int slot)
{
  const uint64_t blk = blockAt(slot);
  const uint64_t ctx = blk ? rd64(blk + 0x1478) : 0;
  const uint64_t vt = ctx && readable(ctx, 8) ? rd64(ctx) : 0;
  const uint64_t f4 = vt && inImage(vt) ? rd64(vt + 0x20) : 0;
  if (!f4 || !inImage(f4))
    return 0;
  const uint64_t prog = reinterpret_cast<uint64_t (*)(uint64_t)>(f4)(ctx);
  const uint32_t count = prog ? rd32(prog + 0x144) : 0;
  return (count > 0 && count <= 64 && readable(rd64(prog + 0x148), 24)) ? prog : 0;
}

uint64_t currentProgram()
{
  if (!imageRange())
    return 0;
  if (g_slot >= 0)
    if (const uint64_t p = programVia(g_slot))
      return p;
  for (int k = 0; k < 128; ++k)
    if (const uint64_t p = programVia(k))
    {
      g_slot = k;
      return p;
    }
  return 0;
}

uint32_t tokenFor(uint64_t prog, uint64_t typeHash)
{
  static uint64_t cProg = 0;
  static uint32_t cTok = 0;
  if (prog == cProg)
    return cTok;
  const uint64_t tab = rd64(prog + 0x148);
  const uint32_t count = rd32(prog + 0x144);
  for (uint32_t i = 0; i < count && i < 64; ++i)
  {
    const uint64_t e = tab + i * 24ull;
    if (!readable(e, 24))
      break;
    const uint64_t recs = rd64(rd64(e) + 0x30);
    const uint32_t base = rd32(e + 0x10), end = rd32(e + 0x14);
    if (!recs || end <= base || end - base > 200000)
      continue;
    for (uint32_t first = base; first < end; first += 1024)
    {
      const uint32_t n = (std::min)(1024u, end - first);
      const uint64_t blk = recs + uint64_t(first - base) * 136;
      if (!readable(blk, size_t(n) * 136))
        break;
      for (uint32_t t = 0; t < n; ++t)
        if (*reinterpret_cast<uint64_t*>(blk + uint64_t(t) * 136 + 0x10) == typeHash)
        {
          cProg = prog, cTok = first + t;
          return cTok;
        }
    }
  }
  return 0;
}

uint64_t resolveStrong(uint32_t handle)
{
  const uint64_t blk = blockAt(g_slot);
  const uint64_t heap = blk ? rd64(blk + 0x1470) : 0;
  if (!heap)
    return 0;
  const uint64_t slots = rd64(heap + 0x1610);
  const uint32_t stride = rd32(heap + 0x161C);
  if (!slots || !stride)
    return 0;
  return rd64(slots + uint64_t((handle >> 4) & 0xFFFFFF) * stride) & 0x00FFFFFFFFFFFFFFull;
}

bool giveItem(const Ped& p, uint32_t item, uint64_t fit, std::string* why)
{
  if (getGameVersion() != kBuild)
  {
    *why = "only game build 1794606036 is known";
    return false;
  }
  const uint64_t prog = currentProgram();
  if (!prog)
  {
    *why = "no script program found";
    return false;
  }
  const uint32_t token = tokenFor(prog, kTaskType);
  if (!token)
  {
    *why = "no task type";
    return false;
  }
  const uint64_t cells[6] = {0, 0, item, kCountOne, kReason, fit};
  nativeInit(kGiveItem);
  nativePush64(p.a);
  nativePush64(p.b);
  for (uint64_t c : cells)
    nativePush64(c);
  nativePush64(0);
  nativePush64(token);
  const uint64_t task = nativeCall()[0];
  if (!readable(task, 0x40))
  {
    *why = "no task came back";
    return false;
  }
  uint64_t holder[4] = {};
  reinterpret_cast<void (*)(void*, void*)>(g_imgLo + kPinRva)(holder, reinterpret_cast<void*>(task));
  if (!uint32_t(holder[0]))
    return true;
  for (int frame = 0; frame < kGiveFrames; ++frame)
  {
    const uint64_t at = resolveStrong(uint32_t(holder[0]));
    const uint32_t st = at && readable(at, 0x40) ? uint32_t((reinterpret_cast<const uint64_t*>(at)[2] >> 16) & 0xFF) : 0;
    if (st >= 5)
    {
      reinterpret_cast<void (*)(void*, void*)>(g_imgLo + kUnpinRva)(holder, nullptr);
      if (st != 5)
        *why = core::fmt("status %u", st);
      return st == 5;
    }
    WAIT(0);
  }
  *why = "still running";
  return true;
}

bool carried(const Ped& p, uint32_t w)
{
  return WEAPON::IS_PED_CARRYING_WEAPON(p, w) != FALSE;
}

void fillAmmo(const Ped& p, uint32_t w)
{
  const uint32_t ammo = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(p, w);
  if (!ammo)
    return;
  int mx = 0;
  vh::invoke<uint64_t>(0x85DF36CC23E9EDD3ull, p, &mx, w);
  if (mx <= 0)
    mx = 9999;
  WEAPON::SET_PED_AMMO_BY_TYPE(p, ammo, mx, 0);
}

bool give(const Ped& p, uint32_t w, bool force)
{
  if (!force && carried(p, w))
  {
    fillAmmo(p, w);
    return true;
  }
  std::string why;
  for (uint64_t fit : {kFitKeep, kFitSwapRemove})
  {
    why.clear();
    const bool started = giveItem(p, w, fit, &why);
    for (int i = 0; i < 30 && !carried(p, w); ++i)
      WAIT(0);
    // Forced (after a respawn): only a give the game actually ran counts.
    if (carried(p, w) && (!force || started))
    {
      fillAmmo(p, w);
      return true;
    }
  }
  core::log("duty weapon %08X not given: %s", w, why.empty() ? "not carried" : why.c_str());
  return false;
}

// One weapon per slot: the first hash this build accepts.
// The duty loadout: slots separated by commas, each slot a list of weapon hashes separated by '/' (the game
// lists most guns twice, as a brand name and a model name, and only one of them may be a weapon in this build).
// The first one the game gives is kept. duty_loadout in lpdfr.ini changes it.
// Slot 1 is the Glock (Klose K17, then its MCD variant, then the Service and Compact pistols: never the plain
// Pistol). Slot 2 the taser (Coil Shocker / Shocker Stun Gun). The K17 then gets its weapon light
// (weaponparts.cpp); the handheld flashlight comes too.
const char* const kDefaultLoadout = "0x5875B5DC/0x857A5CD9/0x58A6DAA2/0xA3A53E1C/0xC79AFBE5/0xC911BFE8, "
                                    "0xF591E1D5/0x5BCC9B46, 0x304358ED, 0xEBA4BBDE";

const char* weaponName(uint32_t h)
{
  switch (h)
  {
  case 0x5875B5DCu:
  case 0x857A5CD9u: return "Klose K17 (Glock)";
  case 0x58A6DAA2u:
  case 0xA3A53E1Cu: return "Klose K17 MCD (Glock)";
  case 0xC79AFBE5u: return "Service Pistol";
  case 0xC911BFE8u: return "Compact Pistol";
  case 0xF591E1D5u: return "Coil Shocker taser";
  case 0x5BCC9B46u: return "Shocker stun gun";
  case 0x304358EDu: return "Baton";
  case 0xEBA4BBDEu: return "Flashlight";
  case 0x7F0243FEu:
  case 0xBA5C92A6u: return "Pistol";
  default: return nullptr;
  }
}

std::vector<std::vector<uint32_t>> parseLoadout(const std::string& text)
{
  std::vector<std::vector<uint32_t>> out(1);
  std::string tok;
  auto flush = [&] {
    const size_t a = tok.find_first_not_of(" \t");
    if (a != std::string::npos)
    {
      const uint32_t h = uint32_t(std::strtoul(tok.c_str() + a, nullptr, 0));
      if (h)
        out.back().push_back(h);
      else
        core::log("duty_loadout: '%s' is not a weapon hash (write it like 0x857A5CD9)", tok.c_str() + a);
    }
    tok.clear();
  };
  for (char c : text)
  {
    if (c == '/')
      flush();
    else if (c == ',')
    {
      flush();
      out.emplace_back();
    }
    else
      tok += c;
  }
  flush();
  out.erase(std::remove_if(out.begin(), out.end(), [](const std::vector<uint32_t>& v) { return v.empty(); }), out.end());
  return out;
}
}

uint32_t giveTaser(const Ped& p)
{
  if (!game::exists(p))
    return 0;
  for (uint32_t w : {0xF591E1D5u, 0x5BCC9B46u}) // the Coil Shocker, then the Shocker stun gun
    if (give(p, w, false))
      return w;
  return 0;
}

int equip(const Ped& p, bool force)
{
  core::Ini ini;
  ini.load(core::iniPath());
  std::string text = ini.get("duty_loadout");
  if (text.empty())
    text = kDefaultLoadout;
  int given = 0;
  std::string names;
  for (const std::vector<uint32_t>& slot : parseLoadout(text))
  {
    // Hashes the game calls weapons first; the others only if none of those could be given (a failed
    // give takes a few seconds).
    std::vector<uint32_t> order, later;
    for (uint32_t h : slot)
      (WEAPON::IS_WEAPON_VALID(h) ? order : later).push_back(h);
    for (uint32_t h : later)
      core::log("duty weapon %08X: the game doesn't list it as a weapon, tried last", h);
    order.insert(order.end(), later.begin(), later.begin() + long(std::min<size_t>(later.size(), 2)));
    for (uint32_t h : order)
      if (give(p, h, force))
      {
        ++given;
        const char* n = weaponName(h);
        names += (names.empty() ? "" : ", ") + (n ? std::string(n) : core::fmt("%08X", h));
        core::log("duty weapon: %08X (%s)", h, n ? n : "?");
        break;
      }
  }
  if (!names.empty())
    core::notify("Issued: %s.", names.c_str());
  // The K17's weapon light (Tactical frame + Brighthour Compact), fitted the way the game fits parts.
  if (given && weaponparts::dutyLight(p))
    core::notify("Your K17 has its weapon light.");
  return given;
}
}
