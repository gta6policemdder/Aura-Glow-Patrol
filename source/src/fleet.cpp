#include "fleet.h"
#include "custom_fleet.h"
#include <map>
#include "slots.inc"
#include "paints.inc"
#include "paint_candidates.inc"
#include "police.h"

namespace fleet
{
namespace
{
constexpr uint64_t kClosestNodeWithHeading = 0x34DBCCABDC3002B3ull;

struct DeptChoice
{
  int model = 0;  // 0 automatic, else 1 + index into choices()
  int livery = 0; // preset number
};
std::vector<std::pair<std::string, DeptChoice>> g_choices;
std::vector<std::pair<std::string, uint64_t>> g_learned;
// A department's police look as seen on its real cars: the model and the parts in the police slots
// (livery, light bar, sirens). Fitted on top of a police preset (which gives the police kit).
struct Look
{
  std::string code;
  uint64_t model = 0;
  std::vector<std::pair<uint32_t, uint32_t>> parts; // (slot, item)
  // Every other part on the car, from the game's own list (its light bar and sirens among them: they sit in
  // slots outside the known list).
  std::vector<uint32_t> extra;
};

// The game's list of the parts on a car (_GET_MOD_ITEMS_ON_VEHICLE, as Kerosene reads it: a pointer to the
// game's managed array lands in the first cell; the count at +0x10, 4-byte hashes from +0x28).
constexpr uint64_t kItemsOn = 0xA94B764BC661FD57ull;
constexpr uint64_t kModInstalled = 0x2A3EF9B7C56C783Aull; // _IS_MOD_INSTALLED_ON_VEHICLE
bool readableMem(uint64_t p, size_t n)
{
  if (p < 0x10000 || p + n < p)
    return false;
  MEMORY_BASIC_INFORMATION mi;
  for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
    if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
        (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
      return false;
  return true;
}
std::vector<uint32_t> itemsOn(const Vehicle& v)
{
  std::vector<uint32_t> out;
  if (!game::exists(v) || !game::has(kItemsOn))
    return out;
  alignas(16) uint64_t buf[8] = {};
  vh::invoke<void>(kItemsOn, v, reinterpret_cast<Any>(buf));
  const uint64_t arr = buf[0];
  if (!readableMem(arr, 0x28))
    return out;
  const uint64_t count = reinterpret_cast<const uint64_t*>(arr)[2];
  if (count == 0 || count > 1024 || !readableMem(arr + 0x28, size_t(count) * 4))
    return out;
  const uint32_t* d = reinterpret_cast<const uint32_t*>(arr + 0x28);
  for (uint64_t i = 0; i < count; ++i)
    if (d[i])
      out.push_back(d[i]);
  return out;
}
std::vector<Look> g_looks;
// Whole cars you saved in the livery lab for a department (code = department key): every part slot,
// paint and livery layers included, so the car is rebuilt exactly.
std::vector<Look> g_saved;
std::vector<std::string> g_savedCleared; // departments whose saved cars were all deleted

// The paint slots (primary, secondary, pearlescent and the fourth paint layer). They read empty through the slot
// reader even while painted, so what's in them is found in the car's own part list.
bool isPaintSlot(uint32_t slot)
{
  return slot == 0xFDB508CBu || slot == 0x96853611u || slot == 0x5A3D8325u || slot == 0x32A87BF6u;
}

// The slot a part goes in (_GET_VEHICLE_MOD_ITEM_SLOT), remembered: a part's slot never changes. 0: unknown.
constexpr uint64_t kItemSlot = 0xAC7E989CA0303B7Aull;
uint32_t slotOf(uint32_t item)
{
  static std::vector<std::pair<uint32_t, uint32_t>> s_known;
  for (const auto& k : s_known)
    if (k.first == item)
      return k.second;
  if (!game::has(kItemSlot))
    return 0;
  const uint32_t slot = uint32_t(vh::invoke<uint64_t>(kItemSlot, uint64_t(item)));
  if (slot && slot != 0xFFFFFFFFu)
  {
    s_known.push_back({item, slot});
    return slot;
  }
  return 0;
}

// A real car's paint is read from its part list (the slot reader says the paint slots are empty), so it lands
// among the other parts, and those go on with the game's plain add: on top of the factory paint, which stays (the
// cars came out in factory pearl blue or silver), and never checked. Moved into the look's slots instead, it's
// fitted like a slot part (the old paint taken off first, then the new one) and checked, with another paint of the
// same colour tried if the car won't take it. A second paint for a slot already filled is dropped.
void paintsToSlots(Look& l)
{
  if (!game::has(kItemSlot))
    return;
  int moved = 0;
  for (size_t i = 0; i < l.extra.size();)
  {
    const uint32_t slot = slotOf(l.extra[i]);
    if (!isPaintSlot(slot))
    {
      ++i;
      continue;
    }
    if (std::none_of(l.parts.begin(), l.parts.end(), [&](const auto& p) { return p.first == slot && p.second != 0; }))
    {
      bool placed = false;
      for (auto& p : l.parts)
        if (p.first == slot)
          p.second = l.extra[i], placed = true; // the slot was listed as empty: it gets the paint
      if (!placed)
        l.parts.push_back({slot, l.extra[i]});
      ++moved;
    }
    l.extra.erase(l.extra.begin() + long(i));
  }
  if (moved)
    core::log("fleet: %d paint(s) of a %s look moved to its paint slots", moved, l.code.c_str());
}

Look parseLook(const std::string& code, const std::string& v)
{
  Look l;
  l.code = code;
  l.model = std::strtoull(v.c_str(), nullptr, 16);
  // model:slot=item,slot=item...|extra,extra...
  const size_t bar = v.find('|');
  const std::string partsText = v.substr(0, bar);
  size_t at = partsText.find(':');
  while (at != std::string::npos && at + 1 < partsText.size())
  {
    unsigned int slot = 0, item = 0;
    if (sscanf(partsText.c_str() + at + 1, "%x=%x", &slot, &item) == 2)
      l.parts.push_back({slot, item});
    at = partsText.find(',', at + 1);
  }
  if (bar != std::string::npos)
    for (size_t i = bar + 1; i + 8 <= v.size(); i += 9)
      if (const uint32_t x = uint32_t(std::strtoul(v.substr(i, 8).c_str(), nullptr, 16)))
        l.extra.push_back(x);
  paintsToSlots(l); // looks saved before paint went in its slots
  return l;
}

std::string lookText(const Look& l)
{
  std::string s = core::fmt("%016llX:", (unsigned long long)l.model);
  for (size_t i = 0; i < l.parts.size(); ++i)
    s += core::fmt("%s%08X=%08X", i ? "," : "", l.parts[i].first, l.parts[i].second);
  if (!l.extra.empty())
  {
    s += "|";
    for (size_t i = 0; i < l.extra.size(); ++i)
      s += core::fmt("%s%08X", i ? "," : "", l.extra[i]);
  }
  return s;
}
// Slots from Kerosene's part list.
constexpr uint32_t kSlotLightBar = 0x3DF45510u, kSlotSirens = 0x290F4879u, kSlotInteriorSirens = 0x89FF4ACFu,
                   kSlotSirenSound = 0x6BB95519u, kSlotLivery2 = 0x46268FEEu, kSlotEmergencyNumber = 0x0DE015EAu;
constexpr uint64_t kRemoveModItem = 0xBAF45734DD937C4Eull; // _REMOVE_MOD_ITEM_FROM_VEHICLE (VISE)
// A police look is the part in every slot of a real local police car: copied exactly onto ours.
// Presets you marked as having no working lights (slicktops): never picked again.
std::vector<uint32_t> g_noLights;
std::vector<std::pair<std::string, uint32_t>> g_lastPreset; // department -> preset of its last car
std::vector<std::string> g_forgotten;                        // looks to blank out in lpdfr.ini
// Every police livery part seen (the livery slot's item); a preset rolls one of them at random.
std::vector<uint32_t> g_liveries = {
    0x05945925, 0x0D191472, 0x0F356A32, 0x1C73557D, 0x2345C806, 0x234E1D4F, 0x339344D3, 0x45B1B20F,
    0x538BB369, 0x53AA5D6B, 0x66638BA5, 0x6C59E819, 0x785A294A, 0x793A7E44, 0x86CFFC62, 0x888559CA,
    0x926AEE6A, 0x99519785, 0x9F460E3C, 0xB0D9AA70, 0xB461449C, 0xB96B3FAB, 0xBFAA7DA1, 0xC0591FC3,
    0xC2EB1A2B, 0xC3CAC7BF, 0xCCDE16F5, 0xDA815EA1, 0xDEC09781, 0xE509D6D6, 0xF5C4D7C1};
bool g_liveriesChanged = false;
std::vector<Vehicle> g_ours; // vehicles LPDFR made: never learned from
constexpr uint64_t kAddModItem = 0xF8D9720AB9633C40ull; // _ADD_MOD_ITEM_TO_VEHICLE (VISE): (vehicle, item), nothing more

bool isOurs(const Vehicle& v)
{
  g_ours.erase(std::remove_if(g_ours.begin(), g_ours.end(), [](const Vehicle& o) { return !game::exists(o); }),
               g_ours.end());
  return std::find(g_ours.begin(), g_ours.end(), v) != g_ours.end();
}

const Look* lookFor(const std::string& code, uint64_t model)
{
  for (const Look& l : g_looks)
    if (l.code == code && l.model == model)
      return &l;
  return nullptr;
}
constexpr uint64_t kModInSlot = 0x5F92584040AFFA8Bull; // _GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE
constexpr uint32_t kLiverySlot = 0x805D8F10u;          // "Livery / Wrap" (Kerosene's part list)


uint32_t partIn(const Vehicle& v, uint32_t slot)
{
  if (!game::has(kModInSlot))
    return 0u;
  const uint32_t item = vh::invoke<uint32_t>(kModInSlot, v, slot);
  return item == 0xFFFFFFFFu ? 0u : item;
}

uint32_t liveryOf(const Vehicle& v)
{
  return partIn(v, kLiverySlot);
}

void noteLivery(uint32_t part)
{
  if (part && std::find(g_liveries.begin(), g_liveries.end(), part) == g_liveries.end())
  {
    g_liveries.push_back(part);
    g_liveriesChanged = true;
    core::log("fleet: new police livery %08X", part);
  }
}

// Puts one livery on (taking off whatever livery it has).
void setLivery(const Vehicle& v, uint32_t part)
{
  if (!game::has(kAddModItem))
    return;
  const uint32_t have = liveryOf(v);
  if (have == part)
    return;
  if (have && game::has(kRemoveModItem))
    vh::invoke<void>(kRemoveModItem, v, have);
  vh::invoke<void>(kAddModItem, v, uint64_t(part)); // (vehicle, item): the native takes two cells
}


// Fits a department's look exactly: in each look slot, whatever doesn't match is taken off and the
// learned part put on (so liveries never stack).
void fitOnce(const Vehicle& v, const std::vector<std::pair<uint32_t, uint32_t>>& parts);

// Part changes land a frame or more later: let what's pending (a preset) land first, fit, then check
// again and fit whatever didn't take.
void fitLook(const Vehicle& v, const std::vector<std::pair<uint32_t, uint32_t>>& parts)
{
  for (int i = 0; i < 4; ++i)
    WAIT(0);
  for (int pass = 0; pass < 3; ++pass)
  {
    fitOnce(v, parts);
    for (int i = 0; i < 3; ++i)
      WAIT(0);
  }
}

// Rebuilt cars are checked again for a few seconds: parts the game changed after the fit are put back.
struct Verify
{
  Vehicle v;
  std::vector<std::pair<uint32_t, uint32_t>> parts;
  double at;
  int tries;
  std::vector<std::pair<uint32_t, uint32_t>> preset; // what the preset had in those slots (0: nothing)
  uint32_t barPreset = 0;  // the preset that brought the light bar: put back if the saved look took it off
  uint64_t model = 0;
  std::vector<uint32_t> refused; // paints this car wouldn't take (another of the same colour is tried)
};
std::vector<Verify> g_verify;

// Cars waiting for their preset to finish before the saved look goes on.
struct PendingLook
{
  Vehicle v;
  std::vector<std::pair<uint32_t, uint32_t>> parts; // the saved look (none: the preset only)
  std::vector<uint32_t> extra;                      // its other parts
  std::vector<uint32_t> last;                       // the parts in those slots at the last look
  double stableSince, giveUpAt, next;
  uint64_t model = 0;
  std::vector<uint32_t> presets; // the model's police presets, to find one with a light bar
  size_t first = 0, tried = 0;   // the one tried first, and how many so far
  double appliedAt = 0;
  bool nativeOnly = false;
};
std::vector<PendingLook> g_pending;

// Cars whose parts went on with the game's add: checked again a little later (the add takes effect a few frames on),
// and what's still missing added again.
struct Recheck
{
  Vehicle v;
  std::vector<uint32_t> wanted;
  double at;
  int left;
  std::vector<uint32_t> tried; // parts given the game's add so far (twice each at most)
  int idle = 0;                // passes in a row that added nothing
};
std::vector<Recheck> g_recheck;

// A saved look going on a couple of parts a frame.
struct FitJob
{
  Vehicle v;
  std::vector<std::pair<uint32_t, uint32_t>> slots; // the look's slots, in order
  std::vector<uint32_t> extra;                      // the real car's other parts (the fit native first)
  std::vector<uint32_t> wanted;                     // everything, for the game's add afterwards
  size_t at = 0, extraAt = 0;
  Verify verify;
};
std::vector<FitJob> g_jobs;

// Per model: the police preset known to bring a light bar, and models whose saved look takes it off again.
std::vector<std::pair<uint64_t, uint32_t>> g_barPreset;
std::vector<uint64_t> g_skipSaved;

uint32_t barPresetOf(uint64_t model)
{
  for (const auto& b : g_barPreset)
    if (b.first == model)
      return b.second;
  core::Ini ini;
  ini.load(core::iniPath());
  const std::string v = ini.get(core::fmt("lightbar_preset_%016llx", (unsigned long long)model));
  const uint32_t p = v.empty() ? 0 : uint32_t(std::strtoul(v.c_str(), nullptr, 16));
  g_barPreset.push_back({model, p});
  return p;
}

void rememberBarPreset(uint64_t model, uint32_t preset)
{
  for (auto& b : g_barPreset)
    if (b.first == model)
    {
      if (b.second == preset)
        return;
      b.second = preset;
    }
  core::Ini ini;
  ini.load(core::iniPath());
  ini.set(core::fmt("lightbar_preset_%016llx", (unsigned long long)model), core::fmt("%08X", preset));
  ini.save(core::iniPath());
}

int partsOff(const Vehicle& v, const std::vector<std::pair<uint32_t, uint32_t>>& parts, std::string* which)
{
  int off = 0;
  for (const auto& pr : parts)
  {
    const uint32_t slot = pr.first, want = pr.second;
    const uint32_t have = partIn(v, slot);
    if (have != want)
    {
      ++off;
      if (which && which->size() < 300)
        *which += core::fmt("%s%08X=%08X(want %08X)", which->empty() ? "" : ",", slot, have, want);
    }
  }
  return off;
}

// What's in a slot when the slot reader says nothing (it reads 0 for the paint slots): the car's own part list,
// each part's slot asked of the game (_GET_VEHICLE_MOD_ITEM_SLOT). 0: nothing found.
uint32_t occupantOf(const Vehicle& v, uint32_t slot, uint32_t except)
{
  // Only the paint slots read empty while holding something: any other slot that reads empty is empty (asking the
  // slot of every part on the car for each one was a lot of work for nothing).
  if (!isPaintSlot(slot))
    return 0;
  if (!game::has(kItemSlot))
    return 0;
  for (uint32_t item : vparts::list(v))
    if (item != except && slotOf(item) == slot)
      return item;
  return 0;
}

void fitOnce(const Vehicle& v, const std::vector<std::pair<uint32_t, uint32_t>>& parts)
{
  if (!game::has(kAddModItem) || !game::exists(v))
    return;
  // Only the slots the look lists: every other slot keeps what it has (the preset's parts, and the light bar,
  // sirens and other parts the game's own add put on; emptying them took the police parts off again).
  for (const auto& pr : parts)
  {
    const uint32_t slot = pr.first, want = pr.second;
    uint32_t have = partIn(v, slot);
    if (have == want)
      continue;
    // The slot reads empty but won't take the part: something's in it the reader doesn't show (the preset's paint):
    // found in the car's part list and taken off first, as the mod shop does.
    if (!have && want)
      have = occupantOf(v, slot, want);
    if (have && game::has(kRemoveModItem))
      vh::invoke<void>(kRemoveModItem, v, uint64_t(have));
    if (want)
      vh::invoke<void>(kAddModItem, v, uint64_t(want)); // (vehicle, item): the native takes two cells
  }
}

double g_nextLearn = 0;
Vehicle g_preview;

// ---- Every agency's cars, as the game builds them (agencies.inc) ----
struct AgencyCar
{
  const char* dept;   // LPDFR's department key ("Vice_City_PD")
  uint64_t model;
  const char* name;
  uint32_t livery;    // its livery part (slot 805D8F10)
  uint32_t lights;    // its light set part (slot 2964C66A); 0: the configuration's own
  bool exact;         // the game's own configuration for this agency (else one of the model's, livery swapped)
  bool roofBarAdded;  // a slicktop configuration given the roof light bar
  int config;
  const uint32_t* parts;
  int count;
};
#include "agencies.inc"
constexpr uint32_t kLightSetSlot = 0x2964C66Au;

bool isVan(uint64_t model)
{
  return model == 0x0BB9FDEFC4BDE3DBull || model == 0xFDA9BEA1D416F987ull; // Police Riot, Police Blast
}

// The model's paint part closest to a colour (the game's own colour of each paint part, _GET_PURCHASABLE_PAINT_RGB,
// VISE's research): 0 when the game can't say.
constexpr uint64_t kPaintRgb = 0xCC9674C536710C5Cull;
constexpr uint32_t kPrimaryPaintSlot = 0xFDB508CBu, kSecondaryPaintSlot = 0x96853611u;
// The game's colour of a paint part; FALSE when it isn't one (or the game can't say).
bool paintRgb(uint32_t item, int* rgb)
{
  if (!game::has(kPaintRgb))
    return false;
  alignas(16) int pr[4] = {-1, 0, 0, 0}, pg[4] = {-1, 0, 0, 0}, pb[4] = {-1, 0, 0, 0};
  vh::invoke<void>(kPaintRgb, uint64_t(item), reinterpret_cast<Any>(pr), reinterpret_cast<Any>(pg), reinterpret_cast<Any>(pb));
  if (pr[0] < 0 || pr[0] > 255 || pg[0] < 0 || pg[0] > 255 || pb[0] < 0 || pb[0] > 255)
    return false;
  rgb[0] = pr[0], rgb[1] = pg[0], rgb[2] = pb[0];
  return true;
}

// Another paint of the model as close as can be to this one's colour, none of `skip` (a car that wouldn't take a
// paint gets the next one of the same colour: paints belong to kits, and a build on the model's own kit refuses
// some). 0: none within about 30 a channel.
uint32_t samePaint(uint64_t model, uint32_t item, const std::vector<uint32_t>& skip)
{
  int want[3];
  if (!paintRgb(item, want))
    return 0;
  uint32_t best = 0;
  long bestD = 3L * 30 * 30 + 1;
  for (const PaintItem& p : kPaintCandidates)
  {
    int c[3];
    if (p.model != model || p.item == item || std::find(skip.begin(), skip.end(), p.item) != skip.end() ||
        !paintRgb(p.item, c))
      continue;
    const long d = long(c[0] - want[0]) * (c[0] - want[0]) + long(c[1] - want[1]) * (c[1] - want[1]) +
                   long(c[2] - want[2]) * (c[2] - want[2]);
    if (d < bestD)
      bestD = d, best = p.item;
  }
  return best;
}

uint32_t paintNear(uint64_t model, int r, int g, int b, int* got = nullptr)
{
  if (!game::has(kPaintRgb))
    return 0;
  uint32_t best = 0;
  long bestD = 1L << 30;
  // First the paints of the model's police versions (known to fit the build), then every paint the model can wear
  // (all its kits), then, if nothing is within about 40 a channel, every police model's paints (put on with the
  // game's own add, which takes another model's part).
  for (int pass = 0; pass < 3 && (pass == 0 || bestD > 3L * 40 * 40); ++pass)
  for (const PaintItem& p : pass == 0 ? std::vector<PaintItem>(std::begin(kPaints), std::end(kPaints))
                                      : std::vector<PaintItem>(std::begin(kPaintCandidates), std::end(kPaintCandidates)))
  {
    if (pass < 2 && p.model != model)
      continue;
    alignas(16) int pr[4] = {-1, 0, 0, 0}, pg[4] = {-1, 0, 0, 0}, pb[4] = {-1, 0, 0, 0};
    vh::invoke<void>(kPaintRgb, uint64_t(p.item), reinterpret_cast<Any>(pr), reinterpret_cast<Any>(pg),
                     reinterpret_cast<Any>(pb));
    if (pr[0] < 0 || pr[0] > 255 || pg[0] < 0 || pg[0] > 255 || pb[0] < 0 || pb[0] > 255)
      continue;
    const long d = long(pr[0] - r) * (pr[0] - r) + long(pg[0] - g) * (pg[0] - g) + long(pb[0] - b) * (pb[0] - b);
    if (d < bestD)
    {
      bestD = d, best = p.item;
      if (got)
        got[0] = pr[0], got[1] = pg[0], got[2] = pb[0];
    }
  }
  return best;
}

// Paint an agency's cars are known to wear that the game data doesn't give with the livery: the Leonida Highway
// Patrol's cars are black (the tan of their black-and-tan look is in the livery itself).
struct AgencyPaint
{
  const char* dept;
  int primary[3], secondary[3];
};
const AgencyPaint kAgencyPaints[] = {
    {"Highway_Patrol", {12, 12, 12}, {12, 12, 12}},
};

// The agency's builds of this model, as looks LPDFR's builder takes (the livery and light set by slot, then every
// other part of the configuration with the game's own add). Made once and kept.
std::vector<const Look*> agencyLooks(const std::string& dept, uint64_t model)
{
  static std::vector<std::pair<const AgencyCar*, Look>> s_looks;
  if (s_looks.empty())
    for (const AgencyCar& a : kAgencyCars)
    {
      Look l;
      l.code = a.dept;
      l.model = a.model;
      l.parts.push_back({kLiverySlot, a.livery});
      if (a.lights)
        l.parts.push_back({kLightSetSlot, a.lights});
      for (int i = 0; i < a.count; ++i)
        if (a.parts[i] != a.livery && a.parts[i] != a.lights)
          l.extra.push_back(a.parts[i]);
      // Its own paint, where known: the model's closest paint parts by slot, and the template's paint left out.
      for (const AgencyPaint& ap : kAgencyPaints)
        if (std::string(ap.dept) == a.dept)
        {
          int c1[3] = {0, 0, 0}, c2[3] = {0, 0, 0};
          const uint32_t p1 = paintNear(a.model, ap.primary[0], ap.primary[1], ap.primary[2], c1);
          const uint32_t p2 = paintNear(a.model, ap.secondary[0], ap.secondary[1], ap.secondary[2], c2);
          if (p1 || p2)
          {
            l.extra.erase(std::remove_if(l.extra.begin(), l.extra.end(),
                                         [&](uint32_t x) {
                                           auto isPaint = [&](const PaintItem& pi) { return pi.model == a.model && pi.item == x; };
                                           return std::any_of(std::begin(kPaints), std::end(kPaints), isPaint) ||
                                                  std::any_of(std::begin(kPaintCandidates), std::end(kPaintCandidates), isPaint);
                                         }),
                          l.extra.end());
            if (p1)
              l.parts.push_back({kPrimaryPaintSlot, p1});
            if (p2)
              l.parts.push_back({kSecondaryPaintSlot, p2});
          }
          core::log("fleet: %s %s paint %08X (%d,%d,%d) and %08X (%d,%d,%d)", a.dept, a.name, p1, c1[0], c1[1], c1[2], p2,
                    c2[0], c2[1], c2[2]);
        }
      s_looks.push_back({&a, l});
    }
  if (const auto* unit = special::find(dept))
  {
    if (unit->row < 0) return {};
    static std::map<std::string, Look> designs;
    const auto& base = kAgencyCars[unit->row];
    if (model != base.model) return {};
    if (auto it=designs.find(dept); it!=designs.end()) return {&it->second};
    for (const auto& e : s_looks)
    {
      if (e.first != &base) continue;
      Look build=e.second;
      build.code=dept;
      paintsToSlots(build);
      auto colour = [&](uint32_t slot, const int* rgb) {
        const auto paint=paintNear(model,rgb[0],rgb[1],rgb[2]);
        if (!paint) return;
        for (auto& p : build.parts)
          if (p.first==slot) {p.second=paint;return;}
        build.parts.push_back({slot,paint});
      };
      colour(kPrimaryPaintSlot,unit->primary);
      colour(kSecondaryPaintSlot,unit->secondary);
      return {&designs.emplace(dept,std::move(build)).first->second};
    }
    return {};
  }
  std::vector<const Look*> out;
  for (const auto& e : s_looks)
    if (dept == e.first->dept && model == e.first->model)
      out.push_back(&e.second);
  return out;
}

DeptChoice& choiceFor(const std::string& code)
{
  for (auto& c : g_choices)
    if (c.first == code)
      return c.second;
  g_choices.push_back({code, DeptChoice{}});
  return g_choices.back().second;
}

uint64_t learned(const std::string& code)
{
  for (const auto& l : g_learned)
    if (l.first == code)
      return l.second;
  return 0;
}
}

// More police models (preset hashes from Kerosene's vehicles.txt).
const Model kMontagne = {0xAB8A9425D879B1C4ull, {0xB6213FB3u}, "Police Montagne"};
const Model kLowline = {0xE72C86983FEF4C16ull,
                        {0x25A217E7u, 0xFEB8CA15u, 0xF8C7DE61u, 0xA8CE1EF9u, 0x8FAD92A8u, 0xAA183385u},
                        "Police Lowline"};
const Model kBison = {0x090032E09079F6FEull, {0x272B583Fu, 0x916E4C03u}, "Police Bison 1800"};
const Model kLandstalker = {0x0969E976D376E60Bull, {0x82D4A58Cu}, "Police Landstalker"};
const Model kGauntlet = {0x1E4C5B339626C217ull, {0x087D0BC4u, 0x829DF565u}, "Police Gauntlet"};

std::vector<Model> choices()
{
  std::vector<Model> m = cruisers(false);
  for (const Model& x : {kMontagne, kLowline, kBison, kLandstalker, kGauntlet})
    m.push_back(x);
  m.push_back(riotVan());
  m.push_back(towTruck());
  return m;
}

// The models each agency drives, from the LCPDFR "VI BOLO" community database of in-game screenshots
// (lcpdfr.com/vi-bolo/vehicles). The livery is learned from their cars on the street.
std::vector<Model> agencyModelsOld(const std::string& key);

// The models an agency drives: from the game's own police configurations (agencies.inc), the exact ones first,
// vans (Riot, Blast) last and only if it has nothing else; else the LCPDFR "VI BOLO" rows below.
std::vector<Model> agencyModels(const std::string& key)
{
  if (const auto* unit = special::find(key))
  {
    if (unit->row < 0) return {Model{unit->model,{unit->preset},unit->label}};
    const auto& a=kAgencyCars[unit->row];
    return {Model{a.model,{},a.name}};
  }
  std::vector<Model> out, vans;
  const std::vector<Model> all = choices();
  for (int pass = 0; pass < 2; ++pass)
    for (const AgencyCar& a : kAgencyCars)
    {
      if (key != a.dept || a.exact != (pass == 0))
        continue;
      std::vector<Model>& to = isVan(a.model) ? vans : out;
      if (std::any_of(to.begin(), to.end(), [&](const Model& m) { return m.key == a.model; }))
        continue;
      for (const Model& m : all)
        if (m.key == a.model)
          to.push_back(m);
      if (std::none_of(all.begin(), all.end(), [&](const Model& m) { return m.key == a.model; }))
        to.push_back(Model{a.model, {}, a.name});
    }
  if (out.empty())
    out = vans;
  if (out.empty())
    out = agencyModelsOld(key);
  return out;
}

std::vector<Model> agencyModelsOld(const std::string& key)
{
  const std::vector<Model> all = cruisers(false);
  const Model& stanier = all[0];
  const Model& buffalo = all[1];
  const Model& granger = all[3];
  struct Row
  {
    const char* key;
    std::vector<Model> models;
  };
  const std::vector<Row> rows = {
      {"Vice_City_PD", {stanier, buffalo, kLowline, kMontagne}},
      {"Vice_Beach_PD", {buffalo, kBison}},
      {"Hamlet_PD", {stanier, granger}},
      {"Capri_PD", {buffalo, kLandstalker}},
      {"Belville_PD", {buffalo, kLandstalker}},
      {"Leonard_Co__Sheriff", {stanier, kMontagne, kLowline}},
      {"Kelly_Co__Sheriff", {kMontagne, kBison}},
      {"Mariana_Co__Sheriff", {granger, kLowline}},
      {"Lummox_Co__Sheriff", {stanier, granger}},
      {"Port_Gellhorn_PD", {stanier, kBison}},
      {"Ambrosia_PD", {kLowline, kBison}},
  };
  for (const Row& r : rows)
    if (key == r.key)
      return r.models;
  return {};
}

void load(const core::Ini& ini)
{
  g_choices.clear();
  g_learned.clear();
  g_looks.clear();
  g_saved.clear();
  g_noLights.clear();
  {
    const std::string v = ini.get("slicktop_presets");
    for (size_t at = 0; at < v.size();)
    {
      g_noLights.push_back(uint32_t(std::strtoul(v.c_str() + at, nullptr, 16)));
      const size_t comma = v.find(',', at);
      if (comma == std::string::npos)
        break;
      at = comma + 1;
    }
  }
  for (const auto& kv : ini.kv)
  {
    if (kv.first.rfind("dept_car_", 0) == 0)
    {
      DeptChoice c;
      sscanf(kv.second.c_str(), "%d:%d", &c.model, &c.livery);
      g_choices.push_back({kv.first.substr(9), c});
    }
    else if (kv.first.rfind("dept_model_", 0) == 0)
      g_learned.push_back({kv.first.substr(11), std::strtoull(kv.second.c_str(), nullptr, 16)});
    else if (kv.first.rfind("livpart_", 0) == 0 || kv.first.rfind("livery_", 0) == 0)
      noteLivery(uint32_t(std::strtoul(kv.first.c_str() + kv.first.size() - 8, nullptr, 16)));
    else if (kv.first.rfind("saved_cars_", 0) == 0)
    {
      // Once: the Highway Patrol's saved cars are dropped (a real LHP car copied without its paint, and old livery
      // lab rolls, made every LHP car come out in factory pearl blue). Its own builds are used instead.
      if (kv.first == "saved_cars_Highway_Patrol" && ini.geti("lhp_saved_dropped", 0) == 0)
      {
        g_savedCleared.push_back("Highway_Patrol");
        core::log("fleet: the Highway Patrol's saved cars dropped (once): its own builds are used");
        continue;
      }
      size_t from = 0;
      while (from < kv.second.size())
      {
        size_t to = kv.second.find(';', from);
        if (to == std::string::npos)
          to = kv.second.size();
        const Look l = parseLook(kv.first.substr(11), kv.second.substr(from, to - from));
        if (l.model && !l.parts.empty())
          g_saved.push_back(l);
        from = to + 1;
      }
    }
    else if (kv.first == "police_liveries")
      for (size_t i = 0; i + 8 <= kv.second.size(); i += 9)
        noteLivery(uint32_t(std::strtoul(kv.second.substr(i, 8).c_str(), nullptr, 16)));
    else if (kv.first.rfind("dept_look_", 0) == 0)
    {
      // model:slot=item,slot=item...
      Look l;
      l.code = kv.first.substr(10);
      const std::string& v = kv.second;
      l.model = std::strtoull(v.c_str(), nullptr, 16);
      size_t at = v.find(':');
      while (at != std::string::npos && at + 1 < v.size())
      {
        unsigned int slot = 0, item = 0;
        if (sscanf(v.c_str() + at + 1, "%x=%x", &slot, &item) == 2)
          l.parts.push_back({slot, item});
        at = v.find(',', at + 1);
      }
      if (l.model)
        g_looks.push_back(l);
    }
  }
}

void save(core::Ini& ini)
{
  ini.seti("lhp_saved_dropped", 1);
  {
    std::vector<std::string> codes;
    for (const Look& l : g_saved)
      if (std::find(codes.begin(), codes.end(), l.code) == codes.end())
        codes.push_back(l.code);
    for (const std::string& c : g_savedCleared)
      if (std::find(codes.begin(), codes.end(), c) == codes.end())
        ini.set("saved_cars_" + c, "");
    for (const std::string& c : codes)
    {
      std::string all;
      for (const Look& l : g_saved)
        if (l.code == c)
          all += (all.empty() ? "" : ";") + lookText(l);
      ini.set("saved_cars_" + c, all);
    }
  }
  for (const auto& c : g_choices)
    ini.set("dept_car_" + c.first, core::fmt("%d:%d", c.second.model, c.second.livery));
  for (const auto& l : g_learned)
    ini.set("dept_model_" + l.first, core::fmt("%016llX", (unsigned long long)l.second));
  {
    std::string v;
    for (uint32_t p : g_noLights)
      v += core::fmt("%s%08X", v.empty() ? "" : ",", p);
    ini.set("slicktop_presets", v);
  }
  if (g_liveriesChanged)
  {
    std::string all;
    for (uint32_t part : g_liveries)
      all += core::fmt("%s%08X", all.empty() ? "" : ",", part);
    ini.set("police_liveries", all);
  }
  for (const std::string& code : g_forgotten)
    ini.set("dept_look_" + code, "");
  g_forgotten.clear();
  for (const Look& l : g_looks)
  {
    std::string v = core::fmt("%016llX:", (unsigned long long)l.model);
    for (size_t i = 0; i < l.parts.size(); ++i)
      v += core::fmt("%s%08X=%08X", i ? "," : "", l.parts[i].first, l.parts[i].second);
    ini.set("dept_look_" + l.code, v);
  }
}

namespace
{
// The agency of a police officer by their uniform (ped model s_m_x_<code>_policeambient_00 / s_f_x_...).
std::string uniformCode(uint64_t pedModel)
{
  static std::vector<std::pair<uint64_t, std::string>> table;
  if (table.empty())
    for (const std::string& m : duty::policeModels())
      table.push_back({game::modelKey(m.c_str()), m.substr(6, 2)}); // s_m_x_<code>_...
  for (const auto& t : table)
    if (t.first == pedModel)
      return t.second;
  return std::string();
}
}

void learnTick(double now, const std::string&)
{
  if (now < g_nextLearn)
    return;
  g_nextLearn = now + 6.0;
  const std::vector<Model> known = choices();
  for (const Vehicle& v : game::nearbyVehicles(160.f, 32))
  {
    const Ped d = game::driverOf(v);
    if (!game::exists(d) || !game::isCop(d) || game::isPlayer(d) || game::claimed(d) || isOurs(v))
      continue;
    // Whose car it is: the driver's uniform says which agency (a car passing through another
    // agency's area is still learned for its own).
    const std::string uc = uniformCode(game::model(d));
    if (uc.empty())
      continue;
    const std::string code = "uniform_" + uc;
    noteLivery(liveryOf(v));
    const uint64_t m = game::model(v);
    for (const Model& k : known)
    {
      if (k.key != m)
        continue;
      if (learned(code) != m)
      {
        bool found = false;
        for (auto& l : g_learned)
          if (l.first == code)
            l.second = m, found = true;
        if (!found)
          g_learned.push_back({code, m});
        core::log("fleet: the %s police drive the %s", code.c_str(), k.name);
      }
      // And their police look: the parts in the livery and emergency slots of their cars.
      if ((!lookFor(code, m) || lookFor(code, m)->parts.size() < 8) && game::distTo(v) < 120.f)
      {
        Look l;
        l.code = code;
        l.model = m;
        for (uint32_t slot : kAllSlots)
          if (const uint32_t item = partIn(v, slot))
            l.parts.push_back({slot, item});
        // Only when it's new or has more parts than the one kept (a car with few parts in those slots would
        // otherwise be "learned" again every few seconds, with a notice each time).
        const Look* had = lookFor(code, m);
        if (!l.parts.empty() && (!had || l.parts.size() > had->parts.size()))
        {
          g_looks.erase(std::remove_if(g_looks.begin(), g_looks.end(),
                                       [&](const Look& o) { return o.code == code && o.model == m; }),
                        g_looks.end());
          g_looks.push_back(l);
          core::log("fleet: the %s %s look: %d part(s), livery %08X", code.c_str(), k.name, int(l.parts.size()),
                    partIn(v, kLiverySlot));
          core::notify("LPDFR learned this department's patrol car livery.");
        }
      }
      return;
    }
  }
}

std::vector<Model> forDepartment(const std::string& code, const std::string& uniform, bool sheriff)
{
  std::vector<Model> out;
  const std::vector<Model> all = choices();
  const DeptChoice c = choiceFor(code);
  auto withLivery = [&](Model m) {
    // Presets marked as slicktops are left out (unless that's all there is).
    std::vector<uint32_t> lit;
    for (uint32_t p : m.presets)
      if (std::find(g_noLights.begin(), g_noLights.end(), p) == g_noLights.end())
        lit.push_back(p);
    if (!lit.empty())
      m.presets = lit;
    if (!m.presets.empty())
    {
      const size_t i = c.livery > 0 ? size_t(c.livery - 1) % m.presets.size()
                                    : std::hash<std::string>{}(code) % m.presets.size();
      m.presets = {m.presets[i]};
    }
    return m;
  };
  // Cars you saved for this department in the livery lab come first (in a random order, so units use
  // all of them); a model you picked yourself goes first only if it's one of them, or none are saved.
  std::vector<Model> saved;
  for (const Look& l : g_saved)
    if (l.code == code)
      for (const Model& m : all)
        if (m.key == l.model && std::none_of(saved.begin(), saved.end(), [&](const Model& x) { return x.key == m.key; }))
          saved.push_back(withLivery(m));
  if (!saved.empty())
    std::rotate(saved.begin(), saved.begin() + long(size_t(std::rand()) % saved.size()), saved.end());
  if (c.model > 0 && size_t(c.model - 1) < all.size())
  {
    const Model& chosen = all[size_t(c.model - 1)];
    if (saved.empty() || std::any_of(saved.begin(), saved.end(), [&](const Model& x) { return x.key == chosen.key; }))
      out.push_back(withLivery(chosen));
  }
  for (const Model& m : saved)
    out.push_back(m);
  // What the agency drives (the game's own builds of its cars), then a car whose look was learned from officers
  // in their uniform, then any cruiser. (An agency whose builds are known never gets a learned car first: the
  // Highway Patrol once got a Vice City Lowline that way.)
  for (const Model& m : agencyModels(code))
    out.push_back(withLivery(m));
  if (!agencyKnown(code))
    for (const Look& l : g_looks)
      if (l.code == "uniform_" + uniform)
        for (const Model& m : all)
          if (m.key == l.model)
            out.push_back(withLivery(m));
  for (const Model& m : cruisers(sheriff))
    out.push_back(withLivery(m));
  return out;
}

int& chosenModel(const std::string& code)
{
  return choiceFor(code).model;
}

int& chosenLivery(const std::string& code)
{
  return choiceFor(code).livery;
}

std::string learnedName(const std::string& uniform)
{
  uint64_t seen = 0;
  for (const Look& l : g_looks)
    if (l.code == "uniform_" + uniform)
      seen = l.model;
  for (const Model& m : choices())
    if (m.key == seen)
      return m.name;
  return "not seen yet";
}

bool markNoLights(const std::string& code)
{
  for (const auto& lp : g_lastPreset)
    if (lp.first == code)
    {
      if (std::find(g_noLights.begin(), g_noLights.end(), lp.second) == g_noLights.end())
        g_noLights.push_back(lp.second);
      core::log("fleet: preset %08X marked as having no lights", lp.second);
      return true;
    }
  return false;
}

void forgetLook(const std::string& uniform)
{
  const std::string code = "uniform_" + uniform;
  g_forgotten.push_back(code);
  g_looks.erase(std::remove_if(g_looks.begin(), g_looks.end(), [&](const Look& l) { return l.code == code; }),
                g_looks.end());
}

namespace
{
Look snapshot(const Vehicle& v, const std::string& code)
{
  Look l;
  l.code = code;
  l.model = game::model(v);
  for (uint32_t slot : kAllSlots)
    if (const uint32_t item = partIn(v, slot))
      l.parts.push_back({slot, item});
  std::vector<uint32_t> all = itemsOn(v);
  for (uint32_t item : vparts::list(v))
    if (std::find(all.begin(), all.end(), item) == all.end())
      all.push_back(item);
  for (uint32_t item : all)
    if (std::none_of(l.parts.begin(), l.parts.end(), [&](const auto& p) { return p.second == item; }))
      l.extra.push_back(item);
  paintsToSlots(l); // its paint is in the part list, not the slot reader
  vparts::learnFrom(v);
  return l;
}

const char* modelName(uint64_t key)
{
  for (const Model& m : choices())
    if (m.key == key)
      return m.name;
  return "car";
}

void showAhead(uint64_t model, const std::string& rollKey)
{
  clearPreview();
  Model m{};
  for (const Model& c : choices())
    if (c.key == model)
      m = c;
  if (!m.key)
    return;
  const Vector3 at = game::offset(game::me(), 0.f, 7.f, 0.f);
  g_preview = spawnVehicle({m}, at, game::heading(game::me()) + 90.f, rollKey);
  if (game::exists(g_preview))
  {
    game::keep(g_preview);
    lightsOnly(g_preview);
  }
}
}

const Look* savedAt(const std::string& dept, int i);

std::vector<int> paintNumbers()
{
  std::vector<int> out;
  if (!game::exists(g_preview))
    return out;
  const uint64_t m = game::model(g_preview);
  for (const PaintItem& p : kPaints)
    if (p.model == m && std::find(out.begin(), out.end(), int(p.number)) == out.end())
      out.push_back(p.number);
  std::sort(out.begin(), out.end());
  return out;
}

void labPaint(int number)
{
  if (!game::exists(g_preview) || !game::has(kAddModItem))
    return;
  const uint64_t m = game::model(g_preview);
  constexpr uint32_t kPrimary = 0xFDB508CBu, kSecondary = 0x96853611u;
  for (uint32_t slot : {kPrimary, kSecondary})
    if (const uint32_t have = partIn(g_preview, slot))
      if (game::has(kRemoveModItem))
        vh::invoke<void>(kRemoveModItem, g_preview, have);
  for (int i = 0; i < 2; ++i)
    WAIT(0);
  for (const PaintItem& p : kPaints)
    if (p.model == m && p.number == number)
      vh::invoke<void>(kAddModItem, g_preview, uint64_t(p.item)); // (vehicle, item): the native takes two cells
  for (int i = 0; i < 3; ++i)
    WAIT(0);
  core::log("livery lab: paint %d -> primary %08X, secondary %08X", number, partIn(g_preview, kPrimary),
            partIn(g_preview, kSecondary));
}

bool labUpdateSaved(const std::string& dept, int i)
{
  const Look* l = savedAt(dept, i);
  if (!l || !game::exists(g_preview))
  {
    core::notify("Show the saved car first.");
    return false;
  }
  Look& target = g_saved[size_t(l - g_saved.data())];
  if (game::model(g_preview) != target.model)
  {
    core::notify("The car in front of you is a different model.");
    return false;
  }
  target = snapshot(g_preview, dept);
  core::log("livery lab: updated saved car %d for %s: %s", i + 1, dept.c_str(), lookText(target).c_str());
  return true;
}

void labRandom(int model)
{
  const std::vector<Model> all = choices();
  if (model < 0 || size_t(model) >= all.size())
    return;
  if (game::inVehicle(game::me()))
    return core::notify("Get out of your vehicle to see the cars.");
  // A random preset (and whatever the game rolls with it).
  showAhead(all[size_t(model)].key, core::fmt("lab%u", unsigned(std::rand())));
}

bool labSave(const std::string& dept)
{
  if (!game::exists(g_preview))
  {
    core::notify("Show a car first.");
    return false;
  }
  g_saved.push_back(snapshot(g_preview, dept));
  core::log("livery lab: saved for %s: %s", dept.c_str(), lookText(g_saved.back()).c_str());
  return true;
}

bool labCopyNearest(const std::string& dept)
{
  Vehicle best;
  float bestD = 30.f;
  for (const Vehicle& v : game::nearbyVehicles(30.f, 32))
  {
    if (v == g_preview || (game::inVehicle(game::me()) && game::vehicleOf(game::me()) == v))
      continue;
    bool police = false;
    for (const Model& m : choices())
      police = police || m.key == game::model(v);
    const float d = game::distTo(v);
    if (police && d < bestD)
      best = v, bestD = d;
  }
  if (!game::exists(best))
  {
    core::notify("No police car within 30 m.");
    return false;
  }
  g_saved.push_back(snapshot(best, dept));
  core::log("livery lab: copied a %s for %s: %s", modelName(g_saved.back().model), dept.c_str(),
            lookText(g_saved.back()).c_str());
  return true;
}

// While you're on duty, what backup is built from stays loaded: the department's car model, the crew's models and
// the assets of every part of the saved police car (light bar, sirens, livery...). Built from nothing at the moment
// you call, the game streamed all of it in at once and hitched.
void prewarm(double now)
{
  static double s_nextModels = 0, s_nextParts = 0;
  static std::vector<uint32_t> s_queue;
  static std::vector<uint64_t> s_held;
  constexpr uint64_t kPreloadItem = 0x813BB26FB97959B2ull; // _PRELOAD_MOD_ITEM_ASSET(item)
  if (!duty::on())
  {
    for (uint64_t k : s_held)
      game::releaseModel(k);
    s_held.clear();
    s_queue.clear();
    s_nextModels = s_nextParts = 0;
    return;
  }
  const std::string key = duty::departmentKey(), code = duty::departmentCode();
  if (now >= s_nextModels)
  {
    s_nextModels = now + 5.0;
    std::vector<uint64_t> want;
    const std::vector<Model> cars = forDepartment(key, code, duty::department().find("Sheriff") != std::string::npos);
    if (!cars.empty())
      want.push_back(cars.front().key);
    for (const Look& l : g_saved)
      if (l.code == key && std::find(want.begin(), want.end(), l.model) == want.end())
        want.push_back(l.model);
    for (bool female : {false, true})
      for (const std::string& n : duty::streetOfficers(code, female))
      {
        const uint64_t k = game::modelKey(n.c_str());
        if (k && std::find(want.begin(), want.end(), k) == want.end())
          want.push_back(k);
      }
    for (uint64_t k : want)
    {
      game::requestModel(k);
      if (std::find(s_held.begin(), s_held.end(), k) == s_held.end())
        s_held.push_back(k);
    }
  }
  // The parts' assets: queued once a minute, four a frame.
  if (now >= s_nextParts && s_queue.empty() && game::has(kPreloadItem))
  {
    s_nextParts = now + 60.0;
    for (const Look& l : g_saved)
      if (l.code == key)
      {
        for (const auto& sp : l.parts)
          if (sp.second)
            s_queue.push_back(sp.second);
        for (uint32_t x : l.extra)
          s_queue.push_back(x);
      }
    for (uint32_t x : {0x4FD248B1u, 0xE98F6CA0u, 0xECEABCD5u, 0x8B99F1D5u})
      s_queue.push_back(x);
  }
  for (int n = 0; n < 4 && !s_queue.empty(); ++n)
  {
    vh::invoke<void>(kPreloadItem, uint64_t(s_queue.back()));
    s_queue.pop_back();
  }
}

namespace
{
struct HiddenBuild
{
  Vehicle v;
  double since, until;
  std::vector<Ped> crew; // people seated in it while hidden (hidden with it, or they'd sit in thin air)
};
std::vector<HiddenBuild> g_hidden;

void reveal(HiddenBuild& h)
{
  ENTITY::SET_ENTITY_VISIBLE(h.v, TRUE);
  ENTITY::SET_ENTITY_COLLISION(h.v, TRUE, TRUE, FALSE);
  ENTITY::FREEZE_ENTITY_POSITION(h.v, FALSE);
  for (const Ped& p : h.crew)
    if (game::exists(p))
      ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
}

// Whoever is in the car's seats now (driver and three passengers) is hidden with it.
void hideCrew(HiddenBuild& h)
{
  for (int seat = -1; seat <= 2; ++seat)
  {
    const Ped p = VEHICLE::GET_PED_IN_VEHICLE_SEAT(h.v, seat);
    if (!game::exists(p) || std::find(h.crew.begin(), h.crew.end(), p) != h.crew.end())
      continue;
    ENTITY::SET_ENTITY_VISIBLE(p, FALSE);
    h.crew.push_back(p);
  }
}

bool stillBuilding(const Vehicle& v)
{
  return std::any_of(g_pending.begin(), g_pending.end(), [&](const PendingLook& p) { return p.v == v; }) ||
         std::any_of(g_jobs.begin(), g_jobs.end(), [&](const FitJob& j) { return j.v == v; }) ||
         std::any_of(g_recheck.begin(), g_recheck.end(), [&](const Recheck& r) { return r.v == v; });
}
} // namespace

bool madeHere(const Vehicle& v)
{
  return game::exists(v) && isOurs(v);
}

bool building(const Vehicle& v)
{
  // Verification may still change the car's equipment after the fitting
  // queue drains. Wait for those retries before putting a unit in motion.
  return stillBuilding(v) || std::any_of(g_verify.begin(),g_verify.end(),[&](const Verify& c){return c.v==v;});
}

void holdUntilBuilt(const Vehicle& v)
{
  if (!game::exists(v) || held(v))
    return;
  ENTITY::SET_ENTITY_VISIBLE(v, FALSE);
  ENTITY::SET_ENTITY_COLLISION(v, FALSE, FALSE, FALSE);
  ENTITY::FREEZE_ENTITY_POSITION(v, TRUE);
  const double now = core::now();
  g_hidden.push_back({v, now, now + 20.0, {}});
}

void buildHidden(const Vehicle& v)
{
  holdUntilBuilt(v);
}

bool held(const Vehicle& v)
{
  return std::any_of(g_hidden.begin(), g_hidden.end(), [&](const HiddenBuild& h) { return h.v == v; });
}

void upkeep(double now)
{
  for (size_t i = 0; i < g_hidden.size();)
  {
    HiddenBuild& h = g_hidden[i];
    if (!game::exists(h.v))
    {
      g_hidden.erase(g_hidden.begin() + long(i));
      continue;
    }
    hideCrew(h); // a crew seated after the car was made
    if ((now - h.since > 0.5 && !stillBuilding(h.v)) || now >= h.until)
    {
      reveal(h);
      core::log("fleet: a car built out of sight is ready after %.1f s", now - h.since);
      g_hidden.erase(g_hidden.begin() + long(i));
      continue;
    }
    ++i;
  }
  double t = core::now();
  // Each step timed: over 50 ms, it's named in the log (a hitch hunt).
  auto lap = [&](const char* what) {
    const double n = core::now(), ms = (n - t) * 1000.0;
    if (ms > 50.0)
      core::log("fleet: %s took %.0f ms", what, ms);
    t = n;
  };
  prewarm(now);
  lap("prewarm");
  // Saved looks going on: one part change every 60 ms at most (each one costs the game a rebuild of the car in its
  // next frame; two a frame still slowed it down for seconds).
  static double s_nextChange = 0;
  if (!g_jobs.empty() && now >= s_nextChange)
  {
    s_nextChange = now + 0.06;
    FitJob& j = g_jobs.front();
    int budget = 1;
    if (!game::exists(j.v))
      g_jobs.erase(g_jobs.begin());
    else
    {
      int slotsLooked = 0;
      while (budget > 0 && slotsLooked < 8 && j.at < j.slots.size())
      {
        const uint32_t slot = j.slots[j.at].first, want = j.slots[j.at].second;
        ++j.at;
        ++slotsLooked;
        uint32_t have = partIn(j.v, slot);
        if (have == want)
          continue;
        if (!have && want)
          have = occupantOf(j.v, slot, want);
        const double t0 = core::now();
        if (have && game::has(kRemoveModItem))
          vh::invoke<void>(kRemoveModItem, j.v, uint64_t(have));
        // The game's own add first (a preset's way, no wait on the part's model); the fit native only if it can't.
        const bool paint = isPaintSlot(slot);
        if (want && (paint || !vparts::add(j.v, want)))
          vh::invoke<void>(kAddModItem, j.v, uint64_t(want)); // (vehicle, item): the native takes two cells
        const double took = (core::now() - t0) * 1000.0;
        if (took > 80.0)
          core::log("fleet: slot %08X part %08X took %.0f ms", slot, want, took);
        --budget;
      }
      // What's on the car: read once a frame from its own part list (asking the game "is this one installed?" for each
      // of 122 parts walked its list every time and froze the game for seconds), and 40 looked at a frame at most.
      std::vector<uint32_t> onCar;
      if (j.at >= j.slots.size() && j.extraAt < j.extra.size())
        onCar = vparts::list(j.v);
      int looked = 0;
      while (budget > 0 && looked < 40 && j.at >= j.slots.size() && j.extraAt < j.extra.size())
      {
        const uint32_t x = j.extra[j.extraAt++];
        ++looked;
        if (std::find(onCar.begin(), onCar.end(), x) != onCar.end())
          continue;
        const double t0 = core::now();
        if (!vparts::add(j.v, x))
          vh::invoke<void>(kAddModItem, j.v, uint64_t(x));
        const double took = (core::now() - t0) * 1000.0;
        if (took > 80.0)
          core::log("fleet: part %08X took %.0f ms", x, took);
        --budget;
      }
      if (j.at >= j.slots.size() && j.extraAt >= j.extra.size())
      {
        core::log("fleet: the saved look is on (%d slots, %d other parts); the game's add next", int(j.slots.size()),
                  int(j.extra.size()));
        g_recheck.push_back({j.v, j.wanted, now + 0.1, 160});
        j.verify.at = now + 1.0;
        g_verify.push_back(j.verify);
        g_jobs.erase(g_jobs.begin());
      }
    }
  }
  lap("the saved look's step");
  // One car at a time (two cars taking parts at once crashed the game, in its own code): only the first.
  for (size_t i = 0; i < g_recheck.size() && i < 1;)
  {
    Recheck& r = g_recheck[i];
    if (!game::exists(r.v))
    {
      g_recheck.erase(g_recheck.begin() + long(i));
      continue;
    }
    if (now < r.at)
    {
      ++i;
      continue;
    }
    // The real car's other parts and the siren parts, six every few frames (all at once, the game hitched).
    if (!vparts::ready())
    {
      r.at = now + 0.25; // the catalog index is still being read
      ++i;
      continue;
    }
    std::string missing;
    int added = 0;
    const int n = vparts::complete(r.v, r.wanted, true, 1, &missing, &r.tried, &added);
    r.idle = added ? 0 : r.idle + 1;
    if (n <= 0 || --r.left <= 0 || r.idle >= 3)
    {
      core::log("fleet: parts done (%d pass(es) left); light bar %d%s%s", r.left, elights::lightBar(r.v),
                n > 0 ? "; still missing:" : "", n > 0 ? missing.c_str() : "");
      g_recheck.erase(g_recheck.begin() + long(i));
      continue;
    }
    r.at = now + 0.08;
    ++i;
  }

  lap("the game's add step");
  // Presets finishing: when the parts haven't changed for 3/4 s (or after 6 s), the saved look goes on.
  for (size_t i = 0; i < g_pending.size();)
  {
    PendingLook& pl = g_pending[i];
    if (!game::exists(pl.v))
    {
      g_pending.erase(g_pending.begin() + long(i));
      continue;
    }
    if (now < pl.next)
    {
      ++i;
      continue;
    }
    pl.next = now + 0.25;
    std::vector<uint32_t> cur;
    cur.reserve(pl.parts.size());
    for (const auto& sp : pl.parts)
      cur.push_back(partIn(pl.v, sp.first));
    if (cur != pl.last)
    {
      pl.last = cur;
      pl.stableSince = now;
    }
    if (now - pl.stableSince < 0.75 && now < pl.giveUpAt)
    {
      ++i;
      continue;
    }
    // Another car still taking its parts: this one waits its turn (one at a time).
    if (!g_jobs.empty() || !g_recheck.empty())
    {
      pl.giveUpAt = std::max(pl.giveUpAt, now + 1.0);
      ++i;
      continue;
    }
    // A light bar? The light set is built as the preset's parts go on: give it 3 s, then try the next preset.
    const int bar = elights::lightBar(pl.v);
    const uint32_t current = pl.presets.empty() ? 0 : pl.presets[(pl.first + pl.tried - 1) % pl.presets.size()];
    if (bar == 0 && now - pl.appliedAt < 3.0)
    {
      ++i;
      continue;
    }
    if (bar == 0 && pl.tried < pl.presets.size())
    {
      const uint32_t next = pl.presets[(pl.first + pl.tried) % pl.presets.size()];
      core::log("fleet: preset %08X has no light bar; trying %08X", current, next);
      game::applyPreset(pl.v, next);
      ++pl.tried;
      pl.appliedAt = now;
      pl.stableSince = now;
      pl.giveUpAt = now + 6.0;
      if (pl.nativeOnly)
        pl.next = now + 4.0;
      pl.last.clear();
      ++i;
      continue;
    }
    if (bar == 1 && current)
      rememberBarPreset(pl.model, current);
    else if (bar == 0 && !pl.presets.empty())
      core::log("fleet: none of this model's %d police presets brought a light bar", int(pl.presets.size()));
    if (pl.parts.empty())
    {
      if (pl.nativeOnly)
      {
        core::log("fleet: native kit %08X light bar %d, no manual parts added", current, bar);
        g_pending.erase(g_pending.begin() + long(i));
        continue;
      }
      // A police car on its preset only: the siren parts (lights and sound) all the same.
      g_recheck.push_back({pl.v, {}, now, 60});
      g_pending.erase(g_pending.begin() + long(i));
      continue;
    }
    // Only the saved look's parts go on: a slot that was empty on the car you drove doesn't empty the preset's
    // (the preset's light bar and siren parts sit in slots the saved car may not have used).
    std::vector<std::pair<uint32_t, uint32_t>> preset, fit;
    int kept = 0;
    for (size_t k = 0; k < pl.parts.size(); ++k)
    {
      preset.push_back({pl.parts[k].first, cur[k]});
      if (pl.parts[k].second != 0)
        fit.push_back(pl.parts[k]);
      else if (cur[k] != 0)
        ++kept;
    }
    // Put on a couple of parts a frame (FitJob): each part change makes the game rebuild part of the car in its own
    // frame, and the whole look at once (some 70 changes) slowed the game to a crawl for seconds. The car is out of
    // sight, 100 m off, while it happens. Then the real car's other parts, then the game's add for whatever's left.
    {
      FitJob job;
      job.v = pl.v;
      job.slots = fit;
      job.extra = pl.extra;
      for (const auto& sp : pl.parts)
        if (sp.second)
          job.wanted.push_back(sp.second);
      for (uint32_t x : pl.extra)
        job.wanted.push_back(x);
      job.verify = {pl.v, fit, 0.0, 2, preset, bar == 1 ? current : 0u, pl.model};
      g_jobs.push_back(job);
    }
    core::log("fleet: preset on after %.1f s; the saved look fitted (%d of the preset's parts kept where the saved car had none)",
              now - (pl.giveUpAt - 6.0), kept);
    g_pending.erase(g_pending.begin() + long(i));
  }

  lap("the pending looks");
  for (size_t i = 0; i < g_verify.size() && g_jobs.empty() && g_recheck.empty();)
  {
    Verify& c = g_verify[i];
    if (!game::exists(c.v))
    {
      g_verify.erase(g_verify.begin() + long(i));
      continue;
    }
    if (now < c.at)
    {
      ++i;
      continue;
    }
    std::string which;
    const int off = partsOff(c.v, c.parts, &which);
    // The saved look took the preset's light bar off: the preset goes back on, and this model's saved look is
    // left off its cars from now on (the bar matters more than the exact look).
    if (c.barPreset && elights::lightBar(c.v) == 0)
    {
      core::log("fleet: the saved look took the light bar off: preset %08X put back; saved looks for this model are "
                "skipped from now on",
                c.barPreset);
      game::applyPreset(c.v, c.barPreset);
      if (std::find(g_skipSaved.begin(), g_skipSaved.end(), c.model) == g_skipSaved.end())
        g_skipSaved.push_back(c.model);
      g_verify.erase(g_verify.begin() + long(i));
      continue;
    }
    if (off == 0)
    {
      g_verify.erase(g_verify.begin() + long(i));
      continue;
    }
    if (--c.tries <= 0)
    {
      core::log("fleet: a rebuilt car still has %d part(s) unlike the saved one: %s", off, which.c_str());
      g_verify.erase(g_verify.begin() + long(i));
      continue;
    }
    // A part the game won't take on this car (the slot is left empty): the preset's own part goes back in that
    // slot instead (a police light bar is better than none), and that slot isn't fitted again.
    for (size_t k = 0; k < c.parts.size();)
    {
      const uint32_t slot = c.parts[k].first;
      auto ps = std::find_if(c.preset.begin(), c.preset.end(), [&](const auto& p) { return p.first == slot; });
      const bool paintSlot = isPaintSlot(slot);
      // A paint slot reads empty even while holding its paint: whether the paint took is read from the car's own
      // list of its parts (taking every "empty" reading for a refusal swapped a black that had taken for one that
      // didn't, and the car showed its factory silver).
      if (paintSlot && c.parts[k].second != 0)
      {
        const std::vector<uint32_t> on = vparts::list(c.v);
        if (std::find(on.begin(), on.end(), c.parts[k].second) != on.end())
        {
          c.parts.erase(c.parts.begin() + long(k)); // it's on: nothing more to do in that slot
          continue;
        }
      }
      if (paintSlot && c.parts[k].second != 0 && partIn(c.v, slot) != c.parts[k].second && c.refused.size() < 16 &&
          c.tries <= 4)
      {
        // A paint it won't take: the next of the same colour (black stays black), before giving the slot back.
        c.refused.push_back(c.parts[k].second);
        const uint32_t alt = samePaint(c.model, c.parts[k].second, c.refused);
        if (alt)
        {
          core::log("fleet: slot %08X won't take %08X: trying %08X (the same colour)", slot, c.parts[k].second, alt);
          c.parts[k].second = alt;
          c.tries = std::max(c.tries, 3);
          ++k;
          continue;
        }
        // No other paint of that colour: it stays as it is (a paint slot can read empty while holding the paint,
        // and putting the old paint back undid a black that had taken).
        c.parts.erase(c.parts.begin() + long(k));
        continue;
      }
      if (!paintSlot && c.tries <= 4 && c.parts[k].second != 0 && partIn(c.v, slot) == 0 && ps != c.preset.end() &&
          ps->second != 0 && ps->second != c.parts[k].second)
      {
        core::log("fleet: slot %08X won't take %08X: the preset's %08X put back", slot, c.parts[k].second, ps->second);
        fitOnce(c.v, {{slot, ps->second}});
        c.parts.erase(c.parts.begin() + long(k));
        continue;
      }
      ++k;
    }
    core::log("fleet: %d part(s) of a rebuilt car changed after the fit, fitted again: %s", off, which.c_str());
    fitOnce(c.v, c.parts);
    c.at = now + 1.0;
    ++i;
  }
  lap("the verify step");
}

bool learnRealCar(const Vehicle& v, const std::string& dept, bool replaceSaved)
{
  if (!game::exists(v) || dept.empty() || isOurs(v) || v == g_preview)
    return false;
  const uint64_t m = game::model(v);
  const std::vector<Model> all = choices();
  if (std::none_of(all.begin(), all.end(), [&](const Model& c) { return c.key == m; }))
  {
    core::log("fleet: %016llX isn't a police model LPDFR knows: not learned", (unsigned long long)m);
    return false;
  }
  Look l = snapshot(v, dept);
  if (l.parts.empty())
    return false;
  if (replaceSaved)
  {
    const int before = savedCount(dept);
    g_saved.erase(std::remove_if(g_saved.begin(), g_saved.end(), [&](const Look& s) { return s.code == dept; }),
                  g_saved.end());
    if (before)
      core::log("fleet: %d car(s) saved for %s before replaced by a real one", before, dept.c_str());
  }
  if (!l.extra.empty())
  {
    // Saved before the full part list was kept: they can't build a working police car, this one can.
    const size_t before = g_saved.size();
    g_saved.erase(std::remove_if(g_saved.begin(), g_saved.end(),
                                 [&](const Look& s) { return s.code == dept && s.model == m && s.extra.empty(); }),
                  g_saved.end());
    if (g_saved.size() != before)
      core::log("fleet: %d older saved %s(s) for %s without the full part list dropped", int(before - g_saved.size()),
                modelName(m), dept.c_str());
  }
  if (savedCount(dept) >= kMaxLearned)
    return false;
  auto sorted = [](std::vector<std::pair<uint32_t, uint32_t>> p) {
    std::sort(p.begin(), p.end());
    return p;
  };
  const auto mine = sorted(l.parts);
  constexpr uint64_t kLawVehicle = 0x1A222320871FDED3ull, kVehicleClass = 0xB9A1D69F41F0839Eull;
  core::log("fleet: the real %s: law enforcement %d, class %d, siren on %d, %d part(s) beyond the known slots",
            modelName(m), game::has(kLawVehicle) ? int(vh::invoke<uint64_t>(kLawVehicle, v) & 0xFF) : -1,
            game::has(kVehicleClass) ? int(vh::invoke<uint64_t>(kVehicleClass, v) & 0xFF) : -1, game::sirenOn(v) ? 1 : 0,
            int(l.extra.size()));
  for (Look& s : g_saved)
    if (s.code == dept && s.model == m && sorted(s.parts) == mine)
    {
      // The same car learned before the full part list was kept: it gets its other parts now.
      if (l.extra.size() > s.extra.size())
      {
        s.extra = l.extra;
        core::log("fleet: a saved %s for %s got its other %d part(s) (light bar, sirens)", modelName(m), dept.c_str(),
                  int(l.extra.size()));
        return true;
      }
      return false;
    }
  g_savedCleared.erase(std::remove(g_savedCleared.begin(), g_savedCleared.end(), dept), g_savedCleared.end());
  g_saved.push_back(l);
  core::log("fleet: learned a real %s for %s: %s", modelName(m), dept.c_str(), lookText(l).c_str());
  return true;
}

bool hasFullLook(const std::string& dept)
{
  for (const Look& s : g_saved)
    if (s.code == dept && !s.extra.empty())
      return true;
  return false;
}

int savedCount(const std::string& dept)
{
  int n = 0;
  for (const Look& l : g_saved)
    n += l.code == dept;
  return n;
}

const Look* savedAt(const std::string& dept, int i)
{
  for (const Look& l : g_saved)
    if (l.code == dept && i-- == 0)
      return &l;
  return nullptr;
}

std::string savedName(const std::string& dept, int i)
{
  const Look* l = savedAt(dept, i);
  return l ? modelName(l->model) : std::string();
}

void labShowSaved(const std::string& dept, int i)
{
  const Look* l = savedAt(dept, i);
  if (!l)
    return;
  if (game::inVehicle(game::me()))
    return core::notify("Get out of your vehicle to see the cars.");
  const Look copy = *l;
  showAhead(copy.model, "");
  if (game::exists(g_preview))
    fitLook(g_preview, copy.parts);
}

void labDeleteSaved(const std::string& dept, int i)
{
  const Look* l = savedAt(dept, i);
  if (!l)
    return;
  g_saved.erase(g_saved.begin() + (l - g_saved.data()));
  if (savedCount(dept) == 0)
    g_savedCleared.push_back(dept);
  clearPreview();
}

void clearPreview()
{
  if (game::exists(g_preview))
    game::removeVehicle(g_preview);
  g_preview = Vehicle{};
}

void preview(const std::string& code, const std::string& uniform, bool sheriff)
{
  clearPreview();
  if (game::inVehicle(game::me()))
    return core::notify("Get out of your vehicle to see a preview.");
  // Each preview the agency's next model (all of them in turn), else the first car it would get.
  std::vector<Model> m = agencyKnown(code) ? agencyModels(code) : forDepartment(code, uniform, sheriff);
  if (m.empty())
    return;
  static int s_next = 0;
  const Model pick = m[size_t(s_next++) % m.size()];
  const Vector3 at = game::offset(game::me(), 0.f, 7.f, 0.f);
  g_preview = spawnVehicle({pick}, at, game::heading(game::me()) + 90.f, code, uniform);
  if (game::exists(g_preview))
  {
    game::keep(g_preview);
    lightsOnly(g_preview);
    core::notify("Preview: %s (%d of %d). Show it again for the next one; it goes when you leave Settings.", pick.name,
                 (s_next - 1) % int(m.size()) + 1, int(m.size()));
  }
  else
    core::notify("That car could not be made here.");
}

std::vector<Model> cruisers(bool sheriffFirst)
{
  std::vector<Model> m = {
      {0xBF0A70C52349C98Full, {0x8BDE041Cu, 0x2CA274DEu, 0x7F8AE636u, 0xD75192A7u}, "Police Stanier"},
      {0x006FB8715D528CAEull, {0x845C4327u, 0x84F29776u, 0x6FCFC207u}, "Police Buffalo"},
      {0x4A107770FE63D53Aull, {0x1FD2CC6Cu}, "Police Buffalo Classic"},
      {0x1226EFAFEE3CCE80ull, {0xF6263CCAu}, "Police Granger"},
  };
  if (sheriffFirst)
    std::rotate(m.begin(), m.end() - 1, m.end());
  return m;
}

Model riotVan()
{
  return {0x0BB9FDEFC4BDE3DBull, {0x0948AC66u, 0x178648E1u, 0x07EC61DCu}, "Police Riot"};
}

Model towTruck()
{
  return {game::modelKey("towtruck"),
          {0xC9BD063Cu, 0x7CA87402u, 0x689467FEu, 0xA2B88B4Du, 0x0BC580F5u, 0x61F6022Au, 0xACB622E5u, 0x938581E5u,
           0x13391A09u, 0x41E1775Du, 0xA2D2ECC9u, 0xFFBA5E01u, 0x471963A4u},
          "Yankee (tow truck)"};
}

Model ambulance()
{
  return {game::modelKey("ambulance"), {}, "Ambulance"};
}

Model helicopter()
{
  return {game::modelKey("polmav"), {}, "Police Maverick"};
}

bool agencyKnown(const std::string& dept)
{
  for (const AgencyCar& a : kAgencyCars)
    if (dept == a.dept)
      return true;
  return false;
}

namespace
{
// A point on screen (in front of the camera, inside the frame).
bool onScreen(Vector3 at)
{
  float sx = 0, sy = 0;
  return game::screenPos(game::vec(at.x, at.y, at.z + 1.f), &sx, &sy) && sx > 0.f && sx < 1.f && sy > 0.f && sy < 1.f;
}

// awaySpot's search. Passes: out of sight at minAway, out of sight at two thirds of it, then (unless unseenOnly)
// the same two in sight. A spot in view is only taken when there's no unseen one at any distance allowed.
bool findAway(Vector3 around, float nearD, float farD, float minAway, bool unseenOnly, Vector3* out, float* heading)
{
  const Vector3 me = game::pos(game::me());
  const std::vector<Vehicle> cars = game::nearbyVehicles(farD + 60.f, 48);
  const float start = core::randFloat(0.f, 360.f);
  const float dists[] = {(nearD + farD) * 0.5f, nearD, farD, nearD + (farD - nearD) * 0.25f};
  for (int pass = 0; pass < (unseenOnly ? 2 : 4); ++pass)
  {
    const float minD = pass % 2 == 0 ? minAway : minAway * 0.66f;
    const bool unseen = pass < 2;
    for (float dist : dists)
      for (int k = 0; k < 12; ++k)
      {
        const float a = (start + 30.f * float(k)) * 0.0174533f;
        const Vector3 probe = game::vec(around.x - std::sin(a) * dist, around.y + std::cos(a) * dist, around.z);
        Vector3 at;
        float h = 0.f;
        if (!roadAt(probe, &at, &h) || (at.x == 0.f && at.y == 0.f))
          continue;
        if (game::dist2d(at, around) < minD || game::dist2d(at, me) < minD)
          continue;
        if (unseen && onScreen(at))
          continue; // in view: one out of sight first, at every distance allowed
        if (std::any_of(cars.begin(), cars.end(), [&](const Vehicle& v) { return game::dist(game::pos(v), at) < 7.f; }))
          continue;
        const float r = h * 0.0174533f;
        if (-std::sin(r) * (around.x - at.x) + std::cos(r) * (around.y - at.y) < 0.f)
          h = std::fmod(h + 180.f, 360.f);
        *out = at;
        *heading = h;
        return true;
      }
  }
  return false;
}
} // namespace

bool awaySpot(Vector3 around, float nearD, float farD, float minAway, Vector3* out, float* heading)
{
  return findAway(around, nearD, farD, minAway, false, out, heading);
}

bool roadNear(Vector3 around, float distance, Vector3* out, float* heading)
{
  if (!game::has(kClosestNodeWithHeading))
    return false;
  const float back = game::heading(game::me()) + 180.f;
  for (float turn : {0.f, 60.f, -60.f, 120.f, -120.f, 180.f})
  {
    const float a = (back + turn) * 0.0174533f;
    // Game headings: 0 north (+y), 90 west (-x).
    const Vector3 probe = game::vec(around.x - std::sin(a) * distance, around.y + std::cos(a) * distance, around.z);
    alignas(16) float pos[4] = {0, 0, 0, 0};
    alignas(16) float h[4] = {0, 0, 0, 0};
    if (!PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(probe, Any(reinterpret_cast<uintptr_t>(pos)),
                                                         Any(reinterpret_cast<uintptr_t>(h)), 1, 3.f, FALSE))
      continue;
    const Vector3 at = game::vec(pos[0], pos[1], pos[2]);
    const float d = game::dist2d(at, around);
    if ((at.x == 0.f && at.y == 0.f) || d < distance * 0.4f || d > distance * 2.5f)
      continue;
    *out = at;
    *heading = game::headingFromGame(h[0]);
    // A unit coming in is turned to face where it's going: put down facing away, it drives off looking for a
    // place to turn round (on a divided road that can be a long way) and never gets closer.
    if (distance >= 50.f)
    {
      const float r = game::headingFromGame(h[0]) * 0.0174533f;
      if (-std::sin(r) * (around.x - at.x) + std::cos(r) * (around.y - at.y) < 0.f)
        *heading = std::fmod(game::headingFromGame(h[0]) + 180.f, 360.f);
    }
    return true;
  }
  return false;
}

bool roadAt(Vector3 probe, Vector3* out, float* heading)
{
  if (!game::has(kClosestNodeWithHeading))
    return false;
  alignas(16) float pos[4] = {0, 0, 0, 0};
  alignas(16) float h[4] = {0, 0, 0, 0};
  if (!PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(probe, Any(reinterpret_cast<uintptr_t>(pos)),
                                                       Any(reinterpret_cast<uintptr_t>(h)), 1, 3.f, FALSE))
    return false;
  if (pos[0] == 0.f && pos[1] == 0.f)
    return false;
  *out = game::vec(pos[0], pos[1], pos[2]);
  if (heading)
    *heading = game::headingFromGame(h[0]);
  return true;
}

// On the ground: the height of the ground just under a point (GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD, VISE; the plain
// GET_GROUND_Z_FOR_3D_COORD isn't in this build), kept only if it's near the height given (not a roof or a cave).
Vector3 onGround(Vector3 at)
{
  constexpr uint64_t kGroundZ = 0x9CE61954D5D63565ull;
  if (!game::has(kGroundZ))
    return at;
  alignas(16) float z[4] = {0, 0, 0, 0};
  alignas(16) float n[4] = {0, 0, 0, 0};
  if (MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(game::vec(at.x, at.y, at.z + 1.5f), Any(reinterpret_cast<uintptr_t>(z)),
                                                 Any(reinterpret_cast<uintptr_t>(n))) &&
      z[0] != 0.f && std::fabs(z[0] - at.z) < 2.5f)
    at.z = z[0];
  return at;
}

bool footSpot(Vector3 around, Vector3* out)
{
  constexpr uint64_t kSafeCoord = 0x75BE663549E37178ull, kSideOfRoad = 0x737FF61BE90B904Eull;
  alignas(16) float o[4] = {0, 0, 0, 0};
  if (game::has(kSafeCoord) &&
      PATHFIND::GET_SAFE_COORD_FOR_PED(around, TRUE, Any(reinterpret_cast<uintptr_t>(o)), 16) && o[2] != 0.f &&
      game::dist2d(game::vec(o[0], o[1], 0.f), around) < 60.f)
  {
    *out = onGround(game::vec(o[0], o[1], o[2]));
    return true;
  }
  if (game::has(kSideOfRoad) && PATHFIND::GET_POSITION_BY_SIDE_OF_ROAD(around, -1, Any(reinterpret_cast<uintptr_t>(o))) &&
      o[2] != 0.f && game::dist2d(game::vec(o[0], o[1], 0.f), around) < 60.f)
  {
    *out = onGround(game::vec(o[0], o[1], o[2]));
    return true;
  }
  return false;
}

bool onHighway(Vector3 node)
{
  // The road's own speed limit (each road node carries one: _GET_ROAD_NODE_SPEED_LIMIT, VISE): 55 mph and up is a
  // highway. (A "safe spot for a person within 25 m" test was used before: the game only answers it near you, so
  // calls set farther away were all taken for highways and none came.)
  constexpr uint64_t kNodeId = 0x58088992BEEB1557ull;   // GET_NTH_CLOSEST_VEHICLE_NODE_ID_WITH_HEADING
  constexpr uint64_t kNodeLimit = 0x59394921903842F9ull; // _GET_ROAD_NODE_SPEED_LIMIT(node, in mph)
  if (!game::has(kNodeId) || !game::has(kNodeLimit))
    return false;
  alignas(16) float heading[4] = {};
  alignas(16) int32_t lanes[4] = {};
  const int32_t id = int32_t(vh::invoke<uint64_t>(kNodeId, node, int32_t(1), reinterpret_cast<Any>(heading),
                                                   reinterpret_cast<Any>(lanes), int32_t(1), 3.f, FALSE));
  if (id == 0 || id == -1)
    return false;
  const float ms = vh::invoke<float>(kNodeLimit, id, FALSE);
  const bool highway = ms >= 24.5f && ms < 80.f;
  static int s_logged = 0;
  if (s_logged < 12)
  {
    ++s_logged;
    core::log("road node %.0f, %.0f: limit %.0f mph, %d lane(s)%s", node.x, node.y, ms * 2.237f, lanes[0],
              highway ? ": a highway" : "");
  }
  return highway;
}

bool curbNear(Vector3 around, Vector3* out)
{
  if (!game::has(kClosestNodeWithHeading))
    return false;
  alignas(16) float pos[4] = {0, 0, 0, 0};
  alignas(16) float h[4] = {0, 0, 0, 0};
  if (!PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(around, Any(reinterpret_cast<uintptr_t>(pos)),
                                                       Any(reinterpret_cast<uintptr_t>(h)), 1, 3.f, FALSE))
    return false;
  const Vector3 node = game::vec(pos[0], pos[1], pos[2]);
  if ((node.x == 0.f && node.y == 0.f) || game::dist2d(node, around) > 40.f)
    return false;
  // Heading 0 is north and turns anticlockwise: the right-hand side is (cos h, sin h).
  const float a = game::headingFromGame(h[0]) * 0.0174533f;
  *out = game::vec(node.x + std::cos(a) * 3.5f, node.y + std::sin(a) * 3.5f, node.z);
  return true;
}

void bringClose(const Vehicle& v, Vector3 around)
{
  if (!game::exists(v) || building(v))
    return; // still taking its parts (held where it was made): moved once it's whole
  Vector3 at;
  float h = game::heading(game::me());
  // A road out of your sight 40-80 m off, facing the scene, so it drives the last stretch in: popping up at the curb
  // beside you was seen. Then 80-140 m, still unseen. The curb only when no road is out of sight.
  const char* where = "out of sight";
  if (!findAway(around, 40.f, 80.f, 35.f, true, &at, &h) && !findAway(around, 80.f, 140.f, 50.f, true, &at, &h))
  {
    where = "in sight (nowhere out of sight)";
    h = game::heading(game::me());
    if (!curbNear(around, &at) && !roadNear(around, 30.f, &at, &h))
    {
      const Vector3 behind = game::offset(game::me(), 0.f, -30.f, 0.f);
      at = game::vec(behind.x, behind.y, around.z);
    }
  }
  game::teleport(v, game::vec(at.x, at.y, at.z + 0.5f));
  game::setHeading(v, h);
  core::log("fleet: a unit that couldn't get through was brought %.0f m from the scene, %s", game::dist2d(at, around),
            where);
}

Vehicle spawnVehicle(const std::vector<Model>& models, Vector3 at, float heading, const std::string& presetKey,
                     const std::string& uniform)
{
  Vehicle car;
  for (const Model& m : models)
  {
    if (!m.key || !game::loadModel(m.key, 4000))
      continue;
    const bool made = game::createVehicle(m.key, game::vec(at.x, at.y, at.z + 0.5f), heading, &car);
    game::releaseModel(m.key);
    if (!made)
      continue;
    g_ours.push_back(car);
    // The Bison's police kit owns its light set. Never inject a saved parts list onto its civilian kit.
    const auto* requested = special::find(presetKey);
    if (m.key == kBison.key || (requested && requested->row < 0 && requested->model == m.key))
    {
      const uint32_t preferred = m.presets.empty() ? barPresetOf(m.key) : m.presets.front();
      auto kits = m.key == kBison.key ? kBison.presets : m.presets;
      if (kits.size() > 1 && preferred == kits[1])
        std::swap(kits[0], kits[1]);
      const double now = core::now();
      if (game::applyPreset(car, kits.front()))
      {
        PendingLook pl{car, {}, {}, {}, now, now + 6.0, now + 4.0};
        pl.model = m.key;
        pl.nativeOnly = true;
        pl.presets = kits;
        pl.tried = 1;
        pl.appliedAt = now;
        g_pending.push_back(pl);
        core::log("fleet: %s native police kit %08X, waiting for lights", m.name, kits.front());
      }
      else
        core::log("fleet: %s police preset native unavailable", m.name);
      return car;
    }
    // A car you saved (or LPDFR learned from a real one) for this department: rebuilt exactly, with no random
    // preset first (the game puts a preset's parts on over several frames, after ours, and they'd mix).
    std::vector<const Look*> mine;
    for (const Look& l : g_saved)
      if (!presetKey.empty() && l.code == presetKey && l.model == m.key)
        mine.push_back(&l);
    // Nothing saved for it: the agency's own build of this model, from the game's police configurations.
    const bool agencyBuild = mine.empty() && !presetKey.empty();
    if (agencyBuild)
      mine = agencyLooks(presetKey, m.key);
    const bool skipSaved = std::find(g_skipSaved.begin(), g_skipSaved.end(), m.key) != g_skipSaved.end();
    // Cars learned with the real car's full part list (light bar and sirens) first: a look without it can't
    // build a working police car.
    {
      std::vector<const Look*> full;
      for (const Look* l : mine)
        if (!l->extra.empty())
          full.push_back(l);
      if (!full.empty())
        mine.swap(full);
    }
    static uint32_t s_roll = uint32_t(GetTickCount());
    s_roll = s_roll * 1664525u + 1013904223u;
    const size_t pickIndex = mine.empty() ? 0 : size_t(s_roll >> 8) % mine.size();
    const Look* pick = mine.empty() || (skipSaved && !special::find(presetKey)) ? nullptr : mine[pickIndex];
    // Built from a copy with its paint in the paint slots (a look kept from before, or one read while the game
    // couldn't say a part's slot, may still have it among the other parts).
    Look built;
    if (pick)
    {
      built = *pick;
      paintsToSlots(built);
      pick = &built;
    }
    if (pick)
      core::log("fleet: built from %s %d of %d for %s (%d parts, %d others)",
                agencyBuild ? "the agency's own build" : "saved car", int(pickIndex) + 1, int(mine.size()),
                presetKey.c_str(), int(pick->parts.size()), int(pick->extra.size()));
    bool waitForPreset = false;
    size_t firstPreset = 0;
    // A car learned with the real car's full part list is built on the model's own kit, no preset: the police preset
    // switches the car to the police kit, and on that kit the real car's white paint is refused (the car stayed
    // black). Its police parts (light bar, sirens, livery) go on with the game's own add, which has no kit check:
    // Kerosene's test, a plain car given a police car's parts this way became the police car, siren included.
    const bool fullCopy = pick && !pick->extra.empty();
    if (fullCopy)
    {
      core::log("fleet: %s on its own kit, no preset (a full copy of the real car)", m.name);
      PendingLook pl{car, pick->parts, pick->extra, {}, core::now(), core::now() + 6.0, core::now() + 0.3};
      pl.model = m.key;
      pl.appliedAt = core::now() - 10.0; // no preset to wait for
      g_pending.push_back(pl);
    }
    else if (!m.presets.empty())
    {
      // The preset known to bring a light bar for this model, else the department's.
      firstPreset = std::hash<std::string>{}(presetKey) % m.presets.size();
      const uint32_t bar = barPresetOf(m.key);
      for (size_t k = 0; k < m.presets.size(); ++k)
        if (bar && m.presets[k] == bar)
          firstPreset = k;
      const uint32_t preset = m.presets[firstPreset];
      const bool applied = game::applyPreset(car, preset);
      bool known = false;
      for (auto& lp : g_lastPreset)
        if (lp.first == presetKey)
          lp.second = preset, known = true;
      if (!known)
        g_lastPreset.push_back({presetKey, preset});
      core::log("fleet: %s with preset %08X (%s)", m.name, preset, applied ? "applied" : "preset native missing");
      waitForPreset = applied;
    }
    else
      core::log("fleet: %s", m.name);
    // A car you saved (or LPDFR learned): it leaves with the department's preset on (its livery and light bar),
    // and the saved parts go on only once the game has finished putting the preset on (that takes a few
    // seconds, part by part; fitted any sooner, the preset's late parts wiped them).
    if (fullCopy)
    {
    }
    // The light bar hunt is for police cars only: an ambulance or the tow truck keeps the preset it was given
    // (trying their other presets for a light bar turned the tow truck into a box truck).
    else if (waitForPreset && (pick || (presetKey != "EMS" && presetKey != "Tow_Truck")))
    {
      // Checked once the preset is on: a light bar, or the next preset; then the saved look (if any).
      PendingLook pl{car, pick ? pick->parts : std::vector<std::pair<uint32_t, uint32_t>>{}, {}, {}, core::now(),
                     core::now() + 6.0, core::now() + 0.3};
      pl.model = m.key;
      if (pick)
        pl.extra = pick->extra;
      pl.presets = m.presets;
      pl.first = firstPreset;
      pl.tried = 1;
      pl.appliedAt = core::now();
      g_pending.push_back(pl);
      if (pick)
        core::log("fleet: %s will be rebuilt as a car saved for %s once its preset is on", m.name, presetKey.c_str());
    }
    else if (pick)
    {
      fitLook(car, pick->parts);
      g_verify.push_back({car, pick->parts, core::now() + 1.0, 6, {}});
      core::log("fleet: %s rebuilt as a car saved for %s", m.name, presetKey.c_str());
    }
    else if (const Look* look = lookFor("uniform_" + uniform, m.key))
    {
      fitLook(car, look->parts);
      core::log("fleet: fitted the look of the %s officers' %s", uniform.c_str(), m.name);
    }
    noteLivery(liveryOf(car));
    return car;
  }
  return Vehicle{};
}

Ped spawnPed(const std::vector<std::string>& models, Vector3 at, float heading)
{
  for (const std::string& name : models)
  {
    const uint64_t key = game::modelKey(name.c_str());
    if (!game::loadModel(key, 4000))
      continue;
    Ped p;
    const bool made = game::createPed(key, at, heading, &p);
    game::releaseModel(key);
    if (made)
      return p;
  }
  return Ped{};
}

void lightsOnly(const Vehicle& v)
{
  constexpr uint64_t kMutedSirens = 0xA8F21F3C1960BF50ull;
  if (!game::exists(v))
    return;
  game::siren(v, true);
  if (game::has(kMutedSirens))
    vh::invoke<void>(kMutedSirens, v, TRUE);
}
}
