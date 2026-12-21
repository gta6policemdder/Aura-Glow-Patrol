// Vehicle parts through the game's own code: the full part list of a car, and the game's own "add this part" with no
// kit check. Used to make a rebuilt police car whole: every part the real one had (its visor lights and siren parts
// among them, which the fit native refuses on the copy) and the four parts every police preset shares (the siren, its
// lights and sound: tested in game by Kerosene on plain cars, motorbikes included).
//
// Ported from Kerosene (ACDevkit/Kerosene, MIT; licenses/Kerosene-LICENSE.txt): src/vehmods.cpp (inspect, parts,
// findItems, addPart) and src/siren.cpp (the four parts), themselves from Gamen0ut's pull request #70 and
// letilav0/VISE (MIT). Game build 1.0.2.1 only (PE stamp 1794606036): the add routine's first 22 bytes and the car
// resolver's first 8 are checked before anything is called, and every pointer read is checked readable first (MinGW
// has no __try).
#include "police.h"

#include <cstring>
#include <unordered_map>

namespace vparts
{
namespace
{
constexpr uint32_t kBuild = 1794606036u;
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint64_t kVehicleResolveRva = 0x00D35050; // CVehicle* (const guid16*)
constexpr uint64_t kModCompC1ERva = 0x04E68150;     // CVehicleModComponent* (uint32 ecs handle)
constexpr uint64_t kAddPartRva = 0x03D1E560;        // (comp, const item def*, uint32 flag, bool)
constexpr uint64_t kItemDatabaseBaseRva = 0x0AB83EC0;
constexpr uint64_t kModItemCatalogRva = 0x0AB83EB8;
const uint8_t kAddPartSig[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55,
                               0x53, 0x48, 0x81, 0xEC, 0x58, 0x04, 0x00, 0x00, 0x48, 0x89, 0xCE};
const uint8_t kResolveSig[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};
using ResolveFn = uint64_t (*)(const void*);
using CompFn = uint64_t (*)(uint32_t);
using AddPartFn = void (*)(uint64_t comp, uint64_t def, uint32_t flag, uint8_t b);

// The four parts every police preset shares: a siren with its lights and sound (Kerosene, siren.cpp).
constexpr uint32_t kSirenParts[] = {0x4FD248B1u, 0xE98F6CA0u, 0xECEABCD5u, 0x8B99F1D5u};

uint64_t g_base = 0;
int g_state = 0;

bool pointerLike(uint64_t p)
{
  return p >= 0x10000ull && (p >> 47) == 0;
}

bool readable(uint64_t p, size_t n)
{
  if (!pointerLike(p) || p + n < p)
    return false;
  MEMORY_BASIC_INFORMATION mi;
  for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
    if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
        (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
      return false;
  return true;
}

// Readable ranges, remembered: the item database is one big block, so most reads hit the last range.
struct Range
{
  uint64_t lo = 0, hi = 0;
};
// Ranges known readable (the item database's regions, the parts' heap): a VirtualQuery only for an address outside
// all of them. Kept for a few seconds (memory can be freed), at most 64.
std::vector<Range> g_ranges;
double g_rangesAt = 0;
bool readableFast(uint64_t p, size_t n)
{
  const double now = core::now();
  if (now - g_rangesAt > 5.0)
  {
    g_ranges.clear();
    g_rangesAt = now;
  }
  for (const Range& r : g_ranges)
    if (p >= r.lo && p + n <= r.hi)
      return true;
  if (!pointerLike(p))
    return false;
  MEMORY_BASIC_INFORMATION mi;
  if (!VirtualQuery(reinterpret_cast<void*>(p), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
      (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
    return false;
  Range r;
  r.lo = reinterpret_cast<uint64_t>(mi.BaseAddress);
  r.hi = r.lo + mi.RegionSize;
  if (g_ranges.size() >= 64)
    g_ranges.erase(g_ranges.begin());
  g_ranges.push_back(r);
  return p + n <= r.hi || readable(p, n);
}

bool executable(uint64_t rva)
{
  MEMORY_BASIC_INFORMATION mi;
  return VirtualQuery(reinterpret_cast<void*>(g_base + rva), &mi, sizeof(mi)) && mi.State == MEM_COMMIT &&
         (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

bool bytesAre(uint64_t rva, const uint8_t* sig, size_t n)
{
  return executable(rva) && readable(g_base + rva, n) && std::memcmp(reinterpret_cast<void*>(g_base + rva), sig, n) == 0;
}

bool check()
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
    core::log("parts: off (only game build 1.0.2.1 is known)");
    return false;
  }
  if (!bytesAre(kAddPartRva, kAddPartSig, sizeof kAddPartSig))
  {
    core::log("parts: off (the game's add-part routine isn't what 1.0.2.1 has)");
    return false;
  }
  if (!bytesAre(kVehicleResolveRva, kResolveSig, sizeof kResolveSig))
  {
    core::log("parts: off (the vehicle resolver isn't what 1.0.2.1 has)");
    return false;
  }
  uint8_t b = 0;
  if (!executable(kModCompC1ERva) || !readable(g_base + kModCompC1ERva, 1) ||
      (b = *reinterpret_cast<uint8_t*>(g_base + kModCompC1ERva)) == 0xCC || b == 0x00)
  {
    core::log("parts: off (the mod component accessor isn't code)");
    return false;
  }
  g_state = 1;
  return true;
}

// The car's mod component (CVehicleModComponent, through the ECS accessor), 0 when it can't be found.
uint64_t compOf(const Vehicle& v)
{
  if (!check() || !game::exists(v))
    return 0;
  alignas(16) Vehicle cell = v;
  const uint64_t veh = reinterpret_cast<ResolveFn>(g_base + kVehicleResolveRva)(&cell);
  if (!readable(veh + 0x9C, 4))
    return 0;
  const uint32_t ecs = *reinterpret_cast<uint32_t*>(veh + 0x9C);
  if (!ecs)
    return 0;
  const uint64_t comp = reinterpret_cast<CompFn>(g_base + kModCompC1ERva)(ecs);
  return readable(comp + 0x300, 0x10) ? comp : 0;
}

struct Part
{
  uint64_t def;
  uint32_t hash;
};

// The parts fitted now: +0x304 count, +0x308 the item definitions, each one's hash at +0x20.
bool partsOf(uint64_t comp, std::vector<Part>* out)
{
  out->clear();
  if (!comp)
    return false;
  const uint32_t n = *reinterpret_cast<const uint32_t*>(comp + 0x304);
  const uint64_t arr = *reinterpret_cast<const uint64_t*>(comp + 0x308);
  if (n > 1024 || (n && !readable(arr, size_t(n) * 8)))
    return false;
  for (uint32_t i = 0; i < n; ++i)
  {
    const uint64_t d = reinterpret_cast<const uint64_t*>(arr)[i];
    if (!readableFast(d + 0x20, 4))
      return false;
    out->push_back({d, *reinterpret_cast<const uint32_t*>(d + 0x20)});
  }
  return true;
}

// The game's item definitions for these hashes, from its mod item catalog (each entry is a definition: +0x19 1 for a
// mod item, +0x20 its hash). Kept for the session.
std::vector<Part> g_defs;
bool g_catalogTrusted = false, g_catalogChecked = false;

uint64_t defFor(uint32_t hash)
{
  for (const Part& p : g_defs)
    if (p.hash == hash)
      return p.def;
  return 0;
}

// Hashes the catalog was searched for and doesn't have: never searched again this session.
std::vector<uint32_t> g_notInCatalog;

// The catalog's mod items by hash, built a slice a frame (it holds up to 262,144 entries: walked in one frame it froze
// the game for a moment each time a unit was built).
std::unordered_map<uint32_t, uint64_t> g_index;
uint32_t g_indexAt = 0;
bool g_indexDone = false, g_indexFailed = false;

void indexStep(uint32_t budget)
{
  if (g_indexDone || g_indexFailed || !check())
    return;
  if (!readable(g_base + kModItemCatalogRva, 8) || !readable(g_base + kItemDatabaseBaseRva, 8))
  {
    g_indexFailed = true;
    return;
  }
  const uint64_t cat = *reinterpret_cast<const uint64_t*>(g_base + kModItemCatalogRva);
  const uint64_t db = *reinterpret_cast<const uint64_t*>(g_base + kItemDatabaseBaseRva);
  if (!readable(cat + 0x14, 0xC) || !pointerLike(db))
  {
    g_indexFailed = true;
    return;
  }
  const uint32_t count = *reinterpret_cast<const uint32_t*>(cat + 0x14);
  const uint64_t offsetsAt = *reinterpret_cast<const uint64_t*>(cat + 0x18);
  if (count == 0 || count > 262144 || !readable(offsetsAt, size_t(count) * 4))
  {
    g_indexFailed = true;
    return;
  }
  const auto* offsets = reinterpret_cast<const uint32_t*>(offsetsAt);
  const uint32_t end = std::min(count, g_indexAt + budget);
  for (; g_indexAt < end; ++g_indexAt)
  {
    const uint32_t off = offsets[g_indexAt];
    if (!off || !readableFast(db + off, 0x24))
      continue;
    const auto* e = reinterpret_cast<const uint8_t*>(db + off);
    if (e[0x19] != 1)
      continue;
    g_index.emplace(*reinterpret_cast<const uint32_t*>(e + 0x20), db + off);
  }
  if (g_indexAt >= count)
  {
    g_indexDone = true;
    core::log("parts: the item catalog read (%u entries, %d mod items)", count, int(g_index.size()));
  }
}

// The catalog's definitions for these hashes (from the index; nothing until it's built).
void lookUp(const std::vector<uint32_t>& hashes)
{
  if (!g_indexDone)
    return;
  for (uint32_t h : hashes)
    if (h && !defFor(h))
    {
      auto it = g_index.find(h);
      if (it != g_index.end())
        g_defs.push_back({it->second, h});
    }
}

// The catalog's entries are the definitions the game's add takes only if the catalog's entry for a part a car holds
// is the very definition the car holds (Kerosene's test). Checked once, on the first car.
bool catalogTrusted(const std::vector<Part>& car)
{
  if (g_catalogChecked)
    return g_catalogTrusted;
  if (car.empty() || !g_indexDone)
    return false;
  g_catalogChecked = true;
  lookUp({car.front().hash});
  const uint64_t found = defFor(car.front().hash);
  g_catalogTrusted = found == car.front().def;
  core::log("parts: the item catalog's %08X is %llX, the car holds %llX: %s", car.front().hash,
            (unsigned long long)found, (unsigned long long)car.front().def,
            g_catalogTrusted ? "the catalog is used" : "only definitions seen on cars are used");
  if (!g_catalogTrusted)
    g_defs.clear();
  return g_catalogTrusted;
}
} // namespace

std::vector<uint32_t> list(const Vehicle& v)
{
  std::vector<uint32_t> out;
  std::vector<Part> ps;
  if (partsOf(compOf(v), &ps))
    for (const Part& p : ps)
      out.push_back(p.hash);
  return out;
}

void learnFrom(const Vehicle& v)
{
  // The definitions on a real car are the game's own: kept for this session, whatever the catalog says.
  std::vector<Part> ps;
  if (!partsOf(compOf(v), &ps))
    return;
  for (const Part& p : ps)
    if (!defFor(p.hash))
      g_defs.push_back(p);
}

void learnAround()
{
  static double s_next = 0;
  const double now = core::now();
  if (now < s_next)
    return;
  s_next = now + 30.0;
  // Police cars around you hold the police parts' definitions too (the siren parts among them).
  constexpr uint64_t kLawVehicle = 0x1A222320871FDED3ull;
  if (!game::has(kLawVehicle))
    return;
  for (const Vehicle& c : game::nearbyVehicles(250.f, 48))
    if (vh::invoke<uint64_t>(kLawVehicle, c) & 0xFF)
      learnFrom(c);
}

void tick()
{
  // On duty: the catalog index a slice a frame (about 20 frames), ready before the first unit is built.
  if (duty::on())
    indexStep(12000);
}

bool ready()
{
  return g_indexDone || g_indexFailed;
}

bool add(const Vehicle& v, uint32_t hash)
{
  if (!ready())
    return false;
  const uint64_t comp = compOf(v);
  if (!comp)
    return false;
  uint64_t def = defFor(hash);
  if (!def)
  {
    lookUp({hash});
    def = defFor(hash);
  }
  if (!def || !readable(def + 0x20, 4) || *reinterpret_cast<const uint32_t*>(def + 0x20) != hash)
    return false;
  reinterpret_cast<AddPartFn>(g_base + kAddPartRva)(comp, def, 0, 1);
  return true;
}

int complete(const Vehicle& v, const std::vector<uint32_t>& wanted, bool siren, int maxAdds, std::string* left,
             std::vector<uint32_t>* tried, int* addedOut)
{
  if (addedOut)
    *addedOut = 0;
  const uint64_t comp = compOf(v);
  std::vector<Part> have;
  if (!partsOf(comp, &have))
  {
    core::log("parts: this car's parts can't be read");
    return -1;
  }
  std::vector<uint32_t> want = wanted;
  if (siren)
    for (uint32_t h : kSirenParts)
      want.push_back(h);
  std::vector<uint32_t> missing;
  for (uint32_t h : want)
    if (h && std::none_of(have.begin(), have.end(), [&](const Part& p) { return p.hash == h; }) &&
        std::find(missing.begin(), missing.end(), h) == missing.end())
      missing.push_back(h);
  if (left)
  {
    left->clear();
    for (uint32_t h : missing)
      *left += core::fmt(" %08X", h);
  }
  if (missing.empty())
    return 0;
  for (const Part& p : have) // what this car holds is the game's own too
    if (!defFor(p.hash))
      g_defs.push_back(p);
  if (catalogTrusted(have))
    lookUp(missing);
  if (std::any_of(missing.begin(), missing.end(), [](uint32_t h) { return !defFor(h); }))
    learnAround();
  int added = 0, unknown = 0;
  std::string none;
  for (uint32_t h : missing)
  {
    if (added >= maxAdds)
      break; // a few a frame: each one makes the game rebuild part of the car
    // Each part twice at most: one the game refuses isn't pushed on it again and again.
    if (tried && std::count(tried->begin(), tried->end(), h) >= 2)
      continue;
    const uint64_t def = defFor(h);
    if (!def || !readable(def + 0x20, 4) || *reinterpret_cast<const uint32_t*>(def + 0x20) != h)
    {
      ++unknown;
      none += core::fmt(" %08X", h);
      continue;
    }
    reinterpret_cast<AddPartFn>(g_base + kAddPartRva)(comp, def, 0, 1);
    ++added;
    if (tried)
      tried->push_back(h);
  }
  (void)unknown;
  if (addedOut)
    *addedOut = added;
  return int(missing.size());
}
} // namespace vparts
