#include "police.h"

namespace uniform
{
void settle(const Ped& officer, const Ped& own);
namespace
{
struct Option
{
  const char* label;
  const char* model;
};
const Option kOptions[] = {
    {"Patrol officer (male) A", "s_m_x_vb_policeambient_00"},
    {"Patrol officer (male) B", "s_m_x_bv_policeambient_00"},
    {"Patrol officer (male) C", "s_m_x_ca_policeambient_00"},
    {"Patrol officer (male) D", "s_m_x_ha_policeambient_00"},
    {"Patrol officer (male) E", "s_m_x_lc_policeambient_00"},
    {"Patrol officer (male) F", "s_m_x_mc_policeambient_00"},
    {"Patrol officer (female) A", "s_f_x_vb_policeambient_00"},
    {"Patrol officer (female) B", "s_f_x_bv_policeambient_00"},
    {"Patrol officer (female) C", "s_f_x_ca_policeambient_00"},
    {"Patrol officer (female) D", "s_f_x_ha_policeambient_00"},
    {"Motorcycle officer (male)", "s_m_x_vc_policebike_00"},
    {"Motorcycle officer (female)", "s_f_x_vc_policebike_00"},
    {"Air unit pilot", "s_m_x_vc_policehelicopter_00"},
    {"SWAT (light armor)", "s_m_x_aa_lightarmoredswat_00"},
    {"SWAT (heavy armor)", "s_m_x_aa_armoredswat_00"},
    {"Park ranger (female)", "s_f_x_aa_parkranger_00"},
};
constexpr int kCount = int(sizeof(kOptions) / sizeof(kOptions[0]));

// Survives a hot reload in the shared block: [0..1] your own character, [2..3] the uniform ped,
// [4..6] where your character stood (float bits), [7] 1 while wearing a uniform.
volatile uint64_t* g_slots = nullptr;
Ped g_original, g_officer;
Vector3 g_home;
double g_deadSince = 0, g_showUntil = 0;
bool g_adopted = false;

void store()
{
  if (!g_slots)
    return;
  const bool on = g_original.valid();
  g_slots[0] = g_original.a;
  g_slots[1] = g_original.b;
  g_slots[2] = g_officer.a;
  g_slots[3] = g_officer.b;
  uint32_t bits[3];
  memcpy(bits, &g_home, sizeof(bits));
  g_slots[4] = bits[0];
  g_slots[5] = bits[1];
  g_slots[6] = bits[2];
  g_slots[7] = on ? 1 : 0;
}

void adopt()
{
  g_adopted = true;
  if (!g_slots || g_slots[7] != 1)
    return;
  g_original.a = g_slots[0];
  g_original.b = g_slots[1];
  g_officer.a = g_slots[2];
  g_officer.b = g_slots[3];
  const uint32_t bits[3] = {uint32_t(g_slots[4]), uint32_t(g_slots[5]), uint32_t(g_slots[6])};
  memcpy(&g_home, bits, sizeof(bits));
  g_showUntil = core::now() + 5.0;
  core::log("uniform: picked up from an earlier copy (character %s, uniform %s)", game::ref(g_original).c_str(),
            game::ref(g_officer).c_str());
  if (game::exists(g_officer) && game::me() == g_officer)
    settle(g_officer, g_original);
}

void forget()
{
  g_original = Ped{};
  g_officer = Ped{};
  g_deadSince = 0;
  store();
}
}

void bind(volatile uint64_t* slots)
{
  g_slots = slots;
}

bool wearing()
{
  return g_original.valid();
}

bool put(int index)
{
  if (index < 0 || index >= kCount)
    return false;
  if (wear(kOptions[index].model, false))
    return true;
  core::notify("Could not change into this uniform (see lpdfr.log).");
  return false;
}

// The officer you now play was made as a street ped: whatever it was given to do as one (wander, its own
// reactions) is cleared, so only your stick moves it (left on, it can pull you off your line as you run).
// Its walk and run are a street ped's too: the ped's walk style is cleared and it takes your own character's
// personality (in GTA VI the personality picks the walk and run animations; a street model's can weave as it runs).
void settle(const Ped& officer, const Ped& own)
{
  constexpr uint64_t kClearWalkStyle = 0xBA5FD42BD0178906ull; // PED::_CLEAR_PED_WALK_STYLE (VISE)
  constexpr uint64_t kGetPersonality = 0xD7A983AE08CAD2D6ull; // PED::_GET_PED_PERSONALITY (VISE)
  constexpr uint64_t kSetPersonality = 0x52D2DBC84749BCF1ull; // PED::_SET_PED_PERSONALITY
  game::clearTasks(officer, true);
  game::ignoreWorld(officer, false);
  if (game::has(kClearWalkStyle))
    vh::invoke<void>(kClearWalkStyle, officer);
  // You play the officer: in the player's group (PLAYER), as the game puts the ped it hands you. Not the police
  // group (COP): the police can't shoot or punch people the way the player does. (An earlier version copied the
  // hidden character's group, which was COP, and left you unable to attack anyone.)
  {
    const Hash player = core::joaat("PLAYER"), was = PED::GET_PED_RELATIONSHIP_GROUP_HASH(officer);
    if (was != player)
      PED::SET_PED_RELATIONSHIP_GROUP_HASH(officer, player);
    core::log("uniform: relationship group %08X -> %08X (PLAYER)", uint32_t(was),
              uint32_t(PED::GET_PED_RELATIONSHIP_GROUP_HASH(officer)));
  }
  if (game::exists(own) && game::has(kGetPersonality) && game::has(kSetPersonality))
  {
    const uint32_t mine = uint32_t(vh::invoke<uint64_t>(kGetPersonality, own));
    const uint32_t theirs = uint32_t(vh::invoke<uint64_t>(kGetPersonality, officer));
    if (mine != 0 && mine != theirs)
      vh::invoke<void>(kSetPersonality, officer, mine);
    const uint32_t now = uint32_t(vh::invoke<uint64_t>(kGetPersonality, officer));
    core::log("uniform: walk style cleared; personality %08X -> %08X (yours %08X)", theirs, now, mine);
  }
}

bool wear(const char* model, bool quiet)
{
  const Ped self = game::me();
  if (game::inVehicle(self))
  {
    if (!quiet)
      core::notify("Get out of the vehicle to change.");
    return false;
  }
  struct
  {
    const char* model;
  } o{model};
  const uint64_t key = game::modelKey(o.model);
  if (!game::loadModel(key, 8000))
  {
    core::log("uniform: model %s (%016llX) did not load", o.model, (unsigned long long)key);
    return false;
  }
  // The model is there: only now take the current uniform off (a failed load keeps it on).
  if (wearing())
  {
    takeOff();
    if (wearing())
    {
      game::releaseModel(key);
      return false;
    }
  }
  const Ped original = game::me();
  const Vector3 at = game::pos(original);
  const float h = game::heading(original);
  Ped officer;
  const bool made = game::createPed(key, game::vec(at.x, at.y, at.z + 0.3f), h, &officer);
  game::releaseModel(key);
  if (!made)
  {
    core::log("uniform: could not spawn %s", o.model);
    return false;
  }
  game::keep(officer);
  game::keep(original);
  if (!game::takeControl(officer))
  {
    core::log("uniform: the game did not hand you %s", o.model);
    game::removePed(officer);
    return false;
  }
  game::hide(original, true);
  game::teleport(original, game::vec(at.x, at.y, at.z - 25.f));
  game::teleport(officer, at);
  game::setHeading(officer, h);
  settle(officer, original);
  g_original = original;
  g_officer = officer;
  game::show(officer);
  g_home = at;
  g_showUntil = core::now() + 5.0;
  store();
  core::log("uniform: now wearing %s (visible %d)", o.model, game::visible(officer) ? 1 : 0);
  return true;
}

bool respawnAt(Vector3 at, float heading)
{
  const Ped dead = g_officer;
  const uint64_t key = game::model(dead);
  if (!key || !game::loadModel(key, 8000))
  {
    core::log("uniform: respawn: the officer model did not load");
    return false;
  }
  Ped officer;
  const bool made = game::createPed(key, game::vec(at.x, at.y, at.z + 0.3f), heading, &officer);
  game::releaseModel(key);
  if (!made)
    return false;
  game::keep(officer);
  if (!game::takeControl(officer))
  {
    core::log("uniform: respawn: the game did not hand you the new officer");
    game::removePed(officer);
    return false;
  }
  game::teleport(officer, at);
  game::setHeading(officer, heading);
  settle(officer, g_original);
  game::show(officer);
  g_officer = officer;
  g_deadSince = 0;
  g_home = at;
  g_showUntil = core::now() + 5.0;
  store();
  // The fallen officer stays where they fell; the game cleans the body up.
  game::release(dead);
  core::log("uniform: respawned at %.0f, %.0f", at.x, at.y);
  return true;
}

void takeOff()
{
  if (!wearing())
    return;
  const Ped cur = game::me();
  if (!game::exists(g_original))
  {
    core::log("uniform: your own character is gone");
    core::notify("Your own character could not be restored.");
    forget();
    return;
  }
  const bool playing = cur == g_officer;
  const Vector3 at = playing ? game::pos(cur) : g_home;
  const float h = playing ? game::heading(cur) : 0.f;
  game::teleport(g_original, at);
  game::setHeading(g_original, h);
  game::hide(g_original, false);
  game::show(g_original);
  if (playing && !game::takeControl(g_original))
  {
    core::log("uniform: the game did not hand your character back");
    game::hide(g_original, true);
    core::notify("Could not change back (see lpdfr.log).");
    return;
  }
  Ped officer = g_officer;
  if (officer != game::me())
    game::removePed(officer);
  game::release(g_original);
  forget();
  core::log("uniform: back in your own clothes");
}

void tick(double now)
{
  if (!g_adopted)
    adopt();
  if (!wearing())
    return;
  const Ped cur = game::me();
  if (cur != g_officer)
  {
    core::log("uniform: the game switched characters; your own character is shown again");
    if (game::exists(g_original))
    {
      game::teleport(g_original, g_home);
      game::hide(g_original, false);
      game::release(g_original);
    }
    if (game::exists(g_officer))
      game::release(g_officer);
    forget();
    return;
  }
  if (now < g_showUntil && !game::visible(cur))
    game::show(cur);
  if (game::dead(cur))
  {
    if (g_deadSince == 0)
      g_deadSince = now;
    else if (now - g_deadSince > 4.0)
    {
      // On duty: back at the nearest station as a new officer of the same department.
      Vector3 at;
      float h = 0.f;
      if (duty::on() && duty::respawnSpot(&at, &h) && respawnAt(at, h))
      {
        duty::onRespawned();
        return;
      }
      core::log("uniform: the officer died: back to your own character");
      takeOff();
    }
  }
  else
    g_deadSince = 0;
}

ui::Page picker(std::function<void()> done)
{
  return {"Choose your uniform", [done](ui::Items& items) {
              items.push_back(ui::action("Keep my own clothes", "Go on duty as you are.", [done] {
                if (wearing())
                  takeOff();
                done();
              }));
              items.push_back(ui::section("Uniforms"));
              for (int i = 0; i < kCount; ++i)
                items.push_back(ui::action(kOptions[i].label, "Change into this uniform and go on duty.", [i, done] {
                  if (put(i))
                    done();
                }));
            }};
}
}
