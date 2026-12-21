// A partner: an officer of your department who rides with you all shift. In the car they take the passenger
// seat; on foot they stay at your shoulder. On a traffic stop they cover the passenger side of the car you pulled
// over; when someone fights or shoots they take them on; in a foot chase they run the suspect down. Settings
// (Partner) or the radio page brings one; they go home when your shift ends. lpdfr.ini: partner=1.
#include "police.h"
#include "realism.h"
#include "radio.h"
#include "fleet.h"
#include "officer_turn.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace partner
{
bool enabled = false;

namespace
{
Ped g_p;
int g_blip = 0;
double g_next = 0, g_nextLine = 0;
bool g_wasOnDuty = false, g_toldDown = false;
// Fallen partner: when (the body is let go after a minute and another officer is sent). You dying: when you were
// last seen dead, and since when you're up again.
double g_downAt = 0;
bool g_meDead = false;
double g_meUpAt = 0;
enum class Doing
{
  Follow,
  Ride,
  Cover,
  Fight,
  Chase
};
Doing g_doing = Doing::Follow;
Ped g_target;
double g_retaskAt = 0;

// Something to say about what they just started doing: once each time it starts (not while it goes on), at most
// one line every 25 seconds, never one of the last few lines again.
Doing g_saidFor = Doing::Follow;
Ped g_saidAbout;
std::vector<const char*> g_lastLines;

void line(Doing about, const Ped& who, const char* const* lines, int n, double now)
{
  if (!game::exists(g_p) || (about == g_saidFor && who == g_saidAbout))
    return; // already said something about this
  if (voice::transmitting())
    return; // you're on the radio: not talked over (not marked said, so it can still come once you let go)
  g_saidFor = about, g_saidAbout = who;
  if (now < g_nextLine)
    return;
  std::vector<const char*> fresh;
  for (int i = 0; i < n; ++i)
    if (std::find(g_lastLines.begin(), g_lastLines.end(), lines[i]) == g_lastLines.end())
      fresh.push_back(lines[i]);
  if (fresh.empty())
    return;
  const char* l = fresh[size_t(core::randInt(0, int(fresh.size()) - 1))];
  g_lastLines.push_back(l);
  if (g_lastLines.size() > 8)
    g_lastLines.erase(g_lastLines.begin());
  g_nextLine = now + 25.0;
  radio::pedSay(g_p, l, true);
}

Ped nearestThreat(float within)
{
  Ped best;
  float bestD = within;
  std::vector<Ped> all = callouts::hostiles();
  for (const Ped& p : pursuit::fighters())
    all.push_back(p);
  for (const Ped& p : scene::attackers()) // anyone armed attacking you or an officer
    all.push_back(p);
  // And what they see themselves: anyone armed close by firing, or fighting you or them (not police, not in cuffs).
  constexpr uint64_t kIsShooting = 0x32F80E5ECB9E97D7ull, kInCombatWith = 0x9959D871B7A60E03ull;
  const Ped me = game::me();
  for (const Ped& p : game::nearbyPeds(within, 32))
  {
    if (!game::exists(p) || game::dead(p) || p == me || p == g_p || game::isPlayer(p) || !game::isHuman(p) ||
        game::isCop(p) || contacts::inCustody(p) || !game::armed(p))
      continue;
    const bool firing = game::has(kIsShooting) && (vh::invoke<uint64_t>(kIsShooting, p) & 0xFF);
    const bool fighting = game::has(kInCombatWith) && ((vh::invoke<uint64_t>(kInCombatWith, p, me) & 0xFF) ||
                                                       (vh::invoke<uint64_t>(kInCombatWith, p, g_p) & 0xFF));
    if (firing || fighting)
      all.push_back(p);
  }
  for (const Ped& p : all)
    if (game::exists(p) && !game::dead(p) && !contacts::inCustody(p))
    {
      const float d = game::dist(game::pos(p), game::pos(g_p));
      if (d < bestD)
        bestD = d, best = p;
    }
  return best;
}

// Someone fighting you or your partner with their fists (or anything but a gun): in combat with either of you,
// or the one who just hurt you, close by. Armed ones are in nearestThreat (scene::attackers).
int g_lastHealth = -1;
Ped brawler(bool hurt)
{
  constexpr uint64_t kInCombatWith = 0x9959D871B7A60E03ull;
  const Ped me = game::me();
  Ped best;
  float bestD = 25.f;
  for (const Ped& p : game::nearbyPeds(25.f, 32))
  {
    if (!game::exists(p) || game::dead(p) || p == me || p == g_p || game::isPlayer(p) || !game::isHuman(p) ||
        game::isCop(p) || contacts::inCustody(p) || (game::claimed(p) && !contacts::known(p) && !pursuit::involves(p)))
      continue;
    if (contacts::isStopped(p))
      continue; // already pinned and stopped: the stop has them
    const float d = game::distTo(p);
    bool fighting = game::has(kInCombatWith) && (PED::IS_PED_IN_COMBAT(p, me) || PED::IS_PED_IN_COMBAT(p, g_p));
    if (!fighting && hurt && d < 5.f)
      fighting = game::damagedBy(me, p);
    if (fighting && d < bestD)
      bestD = d, best = p;
  }
  return best;
}

Ped nearestRunner(float within)
{
  Ped best;
  float bestD = within;
  for (const Ped& p : pursuit::runnersOnFoot())
    if (game::exists(p) && !game::dead(p))
    {
      const float d = game::dist(game::pos(p), game::pos(g_p));
      if (d < bestD)
        bestD = d, best = p;
    }
  return best;
}
// ---- What they tell you ----
// Each thing is said once about each person or event (topic + who), with a few seconds between any two lines.
enum Topic
{
  kPlate,
  kArmed,
  kDrunk,
  kNervous,
  kHostile,
  kStash,
  kWarrant,
  kCall,
  kArrived,
  kBailed,
  kMedic,
  kBackup,
  kStation,
  kCrime,
  kChat
};
std::vector<std::pair<int, Entity>> g_told;
double g_nextTell = 0, g_nextChat = 0, g_stopSeen = 0, g_nextMedic = 0, g_nextBackupCall = 0, g_nextStation = 0;
Ped g_stopDriver;
double g_closeSince = 0; // at the car (or beside the person) since
std::string g_lastCall, g_lastCrime;
int g_maxHealth = 0;

bool told(int topic, const Entity& who)
{
  return std::find(g_told.begin(), g_told.end(), std::make_pair(topic, who)) != g_told.end();
}

// Says it (subtitle and voice) unless already said, or another line went out a moment ago. urgent: no wait.
bool tell(int topic, const Entity& who, const std::string& text, double now, bool urgent = false)
{
  if (!game::exists(g_p) || told(topic, who) || (!urgent && now < g_nextTell) || voice::transmitting())
    return false; // said already, too soon, or you're holding push to talk (it can still come after)
  g_told.push_back({topic, who});
  if (g_told.size() > 120)
    g_told.erase(g_told.begin());
  g_nextTell = now + 7.0;
  g_nextLine = std::max(g_nextLine, now + 6.0); // the action lines wait too
  radio::pedSay(g_p, text, true);
  core::log("partner: %s", text.c_str());
  return true;
}

template <size_t N> std::string pick(const char* const (&lines)[N])
{
  return lines[size_t(core::randInt(0, int(N) - 1))];
}

const char* compassWord(Vector3 from, Vector3 to)
{
  static const char* const k[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
  const float a = std::atan2(to.x - from.x, to.y - from.y) * 57.2958f; // 0 north, 90 east
  return k[int(std::fmod(a + 360.f + 22.5f, 360.f) / 45.f) % 8];
}

void informTick(double now)
{
  const Ped self = game::me();
  const int health = game::health(self);
  g_maxHealth = std::max(g_maxHealth, health);

  // Hurt badly: a medic, without being asked (once every three minutes at most).
  if (g_maxHealth > 0 && health > 0 && health < g_maxHealth * 45 / 100 && now >= g_nextMedic && !game::dead(self))
  {
    g_nextMedic = now + 180.0;
    g_told.erase(std::remove_if(g_told.begin(), g_told.end(), [](const std::pair<int, Entity>& t) { return t.first == kMedic; }),
                 g_told.end());
    tell(kMedic, Entity{}, pick({"You're hit! Hang on, I'm getting you a medic.", "You're bleeding, partner. EMS is on the way.",
                                 "Stay with me, I called for a medic."}),
         now, true);
    backup::request(backup::Type::Ems);
    return;
  }
  // Outnumbered with nobody coming: they call for backup.
  {
    int armed = int(scene::attackers().size());
    for (const Ped& h : callouts::hostiles())
      armed += game::exists(h) && !game::dead(h) && game::armed(h) ? 1 : 0;
    if (armed >= 2 && backup::count() == 0 && now >= g_nextBackupCall)
    {
      g_nextBackupCall = now + 180.0;
      g_told.erase(std::remove_if(g_told.begin(), g_told.end(), [](const std::pair<int, Entity>& t) { return t.first == kBackup; }),
                   g_told.end());
      tell(kBackup, Entity{}, pick({"We're outgunned! I'm calling for backup.", "Shots fired, I'm getting units rolling!",
                                    "There's too many of them. Backup's on the way."}),
           now, true);
      backup::request();
      return;
    }
  }

  // A call: where it is, then when you're there.
  std::string title, where;
  float dist = 0.f;
  bool code3 = false;
  const int call = callouts::status(&title, &dist, &where, &code3);
  if (call >= 2 && title != g_lastCall)
  {
    g_lastCall = title;
    g_told.erase(std::remove_if(g_told.begin(), g_told.end(),
                                [](const std::pair<int, Entity>& t) { return t.first == kCall || t.first == kArrived; }),
                 g_told.end());
  }
  if (call == 0)
    g_lastCall.clear();
  if (call == 2 && dist > 150.f)
  {
    const std::string place = where.empty() ? std::string() : " in " + where;
    if (tell(kCall, Entity{}, core::fmt("%s%s, about %.0f metres out. %s", title.c_str(), place.c_str(),
                                         std::round(dist / 50.f) * 50.f,
                                         code3 ? "Lights and siren, let's go." : "No rush, but let's not dawdle."),
             now))
      return;
  }
  if (call == 3 &&
      tell(kArrived, Entity{}, pick({"This is the place. Eyes open.", "We're here. Suspect should be close.",
                                     "Here we go. I'll watch your back."}),
           now))
    return;

  // A crime you both just saw.
  std::string crime;
  if (ambient::status(&crime))
  {
    if (crime != g_lastCrime)
    {
      g_lastCrime = crime;
      std::string what = crime.substr(0, crime.find(':'));
      if (!what.empty())
        what[0] = char(std::tolower(static_cast<unsigned char>(what[0])));
      if (tell(kCrime, Entity{}, pick({"Did you see that? ", "Whoa, look at that! ", "Hey, over there! "}) + what + ".", now, true))
        return;
    }
  }
  else
    g_lastCrime.clear();

  // A runner who just bailed out of the car.
  for (const Ped& r : pursuit::runnersOnFoot())
    if (game::exists(r) &&
        tell(kBailed, r, pick({"They're out of the car, they're running!", "Bailout! We've got a runner!", "Driver's on foot!"}), now,
             true))
      return;

  // The person you're dealing with: the driver you pulled over, or whoever you're talking to.
  Ped who = contacts::stoppedDriverNear(30.f);
  if (!who.valid())
  {
    const Ped t = contacts::voiceTarget();
    if (t.valid() && contacts::isStopped(t))
      who = t;
  }
  if (who.valid() && game::exists(who) && game::dist(game::pos(g_p), game::pos(who)) < 14.f)
  {
    if (!(who == g_stopDriver))
      g_stopDriver = who, g_stopSeen = now;
    const persona::Record r = persona::of(who);
    const bool inCar = game::inVehicle(who);
    // A suspect who gave up in a car after a chase: no plate run, no small talk. Gun on them, orders out loud.
    if (contacts::highRisk(who))
    {
      tell(kHostile, who, pick({"Driver! Hands out the window, now!", "Show me your hands! Don't you move!",
                                "Engine off, keys out the window!"}),
           now, true);
      return;
    }
    // Runs the plate for you a few seconds into a traffic stop.
    if (inCar && now - g_stopSeen > 5.0 && !contacts::plateRun(who) && !told(kPlate, who))
    {
      if (tell(kPlate, who, pick({"I'll run the plate.", "Running the plate now.", "Let me check the registration."}), now,
               true))
      {
        contacts::voiceAction(who, {"Run the plate", "Run the registration"});
        return;
      }
    }
    // What they notice (a bulge, the smell, something on the seat, nerves) only once they're out and at the car or
    // beside the person, and have had a moment to look: not from the patrol car 14 m back.
    const Vector3 look = inCar ? game::pos(game::vehicleOf(who)) : game::pos(who);
    const bool close = !game::inVehicle(g_p) && game::dist(game::pos(g_p), look) < (inCar ? 4.5f : 3.5f);
    if (!close)
    {
      g_closeSince = 0;
      return;
    }
    if (g_closeSince == 0)
      g_closeSince = now;
    if (now - g_closeSince < 2.0)
      return;
    if (r.armed && !persona::conduct(who).weaponFound &&
        tell(kArmed, who, pick({"Heads up, I think they're carrying. Watch the waistband.",
                                "Careful, there's a bulge under that shirt. Could be a gun.",
                                "Don't let them reach for anything. I think they're armed."}),
             now, true))
      return;
    if (r.bac >= 0.08f &&
        tell(kDrunk, who, pick({"Smell that? They've been drinking.", "Bloodshot eyes, slurring. Might be worth a breathalyzer.",
                                "There's an open container smell coming off them."}),
             now))
      return;
    if (r.warrant.size() && persona::identified(who) &&
        tell(kWarrant, who, core::fmt("They've got a warrant for %s. They're coming with us.", r.warrant.c_str()), now))
      return;
    if (inCar && persona::vehicle(game::vehicleOf(who), who).contraband && core::chance(0.6f) &&
        tell(kStash, who, pick({"I can see something stuffed under the passenger seat. Might be worth a search.",
                                "There's a baggie by the gear stick. Just saying.",
                                "Back seat's got a bag they keep looking at."}),
             now))
      return;
    if (r.attitude == 2 &&
        tell(kHostile, who, pick({"This one's got an attitude. Watch yourself.", "They're itching for a fight. Stay sharp.",
                                  "I don't like how they're looking at you."}),
             now))
      return;
    if (r.attitude == 1 &&
        tell(kNervous, who, pick({"They're nervous. Keep an eye on their hands.", "Sweating a lot for a simple stop.",
                                  "They keep looking around. Might run."}),
             now))
      return;
    return;
  }

  // A prisoner aboard: where to take them.
  if (contacts::custodyCount() > 0 && !duty::canBook() && !transport::busy() && now >= g_nextStation)
  {
    g_nextStation = now + 240.0;
    g_told.erase(std::remove_if(g_told.begin(), g_told.end(), [](const std::pair<int, Entity>& t) { return t.first == kStation; }),
                 g_told.end());
    if (tell(kStation, Entity{}, core::fmt("%s is the closest station for booking, %s from here.", duty::shortName(duty::stationName()).c_str(),
                                           duty::stationDistance().c_str()),
             now))
      return;
  }

  // Nothing going on: a word now and then (every 6-10 minutes, never the same twice in a row).
  if (call == 0 && !pursuit::active() && contacts::custodyCount() == 0 && now >= g_nextChat)
  {
    if (g_nextChat == 0)
    {
      g_nextChat = now + core::randFloat(240.f, 420.f);
      return;
    }
    g_nextChat = now + core::randFloat(360.f, 600.f);
    static const char* const chat[] = {
        "Quiet so far. Don't say it out loud.",
        "Sarge says car break-ins are up around the marinas this month.",
        "If you see a white van with no plates, the detectives want to know.",
        "Heat's going to bring the crazies out tonight.",
        "Third gator call this week. Leonida, man.",
        "Watch the intersections around here, people run the reds.",
        "There's a cruise ship in. Downtown will be packed.",
        "Keep an eye out for street racers on the causeway after midnight.",
        "Radio's been busy on the north side. Might get pulled up there.",
        "My cousin got his catalytic converter stolen last week. Right out of his driveway.",
        "You want coffee after this? There's a Cuban place two blocks down.",
        "Remember to check your mirrors on stops. Traffic here doesn't move over.",
    };
    static int last = -1;
    int i = core::randInt(0, int(sizeof(chat) / sizeof(chat[0])) - 1);
    if (i == last)
      i = (i + 1) % int(sizeof(chat) / sizeof(chat[0]));
    last = i;
    g_told.erase(std::remove_if(g_told.begin(), g_told.end(), [](const std::pair<int, Entity>& t) { return t.first == kChat; }),
                 g_told.end());
    tell(kChat, Entity{}, chat[i], now);
  }
}
} // namespace

bool present()
{
  return game::exists(g_p) && !game::dead(g_p);
}

Ped ped()
{
  return g_p;
}

namespace
{
// A place on foot 15-30 m behind you (or round a corner) that isn't on screen: a partner put there walks up
// rather than appearing at your side. FALSE when none of a few tries is out of view.
bool hiddenSpotBehind(Vector3* out)
{
  const Ped self = game::me();
  for (int k = 0; k < 10; ++k)
  {
    const float side = core::randFloat(-1.f, 1.f) * 14.f, back = -core::randFloat(15.f, 30.f);
    Vector3 spot;
    if (!fleet::footSpot(game::offset(self, side, back, 0.f), &spot))
      continue;
    float sx = 0, sy = 0;
    const bool seen = game::screenPos(game::vec(spot.x, spot.y, spot.z + 1.f), &sx, &sy) && sx > 0.f && sx < 1.f &&
                      sy > 0.f && sy < 1.f;
    if (!seen && game::dist2d(spot, game::pos(self)) > 10.f)
    {
      *out = spot;
      return true;
    }
  }
  return false;
}

// replacement: sent after the last one fell or after you were down (dispatch says so, not the start-of-shift hello).
void bringOne(bool replacement)
{
  if (!duty::on())
    return core::notify("Go on duty first.");
  if (present())
    return core::notify("Your partner is already with you.");
  if (game::exists(g_p))
    sendHome(); // the last one fell: their body goes
  const std::string code = duty::departmentCode();
  const Ped self = game::me();
  Vector3 at = game::offset(self, 1.6f, -12.f, 0.f);
  hiddenSpotBehind(&at);
  g_p = fleet::spawnPed(duty::streetOfficers(code, core::chance(0.4f)), at, game::heading(self));
  g_downAt = 0;
  if (!game::exists(g_p))
    return core::notify("No partner available right now.");
  game::keep(g_p);
  game::claim(g_p);
  game::ignoreWorld(g_p, true);
  game::armBasic(g_p);
  game::setAccuracy(g_p, 55);
  g_blip = game::blipAdd(game::pos(g_p), "blip_style_friendly", "blip_npc_target");
  game::blipColour(g_blip, {"color_blue"});
  game::blipScale(g_blip, 0.7f);
  g_doing = Doing::Follow;
  g_toldDown = false;
  persona::identify(g_p);
  core::log("partner: %s joins you%s", persona::realName(g_p).c_str(), replacement ? " (replacement)" : "");
  if (replacement)
  {
    core::notify("Officer %s is your new partner. They're on their way to you.", persona::realName(g_p).c_str());
    radio::say(core::fmt("%s, Dispatch. We're sending you another unit to ride with you, Officer %s.",
                         radio::callsignSpoken().c_str(), persona::realName(g_p).c_str()));
    return;
  }
  core::notify("Your partner tonight: Officer %s.", persona::realName(g_p).c_str());
  static const char* const hello[] = {"Ready when you are.", "Let's have a quiet one for once.", "I'll ride shotgun.",
                                      "Coffee's on you this time.", "Try not to crash the car tonight."};
  g_nextLine = 0;
  line(Doing::Ride, Ped{}, hello, 5, core::now());
}
} // namespace

void bring()
{
  bringOne(false);
}

// Partners who've gone home: they walk off and are taken away once out of sight.
std::vector<Ped> g_goingHome;

void sendHome()
{
  game::blipRemove(g_blip);
  if (game::exists(g_p))
  {
    if (game::dead(g_p) || !game::inSight(g_p))
    {
      game::unclaim(g_p);
      game::removePed(g_p);
    }
    else
    {
      if (game::inVehicle(g_p))
        game::leaveVehicle(g_p);
      game::wander(g_p);
      g_goingHome.push_back(g_p);
    }
  }
  g_p = Ped{};
}

void goingHomeTick()
{
  for (size_t i = 0; i < g_goingHome.size();)
  {
    Ped p = g_goingHome[i];
    if (!game::exists(p) || !game::inSight(p) || game::distTo(p) > 80.f)
    {
      if (game::exists(p))
      {
        game::unclaim(p);
        game::removePed(p);
      }
      g_goingHome.erase(g_goingHome.begin() + long(i));
      continue;
    }
    ++i;
  }
}

void tick(double now)
{
  goingHomeTick();
  const bool on = duty::on();
  if (on && !g_wasOnDuty && enabled && !present())
    bring();
  if (!on && g_wasOnDuty)
    sendHome();
  g_wasOnDuty = on;

  // You went down: nothing to do meanwhile. Up again (a couple of seconds after, as duty does it) the partner
  // left at the scene goes home (taken away out of sight) and, with the Partner setting on, another meets you.
  const Ped self0 = game::me();
  if (!game::exists(self0) || game::dead(self0))
  {
    g_meDead = true, g_meUpAt = 0;
    return;
  }
  if (g_meDead)
  {
    if (g_meUpAt == 0)
      g_meUpAt = now;
    if (now - g_meUpAt < 2.0)
      return;
    g_meDead = false;
    if (on && game::exists(g_p))
    {
      core::log("partner: you're back after going down, %s goes home", present() ? "your partner" : "the fallen one");
      if (game::dead(g_p))
      {
        // The body is the game's to clean up now.
        game::blipRemove(g_blip);
        game::unclaim(g_p);
        game::release(g_p);
        g_p = Ped{};
      }
      else
        sendHome();
      if (enabled)
        bringOne(true);
    }
  }

  if (!game::exists(g_p))
    return;
  if (game::dead(g_p))
  {
    if (!g_toldDown)
    {
      g_toldDown = true;
      g_downAt = now;
      game::blipRemove(g_blip);
      core::notify("Officer down! Your partner has been hit.");
      radio::say(core::fmt("%s, officer down, officer down! Requesting EMS.", radio::callsignSpoken().c_str()));
    }
    // A minute on, once the body is out of sight (or after three minutes regardless), it's let go for the game to
    // clean up, and dispatch sends another officer if you have the Partner setting on.
    if (g_downAt > 0 && now - g_downAt > 60.0 && (!game::inSight(g_p) || now - g_downAt > 180.0))
    {
      core::log("partner: the fallen partner's body is let go");
      game::unclaim(g_p);
      game::release(g_p);
      g_p = Ped{};
      g_downAt = 0;
      if (on && enabled)
        bringOne(true);
    }
    return;
  }
  game::blipMove(g_blip, game::pos(g_p));
  if (now < g_next)
    return;
  g_next = now + 0.6;
  informTick(now);

  const Ped self = game::me();
  const Vehicle mine = game::myVehicle();
  const bool inCar = game::inVehicle(g_p);
  const int health = game::health(self);
  const bool hurt = g_lastHealth >= 0 && health < g_lastHealth;
  g_lastHealth = health;

  // 0. Someone throwing punches at you (or at them): they grab them and put them against the wall. No gun for a
  // fistfight; the one who swung is stopped and charged with assaulting an officer.
  const Ped fists = brawler(hurt);
  if (fists.valid() && !game::armed(fists))
  {
    if (inCar)
    {
      game::leaveVehicle(g_p);
      return;
    }
    if (game::dist(game::pos(g_p), game::pos(fists)) < 1.8f)
    {
      game::clearTasks(fists, true);
      contacts::stop(fists, false, true); // pinned after swinging at you: high risk
      game::handsUp(fists, g_p, 15000);
      contacts::hold(fists, 15.0);
      persona::conduct(fists).fought = true;
      // Forget who hurt you last, or the next scrape would be put on them again.
      if (game::has(0xB23102F044E65382ull))
        ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(self);
      core::notify("Your partner grabbed %s and pinned them. Cuff them.", persona::name(fists).c_str());
      static const char* const l[] = {"Got you! Hands behind your back!", "That's assault on an officer, pal.",
                                      "Stay down! Stay down!"};
      g_nextLine = 0;
      line(Doing::Cover, fists, l, 3, now);
      g_doing = Doing::Follow, g_retaskAt = now + 2.0;
      return;
    }
    if (g_doing != Doing::Fight || g_target != fists || now >= g_retaskAt)
    {
      game::goTo(g_p, fists, 0.8f, 3.f);
      game::sprint(g_p);
      g_doing = Doing::Fight, g_target = fists, g_retaskAt = now + 1.5;
      static const char* const l[] = {"Hey! Back off!", "Get off my partner!", "Police! Hands off!"};
      g_nextLine = 0;
      line(Doing::Fight, fists, l, 3, now);
    }
    return;
  }

  // 1. Someone fighting or shooting near: take them on (out of the car first, and only once it has stopped: not
  // pulled out of a moving car and left behind).
  const Ped threat = nearestThreat(45.f);
  const bool carMoving = inCar && game::speed(game::vehicleOf(g_p)) > 5.f;
  if (threat.valid() && !carMoving)
  {
    if (inCar)
    {
      if (g_doing != Doing::Fight)
        game::leaveVehicle(g_p);
      g_doing = Doing::Fight, g_target = threat, g_retaskAt = now + 1.5; // out first, then the fight
      return;
    }
    if (g_doing != Doing::Fight || g_target != threat || now >= g_retaskAt)
    {
      // This build's combat attributes (VISE): 7 always fight, 17 chase on foot, 43 never flee, 102 use cover.
      if (game::has(0xF86A1FE660886B8Cull))
        for (int a : {7, 17, 43})
          PED::SET_PED_COMBAT_ATTRIBUTES(g_p, a, TRUE);
      game::fight(g_p, threat);
      g_doing = Doing::Fight, g_target = threat, g_retaskAt = now + 5.0;
      static const char* const l[] = {"Drop it! Drop it now!", "Get on the ground!", "Police! Don't move!",
                                      "I've got this one!", "Stop resisting!"};
      line(Doing::Fight, threat, l, 5, now);
    }
    return;
  }
  // 2. A suspect running on foot: after them; caught, they give up.
  const Ped runner = game::inVehicle(self) ? Ped{} : nearestRunner(120.f);
  if (runner.valid())
  {
    if (inCar)
    {
      game::leaveVehicle(g_p);
      return;
    }
    if (game::dist(game::pos(g_p), game::pos(runner)) < 2.2f)
    {
      pursuit::forceSurrender(runner);
      core::notify("Your partner caught %s!", persona::name(runner).c_str());
      g_doing = Doing::Follow;
      return;
    }
    if (g_doing != Doing::Chase || g_target != runner || now >= g_retaskAt)
    {
      game::goTo(g_p, runner, 1.f, 3.f);
      game::sprint(g_p);
      g_doing = Doing::Chase, g_target = runner, g_retaskAt = now + 2.0;
      static const char* const l[] = {"Stop! Police!", "We've got a runner!", "I'm on them!", "Don't make me chase you!",
                                      "Foot pursuit!"};
      line(Doing::Chase, runner, l, 5, now);
    }
    return;
  }
  // 3. You're in a car: ride with you (passenger seat).
  if (game::exists(mine))
  {
    if (inCar && game::vehicleOf(g_p) == mine)
    {
      g_doing = Doing::Ride;
      return;
    }
    const float d = game::distTo(g_p);
    if (manner::boardHidden(d,game::speed(mine),game::inSight(g_p)))
    {
      // Left behind: they catch up off screen (sat in the seat).
      if (game::seatFree(mine, 0))
        game::seatIn(g_p, mine, 0);
      g_doing = Doing::Ride;
      return;
    }
    if(game::speed(mine)>3.f) return;
    if (g_doing != Doing::Ride || now >= g_retaskAt)
    {
      if (game::seatFree(mine, 0))
        game::enterVehicle(g_p, mine, 0, d > 8.f ? 2.f : 1.f);
      g_doing = Doing::Ride, g_retaskAt = now + 4.0;
    }
    return;
  }
  // 4. A car you pulled over: cover its passenger side.
  const Ped driver = contacts::stoppedDriverNear(35.f);
  if (driver.valid() && game::inVehicle(driver))
  {
    if (inCar)
    {
      game::leaveVehicle(g_p);
      return;
    }
    const Vehicle car = game::vehicleOf(driver);
    // The passenger side (right) by the rear door, a step out from the car: they walk there keeping that place
    // beside the driver (the follow task holds an offset from a person; the driver sits still in the car).
    const Vector3 spot = game::offset(car, 2.1f, -0.6f, 0.f);
    const float d = game::dist(game::pos(g_p), spot);
    if (g_doing != Doing::Cover || now >= g_retaskAt)
    {
      if (d > 1.2f)
        game::follow(g_p, car, game::vec(2.1f,-.6f,0.f), d>12.f?2.f:1.f);
      else
      {
        manner::face(g_p,driver);
      }
      g_doing = Doing::Cover, g_retaskAt = now + (d > 1.2f ? 2.0 : core::randFloat(4.f,7.f));
    }
    // Said once they're actually there.
    if (d <= 2.f)
    {
      static const char* const l[] = {rp::citizens[22], rp::citizens[24], rp::citizens[25], "I'm here if you need me."};
      line(Doing::Cover, driver, l, 4, now);
    }
    return;
  }
  // 5. On foot: out of the car and at your shoulder.
  if (inCar)
  {
    game::leaveVehicle(g_p);
    return;
  }
  if (g_doing != Doing::Follow || now >= g_retaskAt)
  {
    const float d = game::distTo(g_p);
    Vector3 spot;
    if (d > 80.f && !game::inSight(g_p))
    {
      // Far behind and out of view: put them somewhere out of sight 15-30 m back and let them run up; next to you
      // only when there's nowhere hidden.
      if (hiddenSpotBehind(&spot))
      {
        game::teleport(g_p, spot);
        game::follow(g_p, self, game::vec(1.5f, -1.5f, 0.f), 3.f);
      }
      else
        game::follow(g_p,self,game::vec(1.5f,-1.5f,0.f),3.f);
    }
    else if (d > 3.6f || (d>2.8f && game::speed(self)>1.4f))
      game::follow(g_p,self,game::vec(1.55f,-1.75f,0.f),manner::pace(d,game::speed(self)));
    g_doing=Doing::Follow;
    g_retaskAt=now+(d>8.f?1.45:core::randFloat(1.8f,2.7f));
  }
}

void saveSettings()
{
  core::Ini ini;
  ini.load(core::iniPath());
  ini.seti("partner", enabled ? 1 : 0);
  ini.save(core::iniPath());
}

void load()
{
  core::Ini ini;
  ini.load(core::iniPath());
  enabled = ini.geti("partner", 0) != 0;
}

void clear()
{
  sendHome();
  g_downAt = 0;
  for (Ped& p : g_goingHome)
    if (game::exists(p))
    {
      game::unclaim(p);
      game::removePed(p);
    }
  g_goingHome.clear();
}
} // namespace partner
