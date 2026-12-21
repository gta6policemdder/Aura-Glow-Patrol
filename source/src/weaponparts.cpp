// Weapon parts: the duty K17 gets its weapon light. In GTA VI a gun's attachments are inventory items in slots under
// the gun's base part; a part is booked into its slot with the game's own inventory transaction (as a purchase, with no
// price), then fitted. The K17's Brighthour Compact light mounts on the Tactical frame, so the frame goes on first.
//
// Ported from Kerosene (https://github.com/ACDevkit/Kerosene, src/weaponmods.cpp, wallet.cpp, inventory.cpp,
// wardrobe.cpp), MIT License, Copyright (c) 2026 ACDevkit and the Kerosene contributors; see
// licenses/Kerosene-LICENSE.txt. The item transaction is from ReSerendipity's and realKarasu's pull requests to Kerosene
// (with Storm's call details), the add request from Maxello1's. Only game build 1.0.2.1: every function called is first
// checked against the bytes recorded for it, and nothing is called when one differs.
// lpdfr.ini: duty_weapon_light = 0 turns it off.
#include "police.h"

#include <cstddef>
#include <cstring>

namespace weaponparts
{
namespace
{
constexpr uint32_t kBuild = 1794606036u;
constexpr uint32_t kImageSize = 0x0B06D000u;

// Inventory natives.
constexpr uint64_t kInventoryOfPed = 0x5C09919CEC2DCB5Dull; // _INVENTORY_GET_INVENTORY_ID_FROM_PED
constexpr uint64_t kGuidFromItem = 0xE7A37576779202C1ull;   // INVENTORY_GET_GUID_FROM_ITEMID(inv, parent*, item, slot, out*)
constexpr uint64_t kGetItem = 0x3B546F7668FF1710ull;        // INVENTORY_GET_INVENTORY_ITEM(inv, guid*, out*, BOOL)
constexpr uint64_t kGetChild = 0xD4C7C4BB3265B7A0ull;       // _INVENTORY_GET_INVENTORY_ITEM_CHILD(inv, guid*, index, out*)
constexpr uint64_t kEquip = 0x7AD89F2F8CBCEE1Dull;          // _INVENTORY_EQUIP_ITEM_WITH_GUID(inv, guid*, BOOL on, Hash)

// Game functions (RVAs in build 1.0.2.1).
constexpr uint64_t kPedEntityRva = 0x0526E340;        // entity* (const 16-byte ped reference*)
constexpr uint64_t kEntityFromHandleRva = 0x050AB0D0; // entity* (uint32 handle)
constexpr uint64_t kPedHandleOff = 0x9C;
constexpr uint64_t kReadyRva = 0x00129270;           // uint32 (uint32 id, uint64 storage): the inventory is usable
constexpr uint64_t kNoTransactionRva = 0x0AB3CD80;   // uint32: "no transaction"
constexpr uint64_t kQueryOff = 0x198;                // inventory -> its transaction query
constexpr uint32_t kPayReason = 0xBC9403C8u;
constexpr uint64_t kNewTransactionRva = 0x02EC2410;
constexpr uint64_t kFindSlotsRva = 0x008F8C70;
constexpr uint64_t kMakeChangeRva = 0x02EBA520;
constexpr uint64_t kAddChangeRva = 0x015A4F20;
constexpr uint64_t kFreeChangeRva = 0x00BFE920;
constexpr uint64_t kCommitRva = 0x00DAABA0;
constexpr uint64_t kFreeRva = 0x04D9C130;
constexpr uint64_t kNoItemIdRva = 0x0ABB6900;
constexpr uint64_t kTxChangesOff = 0x16C;
// The add request (a part beside one already in its slot).
constexpr uint64_t kAddManager = 0x0A922BD8, kAddMutex = 0x0AAD44E0, kAddLock = 0x00004B40, kAddUnlock = 0x04D9DAB0;
constexpr uint64_t kAddFind = 0x00B44D50, kAddConstruct = 0x05A76220, kAddFill = 0x03EA46A0, kAddValidate = 0x03EA4B70;
constexpr uint64_t kAddThread = 0x055DB994, kAddSubmit = 0x0583D700, kAddSubmitImpl = 0x01B111B0, kAddDestroy = 0x00BFE920;

struct Sig
{
  uint32_t rva;
  uint8_t b[12];
};
const Sig kSigs[] = {
    {uint32_t(kPedEntityRva), {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB, 0x48, 0x85}},
    {uint32_t(kEntityFromHandleRva), {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0}},
    {uint32_t(kReadyRva), {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A, 0x89, 0xCA, 0x48, 0x89}},
    {uint32_t(kNewTransactionRva), {0x48, 0x83, 0xEC, 0x28, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x27, 0x44}},
    {uint32_t(kFindSlotsRva), {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81}},
    {uint32_t(kMakeChangeRva), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x48}},
    {uint32_t(kAddChangeRva), {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {uint32_t(kFreeChangeRva), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {uint32_t(kCommitRva), {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x49, 0x8B}},
    {uint32_t(kFreeRva), {0xE9, 0x1B, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
};
const Sig kAddSigs[] = {
    {uint32_t(kAddFind), {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0xB1, 0x00, 0x78}},
    {uint32_t(kAddConstruct), {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC}},
    {uint32_t(kAddFill), {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x8B, 0x01, 0x48, 0x8D, 0x5C}},
    {uint32_t(kAddValidate), {0x48, 0x83, 0xEC, 0x28, 0x89, 0xCA, 0xB1, 0x01, 0xE8, 0xA3, 0x13, 0x01}},
    {uint32_t(kAddThread), {0x45, 0x33, 0xC0, 0x33, 0xC9, 0x41, 0x8D, 0x50, 0x02, 0xE9, 0x52, 0x1B}},
    {uint32_t(kAddSubmit), {0xE9, 0xAB, 0x3A, 0x2D, 0xFC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
    {uint32_t(kAddSubmitImpl), {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {uint32_t(kAddDestroy), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {uint32_t(kAddLock), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28}},
    {uint32_t(kAddUnlock), {0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A, 0x49, 0xB8, 0x00, 0x00}},
};

constexpr uint32_t kSlotSize = 0x38;
struct alignas(16) SlotList
{
  uint32_t capacity, count;
  uint8_t* data;
  uint8_t own[4 * kSlotSize];
};
static_assert(offsetof(SlotList, data) == 0x08 && offsetof(SlotList, own) == 0x10, "slot list layout");
using PedEntityFn = uint64_t (*)(const Entity* ref);
using EntityFn = uint64_t (*)(uint32_t handle);
using ReadyFn = uint32_t (*)(uint32_t id, uint64_t storage);
using NewTransactionFn = uint64_t (*)(uint64_t query, uint32_t reason, uint8_t flags, uint32_t zero);
using FindSlotsFn = uint8_t (*)(uint64_t query, uint32_t item, int64_t amount, SlotList* out, void* definition, void* snapshot);
using MakeChangeFn = void (*)(void* change, uint32_t item, int64_t amount, const uint8_t* slot, uint32_t slotId, uint8_t,
                              uint32_t reason, const uint8_t* id, uint64_t, uint8_t);
using AddChangeFn = void (*)(uint64_t tx, void* change, uint8_t flags);
using FreeChangeFn = void (*)(void* change);
using CommitFn = void (*)(uint64_t query, uint32_t* transaction, uint64_t* tx);
using FreeFn = void (*)(void* p);
using DeleteTransactionFn = void (*)(uint64_t tx, uint32_t freeIt);

struct AddRequestFields
{
  uint32_t reason = 0xE4DF46D5u; // joaat("default")
  uint32_t reserved[6] = {};
  uint32_t item = 0;
  int32_t quantity = 0;
  uint32_t parent[4] = {};
  uint32_t slot = 0;
  uint32_t flags = 0;
  uint32_t options = 0;
  uintptr_t additionalData = 0;
};
static_assert(offsetof(AddRequestFields, quantity) == 0x20 && offsetof(AddRequestFields, parent) == 0x24 &&
                  offsetof(AddRequestFields, slot) == 0x34 && offsetof(AddRequestFields, additionalData) == 0x40,
              "the add request's layout");

uint64_t g_base = 0;
int g_state = 0, g_addState = 0; // 0 not checked, 1 usable, -1 not

bool readable(uint64_t p, size_t n)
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
bool peek(uint64_t p, void* out, size_t n)
{
  if (!readable(p, n))
    return false;
  std::memcpy(out, reinterpret_cast<const void*>(p), n);
  return true;
}
bool sigsMatch(const Sig* sigs, size_t n)
{
  for (size_t i = 0; i < n; ++i)
  {
    uint8_t now[12] = {};
    if (!peek(g_base + sigs[i].rva, now, 12) || std::memcmp(now, sigs[i].b, 12) != 0)
    {
      core::log("weapon parts: the game's code at %08X isn't the expected one", sigs[i].rva);
      return false;
    }
  }
  return true;
}
// Is this the build the addresses are for, and does every function start with the bytes recorded for it?
bool check()
{
  if (g_state)
    return g_state > 0;
  g_state = -1;
  g_base = reinterpret_cast<uint64_t>(getGameBase());
  uint32_t pe = 0, stamp = 0, size = 0;
  if (!g_base || !peek(g_base + 0x3C, &pe, 4) || pe < 0x40 || pe > 0x1000 || !peek(g_base + pe + 8, &stamp, 4) ||
      !peek(g_base + pe + 0x18 + 0x38, &size, 4) || stamp != kBuild || size != kImageSize)
  {
    core::log("weapon parts: off (only game build 1.0.2.1 is known)");
    return false;
  }
  if (!sigsMatch(kSigs, sizeof(kSigs) / sizeof(kSigs[0])))
    return false;
  g_state = 1;
  return true;
}
bool addCheck()
{
  if (g_addState)
    return g_addState > 0;
  g_addState = check() && sigsMatch(kAddSigs, sizeof(kAddSigs) / sizeof(kAddSigs[0])) ? 1 : -1;
  return g_addState > 0;
}

// ---- The inventory records ----
struct Rec
{
  alignas(16) uint8_t b[128] = {};
  uint32_t u32(int o) const
  {
    uint32_t v;
    std::memcpy(&v, b + o, 4);
    return v;
  }
  uint32_t item() const { return u32(0x10); }
  uint32_t slot() const { return u32(0x24); }
  bool fitted() const { return b[0x28] != 0; }
  uint32_t kids() const { return std::min<uint32_t>(u32(0x38), 8192); }
};
bool recOf(int inv, const uint64_t guid[2], Rec* r)
{
  alignas(16) uint64_t g[4] = {guid[0], guid[1], 0, 0};
  *r = Rec{};
  return (vh::invoke<uint64_t>(kGetItem, int32_t(inv), reinterpret_cast<Any>(g), reinterpret_cast<Any>(r->b), FALSE) &
          0xFF) != 0;
}
bool childOf(int inv, const uint64_t guid[2], uint32_t i, Rec* r)
{
  alignas(16) uint64_t g[4] = {guid[0], guid[1], 0, 0};
  *r = Rec{};
  return (vh::invoke<uint64_t>(kGetChild, int32_t(inv), reinterpret_cast<Any>(g), int32_t(i), reinterpret_cast<Any>(r->b)) &
          0xFF) != 0;
}
// The root, climbed to from an item every inventory has (the wardrobe, else the wallet).
bool rootOf(int inv, uint64_t root[2])
{
  alignas(16) uint64_t zero[4] = {}, g[4] = {};
  if (!(vh::invoke<uint64_t>(kGuidFromItem, int32_t(inv), reinterpret_cast<Any>(zero), 0x350BCC77u, 0x3DABBFA7u,
                             reinterpret_cast<Any>(g)) &
        0xFF) &&
      !(vh::invoke<uint64_t>(kGuidFromItem, int32_t(inv), reinterpret_cast<Any>(zero), 0x7C407083u, 0xF8248DC6u,
                             reinterpret_cast<Any>(g)) &
        0xFF))
    return false;
  Rec r;
  for (int up = 0; up < 16 && recOf(inv, g, &r); ++up)
  {
    if (!(r.u32(0x14) | r.u32(0x18) | r.u32(0x1C) | r.u32(0x20)))
      break;
    std::memcpy(g, r.b + 0x14, 16);
  }
  root[0] = g[0], root[1] = g[1];
  return true;
}

struct Part
{
  uint64_t guid[2] = {}, parent[2] = {};
  uint32_t item = 0, slot = 0;
  bool fitted = false;
};
struct Gun
{
  int inv = 0;
  uint64_t guid[2] = {};
  std::vector<Part> parts; // everything under the gun, three levels down
};

constexpr uint32_t kLockerSlots[] = {0x7A78C04Du, 0xB0D77466u, 0x1D2757A5u}; // where the weapon locker keeps guns

// The copy of `weapon` the ped carries (in the weapon locker's gun slots, the equipped one first), and its parts.
bool readGun(const Ped& p, uint32_t weapon, Gun* g)
{
  *g = Gun{};
  g->inv = vh::invoke<int>(kInventoryOfPed, p);
  if (g->inv == 0 || g->inv == -1)
    return false;
  uint64_t root[2];
  if (!rootOf(g->inv, root))
    return false;
  struct Node
  {
    uint64_t g[2];
    int depth;
  };
  struct Copy
  {
    uint64_t g[2];
    uint32_t slot;
    bool worn;
  };
  std::vector<Copy> copies;
  std::vector<Node> stack{{{root[0], root[1]}, 0}};
  int visited = 0;
  while (!stack.empty() && visited < 30000)
  {
    const Node nd = stack.back();
    stack.pop_back();
    Rec cur;
    if (!recOf(g->inv, nd.g, &cur))
      continue;
    for (uint32_t i = 0; i < cur.kids() && i < 512; ++i)
    {
      Rec c;
      if (!childOf(g->inv, nd.g, i, &c))
        continue;
      ++visited;
      if (c.item() == weapon)
      {
        Copy k;
        std::memcpy(k.g, c.b, 16);
        k.slot = c.slot();
        k.worn = c.fitted();
        copies.push_back(k);
        continue;
      }
      if (c.kids() && nd.depth < 6)
      {
        Node k;
        std::memcpy(k.g, c.b, 16);
        k.depth = nd.depth + 1;
        stack.push_back(k);
      }
    }
  }
  if (copies.empty())
    return false;
  auto locker = [](uint32_t s) { return s == kLockerSlots[0] || s == kLockerSlots[1] || s == kLockerSlots[2]; };
  const Copy* pick = nullptr;
  for (const Copy& c : copies)
    if (!pick && locker(c.slot) && c.worn)
      pick = &c;
  for (const Copy& c : copies)
    if (!pick && locker(c.slot))
      pick = &c;
  if (!pick)
    pick = &copies.front();
  std::memcpy(g->guid, pick->g, 16);
  struct Q
  {
    uint64_t g[2];
    int depth;
  };
  std::vector<Q> todo{{{g->guid[0], g->guid[1]}, 0}};
  while (!todo.empty() && g->parts.size() < 256)
  {
    const Q q = todo.back();
    todo.pop_back();
    Rec cur;
    if (!recOf(g->inv, q.g, &cur))
      continue;
    for (uint32_t i = 0; i < cur.kids() && i < 128; ++i)
    {
      Rec k;
      if (!childOf(g->inv, q.g, i, &k))
        continue;
      Part part;
      std::memcpy(part.guid, k.b, 16);
      part.parent[0] = q.g[0], part.parent[1] = q.g[1];
      part.item = k.item();
      part.slot = k.slot();
      part.fitted = k.fitted();
      g->parts.push_back(part);
      if (k.kids() && q.depth < 2)
        todo.push_back({{part.guid[0], part.guid[1]}, q.depth + 1});
    }
  }
  return true;
}

// ---- Booking a part through the game's transaction ----
struct Purse
{
  uint64_t inventory = 0, storage = 0, query = 0;
  uint32_t id = 0;
};
bool purseOf(const Ped& who, Purse* out)
{
  *out = Purse{};
  alignas(16) const Entity ref = who;
  const uint64_t entity = reinterpret_cast<PedEntityFn>(g_base + kPedEntityRva)(&ref);
  if (!entity || !readable(entity + kPedHandleOff, 4))
    return false;
  const uint32_t handle = *reinterpret_cast<const uint32_t*>(entity + kPedHandleOff);
  if (!handle)
    return false;
  const uint64_t inv = reinterpret_cast<EntityFn>(g_base + kEntityFromHandleRva)(handle);
  if (!inv || !readable(inv, kQueryOff + 8))
    return false;
  out->inventory = inv;
  out->id = *reinterpret_cast<const uint32_t*>(inv + 0x0C);
  out->storage = *reinterpret_cast<const uint64_t*>(inv + 0x10);
  out->query = *reinterpret_cast<const uint64_t*>(inv + kQueryOff);
  return out->query && readable(out->query, 8);
}

// The search writes an owner's GUID with the two 32-bit words of each half swapped.
uint64_t swapWords(uint64_t v)
{
  return (v << 32) | (v >> 32);
}

struct Offer
{
  uint64_t guid[2];
  int64_t fits;
};
// Which parts can hold `item` in a slot of type `slotType`, and how many more each takes.
std::vector<Offer> slotOwners(const Purse& p, uint32_t item, uint32_t slotType)
{
  std::vector<Offer> out;
  if (!reinterpret_cast<ReadyFn>(g_base + kReadyRva)(p.id, p.storage))
    return out;
  SlotList slots;
  slots.capacity = 4;
  slots.count = 0;
  slots.data = slots.own;
  const bool found =
      reinterpret_cast<FindSlotsFn>(g_base + kFindSlotsRva)(p.query, item, 1, &slots, nullptr, nullptr) != 0;
  for (uint32_t k = 0; found && slots.data && k < slots.count && k < 256; ++k)
  {
    const uint8_t* slot = slots.data + k * kSlotSize;
    const uint32_t id = *reinterpret_cast<const uint32_t*>(slot + 0x30);
    if (!id || (slotType && id != slotType))
      continue;
    Offer o;
    uint64_t owner[2];
    std::memcpy(owner, slot, 16);
    o.guid[0] = swapWords(owner[0]);
    o.guid[1] = swapWords(owner[1]);
    o.fits = *reinterpret_cast<const int64_t*>(slot + 0x20);
    out.push_back(o);
  }
  if (slots.data && slots.data != slots.own)
    reinterpret_cast<FreeFn>(g_base + kFreeRva)(slots.data);
  return out;
}

// 0 committed, 1 not ready, 2 no transaction, 3 not taken, 5 no such slot on that owner, 6 its slot is full.
int addItemTo(const Purse& p, uint32_t item, const uint64_t parent[2], uint32_t slotType)
{
  if (!reinterpret_cast<ReadyFn>(g_base + kReadyRva)(p.id, p.storage))
    return 1;
  const uint32_t none = *reinterpret_cast<const uint32_t*>(g_base + kNoTransactionRva);
  uint32_t transaction = none;
  SlotList slots;
  slots.capacity = 4;
  slots.count = 0;
  slots.data = slots.own;
  const bool found =
      reinterpret_cast<FindSlotsFn>(g_base + kFindSlotsRva)(p.query, item, 1, &slots, nullptr, nullptr) != 0;
  const uint64_t want[2] = {swapWords(parent[0]), swapWords(parent[1])};
  alignas(16) uint8_t slotCopy[kSlotSize] = {};
  uint32_t slotId = 0;
  int64_t slotFits = 0;
  for (uint32_t k = 0; found && slots.data && k < slots.count && k < 256; ++k)
  {
    const uint8_t* slot = slots.data + k * kSlotSize;
    uint64_t owner[2];
    std::memcpy(owner, slot, 16);
    const uint32_t id = *reinterpret_cast<const uint32_t*>(slot + 0x30);
    const bool mine = (owner[0] == want[0] && owner[1] == want[1]) || (owner[0] == parent[0] && owner[1] == parent[1]);
    if (!id || (slotType && id != slotType) || slotId || !mine)
      continue;
    std::memcpy(slotCopy, slot, kSlotSize);
    slotId = id;
    slotFits = *reinterpret_cast<const int64_t*>(slot + 0x20);
  }
  if (slots.data && slots.data != slots.own)
    reinterpret_cast<FreeFn>(g_base + kFreeRva)(slots.data);
  if (!slotId)
    return 5;
  if (slotFits <= 0)
    return 6;
  uint64_t tx = reinterpret_cast<NewTransactionFn>(g_base + kNewTransactionRva)(p.query, kPayReason, 0, 0);
  if (!tx)
    return 2;
  alignas(16) uint8_t change[0x200] = {};
  alignas(16) uint8_t id[16];
  std::memcpy(id, reinterpret_cast<const void*>(g_base + kNoItemIdRva), 16);
  reinterpret_cast<MakeChangeFn>(g_base + kMakeChangeRva)(change, item, 1, slotCopy, slotId, 0, kPayReason, id, 0, 1);
  reinterpret_cast<AddChangeFn>(g_base + kAddChangeRva)(tx, change, 0);
  reinterpret_cast<FreeChangeFn>(g_base + kFreeChangeRva)(change);
  if (*reinterpret_cast<const uint32_t*>(tx + kTxChangesOff))
    reinterpret_cast<CommitFn>(g_base + kCommitRva)(p.query, &transaction, &tx);
  else
    (*reinterpret_cast<DeleteTransactionFn**>(tx))[3](tx, 1);
  return transaction != none ? 0 : 3;
}

// The add request: the part goes in beside one already in the slot (the fitting then takes the old one off).
int addItemAt(int invId, uint32_t item, const uint64_t parent[2], uint32_t slot)
{
  if (!addCheck())
    return -1;
  void* const mutex = reinterpret_cast<void*>(g_base + kAddMutex);
  reinterpret_cast<void (*)(void*)>(g_base + kAddLock)(mutex);
  int r = 1;
  void* const manager = *reinterpret_cast<void* const*>(g_base + kAddManager);
  void* const inventory = manager ? reinterpret_cast<void* (*)(void*, int)>(g_base + kAddFind)(manager, invId) : nullptr;
  if (!inventory)
    r = -1;
  else
  {
    AddRequestFields f;
    std::memcpy(f.parent, parent, 16);
    f.item = item;
    f.quantity = 1;
    f.slot = slot;
    if (reinterpret_cast<bool (*)(uint32_t)>(g_base + kAddValidate)(f.reason))
    {
      alignas(16) uint8_t request[0x200] = {};
      reinterpret_cast<void (*)(void*)>(g_base + kAddConstruct)(request);
      reinterpret_cast<void (*)(const AddRequestFields*, void*)>(g_base + kAddFill)(&f, request);
      reinterpret_cast<void (*)()>(g_base + kAddThread)();
      const uint32_t none = *reinterpret_cast<const uint32_t*>(g_base + kNoTransactionRva);
      uint32_t id = none;
      reinterpret_cast<void (*)(void*, uint32_t*, const void*, bool)>(g_base + kAddSubmit)(inventory, &id, request, false);
      reinterpret_cast<void (*)(void*)>(g_base + kAddDestroy)(request);
      r = id == none ? 1 : 0;
    }
  }
  reinterpret_cast<void (*)(void*)>(g_base + kAddUnlock)(mutex);
  return r;
}

int equip(int inv, const uint64_t guid[2], bool on, uint32_t reason)
{
  alignas(16) uint64_t g[4] = {guid[0], guid[1], 0, 0};
  return vh::invoke<int>(kEquip, int32_t(inv), reinterpret_cast<Any>(g), on ? TRUE : FALSE, reason);
}

// `item` as a child of `owner` (in `slot`), the fitted one first.
bool childIn(int inv, const uint64_t owner[2], uint32_t item, uint32_t slot, Part* out)
{
  Rec r;
  if (!recOf(inv, owner, &r))
    return false;
  bool found = false;
  for (uint32_t i = 0; i < r.kids() && i < 256; ++i)
  {
    Rec c;
    if (!childOf(inv, owner, i, &c) || c.item() != item || (slot && c.slot() != slot))
      continue;
    std::memcpy(out->guid, c.b, 16);
    out->slot = c.slot();
    out->item = item;
    out->fitted = c.fitted();
    found = true;
    if (out->fitted)
      break;
  }
  return found;
}

// One part fitted on the gun. "" when it's on; else what stopped it.
std::string fit(const Ped& p, uint32_t weapon, uint32_t part, uint32_t slot)
{
  Gun g;
  if (!readGun(p, weapon, &g))
    return "the gun isn't in your inventory";
  for (const Part& q : g.parts)
    if (q.item == part && q.slot == slot && q.fitted)
      return ""; // on already
  Purse purse;
  if (!purseOf(p, &purse))
    return "the inventory isn't ready";
  // The part of the gun that offers this slot (the gun's base part, or the gun itself).
  const std::vector<Offer> offers = slotOwners(purse, part, slot);
  uint64_t owner[2] = {0, 0};
  int64_t best = -1;
  for (const Offer& o : offers)
  {
    const bool onGun = (o.guid[0] == g.guid[0] && o.guid[1] == g.guid[1]) ||
                       std::any_of(g.parts.begin(), g.parts.end(), [&](const Part& q) {
                         return q.guid[0] == o.guid[0] && q.guid[1] == o.guid[1];
                       });
    if (onGun && o.fits > best)
      owner[0] = o.guid[0], owner[1] = o.guid[1], best = o.fits;
  }
  if (best < 0)
    return core::fmt("no slot %08X on this gun (%d offered elsewhere)", slot, int(offers.size()));
  Part f;
  bool have = childIn(g.inv, owner, part, slot, &f);
  if (!have)
  {
    int r = addItemTo(purse, part, owner, slot);
    if ((r == 6 || r == 3) && addItemAt(g.inv, part, owner, slot) == 0)
      r = 0;
    for (int i = 0; r == 0 && i < 20 && !have; ++i)
    {
      WAIT(i ? 100 : 0);
      have = childIn(g.inv, owner, part, slot, &f);
    }
    if (!have)
      return core::fmt("not booked (transaction %d)", r);
  }
  bool on = f.fitted;
  if (!on)
  {
    equip(g.inv, f.guid, true, f.slot);
    for (int i = 0; i < 10 && !on; ++i)
    {
      WAIT(i ? 50 : 0);
      Rec rec;
      on = recOf(g.inv, f.guid, &rec) && rec.fitted();
    }
  }
  if (!on)
    return "not fitted";
  // One part a slot: what the slot held before comes off (kept, unfitted).
  Gun now;
  if (readGun(p, weapon, &now))
    for (const Part& o : now.parts)
      if (o.slot == f.slot && o.fitted && (o.guid[0] != f.guid[0] || o.guid[1] != f.guid[1]))
        equip(g.inv, o.guid, false, 0);
  return "";
}

// The gun in your hands put away and drawn again, so the game builds it from its parts as they are now.
void redraw(const Ped& p, uint32_t weapon)
{
  uint64_t cur = 0;
  vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, reinterpret_cast<Any>(&cur), int32_t(0), FALSE);
  if (uint32_t(cur) != weapon)
    return;
  WEAPON::SET_CURRENT_PED_WEAPON(p, 0xA2719263u, TRUE, 0, FALSE, FALSE, 0);
  WAIT(0);
  WAIT(0);
  WEAPON::SET_CURRENT_PED_WEAPON(p, weapon, TRUE, 0, FALSE, FALSE, 0);
}

// The K17's light: the Tactical frame (CFE1986B) first, then the Brighthour Compact (2BED60DF).
constexpr uint32_t kK17 = 0x5875B5DCu;
struct Step
{
  uint32_t part, slot;
  const char* name;
};
const Step kK17Light[] = {{0xEF4D4D55u, 0xCFE1986Bu, "Tactical frame"},
                          {0x7FDAFDBCu, 0x2BED60DFu, "Brighthour Compact light"}};
} // namespace

bool dutyLight(const Ped& p)
{
  core::Ini ini;
  ini.load(core::iniPath());
  if (ini.geti("duty_weapon_light", 1) == 0 || !game::exists(p))
    return false;
  if (!(WEAPON::HAS_PED_GOT_WEAPON(p, kK17, 0, FALSE) & 0xFF))
    return false;
  if (!check())
    return false;
  bool all = true;
  for (const Step& s : kK17Light)
  {
    const std::string why = fit(p, kK17, s.part, s.slot);
    core::log("weapon parts: K17 %s: %s", s.name, why.empty() ? "on" : why.c_str());
    if (!why.empty())
    {
      all = false;
      break;
    }
  }
  redraw(p, kK17);
  return all;
}

// ---- The K17's light comes on while you aim ----
namespace
{
constexpr uint64_t kFreeAiming = 0xB41E31626C906982ull;   // IS_PLAYER_FREE_AIMING(player)
constexpr uint64_t kAimCam = 0x46F61F889670BA90ull;       // IS_AIM_CAM_ACTIVE()
constexpr uint64_t kWeaponObject = 0x650F4A03C4C6F56Cull; // GET_CURRENT_PED_WEAPON_ENTITY_INDEX(ped, 0)
constexpr uint64_t kLightIsOn = 0x0EDAF24C4F42011Dull;    // _IS_FLASHLIGHT_ON_WEAPON_OBJECT(object)
constexpr uint64_t kSetLight = 0xF293FF178DF6CD4Bull;     // _SET_FLASHLIGHT_ON_WEAPON_OBJECT(object, on)

int g_aimLight = -1;     // lpdfr.ini aim_light, read once
bool g_weLit = false;    // the light is on because LPDFR put it on (so LPDFR may put it off again)
Entity g_litObject{};
double g_aimEnded = 0;
double g_nextCheck = 0;
bool g_logged = false;

bool k17InHand(const Ped& p)
{
  uint64_t cur = 0;
  vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, reinterpret_cast<Any>(&cur), int32_t(0), FALSE);
  return uint32_t(cur) == kK17 || uint32_t(cur) == 0x857A5CD9u;
}

void lightOff()
{
  if (g_weLit && g_litObject.valid() && (ENTITY::DOES_ENTITY_EXIST(g_litObject) & 0xFF))
    vh::invoke<void>(kSetLight, g_litObject, FALSE);
  g_weLit = false;
  g_litObject = Entity{};
}
} // namespace

void aimTick(double now)
{
  if (g_aimLight < 0)
  {
    core::Ini ini;
    ini.load(core::iniPath());
    g_aimLight = ini.geti("aim_light", 1) != 0 ? 1 : 0;
  }
  if (!g_aimLight || now < g_nextCheck)
    return;
  g_nextCheck = now + 0.1;
  if (!game::has(kWeaponObject) || !game::has(kSetLight) || !game::has(kLightIsOn))
    return;
  const Ped p = game::me();
  const bool aiming = game::exists(p) && !game::dead(p) && !game::inVehicle(p) &&
                      ((game::has(kFreeAiming) && (vh::invoke<uint64_t>(kFreeAiming, game::playerId()) & 0xFF)) ||
                       (game::has(kAimCam) && (vh::invoke<uint64_t>(kAimCam) & 0xFF))) &&
                      k17InHand(p);
  if (aiming)
  {
    g_aimEnded = 0;
    const Entity gun = vh::invoke<Entity>(kWeaponObject, p, int32_t(0));
    if (!gun.valid() || !(ENTITY::DOES_ENTITY_EXIST(gun) & 0xFF))
      return;
    if (!(vh::invoke<uint64_t>(kLightIsOn, gun) & 0xFF))
    {
      vh::invoke<void>(kSetLight, gun, TRUE);
      g_weLit = true;
      g_litObject = gun;
      if (!g_logged)
      {
        g_logged = true;
        core::log("weapon parts: K17 light on while aiming: %s",
                  (vh::invoke<uint64_t>(kLightIsOn, gun) & 0xFF) ? "on" : "the game didn't turn it on (no light fitted?)");
      }
    }
    return;
  }
  // Off half a second after you lower the gun (not between shots or a quick re-aim), and only if LPDFR put it on.
  if (!g_weLit)
    return;
  if (g_aimEnded == 0)
    g_aimEnded = now;
  else if (now - g_aimEnded > 0.5)
    lightOff();
}

void clear()
{
  lightOff();
  g_aimLight = -1;
}
} // namespace weaponparts
