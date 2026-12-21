#pragma once

#include "game.h"
#include "ui.h"

namespace persona
{
struct Record
{
  std::string first, last;
  int age = 0, day = 1, month = 1, year = 1990;
  std::string license;
  std::string warrant;
  std::vector<std::string> pockets;
  bool contraband = false;
  bool armed = false;
  float bac = 0.f;       // blood alcohol
  int priorArrests = 0;
  int attitude = 0;      // 0 calm, 1 nervous, 2 hostile
  int trait = 0;         // how they talk: a Trait
  int nerve = 50;        // 0..99: low folds or bolts under pressure, high holds their ground
};
enum Trait
{
  kPlain,
  kPolite,    // "officer", "sir", thanks a lot
  kTalkative, // says more than you asked
  kCurt,      // as few words as possible
  kSarcastic,
  kJittery,   // stammers, starts over
  kTraitCount
};
Record of(const Ped& p);
// "Unknown male" / "Unknown female" until you know who they are, then their name.
std::string name(const Ped& p);
// Their name whether you know it or not (records, dispatch replies, booking).
std::string realName(const Ped& p);
bool identified(const Ped& p);
void identify(const Ped& p);
std::string randomWarrant();

// Callouts set up who a person is: a wanted person, a drunk, an armed suspect.
struct Override
{
  std::string warrant;
  float bac = -1.f;
  int armed = -1;
  int attitude = -1;
};
void setOverride(const Ped& p, const Override& o);

struct VehicleRecord
{
  std::string owner;
  bool ownerIsDriver = false;
  std::string registration, insurance;
  bool stolen = false;
  std::vector<std::string> trunk;
  bool contraband = false;
};
VehicleRecord vehicle(const Vehicle& v, const Ped& driver);
struct VehicleOverride
{
  bool stolen = false, contraband = false;
};
void setVehicleOverride(const Vehicle& v, const VehicleOverride& o);

// What happened while you dealt with someone: becomes their charges.
struct Conduct
{
  bool fled = false, fledVehicle = false, fought = false, attacked = false, dui = false;
  bool contrabandFound = false, weaponFound = false, stolenVehicle = false, licenseIssue = false;
  std::vector<std::string> extra;
};
Conduct& conduct(const Ped& p);
std::vector<std::string> charges(const Ped& p);
void forget(const Ped& p);
void clearAll();


}

namespace questions
{
struct Question
{
  std::string text, answer;
  std::vector<std::string> alts; // the other stories they could have told (a liar may switch to one)
  int topic = -1;                // a question about the call (see callouts::questioned), -1 not
};
// What you can ask this person now: a traffic stop (car given), a stop on foot, someone in custody, plus
// questions about the call they're part of. Answers follow their record, car, conduct and mood.
std::vector<Question> forPed(const Ped& p, bool stopped, bool custody, const Vehicle& car);
// The answer as they say it this time: in their own way of talking (polite, curt, sarcastic, jittery,
// chatty), slurred when drunk, impatient or "like I said" when asked again, and a nervous liar may change
// their story (*changed is set then).
std::string deliver(const Ped& p, const Question& q, bool* changed);
}

namespace duty
{
void load();
void save();
bool on();
void set(bool on);
void tick(double now);
void shutdown();
// Pick a uniform (at a locker room).
void clockIn();
// Go on duty where you stand, in the uniform of the department with jurisdiction here.
// stayHere: dress and start where you stand instead of being taken to the station first.
void clockInHere(const std::string& chosenModel = "", bool stayHere = false);
// The go-on-duty page: uniform and car for this jurisdiction, then start.
void openClockIn();
void openStationTravel();
void clockOut();
// The department whose jurisdiction you are in (nearest station), and the one you are on duty for.
std::string jurisdiction();
std::string department();
// "Capri PD" for "Capri Police Department" (menus and the HUD).
std::string shortName(const std::string& name);
int gender(); // 0 male, 1 female, 2 random
// A patrol officer of the department you work for (or whose jurisdiction you're in).
std::string officerModel();
// The game's police officer models; a department's uniforms (label, model); the models to use for a
// street officer of a department, best first (falls back to Vice Beach patrol).
const std::vector<std::string>& policeModels();
std::vector<std::pair<std::string, std::string>> uniformsOf(const std::string& code);
std::vector<std::string> streetOfficers(const std::string& code, bool female);
// The model code ("ha", "vb", "lc"...) of the department you work for, and of the area you are in.
std::string departmentCode();
std::string jurisdictionCode();
// The department as a key for its cars ("Vice_Beach_PD"): the one you work for / whose area you're in.
std::string departmentKey();
std::string jurisdictionKey();
// Every department: (name for menus, key for its cars).
std::vector<std::pair<std::string, std::string>> departmentList();
void setGender(int g);
bool atStation();
// Close enough to the nearest station to book suspects (booking_range in lpdfr.ini, default 80 m).
bool canBook();
// Where you book suspects at the nearest station that takes them (FALSE: none).
bool bookingPoint(Vector3* at, std::string* name);
std::string stationName();
std::string stationDistance();
std::string shiftTime();
void addStationHere();
// A new patrol car at the curb beside you (the department's car as now chosen).
void newPatrolCar();
// The patrol car parked for you this shift (none: an empty handle).
Vehicle patrolCar();
// Where you come back after dying on duty: beside the nearest station, on solid ground.
bool respawnSpot(Vector3* at, float* heading);
// After the respawn: weapons again, the scene you left is cleared, dispatch says so.
void onRespawned();
int stationCount();
void blipTest();

struct Stats
{
  int arrests = 0, citations = 0, callouts = 0, shifts = 0, stops = 0, pursuits = 0, warnings = 0;
};
Stats& career();
Stats& shift();
void countArrest(bool charged);
void countCitation();
void countCallout();
void countStop();
void countPursuit();
void countWarning();

extern bool autoCallouts;
extern int calloutMinutes;
extern bool showPrompts;
extern bool neverWantedOnDuty;
extern bool autoStart;
}

namespace contacts
{
enum class Role
{
  Stopped,
  Custody,
  Suspect
};
bool known(const Ped& p);
bool inCustody(const Ped& p);
bool isSuspect(const Ped& p);
bool isStopped(const Ped& p);
void addSuspect(const Ped& p);
void dropSuspect(const Ped& p);
// No longer stopped or held: forgotten by contacts without a word (a callout twist takes over).
void letGo(const Ped& p);
// Stops a person on foot or pulls over a driver. A driver with something to hide may run instead.
// parked: they've already stopped (gave up in a chase): no pull-over, no "show you on a traffic stop".
void stop(const Ped& p, bool mayFlee = true, bool parked = false);
void release(const Ped& p, bool cited);
// byOfficer: a backup officer made the arrest (no arrest move for you, the officer has done it).
void arrest(const Ped& p, bool byOfficer = false);
// Hands someone over without booking them at the station (transport unit took them).
void handOver(const Ped& p);
// Leave this person's current task alone for a while (hands up after a surrender).
void hold(const Ped& p, double seconds);
int custodyCount();
// A suspect who gave up in a car after a chase: a high-risk stop (not a traffic stop).
bool highRisk(const Ped& p);
// TRUE once the plate of the car this person was stopped in has been run.
bool plateRun(const Ped& p);
// The person you stopped in this car (none: an empty handle).
Ped ownerOf(const Vehicle& v);
// People you stopped (on foot or in a car) and haven't released, close by; *traffic: one of them is a traffic stop.
int stoppedCount(bool* traffic = nullptr);
std::vector<Ped> custody();
// Those in custody who are not in your vehicle.
std::vector<Ped> custodyOnFoot();
void bookAll();
Ped interactionTarget();
// On foot beside the car of someone you stopped or arrested (and out of it): that person (car set), else none.
Ped vehicleToSearch(Vehicle* car);
// Searches that car (its trunk and inside), whether its driver is stopped, cuffed or in your car.
void searchVehicleHere();
// The driver of a car you pulled over, if one is close.
Ped stoppedDriverNear(float radius);
Vehicle lastVehicle();
void openFor(const Ped& p);
// Up to three commands for this person right now (hold LT on them): Stop / Hands up / ID, Cuff / Pat down,
// Drag / Uncuff / Put in vehicle...
struct ContextAction
{
  std::string label;
  std::function<void()> run;
};
std::vector<ContextAction> contextActions(const Ped& p);
// What an officer would do next with this person, from what you know so far (up to three, best first),
// each with why: "Arrest: active warrant", "Run the plate", "Breathalyzer (smells of alcohol)"...
struct Suggestion
{
  ContextAction action;
  std::string why;
};
std::vector<Suggestion> suggestions(const Ped& p);
// "Stopped", "In custody (dragging)"...
std::string status(const Ped& p);
// Voice commands: who you're talking to (the person you face, or the driver you stopped, within 12 m), the
// questions you can ask them, asking one, and running a command of their page by its label (the first of
// `labels` that the page has now). FALSE when it can't be done now.
Ped voiceTarget();
std::vector<std::string> voiceQuestions(const Ped& p);
bool voiceAsk(const Ped& p, const std::string& text);
bool voiceAction(const Ped& p, const std::vector<std::string>& labels);
void tick(double now);
void clearAll();
}

namespace callouts
{
void load();
// 10-6 (busy: dispatch holds your calls) and 10-8 (back in service).
void setBusy(bool busy);
bool busy();
void tick(double now);
bool pending();
bool active();
void request();
// Dispatch sends you this call (its callouts.ini id), when you are free and it can be set up here.
void requestCall(const std::string& id);
void accept();
void decline();
void finish(const char* how);
void released(const Ped& p);
void clear();
std::vector<Ped> hostiles();
// You asked a suspect of the call something about the call (topic: 0 what happened, 1 what they carry, 2 who else
// is involved, 3 whether they'll cooperate): what they do next may change. A follow-up line to show, or "".
std::string questioned(const Ped& p, int topic);
// The people of the call you're on (suspects, the victim or the officer who called it), for their name plates:
// a tag (SUSPECT, VICTIM...), what to do (talk to them...) and a colour.
struct Person
{
  Ped ped;
  std::string tag, sub;
  uint32_t accent;
};
std::vector<Person> people();
// You order a fighting suspect to give up at gunpoint. TRUE when they do.
bool demandSurrender(const Ped& p);
void addRows(ui::Items& items);
std::string hudLine(uint32_t* color);
// The call for the status bar: 0 none, 1 waiting for you, 2 en route, 3 on scene; its title, how far, where, Code 3.
int status(std::string* title, float* distance, std::string* where, bool* code3);
int definitionCount();
// The call this person is a suspect in ("assault", "dui", ... the callouts.ini section), or "".
std::string reasonFor(const Ped& p);
// The charge for what a call was about ("Burglary"), "" for calls that aren't a crime.
std::string chargeFor(const std::string& id);
// How far away calls happen: 0 near, 1 medium (default), 2 far.
extern int distance;
}

namespace pursuit
{
// Starts (or joins) a pursuit of this person, in a vehicle or on foot.
void start(const Ped& suspect, const char* reason);
bool active();
bool involves(const Ped& p);
// Someone this pursuit lost: callouts end with "escaped".
bool lost(const Ped& p);
void requestUnits();
// You order a runner to give up at gunpoint. TRUE when they do.
bool demandSurrender(const Ped& p);
// Brought down (a K9 caught them): they give up now.
bool forceSurrender(const Ped& p);
int unitCount();
std::vector<Ped> runnersOnFoot();
// Every suspect still running, in a car or on foot.
std::vector<Ped> runnersAll();
std::vector<Ped> fighters();
void tick(double now);
void end(const char* how);
void clear();
void addRows(ui::Items& items);
// For the status bar: "Foot chase" / "Vehicle pursuit · 85 km/h" / "Air search", and how it's going
// ("Suspect in sight, 39 m ahead · 2 units with you"). FALSE when there's no chase.
bool status(std::string* title, std::string* detail);
std::string hudLine(uint32_t* color);
// The air unit's search for this runner: TRUE while it's looking and hasn't spotted them, with where they were
// last seen and how long it's been looking there.
bool airSearchFor(const Ped& runner, Vector3* lastSeen, double* searchingFor);
}

namespace transport
{
void request();
bool busy();
// TRUE for someone the transport unit has taken over (contacts leaves them alone).
bool carrying(const Ped& p);
void tick(double now);
void clear();
std::string hudLine();
}

// A tow truck for a vehicle: the one you look at, or a stopped driver's.
// Voice commands: hold push-to-talk (K / R3) and speak to dispatch or the person in front of you (voice.cpp).
// Emergency lights on AI-driven cars (elights.cpp, from ViceNativeELS): the AI's locked light flags are
// unlocked so the light bar shows.
namespace elights
{
// Keep this car's lights on (Code 3 units) or stop.
void keep(const Vehicle& v, bool on);
void tick(double now);
void clear();
// Lights the car if it's dark. TRUE when its light bar is lit.
bool ensureLit(const Vehicle& v);
bool lit(const Vehicle& v);
// 1: the car has a light bar (a light pattern in its light set), 0: it hasn't, -1: can't tell (another build).
int lightBar(const Vehicle& v);
} // namespace elights

// Vehicle parts through the game's own code (vparts.cpp, from Kerosene): the full part list and the game's add
// with no kit check, so a rebuilt police car gets every part the real one had, its siren and lights included.
namespace vparts
{
// The parts on a car now (empty: can't be read here).
std::vector<uint32_t> list(const Vehicle& v);
// Keeps the definitions of a real car's parts for this session.
void learnFrom(const Vehicle& v);
void learnAround();
// Adds every wanted part the car hasn't got (and the four police siren parts when siren): how many are on now,
// -1 when the car can't be read.
// At most maxAdds a call (a few a frame). Returns how many were missing (0: none), -1 when the car can't be read; left
// gets the missing ones' hashes.
int complete(const Vehicle& v, const std::vector<uint32_t>& wanted, bool siren, int maxAdds = 6, std::string* left = nullptr,
             std::vector<uint32_t>* tried = nullptr, int* addedOut = nullptr);
void tick();
// The catalog index is built (or can't be): parts can be looked up.
bool ready();
// One part on with the game's own add (as a preset puts its parts on: no freeze waiting for the part's model, as the
// fit native has). FALSE: not possible here (use the fit native).
bool add(const Vehicle& v, uint32_t hash);
} // namespace vparts

// Traffic radar while you drive on duty (radar.cpp): front and rear antennas, patrol speed, lock, speed alert.
namespace radar
{
void tick(double now);
void toggle();
// Locks the front target (or lets go of the lock).
void lock();
bool on();
// The car the radar is locked on (an empty handle when none).
Vehicle locked();
void clear();
void reload();
} // namespace radar

namespace voice
{
void tick(double now);
// wait: outside the loader lock, before a reload (lets the recogniser thread finish).
void shutdown(bool wait);
void reload();
// Microphones for speech ("Windows default" first), the one in use, and a new choice (saved, takes effect at once).
std::vector<std::string> micNames();
int micIndex();
void setMic(int index);
// Free speech: anything you say is matched to the nearest command (Windows dictation), not only the listed wordings.
bool freeSpeech();
void setFreeSpeech(bool on);
// TRUE while you hold push to talk (and while your last words are still being heard): the radio stays quiet.
bool transmitting();
} // namespace voice

// The scene around you on duty: calm bystanders, the shots-fired 10-99 call, traffic control (scene.cpp).
namespace scene
{
void tick(double now);
void clear();
void reload();
// Stop (or let go) all traffic within `radius` m of where you stand.
void stopTraffic(bool on, float radius = 40.f);
// "Shots fired, 10-99": dispatch is told and two Code 3 units are sent (also called when you fire a gun).
void shotsFired();
bool trafficStopped();
float trafficRadius();
// People attacking you or your backup (in combat with you or them, or who just hurt you): backup fights them.
std::vector<Ped> attackers();
} // namespace scene

// Light bar stages on the siren button: lights only, then siren, then off (lightbar.cpp, from Lightbar).
namespace lightbar
{
void tick(double now);
// TRUE when the stages are on: the car's siren mute is this module's to set.
bool active();
void reload();
} // namespace lightbar

// Police holster animations for your sidearm while on duty (holster.cpp).
namespace holster
{
void tick(double now);
void clear();
void reload();
} // namespace holster

namespace tow
{
void request(const Vehicle& v);
void requestLooking();
// "Call a tow truck": a page of the vehicles around you to pick from (numbered on screen while it's open).
void openPicker();
bool busy();
void tick(double now);
void clear();
std::string hudLine();
}

namespace records
{
void addPerson(const Ped& p);
void addVehicle(const Vehicle& v, const Ped& driver);
// The record exactly as dispatch read it out. Kept per car: by PLATE when given, else by the vehicle handle.
void addVehicleRecord(const persona::VehicleRecord& r, const Vehicle& v = Vehicle{}, const std::string& plate = std::string());
void open();
}

namespace uniform
{
void bind(volatile uint64_t* slots);
bool wearing();
bool put(int index);
// Changes into this ped model (out of a vehicle only). FALSE (logged) when the model can't be used.
bool wear(const char* model, bool quiet);
// After the officer died on duty: you take over a new officer of the same model here.
bool respawnAt(Vector3 at, float heading);
void takeOff();
void tick(double now);
ui::Page picker(std::function<void()> done);
}

namespace motorpool
{
void load();
void tick(double now);
void shutdown();
void useCurrentVehicle();
void forgetModels();
int modelCount();
// The patrol car models you put on file (newest last).
std::vector<uint64_t> patrolModels();
}

namespace armory
{
// Gives the duty loadout through the game's inventory; returns how many weapons were given.
// force: give again even if the game says they're carried (after a respawn the inventory still lists
// weapons the new officer doesn't have).
int equip(const Ped& p, bool force = false);
// A taser for someone (a backup officer): the weapon hash given, 0 when none could be. Waits (script thread).
uint32_t giveTaser(const Ped& p);
}

// Weapon parts (weaponparts.cpp, from Kerosene): the duty K17's weapon light, fitted as the game fits parts.
namespace weaponparts
{
// Fits the Tactical frame and the Brighthour Compact light on the K17 the ped carries. TRUE when both are on.
// Waits (script thread). lpdfr.ini duty_weapon_light = 0 turns it off.
bool dutyLight(const Ped& p);
// Turns the light on the K17 in your hands on while you aim and off when you stop (only if it put it on).
// lpdfr.ini aim_light = 0 turns it off.
void aimTick(double now);
void clear();
}

namespace backup
{
enum class Type
{
  Patrol2, // a patrol car, Code 2 (urgent, no siren)
  Patrol3, // a patrol car, Code 3 (lights and siren)
  Swat,    // a SWAT van with four tactical officers
  Air,     // a police helicopter
  Ems,     // an ambulance with two EMTs
  Count
};
const char* typeName(Type t);
void request(Type t);
void request(); // Code 3 patrol
// Patrol units that join a pursuit (chase the suspect, not you). Returns how many were sent.
int requestPursuit(int cars);
// An air unit to search for a suspect out of sight: TRUE when one is already up or one was sent.
bool requestAirSearch();
// Where your air unit is (FALSE when none is up and working).
bool airPosition(Vector3* out);
// TRUE when your air unit sees this person: within RANGE m of the helicopter and nothing in between.
bool airSees(const Ped& p, float range);
// How far the nearest of your police units (its car or one of its officers) is from AT; 1e9 when there's none.
float nearestUnit(Vector3 at);
void dismiss();
int count();
// Officers of your units on the ground (for catching runners).
std::vector<Ped> officers();
// A police unit on scene takes your prisoners instead of a transport car: its car, an officer to drive and escort,
// and the rest of its crew. The unit leaves backup duty (the transport looks after them from now on).
bool lendForTransport(Vehicle* car, Ped* driver, std::vector<Ped>* partners);
// A backup officer who caught a runner cuffs them (the game's arrest move): they're then in your custody.
void takeIntoCustody(const Ped& officer, const Ped& suspect);
void tick(double now);
void clear();
}

namespace partner
{
// Your partner for the shift (partner.cpp): rides with you, covers stops, fights, chases runners.
extern bool enabled; // one joins you at the start of every shift
void load();
void saveSettings();
bool present();
Ped ped();
void bring();
void sendHome();
void tick(double now);
void clear();
} // namespace partner

namespace k9
{
// The K9 unit (k9.cpp): a handler and a dog that sniffs stopped cars and runs down suspects on foot.
void request();
void sniff();
void track();
void dismiss();
bool onScene();
bool busy();
void addRows(ui::Items& items);
void tick(double now);
void clear();
} // namespace k9

namespace tactics
{
// Pursuit tactics (tactics.cpp): spike strips, PIT authorisation, roadblocks, radio updates on the suspect.
void addRows(ui::Items& items);
void tick(double now);
void clear();
} // namespace tactics

namespace ambient
{
// Crimes on patrol (ambient.cpp): things that happen near you between calls.
extern bool enabled;
extern int minutes;
void tick(double now);
void clear();
void saveSettings();
// A crime on patrol going on now ("A fight nearby: break it up"): FALSE when none.
bool status(std::string* what);
} // namespace ambient

namespace court
{
// A case for someone booked (their charges and prior arrests): heard a few minutes later (court.cpp).
void file(const std::string& name, const std::vector<std::string>& charges, int priors);
void tick(double now);
int convictions();
// "Court cases": every case this game, pending and decided.
void open();
} // namespace court

namespace update
{
// Asks GitHub once per game start whether a newer LPDFR is out (update.cpp); tells the player if so.
void tick(double now);
// The newer release's tag ("v0.5.0"), or "" when up to date or not known (yet).
std::string latest();
// Opens the releases page in the browser.
void openDownload();
void shutdown(bool wait);
} // namespace update

namespace discord
{
// Discord Rich Presence (discord.cpp): what you are doing on shift, for your friends list.
void tick(double now);
void shutdown(bool wait);
} // namespace discord
