#pragma once

// Units that come to you: police cars, a SWAT van, an ambulance and a helicopter, made out of sight on a
// road near you, with their crews. Shared by backup and transport.

#include "game.h"

namespace fleet
{
// A vehicle model with its police (or service) presets: light bar, sirens, livery. From Kerosene's
// vehicles.txt.
struct Model
{
  uint64_t key;
  std::vector<uint32_t> presets;
  const char* name;
};
std::vector<Model> cruisers(bool sheriffFirst);
Model riotVan();
// The Yankee (model "towtruck"): one truck built from parts, a box truck, a flatbed or a tow truck by its
// preset. Its 13 presets; the livery lab's "Tow truck" saves the right one.
Model towTruck();
Model ambulance();
Model helicopter();

// Where a unit is made: a road point `near`..`far` metres from `around`, at least `minAway` from it and from you,
// out of sight when it can be, not on another car, facing `around` (so it drives in). Best first: unseen, then
// unseen down to two thirds of minAway; a spot in sight only when there's no unseen one. FALSE when no road could
// be found.
bool awaySpot(Vector3 around, float nearD, float farD, float minAway, Vector3* out, float* heading);
// TRUE when the game's own police builds of this agency's cars are known (agencies.inc): its patrol car can be made
// from the first shift, with its livery, lights and siren.
bool agencyKnown(const std::string& dept);
// The models an agency drives (its own builds first), for the patrol car choice.
std::vector<Model> agencyModels(const std::string& key);
// A road point roughly `distance` from `around`, preferring the side behind you.
bool roadNear(Vector3 around, float distance, Vector3* out, float* heading);
// The road node nearest `probe` (with its heading). FALSE when the game has none loaded there.
bool roadAt(Vector3 probe, Vector3* out, float* heading);
// A spot for a person on foot near `around` (pavement, the game gives the height).
bool footSpot(Vector3 around, Vector3* out);
// A unit that couldn't get through is moved closer: to a road 40-80 m from `around` out of your sight (then
// 80-140 m, still unseen), facing it so it drives the rest; the curb beside you (else 30 m behind you) only when no
// road is out of sight. Does nothing while the car is still being built.
void bringClose(const Vehicle& v, Vector3 around);
// TRUE when the road at `node` looks like a highway: nowhere for a person to stand within 25 m (no pavement).
bool onHighway(Vector3 node);
// The right-hand curb of the road beside `around`.
bool curbNear(Vector3 around, Vector3* out);

// The first model that can be made here, with one of its presets (the same one for the same key, so a
// department's cars match). Invalid when none could be made.
// uniform: the agency's officer code ("vb", "lc"...): its learned look is fitted.
Vehicle spawnVehicle(const std::vector<Model>& models, Vector3 at, float heading, const std::string& presetKey,
                     const std::string& uniform = "");
// The first ped model that can be made here.
Ped spawnPed(const std::vector<std::string>& models, Vector3 at, float heading);

// Every tick: rebuilt cars are checked for a few seconds and parts the game changed are fitted again.
void upkeep(double now);
// Any car LPDFR builds (patrol car, units): hidden, without collision and frozen where it was made until its parts
// are all on (20 s at most), so nobody sees it half built and it doesn't drive off unfinished. Whoever is seated in
// it is hidden with it. Call right after spawnVehicle; give the crew their drive once held() is FALSE.
void holdUntilBuilt(const Vehicle& v);
// The same, under the name the patrol car uses.
void buildHidden(const Vehicle& v);
// TRUE while holdUntilBuilt still holds the car (hidden and frozen).
bool held(const Vehicle& v);
// TRUE while the car is still taking its parts (don't move it then).
bool building(const Vehicle& v);
// TRUE for a vehicle LPDFR made (your patrol car, units): police cars the game doesn't flag as police (a copy of a
// real VCPD car is built on the model's own kit, so the game reports it as a plain SUV).
bool madeHere(const Vehicle& v);

// Lights on with the siren quiet (a unit on scene).
void lightsOnly(const Vehicle& v);

// ---- Department cars ----
// Each department (by its model code: "ha", "vb", "lc"...) drives its own car. LPDFR learns the model from
// the police cars it sees in that department's area; you can pick the model and livery in Settings.
void load(const core::Ini& ini);
void save(core::Ini& ini);
// Every few seconds on duty: notes what the local police drive.
void learnTick(double now, const std::string& code);
// The department's car first (your choice, then the model seen in its area), then the defaults.
std::vector<Model> forDepartment(const std::string& code, const std::string& uniform, bool sheriff);
// The choice for a department: index into choices() (0 = automatic) and the livery (preset) number.
std::vector<Model> choices();
int& chosenModel(const std::string& code);
int& chosenLivery(const std::string& code);
std::string learnedName(const std::string& uniform);
// Parks a preview of the department's car in front of you (the last preview is removed).
void preview(const std::string& code, const std::string& uniform, bool sheriff);
void clearPreview();
// The preset of the department's last car has no working lights (a slicktop): never pick it again.
bool markNoLights(const std::string& code);
// Forget the department's learned look (learned again from the next police car that drives by).
void forgetLook(const std::string& code);

// ---- Livery lab: whole cars. A car that looks right (a random roll shown in front of you, or a real
// police car nearby) is saved for a department with every part slot (paint, livery layers, lights);
// that department's cars are rebuilt exactly as one of its saved cars.
void labRandom(int model);
bool labSave(const std::string& dept);
bool labCopyNearest(const std::string& dept);
int savedCount(const std::string& dept);
// A real police car of the game's (not one LPDFR made) saved whole for a department, as the lab's "copy"
// does: the game's own cars carry the right livery and paint. FALSE when it isn't a known police model, it
// was made by LPDFR, the same look is already saved, or the department has kMaxLearned saved cars.
constexpr int kMaxLearned = 6;
// replaceSaved: the department's cars saved before (lab rolls) are dropped first: a real car is the
// authority on how the department's cars look.
// TRUE when a car learned for this department has the real car's full part list (light bar and sirens).
bool hasFullLook(const std::string& dept);
bool learnRealCar(const Vehicle& v, const std::string& dept, bool replaceSaved = false);
std::string savedName(const std::string& dept, int i);
void labShowSaved(const std::string& dept, int i);
void labDeleteSaved(const std::string& dept, int i);
// Paints the shown car offers ("Paint N" numbers); repaint it; overwrite saved car i with it.
std::vector<int> paintNumbers();
void labPaint(int number);
bool labUpdateSaved(const std::string& dept, int i);
}
