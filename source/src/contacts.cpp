// People you deal with: stops on foot, traffic stops, questioning, searches, citations, arrests and booking.
#include "police.h"
#include "realism.h"
#include "radio.h"
#include "hud.h"

namespace radio {bool lineFree();}
namespace backup {bool hasCover();}
namespace duty {void reviewBooking();}
namespace persona {std::vector<std::string> evidence(const Ped&,bool);}
namespace contacts
{
namespace
{
enum class Pull
{
  None,
  Pulling, // driving to the side of the road
  Parked
};

// What someone in custody does: follow you (and get in your car), walk at your side held by the arm,
// or stay put where you left them.
enum class Hold
{
  Follow,
  Drag,
  Stay
};

// A felony stop once the person is out: just out of the car (hands up a moment), walking back to you, holding
// where they are with hands up, or on their knees.
enum class Felony
{
  None,
  Out,
  WalkBack,
  Hold,
  Knees
};

struct Restraint{
 bool front=false,locked=false,checked=false;
 double attemptAt=0;
 void apply(bool forward,double now,int attitude,bool wanted){
   front=forward;locked=checked=false;
   attemptAt=(attitude==2||(attitude==1&&wanted))?now+(front?25.:45.):0.;
 }
 void secure(){locked=checked=true;attemptAt=0;}
 bool vulnerable(double now,float gap,bool supervised){
   if(locked||!attemptAt||now<attemptAt||gap<9.f||gap>55.f||supervised)return false;
   attemptAt=0;return true;
 }
};
struct Contact
{
  std::vector<std::string> statements;
  Restraint cuffs;
  Ped ped;
  Hold hold = Hold::Follow;
  Vehicle placedIn;      // a car you put them in (not yours): they stay there
  double boardUntil = 0; // walking to a car door; seated directly after this
  double walkInUntil = 0; // walking to your car to get in the back (seated after this if they haven't)
  double nextDrag = 0;   // when the drag walk is given again anyway (0: at once)
  double dragAt = 0;     // when it was last given
  float dragPace = 0.f;  // the pace it was given at
  float dragOff = 0.f;   // how far from the spot beside you they were then
  Role role = Role::Stopped;
  bool idChecked = false, searched = false, cuffed = false, breathTested = false, vehicleChecked = false;
  bool vehicleSearched = false, engineOff = false, greeted = false;
  bool challenged=false,alertRisk=false; double compliantUntil=0; bool checkedIn=false; double riskAt=0,answerBy=0; bool repeatedCheck=false;
  int askedAtWindow=0;
  double nextReply=0;
  double since = 0, nextTask = 0;
  double arrestUntil = 0; // the arrest animation runs until this time
  Vehicle vehicle;        // the car this person was pulled over in
  Pull pull = Pull::None;
  double pullUntil = 0, pullStarted = 0, nextHold = 0;
  Vector3 pullSpot{};
  // Someone who went along with the stop may still run for it later, once you step away (rolled at the stop).
  bool mayBolt = false;
  double boltAfter = 0;
  bool refusedOut = false; // refused the first order out of the car
  // A suspect who gave up in a car after a chase: a high-risk stop, not a traffic stop (no 10-11, no plate run, your
  // partner covers them with a gun out).
  bool highRisk = false;
  Felony felony = Felony::None;
  double felonyUntil = 0; // the current felony step ends by this time (0: not started)
  bool turning = false;   // turned to face you last time (stand still next)
};
std::vector<Contact> g_list;
bool g_quietRelease = false; // the caller already said something (a warning)
Vehicle g_lastVehicle;
Ped g_cachedTarget;
double g_targetAt = -1;
int g_citeReason = 0;

const char* const kCiteDriving[] = {"Speeding",           "Running a red light", "Reckless driving",
                                    "Failure to signal",  "Expired registration", "No insurance",
                                    "Driving without a license", "Broken tail light", "Illegal U-turn",
                                    "Using a phone while driving", "Seatbelt violation", "Tinted windows"};
const char* const kCiteFoot[] = {"Jaywalking",         "Public intoxication", "Disorderly conduct", "Littering",
                                 "Loitering",          "Trespassing",         "Noise complaint",    "Open container",
                                 "Public urination"};

Contact* find(const Ped& p)
{
  for (Contact& c : g_list)
    if (c.ped == p)
      return &c;
  return nullptr;
}

Contact& ensure(const Ped& p, Role role)
{
  if (Contact* c = find(p))
    return *c;
  Contact c;
  c.ped = p;
  c.role = role;
  c.since = core::now();
  g_list.push_back(c);
  return g_list.back();
}

void forget(const Ped& p)
{
  // Their car goes back to the game (unlocked), not kept for good (booked, handed over, let go...).
  for (const Contact& c : g_list)
    if (c.ped == p && game::exists(c.vehicle) && c.vehicle != game::myVehicle() && c.vehicle != duty::patrolCar())
    {
      if (c.highRisk)
        VEHICLE::SET_VEHICLE_DOORS_LOCKED(c.vehicle, 1);
      game::release(c.vehicle);
    }
  g_list.erase(std::remove_if(g_list.begin(), g_list.end(),
                              [&](const Contact& c) {
                                return c.ped == p;
                              }),
               g_list.end());
}

bool usable(const Ped& p)
{
  return game::isPed(p) && !game::dead(p) && !game::isPlayer(p) && game::isHuman(p) && !game::isCop(p);
}

int freeRearSeat(const Vehicle& v)
{
  for (int s : {1, 2, 0, 3, 4})
    if (game::seatFree(v, s))
      return s;
  return -2;
}

bool seatedIn(const Ped& p, const Vehicle& v)
{
  return game::exists(v) && game::inVehicle(p) && game::vehicleOf(p) == v;
}

Vehicle carOf(const Ped& p, const Contact* c)
{
  if (game::inVehicle(p))
    return game::vehicleOf(p);
  return c && game::exists(c->vehicle) ? c->vehicle : Vehicle{};
}

constexpr float kFootRange = 10.f; // metres from you
constexpr float kPickCone = 22.f;  // degrees off the camera's line to pick someone new
constexpr float kKeepCone = 40.f;  // ... and to keep the one you have
constexpr float kSwitchBy = 5.f;   // a new one must score this much better to take over

// How well P sits in your view: degrees off the camera's line, plus a little for distance; lower is better.
// 1e9 when P is out of reach or outside CONE degrees (wider when P is right next to you).
float footScore(const Ped& p, float cone, bool los = true)
{
  if (!game::exists(p) || game::dead(p))
    return 1e9f;
  const float d = game::distTo(p);
  if (d > kFootRange)
    return 1e9f;
  const Vector3 cam = game::camPos(), fwd = game::camForward();
  Vector3 at = game::pos(p);
  at.z += 0.4f; // the chest, not the hips
  const float dx = at.x - cam.x, dy = at.y - cam.y, dz = at.z - cam.z;
  const float len = std::max(0.1f, std::sqrt(dx * dx + dy * dy + dz * dz));
  const float dot = std::max(-1.f, std::min(1.f, (dx * fwd.x + dy * fwd.y + dz * fwd.z) / len));
  const float angle = std::acos(dot) * 57.2958f;
  const float limit = d < 2.5f ? std::max(cone, 52.f) : d<5.f ? std::max(cone,30.f) : cone;
  if (angle > limit)
    return 1e9f;
  float score = angle + d * 1.5f;
  if (find(p))
    score -= 3.f; // someone you are dealing with wins a near tie
  if (los && !game::clearLos(game::me(), p))
    score += 25.f; // behind a wall or a car (a raycast: only for the few best placed)
  return score;
}

Ped computeTarget()
{
  const Ped self = game::me();
  const Entity aimed = game::aimedAt();
  if (game::isPed(aimed) && usable(aimed) && game::distTo(aimed) < 30.f)
    return aimed;

  const Vector3 here = game::pos(self);
  const Vehicle mine = game::myVehicle();
  if (game::exists(mine))
  {
    const Vector3 fwd = game::offset(mine, 0.f, 1.f, 0.f);
    const float fx = fwd.x - here.x, fy = fwd.y - here.y;
    Ped best;
    float bestScore = 1e9f;
    for (const Vehicle& v : game::nearbyVehicles(35.f, 24))
    {
      const Ped d = game::driverOf(v);
      if (!usable(d))
        continue;
      const Vector3 at = game::pos(v);
      const float dx = at.x - here.x, dy = at.y - here.y;
      const float len = std::sqrt(dx * dx + dy * dy);
      if (len < 1.f)
        continue;
      const float ahead = (dx * fx + dy * fy) / len;
      if (ahead < 0.6f)
        continue;
      const float score = len * (2.f - ahead);
      if (score < bestScore)
        bestScore = score, best = d;
    }
    return best;
  }

  // On foot: whoever is nearest the middle of the screen (the camera's line), not the way your body faces.
  // People you are dealing with (stopped, suspects, in custody) count too, but only when you look at them.
  std::vector<Ped> pool;
  for (const Ped& p : game::nearbyPeds(kFootRange, 24))
    if (usable(p))
      pool.push_back(p);
  for (const Contact& c : g_list)
    if (game::exists(c.ped) && !game::dead(c.ped) && game::distTo(c.ped) < kFootRange &&
        std::find(pool.begin(), pool.end(), c.ped) == pool.end())
      pool.push_back(c.ped);
  // Placed by angle and distance first; the line-of-sight raycast only for the two best of those.
  std::vector<std::pair<float, Ped>> ranked;
  for (const Ped& p : pool)
  {
    const float s = footScore(p, kPickCone, false);
    if (s < 1e8f)
      ranked.push_back({s, p});
  }
  std::sort(ranked.begin(), ranked.end(),
            [](const std::pair<float, Ped>& a, const std::pair<float, Ped>& b) { return a.first < b.first; });
  Ped best;
  float bestScore = 1e9f;
  for (size_t i = 0; i < ranked.size() && i < 2; ++i)
  {
    const float s = footScore(ranked[i].second, kPickCone);
    if (s < bestScore)
      bestScore = s, best = ranked[i].second;
  }
  return best;
}

std::string statusOf(const Ped& p)
{
  const Contact* c = find(p);
  if (pursuit::involves(p))
    return "Fleeing";
  if (!c)
    return game::inVehicle(p) ? "Driving" : "Not stopped";
  if (c->role == Role::Custody)
    return seatedIn(p, g_lastVehicle) ? "In custody (in your car)" : "In custody";
  if (c->role == Role::Suspect)
    return "Suspect";
  if (c->highRisk)
    return game::inVehicle(p) ? "Felony stop: in the car" : "Felony stop: hands up";
  if (c->pull == Pull::Pulling)
    return "Pulling over";
  if (game::exists(c->vehicle))
    return game::inVehicle(p) ? "Pulled over" : "Out of the car";
  return "Stopped";
}

// Their Leonida driver license (or state ID when they have no license), with the details a real one carries:
// the same for the same person every time.
hud::IdCard leonidaCard(const Ped& p, const persona::Record& r)
{
  uint64_t s = core::mix64(core::mix64(p.a) ^ p.b ^ 0x1D0CA2D5ull);
  auto roll = [&](int n) {
    s = core::mix64(s + 0x9E3779B97F4A7C15ull);
    return int(s % uint64_t(n));
  };
  static const char* const kStreets[] = {"Ocean Dr", "Collins Ave", "Washington Ave", "Biscayne Blvd", "Flagler St",
                                         "Alton Rd", "Lincoln Rd", "Coral Way", "Calle Ocho", "Brickell Ave",
                                         "Bayshore Dr", "NW 7th St", "Palm Ave", "Mangrove Ln", "Starfish Way",
                                         "Hibiscus Ct", "Seaview Blvd", "Flamingo Dr", "Coconut Grove Ave", "Kelly Rd"};
  static const char* const kCities[] = {"VICE CITY", "VICE CITY", "VICE CITY", "VICE BEACH", "PORT GELLHORN",
                                        "HAMLET", "KELLY COUNTY", "AMBROSIA"};
  static const char* const kEyes[] = {"BRO", "BRO", "BRO", "BLU", "GRN", "HAZ", "BLK"};
  hud::IdCard c;
  c.first = r.first;
  c.last = r.last;
  for (char& ch : c.first)
    ch = char(std::toupper(static_cast<unsigned char>(ch)));
  for (char& ch : c.last)
    ch = char(std::toupper(static_cast<unsigned char>(ch)));
  const char initial = c.last.empty() ? 'X' : c.last[0];
  c.number = core::fmt("%c%03d-%03d-%02d-%03d-%d", initial, roll(1000), roll(1000), roll(100), roll(1000), roll(10));
  c.street = core::fmt("%d %s", 100 + roll(19800), kStreets[roll(20)]);
  const std::string city = kCities[roll(8)];
  c.city = core::fmt("%s, LN %05d", city.c_str(), 33100 + roll(900));
  for (char& ch : c.street)
    ch = char(std::toupper(static_cast<unsigned char>(ch)));
  c.dob = core::fmt("%02d/%02d/%04d", r.month, r.day, r.year);
  const int expYear = 2027 + roll(7);
  c.expires = core::fmt("%02d/%02d/%04d", r.month, r.day, expYear);
  c.issued = core::fmt("%02d/%02d/%04d", 1 + roll(12), 1 + roll(28), expYear - 8);
  constexpr uint64_t kIsPedMale = 0x8B7745B99260A055ull;
  const bool male = !game::has(kIsPedMale) || PED::IS_PED_MALE(p) != FALSE;
  c.sex = male ? "M" : "F";
  const int inches = male ? 64 + roll(12) : 60 + roll(10);
  c.height = core::fmt("%d'-%02d\"", inches / 12, inches % 12);
  c.eyes = kEyes[roll(7)];
  c.cls = r.license == "None" ? "ID" : "E";
  c.donor = roll(100) < 45;
  c.status = r.license;
  return c;
}

// Hands-on things (cuffs, a pat down, a breath test, their ID) need you on foot and at arm's length (at the car
// window for a driver). Orders (stop, hands up, out of the car) carry from further.
bool within(const Ped& p, float reach = 3.5f)
{
  if (game::inVehicle(game::me()))
  {
    core::notify("Get out of your car first.");
    return false;
  }
  const float d = game::inVehicle(p) ? game::dist(game::pos(game::me()), game::pos(game::vehicleOf(p))) - 1.5f
                                     : game::distTo(p);
  if (d > reach)
  {
    core::notify("Walk up to %s first.", persona::name(p).c_str());
    return false;
  }
  return true;
}

// Degrees between where P faces and the way to TARGET (0..180).
float offFacing(const Ped& p, const Entity& target)
{
  const Vector3 a = game::pos(p), b = game::pos(target);
  const float want = std::atan2(-(b.x - a.x), b.y - a.y) * 57.29578f;
  return std::fabs(std::fmod(want - game::heading(p) + 540.f, 360.f) - 180.f);
}

// Felony stop: how far from you they stop when walked back (between the cars, out of reach of their car).
constexpr float kFelonyGap = 5.f;

// Hold where they are, hands up and facing you. TASK_HANDS_UP keeps them on the spot, so it is the
// "stand still" too (a stand-still task given with it would only replace it).
void felonyStay(const Ped& p, bool quiet = false)
{
  Contact* c = find(p);
  if (!c || game::inVehicle(p))
    return;
  game::clearTasks(p, false);
  game::handsUp(p, game::me(), 8000);
  c->felony = Felony::Hold;
  c->felonyUntil = 0;
  c->nextTask = core::now() + 6.0;
  if (!quiet)
    core::notify("\"Stop right there! Hands where I can see them!\"");
}

// Walk back toward you and stop a few metres short, then hands up again. TASK_GO_TO_ENTITY (game::goTo) is the
// tried walk: the coordinate walk tasks have unverified arguments in this build.
void felonyWalkBack(const Ped& p)
{
  Contact* c = find(p);
  if (!c || !c->highRisk || c->role != Role::Stopped || game::inVehicle(p))
    return;
  if (game::distTo(p) <= kFelonyGap + 1.f)
    return felonyStay(p, true); // already close enough
  if (!game::goTo(p, game::me(), kFelonyGap, 1.f))
  {
    core::log("felony stop %s: no go-to task, held where they are", game::ref(p).c_str());
    return felonyStay(p);
  }
  core::notify("\"Walk towards me, slowly! Keep your hands up!\"");
  c->felony = Felony::WalkBack;
  c->felonyUntil = core::now() + 15.0;
  c->nextTask = core::now() + 0.5;
}

// On their knees: TASK_COWER is the nearest the game has (TASK_PLAY_ANIM isn't there). Its arguments in this build
// are a guess (ped, ms, from whom, flags), so it is logged as an experiment; without it they hold with hands up.
// AGAIN: the tick giving it again (no order shouted, not logged twice).
void felonyKneel(const Ped& p, bool again = false)
{
  Contact* c = find(p);
  if (!c || game::inVehicle(p))
    return;
  constexpr uint64_t kTaskCower = 0x716F71EAC14E0161ull;
  if(!again){
    c->compliantUntil=core::now()+15;
    c->mayBolt=false;
    hud::dialogue("YOU",-1,"Get on your knees. Keep your hands where I can see them.");
  }
  if (!game::has(kTaskCower))
  {
    core::log("felony stop %s: no TASK_COWER, hands up instead", game::ref(p).c_str());
    return felonyStay(p, true);
  }
  game::clearTasks(p, false);
  TASK::TASK_COWER(p, -1, game::me(), 0);
  if (!again)
    core::log("felony stop %s: experiment TASK_COWER(ped, -1, you, 0) for 'on your knees'", game::ref(p).c_str());
  c->felony = Felony::Knees;
  c->felonyUntil = 0;
  c->nextTask = core::now() + 20.0;
}

void showId(const Ped& p, Contact& c)
{
  if (!within(p, 4.f))
  {
    c.idChecked = false;
    return;
  }
  const persona::Record r = persona::of(p);
  if (game::exists(c.vehicle) && r.license != "Valid")
    persona::conduct(p).licenseIssue = true;
  // You read the name off the ID and over the radio; dispatch runs it and answers a few seconds later.
  persona::identify(p);
  hud::idCard(leonidaCard(p, r), 10.0);
  radio::chirp();
  const Ped who = p;
  radio::later(core::randFloat(2.5f, 4.0f), [who, r] {
    if (game::exists(who))
    {
      persona::identify(who);
      records::addPerson(who);
    }
    // The result comes over the radio (the radio card shows it as it's said).
    core::log("id check %s: license %s, warrant %s", (r.first + " " + r.last).c_str(), r.license.c_str(),
              r.warrant.empty() ? "none" : r.warrant.c_str());
    std::string spoken = core::fmt("%s, %s %s comes back", radio::callsignSpoken().c_str(), r.first.c_str(), r.last.c_str());
    if (r.license != "Valid")
      spoken += r.license == "None" ? " with no license on file," : " with a " + r.license + " license,";
    if (r.warrant.empty())
      spoken += r.priorArrests ? " no wants, prior arrests on file." : " clear, no wants or warrants.";
    else
    {
      spoken += " with an active warrant for " + r.warrant + ". Use caution.";
      core::notify("Dispatch: %s %s has an ACTIVE WARRANT for %s.", r.first.c_str(), r.last.c_str(), r.warrant.c_str());
    }
    radio::say(spoken);
  });
}

void patDown(const Ped& p)
{
  if (!within(p))
  {
    if (Contact* c = find(p))
      c->searched = false;
    return;
  }
  const persona::Record r = persona::of(p);
  if(auto* t=find(p)){
    if(t->arrestUntil>0 || game::inVehicle(p)){
      t->searched=false;return core::notify("Wait until the person is outside and the cuffing animation has finished.");
    }
    if(t->role==Role::Stopped && r.attitude==2 && !t->cuffed && t->compliantUntil<core::now() && !t->highRisk){
      t->searched=false;return core::notify("They pull away. Order hands up before the pat down.");
    }
    if(r.attitude==0)t->mayBolt=false;
  }
  radio::react(p, radio::Line::PatDown);
  // A wallet or ID in their pockets tells you who they are.
  if (std::find(r.pockets.begin(), r.pockets.end(), std::string("Wallet")) != r.pockets.end())
    persona::identify(p);
  std::vector<std::string> lines;
  for (const std::string& s : r.pockets)
    lines.push_back("- " + s);
  if (r.contraband)
  {
    lines.push_back(r.armed ? "You found a weapon: grounds for an arrest." : "You found contraband: grounds for an arrest.");
    persona::conduct(p).contrabandFound = true;
    if (r.armed)
      persona::conduct(p).weaponFound = true;
  }
  ui::toast("Pat down: " + persona::name(p), lines, 9.0);
}

hud::PlateCard dispatchPlate(const Vehicle& v,const persona::VehicleRecord& r){
    uint64_t s = core::mix64(core::mix64(v.a) ^ v.b ^ 0x91A7E5EDull);
    auto roll = [&](int n) {
      s = core::mix64(s + 0x9E3779B97F4A7C15ull);
      return int(s % uint64_t(n));
    };
    const char* const letters = "ABCDEFGHJKLMNPQRSTUVWXYZ";
    auto L = [&] { return std::string(1, letters[roll(24)]); };
    auto N = [&] { return std::string(1, char('0' + roll(10))); };
    static const char* const kCounties[] = {"VICE-DALE COUNTY", "VICE-DALE COUNTY", "LEONARD COUNTY", "KELLY COUNTY",
                                            "GRASSRIVERS COUNTY", "MOUNT KALAGA COUNTY"};
    static const char* const kMonths[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    hud::PlateCard pc;
    switch (roll(3))
    {
    case 0: pc.text = L() + L() + L() + " " + N() + L() + L(); break;
    case 1: pc.text = N() + N() + N() + " " + L() + L() + L(); break;
    default: pc.text = L() + N() + N() + " " + N() + L() + L(); break;
    }
    
    pc.county = kCounties[roll(6)];
    pc.month = kMonths[roll(12)];
    pc.expired = r.registration != "Valid";
    pc.year = pc.expired ? 2024 + roll(2) : 2027 + roll(2);
    return pc;
}
std::string boloPlate;
double expires=0;
void runVehicle(const Ped& p, Contact* c)
{
  const Vehicle v = carOf(p, c);
  if (!game::exists(v))
    return core::notify("There is no vehicle to run.");
  const persona::VehicleRecord r = persona::vehicle(v, p);
  if (c)
    {c->vehicleChecked = true;if(r.stolen&&!c->alertRisk&&!c->highRisk){c->alertRisk=true;c->checkedIn=false;}}
  if (r.stolen)
    persona::conduct(p).stolenVehicle = true;
  // The plate as you read it off the car; dispatch's answer comes over the radio.
  std::string plate;
  {
    auto pc=dispatchPlate(v,r); plate=pc.text;
    if(core::now()<expires && plate==boloPlate){
      expires=0;
      core::notify("BOLO plate match / %s. Verify driver and vehicle record.",plate.c_str());
    }
    hud::plateCard(pc, 9.0);
  }
  radio::chirp();
  const Ped who = p;
  const Vehicle car = v;
  radio::later(core::randFloat(2.5f, 4.0f), [who, car, r, plate] {
    records::addVehicleRecord(r, car, plate);
    std::string spoken = core::fmt("%s, vehicle comes back registered to %s", radio::callsignSpoken().c_str(), r.owner.c_str());
    if (r.registration != "Valid")
      spoken += ", registration " + r.registration;
    if (r.insurance != "Insured")
      spoken += ", no insurance on file";
    if (r.stolen)
    {
      spoken += ". Be advised, the vehicle is reported stolen. Felony stop.";
      core::notify("Dispatch: the vehicle is reported stolen. Treat the driver as a felony suspect.");
    }
    else
      spoken += ", no stolen report.";
    radio::say(spoken);
  });
}

void searchVehicle(const Ped& p, Contact* c)
{
  const Vehicle v = carOf(p, c);
  if (!game::exists(v))
    return core::notify("There is no vehicle to search.");
  if (game::inVehicle(game::me()))
    return core::notify("Get out of your car to search the vehicle.");
  if (game::dist(game::pos(game::me()), game::pos(v)) > 6.f)
    return core::notify("Walk up to the vehicle to search it.");
  const persona::VehicleRecord r = persona::vehicle(v, p);
  if (c)
    c->vehicleSearched = true;
  std::vector<std::string> lines;
  if (r.trunk.empty())
    lines.push_back("Nothing of note.");
  for (const std::string& s : r.trunk)
    lines.push_back("- " + s);
  if (r.contraband)
  {
    lines.push_back("You found contraband in the vehicle.");
    persona::conduct(p).contrabandFound = true;
  }
  ui::toast("Vehicle search", lines, 9.0);
}

void breathalyze(const Ped& p, Contact& c)
{
  if (!within(p, 4.f))
    return;
  const persona::Record r = persona::of(p);
  c.breathTested = true;
  radio::react(p, radio::Line::Breathalyzer);
  const bool over = r.bac >= 0.08f;
  if (over && game::exists(c.vehicle))
    persona::conduct(p).dui = true;
  ui::toast("Breathalyzer: " + r.first + " " + r.last,
            {core::fmt("BAC %.3f", r.bac), over ? "Over the legal limit (0.08)." : r.bac > 0.f ? "Under the limit." : "No alcohol."},
            8.0);
}

void ask(const Ped& p, const questions::Question& q)
{
  bool changed = false;
  const std::string said = questions::deliver(p, q, &changed);
  if(auto* subject=find(p)){
    auto& log=subject->statements;
    if(log.size()>=8)log.erase(log.begin());
    log.push_back(q.text+" / "+said+(changed?" (story changed)":""));
  }
  radio::pedSay(p, said, true); // the game has no lines for answers: always spoken
  std::vector<std::string> notes;
  if (changed)
    notes.push_back("(That's not what they said before.)");
  // A question about the call can change what they do next.
  if (q.topic >= 0)
  {
    const std::string after = callouts::questioned(p, q.topic);
    if (!after.empty())
      notes.push_back(after);
  }
  hud::dialogue(persona::name(p), persona::of(p).attitude, said, q.text, notes);
  core::log("question to %s: %s -> %s%s", persona::realName(p).c_str(), q.text.c_str(), said.c_str(),
            changed ? " (story changed)" : "");
}

double g_notebookUntil = 0;

// You write in your notebook for a few seconds (on foot only).
void writeNotes(double seconds)
{
  const Ped self = game::me();
  if (game::inVehicle(self))
    return;
  game::scenario(self, game::scene::kNotebook);
  g_notebookUntil = core::now() + seconds;
}

void book(const Ped& p)
{
  persona::identify(p); // fingerprinted at booking
  radio::react(p, radio::Line::Booked);
  Ped copy = p;
  const std::string who = persona::name(p);
  const std::vector<std::string> list = persona::charges(p);
  for(auto& item:persona::evidence(p,false))core::log("Booking evidence / %s / %s",who.c_str(),item.c_str());
  if(list.size()==1 && list[0].rfind("No charges",0)==0)duty::reviewBooking();
  court::file(who, list, persona::of(p).priorArrests);
  ui::toast("Booked: " + who, list, 10.0);
  core::log("booked %s: %d charge(s)", who.c_str(), int(list.size()));
  forget(p);
  persona::forget(p);
  game::removePed(copy);
  duty::countArrest(!list.empty() && list.front().rfind("No charges",0)!=0);
  core::notify("%s was booked at %s.", who.c_str(), duty::stationName().c_str());
  radio::say(core::fmt("%s, copy, %s booked at %s.", radio::callsignSpoken().c_str(), who.c_str(),
                       duty::shortName(duty::stationName()).c_str()));
}

// Would this driver rather run than pull over? A warrant, a stolen car, drugs or drink make it likelier.
bool wantsToRun(const Ped& p)
{
  const persona::Record r = persona::of(p);
  // Most people pull over and stay put, even with something to hide.
  int pct = game::inVehicle(p) ? 2 : 0;
  if (!r.warrant.empty())
    pct += game::inVehicle(p) ? 18 : 12;
  if (game::inVehicle(p) && persona::vehicle(game::vehicleOf(p), p).stolen)
    pct += 25;
  if (r.contraband)
    pct += 7;
  if (r.bac >= 0.08f && game::inVehicle(p))
    pct += 6;
  if (game::inVehicle(p) && (r.license == "Suspended" || r.license == "None"))
    pct += 4;
  if (r.attitude == 2)
    pct = pct * 5 / 4;
  return core::randInt(0, 99) < std::min(pct, 45);
}

void openCitation(const Ped& p)
{
  const bool driving = game::inVehicle(p) || (find(p) && game::exists(find(p)->vehicle));
  g_citeReason = 0;
  ui::push({"Write a citation", [p, driving](ui::Items& items) {
              std::vector<std::string> reasons;
              if (driving)
                for (const char* r : kCiteDriving)
                  reasons.push_back(r);
              else
                for (const char* r : kCiteFoot)
                  reasons.push_back(r);
              items.push_back(ui::choice("Violation", reasons, &g_citeReason, "Pick what the citation is for."));
              items.push_back(ui::action("Hand over the citation", "Write the ticket and let the person go.",
                                         [p, reasons] {
                                           const std::string why = reasons[size_t(g_citeReason)];
                                           writeNotes(5.0);
                                           core::notify("Citation for %s: %s.", persona::name(p).c_str(), why.c_str());
                                           release(p, true);
                                           ui::pop();
                                           ui::pop();
                                         }));
            }});
}

void openQuestions(const Ped& p)
{
  ui::push({"Questions", [p](ui::Items& items) {
              if (!game::exists(p) || game::dead(p))
                return;
              const Contact* c = find(p);
              const bool custody = c && c->role == Role::Custody;
              const bool stopped = c && c->role == Role::Stopped;
              if(c&&!c->statements.empty())items.push_back(ui::link("Interview notes","Review answers and changes in this contact's account.",[p]{
                ui::push({"Interview notes",[p](ui::Items& list){
                  if(auto* who=find(p))for(auto line:who->statements)
                    list.push_back(ui::action(line,line,[line]{ui::toast("Statement",{line},8.);}));
                }});
              }));
              for (const questions::Question& q : questions::forPed(p, stopped, custody, carOf(p, c)))
                items.push_back(ui::action(q.text, "Ask and hear the answer.", [p, q] {
                  ask(p, q);
                }));
            }});
}

void openCharges(const Ped& p)
{
  ui::push({"Charges", [p](ui::Items& items) {
              for (const std::string& c : persona::charges(p))
                items.push_back(ui::info(c, [] {
                  return std::string();
                }));
            }});
}
}

namespace
{
// The vehicle to put someone in: yours if it is close to them, else the nearest one with a free back seat.
Vehicle vehicleFor(const Ped& p)
{
  if (game::exists(g_lastVehicle) && game::dist(game::pos(g_lastVehicle), game::pos(p)) < 9.f)
    return g_lastVehicle;
  Vehicle best;
  float bestD = 9.f;
  for (const Vehicle& v : game::nearbyVehicles(14.f, 16))
  {
    const float d = game::dist(game::pos(v), game::pos(p));
    if (d < bestD && freeRearSeat(v) >= -1 && !game::exists(game::driverOf(v)))
      bestD = d, best = v;
  }
  return best;
}

void putIn(const Ped& p)
{
  Contact* c = find(p);
  if (!c)
    return;
  const Vehicle v = vehicleFor(p);
  const int seat = game::exists(v) ? freeRearSeat(v) : -2;
  if (seat < -1)
    return core::notify("No vehicle with a free back seat next to %s.", persona::name(p).c_str());
  c->hold = Hold::Follow;
  c->placedIn = v;
  hud::dialogue("YOU",-1,"Mind your head getting in.");
  game::clearTasks(p, false);
  if (game::enterVehicle(p, v, seat, 1.f))
    c->boardUntil = core::now() + 7.0;
  else
    game::seatIn(p, v, seat);
  c->nextTask = core::now() + 8.0;
}

void takeOut(const Ped& p)
{
  Contact* c = find(p);
  game::leaveVehicle(p);
  if (c)
  {
    c->placedIn = Vehicle{};
    c->hold = Hold::Stay;
    c->nextTask = core::now() + 3.0;
  }
}

void setHold(const Ped& p, Hold h)
{
  Contact* c = find(p);
  if (!c)
    return;
  c->hold = h;
  c->nextDrag = 0;
  c->nextTask = core::now();
  const std::string n = persona::name(p);
  if (h == Hold::Drag){
    hud::dialogue("YOU",-1,"Walk with me. Watch your step.");
    core::notify("You take %s by the arm.", n.c_str());
  }
  else if (h == Hold::Stay)
  {
    game::clearTasks(p, false);
    game::standStill(p, -1);
    core::notify("%s waits here.", n.c_str());
  }
  else
    core::notify("%s follows you.", n.c_str());
}

// Takes the cuffs off; the person stays detained (stopped) until you let them go.
void uncuffPerson(const Ped& p)
{
  Contact* c = find(p);
  if(!c||c->role!=Role::Custody||!game::exists(p)||transport::carrying(p)||!within(p))return;
  if(c->arrestUntil!=0)return core::notify("Finish cuffing first.");
  if(game::inVehicle(p))return core::notify("Take them out of the vehicle first.");
  game::uncuff(p);
  game::showCuffs(p, false);
  c->cuffed = false;
  c->cuffs={};c->walkInUntil=0;c->arrestUntil=0;c->boardUntil=0;c->nextDrag=0;c->felony=Felony::None;
  hud::dialogue("YOU",-1,"I'm removing the cuffs. Stay here for now.");
  c->role = Role::Stopped;
  c->hold = Hold::Follow;
  c->placedIn = Vehicle{};
  c->nextTask = core::now() + 2.0;
  core::notify("You take the cuffs off %s. They're still detained.", persona::name(p).c_str());
}

void idCheck(const Ped& p)
{
  Contact& cc = ensure(p, Role::Stopped);
  cc.idChecked = true;
  writeNotes(4.0);
  showId(p, cc);
}

void handsUpOrder(const Ped& p)
{
  Contact& c0 = ensure(p, Role::Stopped);
  if (c0.highRisk && !game::inVehicle(p))
    c0.felony = Felony::Hold; // stops a walk back where they are
  game::keep(p);
  game::ignoreWorld(p, true);
  c0.compliantUntil=core::now()+15;c0.mayBolt=false;
  game::handsUp(p, game::me(), 15000);
  radio::react(p, radio::Line::HandsUp);
  if (Contact* cc = find(p))
    cc->nextTask = core::now() + 15.0;
}

void orderOut(const Ped& p)
{
  Contact& cc = ensure(p, Role::Stopped);
  if (!game::exists(cc.vehicle))
    cc.vehicle = game::vehicleOf(p);
  // Not everyone gets out the first time: a hostile driver may refuse, a nervous one with something to
  // hide may stall. Ask again and they comply.
  if (!cc.refusedOut && !cc.highRisk && game::inVehicle(p))
  {
    const persona::Record r = persona::of(p);
    const bool hiding = r.contraband || !r.warrant.empty();
    const float odds = r.attitude == 2 ? 0.12f + float(r.nerve) / 400.f : r.attitude == 1 && hiding ? 0.08f : 0.f;
    if (core::chance(odds))
    {
      cc.refusedOut = true;
      static const char* const kHostile[] = {"I'm not getting out.", "No. I know my rights.",
                                             "For what? I'm staying right here.", "Not happening.",
                                             "You'll have to drag me out."};
      static const char* const kNervous[] = {"Do I really have to?", "Can't we just do this here?",
                                             "Why? What did I do?", "I-I'd rather stay in the car."};
      const char* said = r.attitude == 2 ? kHostile[core::randInt(0, 4)] : kNervous[core::randInt(0, 3)];
      radio::pedSay(p, said, true);
      ui::toast(persona::name(p), {std::string("\"") + said + "\"", "(Order them out again.)"}, 6.0);
      return;
    }
  }
  cc.pull = Pull::None;
  game::keep(p);
  game::ignoreWorld(p, true);
  if (cc.highRisk && game::exists(cc.vehicle))
  {
    game::engine(cc.vehicle, false); // felony stop: engine off first
    // Then out with hands up, and walked back to you (the tick does the steps).
    cc.felony = Felony::Out;
    cc.felonyUntil = 0;
  }
  game::leaveVehicle(p);
  radio::react(p, radio::Line::OrderedOut);
  cc.nextTask = core::now() + 3.0;
}
}

std::string status(const Ped& p)
{
  const Contact* c = find(p);
  std::string s = statusOf(p);
  if (c && c->role == Role::Custody && !game::inVehicle(p))
    s += c->hold == Hold::Drag ? ", held by the arm" : c->hold == Hold::Stay ? ", waiting" : ", following";
  if(c&&c->role==Role::Custody){
    if(c->arrestUntil)return "Applying cuffs";
    s+=c->cuffs.front?" / front":" / rear";
    if(c->cuffs.locked)s+=" / locked";
  }
  return s;
}

void secureCuffs(const Ped& p){
  auto* c=find(p);
  if(!c||c->role!=Role::Custody||!game::exists(p)||game::dead(p)||!within(p,2.5f))return;
  if(c->arrestUntil||game::inVehicle(p)||transport::carrying(p))return core::notify("Wait until they are standing clear.");
  if(c->cuffs.locked)return core::notify("Cuffs already double locked.");
  if(!game::cuffed(p))game::cuff(p);
  game::showCuffs(p,true);
  c->cuffed=game::cuffed(p);
  if(!c->cuffed)return core::notify("Cuffs not confirmed. Check again.");
  c->cuffs.secure();
  hud::dialogue("YOU",-1,"I'm checking the fit and double locking your cuffs.");
  radio::pedSay(p,persona::of(p).attitude==2?"Just get this over with.":"Okay. That's better.",true);
  core::notify("Fit checked. Double lock engaged.");
}
void collectEvidence(const Ped& p){
  auto* c=find(p);
  if(!c||!game::exists(p)||game::dead(p)||!within(p)||game::inVehicle(p)||c->arrestUntil)return;
  if(!c->searched)return core::notify("Pat down the person first.");
  auto items=persona::evidence(p,true);
  if(items.empty())return core::notify("No prohibited items found.");
  ui::toast("Sealed evidence / "+persona::name(p),items,9.);
  core::log("custody: %s evidence sealed (%d)",game::ref(p).c_str(),int(items.size()));
}

// At gunpoint: "drop it, hands up". Runners and fighters may give up; anyone else complies.
void orderSurrender(const Ped& p)
{
  core::notify("\"Police! Drop it! Hands up!\"");
  if (pursuit::involves(p))
  {
    if (!pursuit::demandSurrender(p))
      core::notify("%s won't give up!", persona::name(p).c_str());
    return;
  }
  for (const Ped& h : callouts::hostiles())
    if (h == p)
    {
      if (!callouts::demandSurrender(p))
        core::notify("%s won't give up!", persona::name(p).c_str());
      return;
    }
  Contact* c = find(p);
  if (c && c->role == Role::Custody)
    return;
  game::clearTasks(p, !game::inVehicle(p));
  stop(p, false, true); // at gunpoint: a high-risk stop where they are (a driver stays put, no pulling over)
  if (!game::inVehicle(p))
  {
    game::handsUp(p, game::me(), 20000);
    hold(p, 20.0);
  }
  radio::react(p, radio::Line::HandsUp);
}

std::vector<ContextAction> baseActions(const Ped& p)
{
  std::vector<ContextAction> out;
  if (!game::exists(p) || game::dead(p))
    return out;
  // A weapon pointed at them: the first command is to give up.
  const Contact* held = find(p);
  if (game::aimedAt() == p && game::armed(game::me()) && !(held && held->role == Role::Custody))
    out.push_back({"Drop it! Hands up!", [p] { orderSurrender(p); }});
  if (pursuit::involves(p))
    return out;
  Contact* c = find(p);
  const bool inCar = game::inVehicle(p);
  if (!c || c->role == Role::Suspect)
  {
    out.push_back({inCar ? "Pull over" : "Stop", [p] { stop(p); }});
    if (!inCar)
      out.push_back({"Hands up", [p] { handsUpOrder(p); }});
    out.push_back({"Ask for ID", [p] { idCheck(p); }});
    out.push_back({"Ask questions", [p] { openQuestions(p); }});
    return out;
  }
  if (c->role == Role::Stopped)
  {
    out.push_back({"Ask for ID", [p] { idCheck(p); }});
    out.push_back({"Ask questions", [p] { openQuestions(p); }});
    if (inCar)
    {
      out.push_back({"Order out", [p] { orderOut(p); }});
      out.push_back({"Run the plate", [p] { runVehicle(p, find(p)); }});
    }
    else
    {
      if (c->highRisk)
      {
        out.push_back({"Walk back to me", [p] { felonyWalkBack(p); }});
        out.push_back({"Stay there", [p] { felonyStay(p); }});
        out.push_back({"Get on your knees", [p] { felonyKneel(p); }});
      }
      if(!c->highRisk)out.push_back({"Get on your knees",[p]{felonyKneel(p);}});
      out.push_back({"Cuff", [p] { arrest(p); }});
      out.push_back({"Pat down", [p] {
                       ensure(p, Role::Stopped).searched = true;
                       patDown(p);
                     }});
    }
    return out;
  }
  // In custody.
  if (inCar)
  {
    out.push_back({"Take out", [p] { takeOut(p); }});
    return out;
  }
  if (c->arrestUntil != 0)
    return out; // still being cuffed
  if(!c->cuffs.locked)out.push_back({"Double lock cuffs",[p]{secureCuffs(p);}});
  out.push_back({c->hold == Hold::Drag ? "Let go" : "Escort by arm", [p] {
                   Contact* cc = find(p);
                   if (cc)
                     setHold(p, cc->hold == Hold::Drag ? Hold::Stay : Hold::Drag);
                 }});
  out.push_back({"Ask questions", [p] { openQuestions(p); }});
  out.push_back({"Uncuff", [p] { uncuffPerson(p); }});
  if (game::exists(vehicleFor(p)))
    out.push_back({"Put in vehicle", [p] { putIn(p); }});
  else
    out.push_back({c->hold == Hold::Stay ? "Follow me" : "Stay here", [p] {
                     Contact* cc = find(p);
                     if (cc)
                       setHold(p, cc->hold == Hold::Stay ? Hold::Follow : Hold::Stay);
                   }});
  return out;
}

std::vector<Suggestion> suggestions(const Ped& p)
{
  std::vector<Suggestion> out;
  if (!game::exists(p) || game::dead(p) || pursuit::involves(p))
    return out;
  Contact* c = find(p);
  if (!c || c->role == Role::Suspect)
    return out;
  const persona::Record r = persona::of(p);
  const persona::Conduct cd = persona::conduct(p);
  const Vehicle car = carOf(p, c);
  const bool driving = game::exists(car);
  const std::string call = callouts::reasonFor(p);
  auto add = [&](std::string label, std::function<void()> fn, std::string why) {
    if (out.size() < 3)
      out.push_back({{std::move(label), std::move(fn)}, std::move(why)});
  };

  if (c->role == Role::Custody)
  {
    if (duty::canBook())
      add("Book suspect", [p] { book(p); }, "You're at the station.");
    if (!game::inVehicle(p) && game::exists(vehicleFor(p)))
      add("Put in vehicle", [p] { putIn(p); }, "There's a car right here.");
    if (!transport::busy() && !duty::canBook())
      add("Request a transport unit", [] { transport::request(); }, "Hand them over and stay on patrol.");
    return out;
  }

  // Grounds for an arrest come first: running from you or fighting you is enough on its own.
  if (c->highRisk && game::inVehicle(p))
    add("Order out of the vehicle", [p] { orderOut(p); }, "High-risk stop: get them out where you can see their hands.");
  if (cd.fledVehicle || cd.fled)
    add("Arrest: evading", [p] { arrest(p); }, cd.fledVehicle ? "They fled from you in a vehicle." : "They ran from you.");
  if (cd.fought || cd.attacked)
    add("Arrest: assault", [p] { arrest(p); }, cd.fought ? "They fought you." : "They attacked someone.");
  if (c->idChecked && !r.warrant.empty())
    add("Arrest: active warrant", [p] { arrest(p); }, "Dispatch says they're wanted for " + r.warrant + ".");
  if (cd.stolenVehicle)
    add("Arrest: stolen vehicle", [p] { arrest(p); }, "The car they were driving is reported stolen.");
  if (cd.dui)
    add("Arrest: DUI", [p] { arrest(p); }, core::fmt("They blew %.3f, over the limit.", r.bac));
  if (cd.weaponFound || cd.contrabandFound)
    add("Arrest: contraband found", [p] { arrest(p); }, cd.weaponFound ? "You found a weapon on them." : "You found contraband.");

  // Then what you haven't checked yet.
  if (!c->idChecked)
    add("Ask for ID", [p] { idCheck(p); }, "You don't know who they are yet.");
  if (driving && !c->vehicleChecked)
    add("Run the plate", [p] { runVehicle(p, find(p)); }, "Check the car's owner, registration and stolen status.");
  if (driving && !c->breathTested && (r.bac > 0.04f || call == "dui" || call == "drunk"))
    add("Breathalyzer", [p] { breathalyze(p, ensure(p, Role::Stopped)); }, "You can smell alcohol.");
  if (!c->searched && !game::inVehicle(p) && (r.attitude == 1 || r.armed))
    add("Pat down", [p] {
          ensure(p, Role::Stopped).searched = true;
          patDown(p);
        },
        r.armed ? "Something about the way they hold their jacket." : "They seem nervous.");
  if (driving && !c->vehicleSearched && !game::inVehicle(p) && (r.attitude == 1 || r.contraband))
    add("Search the vehicle", [p] { searchVehicle(p, find(p)); }, "They keep glancing at the car.");

  // Everything checked and nothing serious: finish the stop (not for someone who ran or fought).
  if (!c->highRisk && !cd.fled && !cd.fledVehicle && !cd.fought && !cd.attacked && c->idChecked &&
      (!driving || c->vehicleChecked) && r.warrant.empty() && !cd.dui && !cd.stolenVehicle && !cd.contrabandFound &&
      !cd.weaponFound)
  {
    if (cd.licenseIssue)
      add("Issue a citation", [p] { openCitation(p); }, "They were driving without a valid license.");
    else if (driving)
      add("Let go with a warning", [p] {
            duty::countWarning();
            radio::react(p, radio::Line::Warned);
            g_quietRelease = true;
            release(p, false);
          },
          "They're clean. A warning will do.");
    else
      add("Release", [p] { release(p, false); }, "Nothing on them. Let them go.");
  }
  return out;
}

// The suggestions first, then the rest of what fits (without repeats).
std::vector<ContextAction> contextActions(const Ped& p)
{
  std::vector<ContextAction> base = baseActions(p);
  std::vector<ContextAction> out;
  // "Drop it" (at gunpoint) stays first.
  if (!base.empty() && base.front().label == "Drop it! Hands up!")
  {
    out.push_back(base.front());
    base.erase(base.begin());
  }
  for (const Suggestion& sg : suggestions(p))
    out.push_back(sg.action);
  for (const ContextAction& a : base)
  {
    bool dup = false;
    for (const ContextAction& o : out)
      dup = dup || o.label == a.label || (o.label.rfind("Arrest", 0) == 0 && a.label == "Cuff");
    if (!dup)
      out.push_back(a);
  }
  return out;
}

void bookAll()
{
  // Those with you: in your car or within 25 m (not one left on "stay" across the map).
  for (const Ped& p : custody())
    if (game::distTo(p) < 25.f || seatedIn(p, g_lastVehicle))
      book(p);
}

bool known(const Ped& p)
{
  return find(p) != nullptr;
}

bool inCustody(const Ped& p)
{
  const Contact* c = find(p);
  return c && c->role == Role::Custody;
}

bool isSuspect(const Ped& p)
{
  const Contact* c = find(p);
  return c && c->role == Role::Suspect;
}

bool isStopped(const Ped& p)
{
  const Contact* c = find(p);
  return c && c->role == Role::Stopped;
}

void addSuspect(const Ped& p)
{
  Contact& c = ensure(p, Role::Suspect);
  if (c.role == Role::Stopped)
    c.role = Role::Suspect;
}

void letGo(const Ped& p)
{
  forget(p);
}

void dropSuspect(const Ped& p)
{
  if (Contact* c = find(p))
    if (c->role == Role::Suspect)
      forget(p);
}

void stop(const Ped& p, bool mayFlee, bool parked)
{
  if (!usable(p))
    return;
  const Contact* before = find(p);
  if (mayFlee && (!before || before->role == Role::Suspect) && wantsToRun(p))
  {
    duty::countStop();
    core::log("stop %s: runs instead", game::ref(p).c_str());
    forget(p);
    pursuit::start(p, game::inVehicle(p) ? "Failed to yield" : "Fled from a stop");
    return;
  }
  Contact& c = ensure(p, Role::Stopped);
  if (c.role == Role::Suspect)
    c.role = Role::Stopped;
  game::keep(p);
  game::ignoreWorld(p, true);
  const double now = core::now();
  {
    const persona::Record r = persona::of(p);
    const bool hiding = r.contraband || !r.warrant.empty() ||
                        (game::inVehicle(p) && persona::vehicle(game::vehicleOf(p), p).stolen);
    int pct = hiding ? 8 : 1;
    if (r.nerve < 30)
      pct += 4;
    if (r.attitude == 2)
      pct += 3;
    c.mayBolt = mayFlee && core::randInt(0, 99) < pct;
    c.boltAfter = now + double(core::randInt(20, 75));
    if (c.mayBolt)
      core::log("stop %s: may run later (after %.0f s)", game::ref(p).c_str(), c.boltAfter - now);
  }
  if (game::inVehicle(p) && parked)
  {
    const Vehicle v = game::vehicleOf(p);
    c.highRisk = true;
    c.vehicle = v;
    game::keep(v);
    game::haltVehicle(v, p);
    c.pull = Pull::Parked;
    c.greeted = false;
  }
  else if (game::inVehicle(p))
  {
    const Vehicle v = game::vehicleOf(p);
    c.vehicle = v;
    game::keep(v);
    c.pull = Pull::Pulling;
    c.pullStarted = now;
    c.pullUntil = now + 8.0;
    // Drivers differ: most signal, some forget; some ease over slowly, some brake right where they are.
    if (!core::chance(0.12f))
      game::indicators(v, false, true);
    const float pace = 0.4f + float(core::randInt(0, 30)) / 100.f;
    // Pull over somewhere safe: the roadside a little way ahead, at a calm speed. A driver who is already
    // stopping, or who has nowhere to go, just stops where they are.
    Vector3 spot;
    bool found = game::speed(v)>=2.f && game::roadsideSpot(v,&spot);
    if(found) {
      const auto pos=game::pos(v), right=game::offset(v,1.f,0.f,0.f);
      const float side=(spot.x-pos.x)*(right.x-pos.x)+(spot.y-pos.y)*(right.y-pos.y);
      found=side>.65f && side<9.f && std::fabs(spot.z-pos.z)<4.f;
      if(found) for(const Vehicle& other:game::nearbyVehicles(135.f,48))
        if(other!=v && game::exists(other) && game::dist(game::pos(other),spot)<6.f){found=false;break;}
    }
    if (!found || !game::driveTo(p, v, spot, std::min(8.f, std::max(4.f, game::speed(v) * pace)),
                                 game::drive::kNormal, 2.f))
    {
      game::haltVehicle(v, p);
      c.pull = Pull::Parked;
    }
    else
    {
      c.pullUntil = now + 16.0;
      c.pullSpot = spot;
      core::log("traffic stop %s: pulling over %.0f m ahead", game::ref(p).c_str(), game::dist(game::pos(v), spot));
    }
    core::notify("You signalled %s to pull over.", persona::name(p).c_str());
    radio::chirp();
    rp::respond(core::randInt(22,23),radio::district(game::pos(v)));
    // 10-11: a call that was waiting for you goes to another unit.
    if (callouts::pending())
      callouts::decline();
  }
  else if (parked)
  {
    // Gave up on foot (a chase, a fight, at gunpoint): hands up, a high-risk contact, not a friendly stop.
    c.highRisk = true;
    c.greeted = true;
  }
  else
  {
    game::clearTasks(p, false);
    game::standStill(p, -1);
    core::notify("You stopped %s.", persona::name(p).c_str());
    radio::react(p, radio::Line::Stopped);
    c.greeted = true;
  }
  c.nextTask = now + 4.0;
  if (!parked)
    duty::countStop();
}

void releaseNow(const Ped& p, bool cited);

void release(const Ped& p, bool cited)
{
  const Contact* c = find(p);
  const bool trafficStop = c && c->role == Role::Stopped && game::exists(c->vehicle);
  releaseNow(p, cited);
  // The last person of a traffic stop let go, and nothing else on (no one else stopped or in custody, no call,
  // no chase): the units who came for it go back to patrol, the K9 too.
  std::string t, w;
  float d = 0;
  bool c3 = false;
  if (trafficStop && stoppedCount() == 0 && custodyCount() == 0 && !pursuit::active() &&
      callouts::status(&t, &d, &w, &c3) < 2)
  {
    if (backup::count() > 0)
      backup::dismiss();
    if (k9::onScene())
      k9::dismiss();
  }
}

void releaseNow(const Ped& p, bool cited)
{
  if (!g_quietRelease && game::exists(p))
    radio::react(p, cited ? radio::Line::Cited : radio::Line::Released);
  g_quietRelease = false;
  Contact* c = find(p);
  const Vehicle car = c ? c->vehicle : Vehicle{};
  if (c && (c->cuffed||c->role==Role::Custody) && game::exists(p))
  {
    game::uncuff(p);
    game::showCuffs(p, false);
  }
  if (game::exists(p))
  {
    if (seatedIn(p, g_lastVehicle))
      game::leaveVehicle(p);
    else if (game::exists(car) && seatedIn(p, car))
    {
      game::resumeDriving(p, car);
      const Vehicle signalled = car;
      radio::later(4.0, [signalled] { game::indicators(signalled, false, false); });
      game::release(p);
      game::release(car);
      if (cited)
        duty::countCitation();
      core::notify(cited ? "%s was cited and released." : "%s was released.", persona::name(p).c_str());
      forget(p);
      persona::forget(p);
      callouts::released(p);
      return;
    }
    else if (game::exists(car) && !game::inVehicle(p) && game::dist(game::pos(p), game::pos(car)) < 25.f)
    {
      // Back to their car, then away: checked for a while until they are in.
      game::enterVehicle(p, car, -1, 1.f);
      const Ped who = p;
      const Vehicle theirs = car;
      for (double t : {4.0, 8.0, 12.0, 16.0})
        radio::later(t, [who, theirs] {
          if (game::exists(who) && game::exists(theirs) && game::inVehicle(who) && game::vehicleOf(who) == theirs &&
              game::speed(theirs) < 1.f)
            game::resumeDriving(who, theirs);
        });
    }
    else
      game::clearTasks(p, false);
    game::ignoreWorld(p, false);
    game::release(p);
  }
  if (game::exists(car))
    game::release(car);
  if (cited)
    duty::countCitation();
  core::notify(cited ? "%s was cited and released." : "%s was released.", persona::name(p).c_str());
  forget(p);
  persona::forget(p);
  callouts::released(p);
}

void applyCuffs(const Ped& p, bool byOfficer,bool front)
{
  if (!game::exists(p) || game::dead(p))
    return;
  if(inCustody(p)||game::isPlayer(p))return;
  // You cuff them yourself: out of your car, at arm's length, and they out of theirs.
  if (!byOfficer)
  {
    if (game::inVehicle(p))
      return core::notify("Order %s out of the vehicle first.", persona::name(p).c_str());
    if (!within(p))
      return;
  }
  if(!byOfficer)if(auto* t=find(p);t && t->role==Role::Stopped && !t->challenged && !t->highRisk && !t->cuffed && t->compliantUntil<core::now() && !pursuit::active() && !callouts::active()){
    t->challenged=true;
    auto rec=persona::of(p);
    if((rec.attitude==2&&core::chance(.30f))||(rec.attitude==1&&!rec.warrant.empty()&&core::chance(.16f))){
      core::notify(rec.attitude==2?"Suspect pulled away from the cuffs!":"Suspect panicked and ran!");
      forget(p);game::ignoreWorld(p,false);pursuit::start(p,"Fled during arrest");return;
    }
  }
  // A suspect of the call you're on: charged with what the call was about (a shoplifter with theft, not "no charges").
  {
    const std::string charge = callouts::chargeFor(callouts::reasonFor(p));
    std::vector<std::string>& extra = persona::conduct(p).extra;
    if (!charge.empty() && std::find(extra.begin(), extra.end(), charge) == extra.end())
      extra.push_back(charge);
  }
  Contact& c = ensure(p, Role::Custody);
  c.role = Role::Custody;
  c.pull = Pull::None;
  auto record=persona::of(p);
  c.cuffs.apply(front,core::now(),record.attitude,!record.warrant.empty());
  if(byOfficer)c.cuffs.secure();
  c.mayBolt=false;
  const bool lowered=c.felony==Felony::Knees;
  c.felony=Felony::None;
  if(!byOfficer)hud::dialogue("YOU",-1,front?"Hands together in front, please.":lowered?"Stay down. Hands behind your back.":"Turn around. Hands behind your back.");
  game::keep(p);
  game::ignoreWorld(p, true);
  if (game::exists(c.vehicle))
    game::indicators(c.vehicle, false, false);
  if (game::inVehicle(p) && !seatedIn(p, g_lastVehicle))
    game::leaveVehicle(p);
  else
    game::clearTasks(p, true);
  const Ped self = game::me();
  if (!byOfficer && !front && !lowered && !game::inVehicle(p) && !game::inVehicle(self) && game::distTo(p) < 6.f)
  {
    // The game's arrest: you step behind the suspect and put the cuffs on.
    game::arrestAnim(self, p);
    c.arrestUntil = core::now() + 8.0;
    c.nextTask = c.arrestUntil;
    core::log("arrest %s: arrest animation started", game::ref(p).c_str());
  }
  else
  {
    game::cuff(p);
    game::showCuffs(p, true);
    c.cuffed = game::cuffed(p);
    core::log("arrest %s: cuffed %d", game::ref(p).c_str(), c.cuffed ? 1 : 0);
    c.nextTask = core::now() + (game::inVehicle(p) ? 3.0 : 1.0);
  }
  if (byOfficer)
    core::notify("A backup officer has %s in cuffs: they're in your custody.", persona::name(p).c_str());
  else
    core::notify("%s is under arrest.", persona::name(p).c_str());
  radio::react(p, radio::Line::Arrested);
  radio::say(core::fmt("Copy %s, one in custody.", radio::callsignSpoken().c_str()));
}

void arrest(const Ped& p,bool byOfficer){applyCuffs(p,byOfficer,false);}

void hold(const Ped& p, double seconds)
{
  if (Contact* c = find(p))
    c->nextTask = core::now() + seconds;
}

void handOver(const Ped& p)
{
  forget(p);
  persona::forget(p);
}

bool highRisk(const Ped& p)
{
  const Contact* c = find(p);
  return c && c->highRisk;
}

std::string bulletin;
std::string bulletinText(){return core::now()<expires?bulletin:"No current alert";}
std::string scanRecord(const Vehicle& v,const Ped& driver,std::string& flag){
  const auto rec=persona::vehicle(v,driver);
  const auto plate=dispatchPlate(v,rec).text;
  flag=core::now()<expires&&plate==boloPlate?"BOLO":rec.stolen?"STOLEN":rec.registration!="Valid"?rec.registration:
       rec.insurance!="Insured"?"UNINSURED":"CLEAR";
  return plate;
}
void bolo(bool manual){
 constexpr uint64_t cls=0xB9A1D69F41F0839Eull;
 static const char* types[]={"compact","sedan","SUV","coupe","muscle car","classic sports car","sports car","supercar","motorcycle","off-road vehicle","industrial truck","utility vehicle","van"};
 if(manual && (callouts::pending()||pursuit::active()))return core::notify("Radio busy. Finish the urgent traffic first.");
 if(!manual && (voice::transmitting()||callouts::active()||callouts::pending()||stoppedCount()))return;
 if(game::has(cls))for(auto v:game::nearbyVehicles(135.f,32)){
 if(!game::exists(v)||game::claimed(v)||game::sirenOn(v))continue;
 auto p=game::driverOf(v);
 if(!game::isPed(p)||game::dead(p)||game::isPlayer(p)||game::isCop(p)||game::claimed(p)||known(p))continue;
 unsigned i=vh::invoke<uint64_t>(cls,v)&255;
 if(i>=13)continue;
 auto rec=persona::vehicle(v,p);
 if(!manual && !rec.stolen && rec.registration=="Valid")continue;
 auto pc=dispatchPlate(v,rec);
 bulletin=std::string(rec.stolen?"Reported stolen ":rec.registration!="Valid"?"Check registration / ":"Witness vehicle / ")+types[i]+" / "+pc.text+" / "+radio::district(game::pos(v));
 boloPlate=pc.text;expires=core::now()+180;
 hud::plateCard(pc,10.0);
 radio::sayClips("BOLO / "+bulletin,{"adv_b"},true);
 core::notify("%s",bulletin.c_str());return;
 }
 if(manual)core::notify("No eligible civilian vehicles nearby.");
}
void checkOK(){
 if(!stoppedCount())return core::notify("No active stop.");
 for(auto& c:g_list)if(c.role==Role::Stopped)c.answerBy=0;
 rp::send(core::randInt(16,17),true);
}
void consoleAction(int job) {
 if(!duty::on())return core::notify("Go on duty first.");
 const Ped p=stoppedDriverNear(35.f);
 Contact* c=find(p);
 if(!game::exists(p)||game::dead(p)||!c||c->role!=Role::Stopped||!game::exists(c->vehicle))
   return core::notify("No active driver within 35 metres.");
 if(c->pull==Pull::Pulling || game::speed(c->vehicle)>1.f)return core::notify("Wait for the driver to pull over.");
 if(c->highRisk)return core::notify("High-risk stop. Use the regular interaction menu.");
 if(job==0){runVehicle(p,c);return;}
 if(job==1){
   std::vector<std::string> notes;
   notes.push_back(c->vehicleChecked?"Plate check sent":"Plate not checked");
   notes.push_back(c->idChecked?"ID check sent":"ID not checked");
   if(c->breathTested)notes.push_back(core::fmt("BAC %.3f",persona::of(p).bac));
   notes.push_back("View Records for completed checks.");
   ui::toast("Stop | "+persona::name(p),notes,9.0);return;
 }
 if(game::inVehicle(game::me()) || game::distTo(p)>4.f)return core::notify("Approach the driver on foot within 4 metres.");
 if(job==2){idCheck(p);return;}
 if(job==3){breathalyze(p,*c);return;}
 if(job==4){openFor(p);return;}
 const int topic=job-5;
 if(topic<0||topic>3)return;
 if(core::now()<c->nextReply)return core::notify("Let the driver finish speaking.");
 const auto person=persona::of(p);const auto vehicle=persona::vehicle(c->vehicle,p);
 int line=rp::reply(topic,person.attitude,person.license!="None",vehicle.ownerIsDriver,vehicle.registration=="Valid",vehicle.insurance=="Insured");
 if(c->askedAtWindow&(1<<topic))line=person.attitude==2?26:27;
 c->askedAtWindow|=1<<topic;c->nextReply=core::now()+4.5;
 rp::talk(p,line);
}
bool plateRun(const Ped& p)
{
  const Contact* c = find(p);
  return c && c->vehicleChecked;
}

Ped ownerOf(const Vehicle& v)
{
  for (const Contact& c : g_list)
    if (c.vehicle == v && game::exists(c.ped))
      return c.ped;
  return Ped{};
}

int stoppedCount(bool* traffic)
{
  // Those you stopped and haven't let go yet (still around: someone left far behind doesn't count).
  int n = 0;
  if (traffic)
    *traffic = false;
  for (const Contact& c : g_list)
    if (c.role == Role::Stopped && game::exists(c.ped) && !game::dead(c.ped) && game::distTo(c.ped) < 150.f)
    {
      ++n;
      if (traffic && game::exists(c.vehicle) && !c.highRisk)
        *traffic = true;
    }
  return n;
}

int custodyCount()
{
  int n = 0;
  for (const Contact& c : g_list)
    n += c.role == Role::Custody ? 1 : 0;
  return n;
}

std::vector<Ped> custody()
{
  std::vector<Ped> out;
  for (const Contact& c : g_list)
    if (c.role == Role::Custody)
      out.push_back(c.ped);
  return out;
}

std::vector<Ped> custodyOnFoot()
{
  std::vector<Ped> out;
  for (const Contact& c : g_list)
    if (c.role == Role::Custody && c.arrestUntil == 0 && !seatedIn(c.ped, g_lastVehicle))
      out.push_back(c.ped);
  return out;
}

Ped interactionTarget()
{
  const double now = core::now();
  const bool onFoot = !game::inVehicle(game::me());
  const bool held = game::exists(g_cachedTarget) && !game::dead(g_cachedTarget);
  // Holding LT on someone keeps them until you let go (or walk away), whatever crosses the screen.
  if (onFoot && held && input::contextHeld() && game::distTo(g_cachedTarget) < 20.f)
    return g_cachedTarget;
  if (now - g_targetAt > 0.15)
  {
    g_targetAt = now;
    const Entity aimed = game::aimedAt();
    Ped next = computeTarget();
    // On foot the one you have stays while you still look roughly at them, unless someone else is clearly
    // more in the middle of the screen; aiming your gun at someone always takes them.
    if (onFoot && held && next != g_cachedTarget && !(game::isPed(aimed) && Ped(aimed) == next))
    {
      const float keep = footScore(g_cachedTarget, kKeepCone);
      if (keep < 1e8f && (!next.valid() || footScore(next, kPickCone) > keep - kSwitchBy))
        next = g_cachedTarget;
    }
    g_cachedTarget = next;
  }
  if (!game::exists(g_cachedTarget) || game::dead(g_cachedTarget))
    return Ped{};
  return g_cachedTarget;
}

Ped vehicleToSearch(Vehicle* car)
{
  // On foot beside the car of someone you stopped or arrested, whoever is in it now: their car, them.
  if (game::inVehicle(game::me()))
    return Ped{};
  const Vector3 me = game::pos(game::me());
  float best = 6.f;
  Ped owner;
  for (const Contact& c : g_list)
  {
    if (!game::exists(c.vehicle) || !game::exists(c.ped) || game::vehicleOf(c.ped) == c.vehicle)
      continue;
    const float d = game::dist(me, game::pos(c.vehicle));
    if (d < best)
      best = d, owner = c.ped, *car = c.vehicle;
  }
  return owner;
}

void searchVehicleHere()
{
  Vehicle car;
  const Ped owner = vehicleToSearch(&car);
  if (!owner.valid())
    return core::notify("Walk up to the car of someone you stopped to search it.");
  searchVehicle(owner, find(owner));
}

Ped stoppedDriverNear(float radius)
{
  Ped best;
  float bestD = radius;
  for (const Contact& c : g_list)
    if (c.role == Role::Stopped && game::exists(c.vehicle) && game::exists(c.ped))
    {
      const float d = game::distTo(c.ped);
      if (d < bestD)
        bestD = d, best = c.ped;
    }
  return best;
}

Vehicle lastVehicle()
{
  return g_lastVehicle;
}

// The person page: everything you can do with this person now (also what voice commands run).
void buildPerson(const Ped& p, ui::Items& items)
{
  if (!game::exists(p) || game::dead(p))
  {
    items.push_back(ui::info("This person is gone", [] {
      return std::string();
    }));
    return;
  }
  Contact* c = find(p);
  const bool custody = c && c->role == Role::Custody;
  const bool stopped = c != nullptr && c->role == Role::Stopped;
  const bool inCar = game::inVehicle(p);
  const Vehicle car = carOf(p, c);
  const bool fleeing = pursuit::involves(p);
  const persona::Record r = persona::of(p);

  items.push_back(ui::info("Status", [p] {
    return status(p);
  }));
  items.push_back(ui::info("Distance", [p] {
    return core::fmt("%.0f m", game::distTo(p));
  }));
  if (c && c->idChecked)
    items.push_back(ui::colored(
        ui::info(
            "Identity",
            [r] {
              return core::fmt("%s, %d", (r.first + " " + r.last).c_str(), r.age);
            },
            r.warrant.empty() ? "No outstanding warrants." : ("Wanted for " + r.warrant + ".")),
        r.warrant.empty() ? 0u : ui::kRed));

  if(custody&&c->arrestUntil){
    items.push_back(ui::section("Applying handcuffs"));
    return;
  }
  // What to do next, from what you know so far.
  const std::vector<Suggestion> sugg = suggestions(p);
  if (!sugg.empty())
  {
    items.push_back(ui::section("Suggested"));
    for (const Suggestion& sg : sugg)
    {
      const std::function<void()> run = sg.action.run;
      items.push_back(ui::colored(ui::action(sg.action.label, sg.why, [run] { run(); }), ui::kAmber));
    }
  }

  if (fleeing)
  {
    items.push_back(ui::section("Pursuit"));
    items.push_back(ui::action("Request pursuit units", "Police cars nearby join the chase.", [] {
      pursuit::requestUnits();
    }));
    return;
  }

  if (stopped && c->highRisk && !inCar)
  {
    items.push_back(ui::section("Felony stop"));
    items.push_back(ui::action("Walk back to me", "They walk towards you and stop a few metres short, hands up.",
                               [p] { felonyWalkBack(p); }));
    items.push_back(ui::action("Stay there", "They stop where they are, hands up and facing you.",
                               [p] { felonyStay(p); }));
    items.push_back(ui::action("Get on your knees", "They get down where they are (hands up if they can't).",
                               [p] { felonyKneel(p); }));
  }

  if (!custody)
  {
    items.push_back(ui::section(inCar || game::exists(car) ? "Traffic stop" : "Stop"));
    if (!stopped)
      items.push_back(ui::action(inCar ? "Pull over" : "Stop", "Order this person to stop and wait.",
                                 [p] {
                                   stop(p);
                                 }));
    if (game::exists(car))
    {
      items.push_back(ui::action("Run the registration", "Owner, registration, insurance and stolen check.",
                                 [p] {
                                   runVehicle(p, find(p));
                                 }));
      if (inCar && stopped)
        items.push_back(ui::action("Turn off the engine", "The driver switches the engine off.", [p] {
          if (Contact* cc = find(p))
          {
            game::engine(cc->vehicle, false);
            cc->engineOff = true;
            radio::react(p, radio::Line::EngineOff);
            core::notify("%s turns off the engine.", persona::name(p).c_str());
          }
        }));
      if (inCar)
        items.push_back(ui::action("Order out of the vehicle", "The person gets out and waits beside it.",
                                   [p] {
                                     orderOut(p);
                                   }));
      else
      {
        items.push_back(ui::action("Search the vehicle", "Look through the car and the trunk.", [p] {
          searchVehicle(p, find(p));
        }));
        if (!tow::busy())
          items.push_back(ui::action("Tow the vehicle", "A tow truck comes and takes their car away.",
                                     [car] {
                                       tow::request(car);
                                     }));
      }
    }
  }

  items.push_back(ui::section("Talk"));
  items.push_back(ui::action("Ask for identification", "Check their ID and run their name for warrants.",
                             [p] {
                               Contact& cc = ensure(p, Role::Stopped);
                               cc.idChecked = true;
                               writeNotes(4.0);
                               showId(p, cc);
                             }));
  items.push_back(ui::link("Ask questions", "Where they're going, drinking, anything illegal...", [p] {
    openQuestions(p);
  }));
  items.push_back(ui::action("Breathalyzer", "Test their blood alcohol.", [p] {
    breathalyze(p, ensure(p, Role::Stopped));
  }));
  if (!custody)
    items.push_back(ui::action("Hands up", "Order the person to raise their hands.", [p] {
      handsUpOrder(p);
    }));
  if (!inCar)
    items.push_back(ui::action("Pat down", "Search the person for weapons and contraband.", [p] {
      Contact& cc = ensure(p, Role::Stopped);
      cc.searched = true;
      patDown(p);
    }));

  if(!inCar && c && c->searched){
    auto itemsHeld=persona::evidence(p,false);
    if(!itemsHeld.empty())items.push_back(ui::action("Evidence receipt","View sealed items for this person.",[p]{ui::toast("Evidence / "+persona::name(p),persona::evidence(p,false),9.);}));
    else if(r.contraband)items.push_back(ui::action("Seize evidence","Bag prohibited pocket items and leave personal effects.",[p]{collectEvidence(p);}));
  }
  if(!inCar && !custody){
    items.push_back(ui::section("Handcuffs"));
    if(stopped&&!c->highRisk)items.push_back(ui::action("Get on your knees","Order them down before applying cuffs.",[p]{felonyKneel(p);}));
    items.push_back(ui::action("Rear cuffs","Standard arrest. Order them down first for a kneeling arrest.",[p]{arrest(p);}));
    items.push_back(ui::action("Front cuffs","Higher escape risk. Uses the standard cuff model.",[p]{applyCuffs(p,false,true);}));
  }
  if(custody){
    items.push_back(ui::section(c->cuffs.front?"Front cuffs":"Rear cuffs"));
    if(!inCar&&!c->cuffs.locked)items.push_back(ui::action("Double lock cuffs","Check fit and secure the cuffs to prevent an escape.",[p]{secureCuffs(p);}));
    items.push_back(ui::action("Check restraints","Review lock, search and escort status.",[p]{
      auto* t=find(p);if(!t)return;
      ui::toast("Custody / "+persona::name(p),{t->cuffs.front?"Front restraint":"Rear restraint",
        t->cuffs.locked?"Fit checked / double locked":"Single lock / check fit",
        t->searched?"Pat down complete":"Search pending",t->hold==Hold::Drag?"Arm escort active":"No arm escort"},7.);
    }));
  }
  items.push_back(ui::section(custody ? "Custody" : "Decide"));
  if (!custody)
  {

    if (stopped && !(c && c->highRisk))
    {
      items.push_back(ui::link("Issue a citation", "Pick a violation and write a ticket.", [p] {
        openCitation(p);
      }));
      items.push_back(ui::action("Let go with a warning", "No ticket this time.", [p] {
        duty::countWarning();
        core::notify("You gave %s a verbal warning.", persona::name(p).c_str());
        radio::react(p, radio::Line::Warned);
        g_quietRelease = true;
        release(p, false);
        ui::pop();
      }));
      items.push_back(ui::action("Release", "End the stop and let the person go.", [p] {
        release(p, false);
        ui::pop();
      }));
    }
  }
  else
  {
    items.push_back(ui::link("View charges", "What this person will be booked for.", [p] {
      openCharges(p);
    }));
    if (!game::inVehicle(p) && c->arrestUntil == 0)
    {
      const Hold h = c->hold;
      if (h != Hold::Drag)
        items.push_back(ui::action("Escort by arm", "Hold them by the arm: they walk at your side wherever you go.", [p] {
          setHold(p, Hold::Drag);
        }));
      if (h != Hold::Follow)
        items.push_back(ui::action("Follow me", "They follow a few steps behind you.", [p] {
          setHold(p, Hold::Follow);
        }));
      if (h != Hold::Stay)
        items.push_back(ui::action("Stay here", "They wait where they are.", [p] {
          setHold(p, Hold::Stay);
        }));
      if (game::exists(vehicleFor(p)))
        items.push_back(ui::action("Put in the nearest vehicle", "Seat them in the back of the car beside them.",
                                   [p] {
                                     putIn(p);
                                   }));
    }
    items.push_back(ui::action("Uncuff", "Take the cuffs off. They stay detained until you let them go.", [p] {
      uncuffPerson(p);
    }));
    const bool seated = seatedIn(p, g_lastVehicle);
    if (!seated && game::exists(g_lastVehicle) && game::dist(game::pos(g_lastVehicle), game::pos(p)) < 20.f)
      items.push_back(ui::action("Place in your vehicle", "Seat the suspect in the back of your vehicle.",
                                 [p] {
                                   const int s = freeRearSeat(g_lastVehicle);
                                   if (s < -1 || !game::seatIn(p, g_lastVehicle, s))
                                     core::notify("No free seat in your vehicle.");
                                 }));
    if (seated)
      items.push_back(ui::action("Take out of your vehicle", "The suspect gets out and follows you.", [p] {
        game::leaveVehicle(p);
        if (Contact* cc = find(p))
          cc->nextTask = core::now() + 3.0;
      }));
    if (duty::canBook())
      items.push_back(ui::action("Book suspect", "Hand the suspect over at the station.", [p] {
        book(p);
        ui::pop();
      }));
    else
      items.push_back(ui::info("Book suspect", [] {
        return "drive to " + duty::stationName() + " (" + duty::stationDistance() + ")";
      }));
    if (!transport::busy())
      items.push_back(ui::action("Request a transport unit", "Another unit takes the suspect to jail.",
                                 [] {
                                   transport::request();
                                 }));
    items.push_back(ui::action("Release", "Remove the handcuffs and let the person go.", [p] {
      release(p, false);
      ui::pop();
    }));
  }
}

void deskInterview(const Ped& p){openQuestions(p);}
void deskPlate(const Ped& p){runVehicle(p,find(p));}
void openFor(const Ped& target)
{
  const Ped p = target;
  if (Contact* c = find(p))
    if (!c->greeted && !c->highRisk && c->role == Role::Stopped && game::exists(c->vehicle) && game::distTo(p) < 12.f)
    {
      c->greeted = true;
      radio::react(p, radio::Line::PulledOver);
    }
  ui::push({persona::name(p), [p](ui::Items& items) { buildPerson(p, items); }});
}

// ---- Voice ----
Ped voiceTarget()
{
  // Who you're talking to: someone right in front of you on foot, someone you're already dealing with, or the
  // driver you stopped. Anyone else around (a passer-by) doesn't take what you say off the radio.
  const Ped self = game::me();
  const Ped t = interactionTarget();
  if (game::exists(t) && !game::dead(t))
  {
    const float d = game::distTo(t);
    if ((d < 6.f && !game::inVehicle(self)) || (known(t) && d < 10.f))
      return t;
  }
  return stoppedDriverNear(8.f);
}

std::vector<std::string> voiceQuestions(const Ped& p)
{
  std::vector<std::string> out;
  if (!game::exists(p) || game::dead(p))
    return out;
  const Contact* c = find(p);
  const bool custody = c && c->role == Role::Custody;
  const bool stopped = c && c->role == Role::Stopped;
  for (const questions::Question& q : questions::forPed(p, stopped, custody, carOf(p, c)))
    out.push_back(q.text);
  return out;
}

bool voiceAsk(const Ped& p, const std::string& text)
{
  if (!game::exists(p) || game::dead(p))
    return false;
  const Contact* c = find(p);
  const bool custody = c && c->role == Role::Custody;
  const bool stopped = c && c->role == Role::Stopped;
  for (const questions::Question& q : questions::forPed(p, stopped, custody, carOf(p, c)))
    if (q.text == text)
    {
      ask(p, q);
      return true;
    }
  return false;
}

bool voiceAction(const Ped& p, const std::vector<std::string>& labels)
{
  if (!game::exists(p))
    return false;
  ui::Items items;
  buildPerson(p, items);
  for (const std::string& want : labels)
    for (const ui::Item& it : items)
      if (!it.header && it.select && it.label == want)
      {
        it.select();
        return true;
      }
  return false;
}

namespace
{
bool g_bookingWaypoint = false; // LPDFR set the map waypoint to the station for booking
double g_nextBookingCheck = 0;

// Someone in custody sitting in your car: the waypoint goes to the nearest station for booking (once), and
// it's taken off again when nobody's left to book.
void bookingWaypointTick(double now)
{
  if (now < g_nextBookingCheck)
    return;
  g_nextBookingCheck = now + 1.0;
  bool seated = false, anyone = false;
  for (const Contact& c : g_list)
    if (c.role == Role::Custody && game::exists(c.ped))
    {
      anyone = true;
      seated = seated || (game::exists(g_lastVehicle) && seatedIn(c.ped, g_lastVehicle)) ||
               (game::exists(c.placedIn) && seatedIn(c.ped, c.placedIn));
    }
  if (seated && !g_bookingWaypoint && !duty::canBook())
  {
    Vector3 at;
    std::string name;
    if (duty::bookingPoint(&at, &name))
    {
      game::setWaypoint(at);
      g_bookingWaypoint = true;
      core::notify("Waypoint set to %s for booking (%s).", name.c_str(), duty::stationDistance().c_str());
      core::log("custody: booking waypoint set to %s", name.c_str());
    }
  }
  else if (g_bookingWaypoint && (!anyone || duty::canBook()))
  {
    game::clearWaypoint();
    g_bookingWaypoint = false;
  }
}
}

void tick(double now)
{
  bookingWaypointTick(now);
  if (g_notebookUntil != 0 && now >= g_notebookUntil)
  {
    g_notebookUntil = 0;
    game::clearTasks(game::me(), false);
  }
  const Vehicle mine = game::myVehicle();
  if (game::exists(mine))
    g_lastVehicle = mine;

  const Ped self = game::me();
  std::vector<Ped> bolting;
  for (size_t i = 0; i < g_list.size();)
  {
    Contact& c = g_list[i];
    // Went along with the stop, but runs for it once you step away (back to your car, or busy elsewhere).
    if (c.mayBolt && c.role == Role::Stopped && !c.cuffed && now >= c.boltAfter && game::exists(c.ped) &&
        !game::dead(c.ped))
    {
      if (game::distTo(c.ped) > 7.f || game::inVehicle(self))
      {
        c.mayBolt = false;
        bolting.push_back(c.ped);
      }
      else
        c.boltAfter = now + 4.0; // you're right there: wait for a better moment
    }
    if (!game::exists(c.ped) || game::dead(c.ped))
    {
      if (game::exists(c.ped))
      {
        game::noteCasualty(c.ped);
        game::release(c.ped);
      }
      if (game::exists(c.vehicle))
        game::release(c.vehicle);
      // Callouts see for themselves that the suspect is dead or gone.
      g_list.erase(g_list.begin() + long(i));
      continue;
    }
    if (transport::carrying(c.ped))
    {
      ++i;
      continue;
    }
    if (c.arrestUntil != 0)
    {
      const bool done = game::cuffed(c.ped) && !game::beingArrested(c.ped);
      if (!done && now < c.arrestUntil)
      {
        ++i;
        continue;
      }
      if (!game::cuffed(c.ped))
        game::cuff(c.ped);
      game::showCuffs(c.ped, true);
      c.cuffed = game::cuffed(c.ped);
      core::log("arrest %s: animation %s, cuffed %d", game::ref(c.ped).c_str(), done ? "finished" : "timed out",
                c.cuffed ? 1 : 0);
      c.arrestUntil = 0;
      c.nextTask = now + 0.5;
    }
    const float d = game::distTo(c.ped);
    if(c.role==Role::Custody && c.cuffs.attemptAt && now>=c.cuffs.attemptAt &&
       c.cuffs.vulnerable(now,d,c.hold==Hold::Drag||game::inVehicle(c.ped)||c.boardUntil>now||c.walkInUntil>now||
       transport::busy()||pursuit::active()||callouts::active()||ui::isOpen()) &&
       core::chance(c.cuffs.front?.35f:.12f)){
      game::uncuff(c.ped);game::showCuffs(c.ped,false);
      c.cuffed=false;c.role=Role::Stopped;
      game::clearTasks(c.ped,false);
      bolting.push_back(c.ped);
      core::notify("Custody escape! A suspect slipped the cuffs.");
      ++i;continue;
    }
    if (c.role == Role::Stopped && d > 120.f)
    {
      game::ignoreWorld(c.ped, false);
      game::indicators(c.vehicle, false, false);
      game::release(c.ped);
      if (game::exists(c.vehicle))
        game::release(c.vehicle);
      persona::forget(c.ped);
      g_list.erase(g_list.begin() + long(i));
      continue;
    }

    // Traffic stop: the driver pulls in, then stays put until you are done.
    if (c.role == Role::Stopped && c.pull == Pull::Pulling && game::exists(c.vehicle))
    {
      const bool slow = now - c.pullStarted > 2.5 && game::speed(c.vehicle) < 0.6f;
      const bool there = (c.pullSpot.x != 0.f || c.pullSpot.y != 0.f) &&
                         game::dist(game::pos(c.vehicle), c.pullSpot) < 4.f;
      if (slow || there || now >= c.pullUntil)
      {
        game::haltVehicle(c.vehicle, c.ped);
        c.pull = Pull::Parked;
        c.nextHold = now + 15.0;
        core::log("traffic stop %s: parked (%s)", game::ref(c.ped).c_str(), slow ? "stopped" : "timed out");
      }
    }
    else if(c.role==Role::Stopped && (c.highRisk||c.alertRisk) && c.pull!=Pull::Pulling && !pursuit::active() && !game::dead(c.ped) && game::distTo(c.ped)<45.f){
      if(!c.riskAt)c.riskAt=now+18;
      if(!c.checkedIn && now>=c.riskAt && !voice::transmitting() && radio::lineFree()){
       c.checkedIn=true;c.answerBy=now+35;
       c.repeatedCheck=false;
       radio::sayClips("Everything all right over there? Give me a status when you can.",{"rp_d15"},true);
       core::notify("Hold K and say Dispatch, status okay or use F4 > Dispatch desk. Cover in 35s.");
      }else if(c.answerBy && !c.repeatedCheck && now>=c.answerBy-15 && now<c.answerBy-8 && !voice::transmitting() && !ui::isOpen() && radio::lineFree()){
       c.repeatedCheck=true;
       radio::sayClips("Are you safe on that felony stop? Confirm your status.",{"adv_s"},true);
      }else if(c.answerBy && now>=c.answerBy && !voice::transmitting() && !ui::isOpen()){
       c.answerBy=0;
       if(!backup::hasCover()){
         core::notify("No answer received. Requesting urgent cover.");
         backup::request(backup::Type::Patrol3);
       }else core::notify("No answer received. Cover already assigned.");
      }
    }
    else if (c.role==Role::Stopped && c.pull==Pull::Parked && !c.highRisk && !c.alertRisk && !c.checkedIn &&
             now-c.pullStarted>100 && c.pullStarted>0 && game::distTo(c.ped)<30.f &&
             !pursuit::active() && !callouts::active() && !callouts::pending() && !ui::isOpen() && !voice::transmitting()){
      c.checkedIn=true;
      rp::send(core::randInt(14,15),true);
      core::notify("Dispatch check. F4 > Patrol computer > Status OK.");
    }
    else if (c.role == Role::Stopped && c.pull == Pull::Parked && seatedIn(c.ped, c.vehicle) && now >= c.nextHold)
    {
      game::haltVehicle(c.vehicle, c.ped);
      c.nextHold = now + 15.0;
    }

    // Walking to a car you put them in: seat them if it takes too long (cuffed peds can be slow at doors).
    if (c.role == Role::Custody && c.boardUntil != 0)
    {
      if (game::exists(c.placedIn) && seatedIn(c.ped, c.placedIn))
        c.boardUntil = 0;
      else if (now >= c.boardUntil)
      {
        c.boardUntil = 0;
        if (game::exists(c.placedIn))
        {
          const int s = freeRearSeat(c.placedIn);
          if (s >= -1)
            game::seatIn(c.ped, c.placedIn, s);
        }
      }
      ++i;
      continue;
    }
    // Held by the arm: they walk at your side at your pace; if they fall behind they are pulled along.
    if (c.role == Role::Custody && c.hold == Hold::Drag && !game::inVehicle(c.ped))
    {
      if (game::inVehicle(self))
        c.hold = Hold::Follow; // you got in a car: they come along as usual
      else
      {
        const Vector3 here = game::pos(c.ped);
        const Vector3 want = game::offset(self, 0.45f, 0.55f, 0.f);
        const float off = game::dist2d(here, want);
        if (off > 6.f)
        {
          // Stuck behind something: put them beside you, at the height they stand at now (never in the air).
          game::teleport(c.ped, game::vec(want.x, want.y, here.z));
          game::setHeading(c.ped, game::heading(self));
          c.nextDrag = 0;
        }
        if (off > 0.5f)
        {
          // Keep pace: walk with you, jog when you hurry or they fall behind, run when you sprint. The follow
          // task keeps going on its own; giving it again restarts it (a stutter), so only when the pace changes,
          // when they drift further from your side than when it was given, or every 2 s anyway.
          const float sp = game::speed(self);
          const float pace = (sp > 5.f || off > 3.f) ? 3.f : (sp > 1.8f || off > 1.5f) ? 2.f : 1.f;
          const bool settled = now - c.dragAt > 0.75;
          const bool paceChanged = pace != c.dragPace && settled;
          const bool drifting = off > c.dragOff + 0.75f && off > 1.2f && settled;
          if (c.nextDrag == 0 || now >= c.nextDrag || paceChanged || drifting)
          {
            game::follow(c.ped, self, game::vec(0.45f, 0.55f, 0.f), pace);
            c.nextDrag = now + 2.0;
            c.dragAt = now;
            c.dragPace = pace;
            c.dragOff = off;
          }
        }
        ++i;
        continue;
      }
    }
    if (now >= c.nextTask)
    {
      if (c.role == Role::Stopped && !game::inVehicle(c.ped) && c.highRisk)
      {
        // High-risk: out of the car, walked back to you, hands up facing you until you cuff them; their car is
        // locked behind them (so they can't climb back in).
        if (game::exists(c.vehicle) && !c.engineOff)
        {
          VEHICLE::SET_VEHICLE_DOORS_LOCKED(c.vehicle, 2);
          c.engineOff = true;
        }
        switch (c.felony)
        {
        case Felony::Out:
          // Just out of the car: hands up a moment beside it, then walked back to you.
          if (c.felonyUntil == 0)
          {
            game::handsUp(c.ped, self, 3000);
            c.felonyUntil = now + 2.5;
            c.nextTask = c.felonyUntil;
          }
          else
            felonyWalkBack(c.ped);
          break;
        case Felony::WalkBack:
          // Stop a few metres short of you (or if the walk takes too long), hands up again.
          if (d <= kFelonyGap + 0.8f || now >= c.felonyUntil)
          {
            core::log("felony stop %s: walked back, %.1f m from you", game::ref(c.ped).c_str(), d);
            felonyStay(c.ped, true);
          }
          else
            c.nextTask = now + 0.5;
          break;
        case Felony::Knees:
          felonyKneel(c.ped, true);
          break;
        default:
          game::handsUp(c.ped, self, 8000);
          c.nextTask = now + 6.0;
          break;
        }
      }
      else if (c.role == Role::Stopped && !game::inVehicle(c.ped))
      {
        // They face you while you deal with them: turned when you're close and they look away, then left
        // standing (the turn task ends on its own and they'd otherwise stand idle).
        if (c.turning)
        {
          c.turning = false;
          game::standStill(c.ped, -1);
          c.nextTask = now + 3.0;
        }
        else if (d < 8.f && !game::inVehicle(self) && offFacing(c.ped, self) > 35.f)
        {
          game::turnToFace(c.ped, self);
          c.turning = true;
          c.nextTask = now + 2.0;
        }
        else
        {
          game::standStill(c.ped, -1);
          c.nextTask = now + (d < 8.f ? 3.0 : 6.0);
        }
      }
      else if (c.role == Role::Custody)
      {
        const bool placed = game::exists(c.placedIn) && seatedIn(c.ped, c.placedIn);
        if (placed || c.hold == Hold::Stay)
          c.nextTask = now + 2.0; // where you left them
        else if (game::exists(mine) && !seatedIn(c.ped, mine) && d < 15.f && !game::inVehicle(c.ped))
        {
          // They walk to your car and get in the back (not put in from 15 m away); only if that stalls for 8 s
          // are they seated.
          const int s = freeRearSeat(mine);
          if (s >= -1)
          {
            if (c.walkInUntil == 0)
            {
              c.walkInUntil = now + 8.0;
              game::enterVehicle(c.ped, mine, s, 1.f);
            }
            else if (now > c.walkInUntil)
            {
              game::seatIn(c.ped, mine, s);
              c.walkInUntil = 0;
            }
          }
          c.nextTask = now + 1.0;
        }
        else if (game::inVehicle(c.ped) && !seatedIn(c.ped, g_lastVehicle))
        {
          // Still in their own car: get out first.
          game::leaveVehicle(c.ped);
          c.nextTask = now + 3.0;
        }
        else if (!game::inVehicle(c.ped))
        {
          if (d > 2.5f)
            game::follow(c.ped, self, game::vec(0.6f, -1.4f, 0.f), d > 12.f ? 3.f : 2.f);
          c.nextTask = now + 5.0;
        }
        else
          c.nextTask = now + 2.0;
      }
      else
        c.nextTask = now + 2.0;
    }
    ++i;
  }
  for (const Ped& p : bolting)
  {
    if (!find(p))
      continue;
    const bool driving = game::inVehicle(p);
    core::log("stop %s: runs for it mid-stop", game::ref(p).c_str());
    core::notify("%s is making a run for it!", persona::name(p).c_str());
    forget(p);
    if (driving)
      game::unhalt(p, game::vehicleOf(p));
    game::ignoreWorld(p, false);
    pursuit::start(p, driving ? "Fled a traffic stop" : "Fled from a stop");
  }
}

void clearAll()
{
  for (Contact& c : g_list)
  {
    if (game::exists(c.ped))
    {
      if(c.cuffed||c.role==Role::Custody){
        game::uncuff(c.ped);
        game::showCuffs(c.ped,false);
      }
      game::ignoreWorld(c.ped, false);
      game::clearTasks(c.ped, false);
      game::release(c.ped);
    }
    if (game::exists(c.vehicle))
    {
      game::indicators(c.vehicle, false, false);
      game::release(c.vehicle);
    }
  }
  g_list.clear();
  persona::clearAll();
}
}
