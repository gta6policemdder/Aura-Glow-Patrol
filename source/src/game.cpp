#include "game.h"
#include <cstdlib>

namespace game
{
void show(const Entity& e);
namespace
{
constexpr uint64_t kGetEntityModel = 0x6DEF2C9A2589560Cull;
constexpr uint64_t kGetPedNearbyPeds = 0x8173B594DC070A03ull;
constexpr uint64_t kGetPedNearbyVehicles = 0x05DEF27D30079634ull;
constexpr uint64_t kRequestModel = 0x9DB903CF05D701C5ull;
constexpr uint64_t kHasModelLoaded = 0x622A2E49ED7C4747ull;
constexpr uint64_t kModelNoLongerNeeded = 0xD742B065B5269106ull;

uint64_t rotl(uint64_t x, int r)
{
  return (x << r) | (x >> (64 - r));
}

uint64_t fmix(uint64_t k)
{
  k ^= k >> 33;
  k *= 0xff51afd7ed558ccdull;
  k ^= k >> 33;
  k *= 0xc4ceb9fe1a85ec53ull;
  k ^= k >> 33;
  return k;
}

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

// GET_PED_NEARBY_PEDS / _VEHICLES fill a script array: the first cell points at the array
// object, its third cell is the count and the entity references follow from the sixth cell.
template <typename Fill> std::vector<Entity> readEntityArray(Fill fill)
{
  std::vector<Entity> out;
  alignas(16) uint64_t buf[8] = {};
  fill(reinterpret_cast<Any>(buf));
  const uint64_t arr = buf[0];
  if (!readable(arr, 0x30))
    return out;
  const uint64_t* q = reinterpret_cast<const uint64_t*>(arr);
  const uint64_t count = q[2];
  if (count == 0 || count > 512 || !readable(arr + 0x28, size_t(count) * 16))
    return out;
  for (uint64_t i = 0; i < count; ++i)
  {
    Entity e;
    e.a = q[5 + i * 2];
    e.b = q[6 + i * 2];
    if (e.valid())
      out.push_back(e);
  }
  return out;
}

void sortByDistance(std::vector<Entity>& v)
{
  const Vector3 c = pos(me());
  std::sort(v.begin(), v.end(), [&](const Entity& a, const Entity& b) {
    return dist(pos(a), c) < dist(pos(b), c);
  });
}
}

Ped me()
{
  return PLAYER::PLAYER_PED_ID();
}

int playerId()
{
  return PLAYER::GET_PLAYER_INDEX();
}

Vehicle myVehicle()
{
  const Ped p = me();
  return inVehicle(p) ? vehicleOf(p) : Vehicle{};
}

bool exists(const Entity& e)
{
  return e.valid() && ENTITY::DOES_ENTITY_EXIST(e) != FALSE;
}

bool isPed(const Entity& e)
{
  return exists(e) && ENTITY::IS_ENTITY_A_PED(e) != FALSE;
}

bool isVehicle(const Entity& e)
{
  return exists(e) && ENTITY::IS_ENTITY_A_VEHICLE(e) != FALSE;
}

bool dead(const Entity& e)
{
  return !exists(e) || ENTITY::IS_ENTITY_DEAD(e) != FALSE;
}

Vector3 pos(const Entity& e)
{
  return ENTITY::GET_ENTITY_COORDS(e, FALSE);
}

// Headings: the game takes and gives radians in this build (0 north, turning anticlockwise; a value past 2 pi is
// ignored), as the natives audit found and the radio confirmed (every "heading ..." it ever said was "north").
// LPDFR works in degrees (0 north, 90 west): converted here, at the game. A value past 2 pi from the game (a build
// in degrees) switches the conversion off.
bool g_headingDegrees = false;

float headingFromGame(float raw)
{
  if (std::fabs(raw) > 6.3f)
    g_headingDegrees = true;
  float d = g_headingDegrees ? raw : raw * 57.29578f;
  d = std::fmod(d, 360.f);
  return d < 0.f ? d + 360.f : d;
}

float headingToGame(float deg)
{
  deg = std::fmod(deg, 360.f);
  if (deg < 0.f)
    deg += 360.f;
  return g_headingDegrees ? deg : deg * 0.01745329f;
}

float heading(const Entity& e)
{
  return headingFromGame(ENTITY::GET_ENTITY_HEADING(e));
}

float speed(const Entity& e)
{
  return ENTITY::GET_ENTITY_SPEED(e);
}

Vector3 offset(const Entity& e, float right, float forward, float up)
{
  return ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(e, vec(right, forward, up));
}

uint64_t model(const Entity& e)
{
  return e.valid() ? vh::invoke<uint64_t>(kGetEntityModel, e) : 0;
}

int health(const Entity& e)
{
  return ENTITY::GET_ENTITY_HEALTH(e);
}

Vector3 vec(float x, float y, float z)
{
  Vector3 v;
  v.x = x;
  v.y = y;
  v.z = z;
  return v;
}

float dist(Vector3 a, Vector3 b)
{
  const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float dist2d(Vector3 a, Vector3 b)
{
  const float dx = a.x - b.x, dy = a.y - b.y;
  return std::sqrt(dx * dx + dy * dy);
}

float distTo(const Entity& e)
{
  return exists(e) ? dist(pos(e), pos(me())) : 1e9f;
}

std::string ref(const Entity& e)
{
  return core::fmt("%llX:%llX", (unsigned long long)e.a, (unsigned long long)e.b);
}

// Model keys are the first half of MurmurHash3 x64-128 (seed 0) over the lower-case name.
uint64_t modelKey(const char* name)
{
  // A model the game has no name for, given by its key: "0xCA1803977EEBCB17".
  if (name[0] == '0' && (name[1] == 'x' || name[1] == 'X'))
    return std::strtoull(name + 2, nullptr, 16);
  std::string str(name);
  for (char& c : str)
    if (c >= 'A' && c <= 'Z')
      c = char(c + 32);
  const uint8_t* data = reinterpret_cast<const uint8_t*>(str.data());
  const size_t len = str.size(), blocks = len / 16;
  const uint64_t c1 = 0x87c37b91114253d5ull, c2 = 0x4cf5ad432745937full;
  uint64_t h1 = 0, h2 = 0;
  for (size_t i = 0; i < blocks; ++i)
  {
    uint64_t k1, k2;
    memcpy(&k1, data + i * 16, 8);
    memcpy(&k2, data + i * 16 + 8, 8);
    k1 *= c1, k1 = rotl(k1, 31), k1 *= c2, h1 ^= k1;
    h1 = rotl(h1, 27), h1 += h2, h1 = h1 * 5 + 0x52dce729;
    k2 *= c2, k2 = rotl(k2, 33), k2 *= c1, h2 ^= k2;
    h2 = rotl(h2, 31), h2 += h1, h2 = h2 * 5 + 0x38495ab5;
  }
  const uint8_t* tail = data + blocks * 16;
  uint64_t k1 = 0, k2 = 0;
  const size_t rest = len & 15;
  for (size_t i = rest; i > 8; --i)
    k2 ^= uint64_t(tail[i - 1]) << ((i - 9) * 8);
  if (rest > 8)
    k2 *= c2, k2 = rotl(k2, 33), k2 *= c1, h2 ^= k2;
  for (size_t i = std::min<size_t>(rest, 8); i > 0; --i)
    k1 ^= uint64_t(tail[i - 1]) << ((i - 1) * 8);
  if (rest > 0)
    k1 *= c1, k1 = rotl(k1, 31), k1 *= c2, h1 ^= k1;
  h1 ^= len, h2 ^= len;
  h1 += h2, h2 += h1;
  h1 = fmix(h1), h2 = fmix(h2);
  h1 += h2;
  return h1;
}

bool loadModel(uint64_t key, int timeoutMs)
{
  for (int waited = 0;; waited += 50)
  {
    vh::invoke<void>(kRequestModel, key, FALSE);
    if (vh::invoke<uint64_t>(kHasModelLoaded, key) & 0xFF)
      return true;
    if (waited >= timeoutMs)
      return false;
    WAIT(50);
  }
}

bool patrolModelReady(uint64_t key){
  return key && (vh::invoke<uint64_t>(kHasModelLoaded,key)&0xFF)!=0;
}
void requestModel(uint64_t key)
{
  if (key)
    vh::invoke<void>(kRequestModel, key, FALSE);
}

void releaseModel(uint64_t key)
{
  vh::invoke<void>(kModelNoLongerNeeded, key);
}

bool createPed(uint64_t key, Vector3 at, float heading, Ped* out)
{
  *out = Ped{};
  if (!spawnPed(key, at, headingToGame(heading), out) || !out->valid() || !exists(*out))
    return false;
  // Peds made through ViceHook start out invisible.
  show(*out);
  return true;
}

bool createVehicle(uint64_t key, Vector3 at, float heading, Vehicle* out)
{
  *out = Vehicle{};
  if (!spawnVehicle(key, at, headingToGame(heading), out) || !out->valid() || !exists(*out))
    return false;
  show(*out);
  VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(*out, FALSE, 0, FALSE);
  return true;
}

uint64_t vehicleLook(const Vehicle& v)
{
  uint64_t look = 0;
  for (int i = 0; i <= 20; ++i)
    if (VEHICLE::IS_VEHICLE_EXTRA_TURNED_ON(v, i))
      look |= 1ull << i;
  return look;
}

bool removeVehicle(Vehicle& v)
{
  if (!exists(v))
  {
    v = Vehicle{};
    return true;
  }
  ENTITY::SET_ENTITY_AS_MISSION_ENTITY(v, TRUE, TRUE);
  alignas(16) Entity cell = v;
  VEHICLE::DELETE_VEHICLE(reinterpret_cast<Any>(&cell));
  const bool gone = !ENTITY::DOES_ENTITY_EXIST(v);
  if (gone)
    v = Vehicle{};
  return gone;
}

void setInvincible(const Entity& e, bool on)
{
  ENTITY::SET_ENTITY_INVINCIBLE(e, on ? TRUE : FALSE);
}

void setHeading(const Entity& e, float h)
{
  ENTITY::SET_ENTITY_HEADING(e, headingToGame(h));
}

void teleport(const Entity& e, Vector3 at)
{
  ENTITY::SET_ENTITY_COORDS(e, at, FALSE, FALSE, FALSE, FALSE, -1.0f);
}

void show(const Entity& e)
{
  ENTITY::SET_ENTITY_VISIBLE(e, TRUE);
}

bool visible(const Entity& e)
{
  return ENTITY::IS_ENTITY_VISIBLE(e) != FALSE;
}

void hide(const Ped& p, bool hidden)
{
  ENTITY::SET_ENTITY_VISIBLE(p, hidden ? FALSE : TRUE);
  ENTITY::SET_ENTITY_COLLISION(p, hidden ? FALSE : TRUE, hidden ? FALSE : TRUE, FALSE);
  ENTITY::FREEZE_ENTITY_POSITION(p, hidden ? TRUE : FALSE);
  ENTITY::SET_ENTITY_INVINCIBLE(p, hidden ? TRUE : FALSE);
}

// Hands the player over to another ped and waits until the game reports it.
bool takeControl(const Ped& p)
{
  constexpr uint64_t kChangePlayerPed = 0x0AB768C90340657Cull;
  vh::invoke<uint64_t>(kChangePlayerPed, playerId(), p, TRUE, FALSE, FALSE);
  for (int i = 0; i < 30; ++i)
  {
    if (me() == p)
      return true;
    WAIT(50);
  }
  return me() == p;
}

void keep(const Entity& e)
{
  if (exists(e))
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
}

void release(const Entity& e)
{
  if (!exists(e))
    return;
  alignas(16) Entity cell = e;
  if (ENTITY::IS_ENTITY_A_PED(e))
    ENTITY::SET_PED_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&cell));
  else
    ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&cell));
}

bool isHuman(const Ped& p)
{
  return PED::IS_PED_HUMAN(p) != FALSE;
}

bool isPlayer(const Ped& p)
{
  return PED::IS_PED_A_PLAYER(p) != FALSE;
}

bool isCop(const Ped& p)
{
  static const uint32_t cop = core::joaat("COP");
  return PED::GET_PED_RELATIONSHIP_GROUP_HASH(p) == cop || PED::GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(p) == cop;
}

bool inVehicle(const Ped& p)
{
  return PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) != FALSE;
}

Vehicle vehicleOf(const Ped& p)
{
  return PED::GET_VEHICLE_PED_IS_USING(p, FALSE);
}

Ped driverOf(const Vehicle& v)
{
  return exists(v) ? VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, -1) : Ped{};
}

bool seatFree(const Vehicle& v, int seat)
{
  return VEHICLE::IS_VEHICLE_SEAT_FREE(v, seat) != FALSE;
}

bool seatIn(const Ped& p, const Vehicle& v, int seat)
{
  PED::SET_PED_INTO_VEHICLE(p, v, seat);
  return VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, seat) == p;
}

bool fleeing(const Ped& p)
{
  return PED::IS_PED_FLEEING(p) != FALSE;
}

bool damagedBy(const Entity& victim, const Entity& attacker)
{
  return ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(victim, attacker, TRUE, FALSE) != FALSE;
}

void ignoreWorld(const Ped& p, bool on)
{
  PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, on ? TRUE : FALSE);
  PED::SET_PED_KEEP_TASK(p, on ? TRUE : FALSE);
}

void clearTasks(const Ped& p, bool immediately)
{
  if (immediately)
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
  else
    TASK::CLEAR_PED_TASKS(p, FALSE, FALSE);
}

void scenario(const Ped& p, uint32_t hash)
{
  TASK::CLEAR_PED_TASKS(p, TRUE, FALSE);
  TASK::TASK_START_SCENARIO_IN_PLACE_HASH(p, hash, -1, TRUE, 0, -1.0f, FALSE);
}

void turnToFace(const Ped& p, const Entity& target)
{
  // The game keeps a standing ped's own heading: set the wanted heading, the entity heading and a turn
  // task together.
  const Vector3 a = pos(p), b = pos(target);
  float want = std::atan2(-(b.x - a.x), b.y - a.y) * 57.29578f;
  if (want < 0.f)
    want += 360.f;
  PED::SET_PED_DESIRED_HEADING(p, headingToGame(want));
  ENTITY::SET_ENTITY_HEADING(p, headingToGame(want));
  TASK::TASK_ACHIEVE_HEADING(p, headingToGame(want), 2000);
}

bool inScenario(const Ped& p)
{
  return PED::IS_PED_USING_ANY_SCENARIO(p, FALSE) != FALSE;
}

void standStill(const Ped& p, int ms)
{
  TASK::TASK_STAND_STILL(p, ms);
}

void fight(const Ped& p, const Ped& target)
{
  TASK::TASK_COMBAT_PED(p, target, 0, 16, 0, 0); // 16: the standard threat response (VISE's and GTA V's)
}

void follow(const Ped& p, const Ped& leader, Vector3 off, float pace)
{
  TASK::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(p, leader, off, pace, -1, 0.75f, TRUE, FALSE, FALSE, FALSE, FALSE);
}

void leaveVehicle(const Ped& p)
{
  TASK::TASK_LEAVE_ANY_VEHICLE(p, 0, 0);
}

void flee(const Ped& p, const Ped& from)
{
  // This build's layout is (ped, from, flee style, 64-bit flags): style 0 and no flags (as VISE and Kerosene's
  // tested calls). It used to be given 1000 and -1 (GTA V's distance and time), read as a style and every flag.
  TASK::TASK_FLEE_PED(p, from, 0, 0);
}

void fleeFrom(const Ped& p, Vector3 from)
{
  constexpr uint64_t kFleeCoord = 0x40B49B1BA7BD7DB7ull;
  if (has(kFleeCoord))
    TASK::TASK_FLEE_COORD(p, from, 0, 0);
  else
    flee(p, me());
}

bool runTo(const Ped& p, Vector3 at)
{
  constexpr uint64_t kGoToAnyMeans = 0x8705C177A43BB734ull;
  if (!exists(p) || !has(kGoToAnyMeans))
    return false;
  TASK::TASK_GO_TO_COORD_ANY_MEANS(p, at, 3.0f, Entity{}, FALSE, 0, -1.0f);
  return true;
}

bool inSight(const Entity& e)
{
  if (!exists(e) || distTo(e) > 120.f)
    return false;
  float x = 0, y = 0;
  return screenPos(pos(e), &x, &y) && x > -0.05f && x < 1.05f && y > -0.05f && y < 1.05f;
}

void sprint(const Ped& p)
{
  constexpr uint64_t kMoveBlend = 0x8E96ED3AE167D537ull;
  if (exists(p) && has(kMoveBlend))
    TASK::SET_PED_DESIRED_MOVE_BLEND_RATIO(p, 3.0f);
}

void handsUp(const Ped& p, const Ped& facing, int ms)
{
  TASK::TASK_HANDS_UP(p, ms, facing, -1, 0);
}

void arrestAnim(const Ped& officer, const Ped& suspect)
{
  TASK::TASK_ARREST_PED(officer, suspect);
}

bool beingArrested(const Ped& p)
{
  return TASK::IS_PED_BEING_ARRESTED(p) != 0;
}

void showCuffs(const Ped& p, bool on)
{
  PED::SET_ENABLE_HANDCUFFS(p, on ? TRUE : FALSE, FALSE);
}

void cuff(const Ped& p)
{
  TASK::CUFF_PED(p);
}

bool cuffed(const Ped& p)
{
  return TASK::IS_PED_CUFFED(p) != FALSE;
}

void uncuff(const Ped& p)
{
  TASK::UNCUFF_PED(p);
}

void armBasic(const Ped& p)
{
  WEAPON::_GIVE_WEAPON_COLLECTION_TO_PED(p, core::joaat("LOADOUT_CHEAT_BASIC_WEAPONS"), core::joaat("loadout"));
}

void setAccuracy(const Ped& p, int accuracy)
{
  PED::SET_PED_ACCURACY(p, accuracy);
}

bool removePed(Entity& p)
{
  if (!exists(p))
  {
    p = Entity{};
    return true;
  }
  if (p == me())
    return false;
  // A ped deleted in the middle of a scenario (with its prop in hand) can take the game down:
  // end every task first.
  TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
  ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
  alignas(16) Entity cell = p;
  PED::DELETE_PED(reinterpret_cast<Any>(&cell));
  if (ENTITY::DOES_ENTITY_EXIST(p))
  {
    cell = p;
    ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&cell));
  }
  const bool gone = !ENTITY::DOES_ENTITY_EXIST(p);
  if (gone)
    p = Entity{};
  return gone;
}

void haltVehicle(const Vehicle& v, const Ped& driver)
{
  VEHICLE::BRING_VEHICLE_TO_HALT(v, 8.f, 20000, FALSE, FALSE);
  if (exists(driver))
    TASK::TASK_VEHICLE_TEMP_ACTION(driver, v, 27, 20000); // 27: brake to a stop (VISE: the car stopped within 0.5 m)
}

Vector3 camPos()
{
  return CAM::GET_GAMEPLAY_CAM_COORD();
}

namespace
{
// 1 degrees, 2 radians, 0 not known yet. Learned from the gameplay camera (as Kerosene does): it looks at you,
// so whichever reading of its rotation points at you is the right one; 12 clear votes decide. Until then,
// radians (what build 1.0.2.1 uses).
int g_rotUnits = 0, g_degVotes = 0, g_radVotes = 0;

Vector3 dirFrom(Vector3 rot, bool degrees)
{
  const float k = degrees ? 0.01745329f : 1.f;
  const float px = rot.x * k, yz = rot.z * k;
  return vec(-std::sin(yz) * std::cos(px), std::cos(yz) * std::cos(px), std::sin(px));
}

void learnRotUnits(Vector3 rot)
{
  if (g_rotUnits)
    return;
  const Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD();
  Vector3 at = pos(me());
  at.z += 0.4f;
  float dx = at.x - cam.x, dy = at.y - cam.y, dz = at.z - cam.z;
  const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
  if (len < 0.5f || len > 15.f)
    return; // first person, or a camera somewhere else
  dx /= len, dy /= len, dz /= len;
  const Vector3 fd = dirFrom(rot, true), fr = dirFrom(rot, false);
  const float dd = fd.x * dx + fd.y * dy + fd.z * dz, dr = fr.x * dx + fr.y * dy + fr.z * dz;
  if (std::fabs(dd - dr) < 0.4f)
    return; // this angle can't tell them apart
  if (dd > 0.8f && dd > dr)
    ++g_degVotes;
  if (dr > 0.8f && dr > dd)
    ++g_radVotes;
  if (g_degVotes >= 12 && g_degVotes > g_radVotes * 4)
    g_rotUnits = 1;
  if (g_radVotes >= 12 && g_radVotes > g_degVotes * 4)
    g_rotUnits = 2;
  if (g_rotUnits)
    core::log("rotations are in %s", g_rotUnits == 1 ? "degrees" : "radians");
}

bool rotInDegrees()
{
  return g_rotUnits == 1;
}
}

float rotToDegrees(float a)
{
  return rotInDegrees() ? a : a * 57.29578f;
}

float degreesToRot(float d)
{
  return rotInDegrees() ? d : d * 0.01745329f;
}

bool modelBox(const Entity& e, Vector3* outMin, Vector3* outMax)
{
  constexpr uint64_t kDims = 0x2FAB58182347222Aull; // GET_MODEL_DIMENSIONS
  if (!exists(e) || !has(kDims))
    return false;
  alignas(16) float mn[8] = {}, mx[8] = {};
  vh::invoke<void>(kDims, model(e), reinterpret_cast<Any>(mn), reinterpret_cast<Any>(mx));
  const float w = mx[0] - mn[0], l = mx[1] - mn[1], h = mx[2] - mn[2];
  if (!std::isfinite(w) || !std::isfinite(l) || !std::isfinite(h) || l < 1.f || l > 30.f || w <= 0.f || h <= 0.f ||
      h > 15.f)
    return false;
  *outMin = vec(mn[0], mn[1], mn[2]);
  *outMax = vec(mx[0], mx[1], mx[2]);
  return true;
}

float halfLength(const Entity& e, float fallback)
{
  Vector3 mn{}, mx{};
  if (!modelBox(e, &mn, &mx))
    return fallback;
  return std::max(std::fabs(mn.y), std::fabs(mx.y));
}

bool hitchTrailer(const Vehicle& truck, const Vehicle& trailer)
{
  constexpr uint64_t kAttach = 0x7423906E9A963923ull, kTrailerOf = 0x613CF8BE307985DCull;
  if (!exists(truck) || !exists(trailer) || !has(kAttach))
    return false;
  VEHICLE::ATTACH_VEHICLE_TO_TRAILER(truck, trailer, 10.f);
  if (!has(kTrailerOf))
    return true; // can't check: take the game's word
  for (int i = 0; i < 10; ++i)
  {
    WAIT(0);
    alignas(16) Entity got{};
    if (VEHICLE::GET_VEHICLE_TRAILER_VEHICLE(truck, reinterpret_cast<Any>(&got)) && got == trailer)
      return true;
  }
  return false;
}

void attach(const Entity& child, const Entity& parent, Vector3 offset, float pitch)
{
  ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(child, parent, FALSE);
  ENTITY::ATTACH_ENTITY_TO_ENTITY(child, parent, 0, offset, vec(degreesToRot(pitch), 0.f, 0.f), FALSE, FALSE, FALSE,
                                  FALSE, 2);
}

void detach(const Entity& e)
{
  if (exists(e) && ENTITY::IS_ENTITY_ATTACHED(e))
    ENTITY::DETACH_ENTITY(e, TRUE, TRUE);
}

bool attached(const Entity& e)
{
  return exists(e) && ENTITY::IS_ENTITY_ATTACHED(e);
}

Vector3 camForward()
{
  const Vector3 r = CAM::GET_GAMEPLAY_CAM_ROT(2); // x pitch, z yaw
  learnRotUnits(r);
  const float pitch = rotToDegrees(r.x) * 0.01745329f, yaw = rotToDegrees(r.z) * 0.01745329f;
  Vector3 f{};
  f.x = -std::sin(yaw) * std::cos(pitch);
  f.y = std::cos(yaw) * std::cos(pitch);
  f.z = std::sin(pitch);
  return f;
}

bool clearLos(const Entity& from, const Entity& to)
{
  return ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(from, to, 17, FALSE) != FALSE;
}

Entity aimedAt()
{
  alignas(16) Entity target;
  if (!PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(playerId(), reinterpret_cast<Any>(&target)))
    return Entity{};
  return target;
}

namespace
{
// Moved far in an instant (a teleport): the world around isn't streamed in yet, so scans of it wait a
// few seconds.
bool justTeleported()
{
  static Vector3 s_last{};
  static unsigned long long s_at = 0, s_quietUntil = 0;
  const unsigned long long t = GetTickCount64();
  if (t - s_at < 250)
    return t < s_quietUntil;
  const Vector3 here = pos(me());
  if (s_at && dist(here, s_last) > 150.f && t - s_at < 3000)
    s_quietUntil = t + 4000;
  s_last = here, s_at = t;
  return t < s_quietUntil;
}
}

std::vector<Ped> nearbyPeds(float radius, int max)
{
  if (justTeleported())
    return {};
  const Ped self = me();
  const Vector3 c = pos(self);
  std::vector<Ped> out;
  auto take = [&](const Entity& e) {
    if (int(out.size()) >= max || e == self || std::find(out.begin(), out.end(), e) != out.end())
      return;
    if (!isPed(e) || isPlayer(e) || dist(pos(e), c) > radius)
      return;
    out.push_back(e);
  };
  if (nativeExists(kGetPedNearbyPeds))
    for (const Entity& e : readEntityArray([&](Any buf) {
           PED::GET_PED_NEARBY_PEDS(self, buf, -1);
         }))
      take(e);
  // (GET_CLOSEST_PED used to fill in when the list was empty; like GET_CLOSEST_VEHICLE it can crash the
  // game when the area around isn't loaded.)
  sortByDistance(out);
  return out;
}

std::vector<Vehicle> nearbyVehicles(float radius, int max)
{
  if (justTeleported())
    return {};
  const Ped self = me();
  const Vector3 c = pos(self);
  const Vehicle mine = myVehicle();
  std::vector<Vehicle> out;
  auto take = [&](const Entity& e) {
    if (int(out.size()) >= max || e == mine || std::find(out.begin(), out.end(), e) != out.end())
      return;
    if (!isVehicle(e) || dist(pos(e), c) > radius)
      return;
    out.push_back(e);
  };
  if (nativeExists(kGetPedNearbyVehicles))
    for (const Entity& e : readEntityArray([&](Any buf) {
           PED::GET_PED_NEARBY_VEHICLES(self, buf);
         }))
      take(e);
  // (GET_CLOSEST_VEHICLE used to fill in when the list was empty: it crashed the game when the area
  // around wasn't loaded yet, right after a teleport.)
  sortByDistance(out);
  return out;
}

void neverWanted(bool on)
{
  static int saved = -1;
  const Ped p = me();
  if (on)
  {
    if (saved < 0)
      saved = PLAYER::GET_MAX_WANTED_LEVEL();
    PLAYER::SET_MAX_WANTED_LEVEL(0);
    PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
  }
  else
  {
    PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE);
    PLAYER::SET_MAX_WANTED_LEVEL(saved > 0 ? saved : 5);
    saved = -1;
  }
}

namespace
{
volatile LONG* g_blipSlots = nullptr;
int g_blipSlotCount = 0;

void trackBlip(int blip, bool add)
{
  if (!g_blipSlots || !blip)
    return;
  for (int i = 0; i < g_blipSlotCount; ++i)
    if (add ? InterlockedCompareExchange(&g_blipSlots[i], LONG(blip), 0) == 0
            : InterlockedCompareExchange(&g_blipSlots[i], 0, LONG(blip)) == LONG(blip))
      return;
}
}

void blipRegistry(volatile LONG* slots, int count)
{
  g_blipSlots = slots;
  g_blipSlotCount = count;
}

void removeLeftoverBlips()
{
  if (!g_blipSlots)
    return;
  int removed = 0;
  for (int i = 0; i < g_blipSlotCount; ++i)
  {
    int b = int(InterlockedExchange(&g_blipSlots[i], 0));
    if (b && blipExists(b))
    {
      blipRemove(b);
      ++removed;
    }
  }
  if (removed)
    core::log("removed %d blips left by an earlier copy", removed);
}

// Tells the game a mission is running, so story missions and random events do not start.
void storyPaused(bool on)
{
  MISC::SET_MISSION_FLAG(on ? TRUE : FALSE);
}

int blipAdd(Vector3 at, const char* style, const char* icon)
{
  const int b = MAP::BLIP_ADD_FOR_COORDS(core::joaat(style), at);
  if (b && icon)
    HUD::SET_BLIP_SPRITE(b, core::joaat(icon), FALSE);
  trackBlip(b, true);
  return b;
}

void blipMove(int blip, Vector3 at)
{
  if (blip)
    HUD::SET_BLIP_COORDS(blip, at);
}

void blipColour(int blip, std::initializer_list<const char*> colours)
{
  // MAP::_BLIP_OVERRIDE_COLOUR (VISE): GTA VI's SET_BLIP_COLOUR, by HUD colour hash.
  constexpr uint64_t kOverrideColour = 0xB8122E322D15FD34ull;
  if (!blip || !has(kOverrideColour))
    return;
  for (const char* c : colours)
    if (vh::invoke<uint64_t>(kOverrideColour, int32_t(blip), TRUE, core::joaat(c)) & 0xFF)
      return;
  static bool s_logged = false;
  if (!s_logged)
  {
    s_logged = true;
    core::log("blip colour: none of the colours was taken (first: %s)", *colours.begin());
  }
}

void blipScale(int blip, float scale)
{
  if (blip)
    HUD::SET_BLIP_SCALE(blip, scale);
}

bool blipExists(int blip)
{
  return blip && HUD::DOES_BLIP_EXIST(blip) != FALSE;
}

void blipRemove(int& blip)
{
  if (!blip)
    return;
  trackBlip(blip, false);
  alignas(16) uint64_t cell[2] = {uint64_t(uint32_t(blip)), 0};
  HUD::REMOVE_BLIP(Any(reinterpret_cast<uintptr_t>(cell)));
  blip = 0;
}

bool gameFocused()
{
  const HWND fg = GetForegroundWindow();
  DWORD pid = 0;
  if (fg)
    GetWindowThreadProcessId(fg, &pid);
  return fg && pid == GetCurrentProcessId();
}

bool keyDown(int vk)
{
  return gameFocused() && (GetAsyncKeyState(vk) & 0x8000) != 0;
}

namespace
{
constexpr uint64_t kTaskVehicleChase = 0xFC9C4CACC3F7571Cull;
constexpr uint64_t kTaskVehicleDriveToCoord = 0x9A6288581D5D55D0ull;
constexpr uint64_t kTaskVehicleDriveWander = 0x62CC82FFB7FEBD6Aull;
constexpr uint64_t kTaskVehicleMissionPed = 0x0EA29A856BABAD72ull;
constexpr uint64_t kTaskEnterVehicle = 0xB92F63573DF1AF55ull;
constexpr uint64_t kTaskGoToEntity = 0x14F2E77D95F8EDBAull;
constexpr uint64_t kSetIndicators = 0x1561A233A564614Aull;
constexpr uint64_t kSetEngineOn = 0x3465D18749B305EBull;
constexpr uint64_t kEngineHealth = 0xBC4DDF7E6F240053ull;
constexpr uint64_t kIsPedArmed = 0xF5C1568E3496F097ull;
constexpr uint64_t kIsVehicleStopped = 0x8CECADBE873CCEE5ull;

struct Known
{
  uint64_t id;
  int state; // 0 unknown, 1 there, 2 missing
};
std::vector<Known> g_known;
}

namespace
{
std::vector<Entity> g_claims;
}

void claim(const Entity& e)
{
  if (e.valid() && !claimed(e))
    g_claims.push_back(e);
}

void unclaim(const Entity& e)
{
  g_claims.erase(std::remove(g_claims.begin(), g_claims.end(), e), g_claims.end());
}

bool claimed(const Entity& e)
{
  return std::find(g_claims.begin(), g_claims.end(), e) != g_claims.end();
}

bool speak(const Ped& p, uint32_t context, const Entity& to)
{
  constexpr uint64_t kPlaySpeech = 0xD72BDB9D71FB0122ull;
  if (!exists(p) || dead(p) || !has(kPlaySpeech))
    return false;
  // The request as the game's scripts fill it (VISE: docs/re-deep/ambient-speech-1.0.2.1.md, section 2):
  // +0x10 context, +0x14 force (play even over a line in progress), +0x18 variation (-1: the game picks),
  // +0x1C params 0xA7D938A5, +0x24 = 4, +0x28 = 2, +0x2C the entity spoken to, +0x40 flags.
  alignas(16) uint8_t req[0x60] = {};
  auto put32 = [&](size_t at, uint32_t v) { memcpy(req + at, &v, 4); };
  put32(0x10, context);
  put32(0x14, 1);
  put32(0x18, 0xFFFFFFFFu);
  put32(0x1C, 0xA7D938A5u);
  put32(0x24, 4);
  put32(0x28, 2);
  if (to.valid())
    memcpy(req + 0x2C, &to, sizeof(Entity));
  const uint64_t flags = 0x0001010100000002ull;
  memcpy(req + 0x40, &flags, 8);
  const bool ok = vh::invoke<bool>(kPlaySpeech, p, Any(reinterpret_cast<uintptr_t>(req)));
  core::log("speech %08X on %s: %s", context, ref(p).c_str(), ok ? "played" : "refused");
  return ok;
}

namespace
{
std::vector<Entity> g_casualties;
}

std::vector<std::pair<Entity, unsigned long long>> g_deathAt;

double deadFor(const Ped& p)
{
  for (const auto& d : g_deathAt)
    if (d.first == p)
      return double(GetTickCount64() - d.second) / 1000.0;
  return 0.0;
}

void noteCasualty(const Ped& p)
{
  if (p.valid() && std::find(g_casualties.begin(), g_casualties.end(), p) == g_casualties.end())
  {
    g_casualties.push_back(p);
    g_deathAt.push_back({p, GetTickCount64()});
    if (g_deathAt.size() > 64)
      g_deathAt.erase(g_deathAt.begin());
  }
  if (g_casualties.size() > 64)
    g_casualties.erase(g_casualties.begin());
}

void wander(const Ped& p)
{
  if (exists(p) && !dead(p))
    TASK::TASK_WANDER_STANDARD(p, 10.f, 10);
}

bool reviveOnFeet(const Ped& p)
{
  if (!exists(p))
    return false;
  if (dead(p))
    PED::RESURRECT_PED(p);
  PED::REVIVE_INJURED_PED(p);
  ENTITY::SET_ENTITY_HEALTH(p, ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE), Entity{}, FALSE, FALSE);
  TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
  return !dead(p);
}

std::vector<Ped> casualties(Vector3 around, float radius)
{
  g_casualties.erase(std::remove_if(g_casualties.begin(), g_casualties.end(), [](const Entity& e) { return !exists(e); }),
                     g_casualties.end());
  std::vector<Ped> out;
  for (const Entity& e : g_casualties)
    if (dist(pos(e), around) < radius)
      out.push_back(e);
  return out;
}

void forgetCasualty(const Ped& p)
{
  g_casualties.erase(std::remove(g_casualties.begin(), g_casualties.end(), p), g_casualties.end());
}

bool has(uint64_t id)
{
  for (Known& k : g_known)
    if (k.id == id)
      return k.state == 1;
  const bool there = nativeExists(id) != FALSE;
  g_known.push_back({id, there ? 1 : 2});
  if (!there)
    core::log("native %016llX is not in this game build", (unsigned long long)id);
  return there;
}

bool driveTo(const Ped& driver, const Vehicle& v, Vector3 at, float speed, int style, float stopRange)
{
  if (!exists(driver) || !exists(v) || !has(kTaskVehicleDriveToCoord))
    return false;
  TASK::TASK_VEHICLE_DRIVE_TO_COORD(driver, v, at, speed, 0, 0, style, stopRange, -1.f);
  return true;
}

bool driveWander(const Ped& driver, const Vehicle& v, float speed, int style)
{
  if (!exists(driver) || !exists(v) || !has(kTaskVehicleDriveWander))
    return false;
  TASK::TASK_VEHICLE_DRIVE_WANDER(driver, v, speed, Hash(style), FALSE);
  return true;
}

bool driveFlee(const Ped& driver, const Vehicle& v, const Ped& from, float speed)
{
  if (!exists(driver) || !exists(v))
    return false;
  if (has(kTaskVehicleMissionPed))
  {
    // A flee with no end: given a "far enough" of 300 m the driver stopped there, got out and went back to being
    // a normal driver. Driving as well and as hard as the game lets them.
    constexpr uint64_t kAbility = 0xFBD03A3C4E6A0057ull, kAggression = 0x35EFB1C358CE09F7ull;
    if (has(kAbility))
      PED::SET_DRIVER_ABILITY(driver, 1.0f);
    if (has(kAggression))
      PED::SET_DRIVER_AGGRESSIVENESS(driver, 1.0f);
    TASK::TASK_VEHICLE_MISSION_PED_TARGET(driver, v, from, 8, speed, Hash(drive::kReckless), 100000.f, -1.f, TRUE);
    return true;
  }
  return driveWander(driver, v, speed, drive::kRushed);
}

bool driveChase(const Ped& driver, const Vehicle& v, const Ped& target)
{
  if (!exists(driver) || !exists(target))
    return false;
  if (has(kTaskVehicleChase))
  {
    TASK::TASK_VEHICLE_CHASE(driver, target, 0);
    return true;
  }
  if (exists(v) && has(kTaskVehicleMissionPed))
  {
    TASK::TASK_VEHICLE_MISSION_PED_TARGET(driver, v, target, 7, 40.f, Hash(drive::kRushed), 8.f, -1.f, TRUE);
    return true;
  }
  return false;
}

void unhalt(const Ped& driver, const Vehicle& v)
{
  if (!exists(v))
    return;
  if (has(0xF043FD1068E2C789ull))
    VEHICLE::STOP_BRINGING_VEHICLE_TO_HALT(v);
  engine(v, true);
  if (exists(driver))
  {
    TASK::CLEAR_PED_TASKS(driver, FALSE, FALSE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(driver, FALSE);
  }
}

void resumeDriving(const Ped& driver, const Vehicle& v)
{
  if (!exists(driver) || !exists(v))
    return;
  if (has(0xF043FD1068E2C789ull))
    VEHICLE::STOP_BRINGING_VEHICLE_TO_HALT(v);
  TASK::CLEAR_PED_TASKS(driver, FALSE, FALSE); // ends the roadside "brake" action
  indicators(v, true, false);                 // signal out
  engine(v, true);
  PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(driver, FALSE);
  if (!driveWander(driver, v, 14.f, drive::kNormal))
    driveTo(driver, v, offset(v, 0.f, 200.f, 0.f), 14.f, drive::kNormal, 5.f);
  PED::SET_PED_KEEP_TASK(driver, TRUE); // keeps driving after it's no longer ours
}

bool roadsideSpot(const Vehicle& v, Vector3* out)
{
  constexpr uint64_t kSideOfRoad = 0x737FF61BE90B904Eull;
  if (!exists(v) || !has(kSideOfRoad))
    return false;
  const Vector3 at = pos(v);
  const Vector3 ahead = offset(v, 0.f, 1.f, 0.f), right = offset(v, 1.f, 0.f, 0.f);
  const float fx = ahead.x - at.x, fy = ahead.y - at.y, rx = right.x - at.x, ry = right.y - at.y;
  bool haveLeft = false;
  Vector3 leftSpot{};
  for (float d : {35.f, 50.f, 25.f, 65.f})
  {
    const Vector3 probe = offset(v, 0.f, d, 0.f);
    alignas(16) float side[4] = {0, 0, 0, 0};
    if (!PATHFIND::GET_POSITION_BY_SIDE_OF_ROAD(probe, -1, Any(reinterpret_cast<uintptr_t>(side))))
      continue;
    const Vector3 s = vec(side[0], side[1], side[2]);
    if (s.x == 0.f && s.y == 0.f)
      continue;
    const float dx = s.x - at.x, dy = s.y - at.y;
    const float along = dx * fx + dy * fy, across = dx * rx + dy * ry;
    // Ahead of the car, near its road (not a parallel street), not a full u-turn away.
    if (along < 12.f || along > d + 25.f || std::fabs(across) > 14.f)
      continue;
    if (across > 0.5f)
    {
      *out = s;
      return true;
    }
    if (!haveLeft)
      haveLeft = true, leftSpot = s;
  }
  if (haveLeft)
  {
    // Only the left side (a one-way street or the median side): still better than the middle of the lane.
    *out = leftSpot;
    return true;
  }
  return false;
}

void siren(const Vehicle& v, bool on)
{
  constexpr uint64_t kSetSiren = 0xBF8DB1700AE93DC1ull, kActAsIfSirenOn = 0x313396396BBC68B5ull,
                     kMutedSirens = 0xA8F21F3C1960BF50ull;
  if (!exists(v))
    return;
  // SET_VEHICLE_ACT_AS_IF_HAS_SIREN_ON (read for years as "AI can use the siren" and set FALSE, which told the car
  // its siren was off): the car behaves as an emergency vehicle with its siren on, its lights included.
  if (has(kActAsIfSirenOn))
    vh::invoke<void>(kActAsIfSirenOn, v, on ? TRUE : FALSE);
  if (has(kMutedSirens))
    vh::invoke<void>(kMutedSirens, v, FALSE);
  if (has(kSetSiren))
    vh::invoke<void>(kSetSiren, v, on ? TRUE : FALSE);
  // The light bar itself: in GTA VI SET_VEHICLE_SIREN only sets the siren flag; the emergency lights are
  // the vehicle's light controller, "special lights" (mode 4 of the siren controller, VISE's notes).
  constexpr uint64_t kSpecialLights = 0x1B9107B9A2DDFF65ull;
  if (has(kSpecialLights))
    vh::invoke<void>(kSpecialLights, v, on ? TRUE : FALSE);
}

bool sirenOn(const Vehicle& v)
{
  constexpr uint64_t kIsSirenOn = 0x2BD8340A7E0612F6ull;
  return exists(v) && has(kIsSirenOn) && VEHICLE::IS_VEHICLE_SIREN_ON(v) != FALSE;
}

void setWaypoint(Vector3 at)
{
  constexpr uint64_t kSetWaypoint = 0x43D5F41AED047FF0ull; // HUD::_SET_NEW_WAYPOINT_AT_COORD (VISE)
  if (has(kSetWaypoint))
    vh::invoke<void>(kSetWaypoint, at.x, at.y, at.z, int32_t(0));
}

void clearWaypoint()
{
  constexpr uint64_t kWaypointOff = 0xFDF2CBC60573BE17ull;
  if (has(kWaypointOff))
    vh::invoke<void>(kWaypointOff);
}

bool screenPos(Vector3 at, float* x, float* y)
{
  constexpr uint64_t kWorldToScreen = 0x3374F13934AF2850ull;
  if (!has(kWorldToScreen))
    return false;
  alignas(16) float sx[4] = {0, 0, 0, 0}, sy[4] = {0, 0, 0, 0};
  if (!GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(at, Any(reinterpret_cast<uintptr_t>(sx)), Any(reinterpret_cast<uintptr_t>(sy))))
    return false;
  if (sx[0] <= 0.f || sx[0] >= 1.f || sy[0] <= 0.f || sy[0] >= 1.f)
    return false;
  *x = sx[0];
  *y = sy[0];
  return true;
}

bool applyPreset(const Vehicle& v, uint32_t preset)
{
  constexpr uint64_t kApplyPreset = 0x6641A3E95C5A9BCFull; // VEHICLE::_APPLY_VEHICLE_PRESET_BY_HASH (VISE)
  if (!exists(v) || !has(kApplyPreset))
    return false;
  vh::invoke<void>(kApplyPreset, v, preset);
  return true;
}

void indicators(const Vehicle& v, bool left, bool right)
{
  if (!exists(v) || !has(kSetIndicators))
    return;
  // Light 0 is the right side, 1 the left (as in earlier games).
  VEHICLE::SET_VEHICLE_INDICATOR_LIGHTS(v, 1, left ? TRUE : FALSE);
  VEHICLE::SET_VEHICLE_INDICATOR_LIGHTS(v, 0, right ? TRUE : FALSE);
}

void engine(const Vehicle& v, bool on)
{
  if (exists(v) && has(kSetEngineOn))
    VEHICLE::SET_VEHICLE_ENGINE_ON(v, on ? TRUE : FALSE, TRUE, TRUE);
}

float engineHealth(const Vehicle& v)
{
  if (!exists(v) || !has(kEngineHealth))
    return 1000.f;
  return VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v);
}

bool stopped(const Vehicle& v)
{
  if (!exists(v))
    return true;
  if (has(kIsVehicleStopped))
    return VEHICLE::IS_VEHICLE_STOPPED(v) != FALSE;
  return speed(v) < 0.5f;
}

bool goTo(const Ped& p, const Entity& target, float stopDistance, float pace)
{
  if (!exists(p) || !exists(target) || !has(kTaskGoToEntity))
    return false;
  TASK::TASK_GO_TO_ENTITY(p, target, -1, stopDistance, pace);
  return true;
}

bool enterVehicle(const Ped& p, const Vehicle& v, int seat, float pace)
{
  if (!exists(p) || !exists(v) || !has(kTaskEnterVehicle))
    return false;
  TASK::TASK_ENTER_VEHICLE(p, v, 20000, seat, pace, 1);
  return true;
}

bool armed(const Ped& p)
{
  return exists(p) && has(kIsPedArmed) && WEAPON::IS_PED_ARMED(p, 6) != FALSE;
}
}
