namespace duty {void quickDuty();}
#include "police.h"
#include "hud.h"
#include "radio.h"
#include "police_air.h"
#include "fleet.h"
#include "custom_fleet.h"
#include "police_extras.h"

namespace ambient {Ped caller();const char* callerStep();bool callerInteract();}
namespace callouts {void deskReport(ui::Items&);}
namespace contacts {void deskInterview(const Ped&);void deskPlate(const Ped&);void checkOK();}
HMODULE g_module = nullptr;

namespace
{
// The game can load a plugin twice (straight from mods and as ViceHook's reloadable copy).
// All copies share this block: the newest copy that started owns the game, the others idle.
struct Shared
{
  volatile LONGLONG owner;
  volatile LONG blips[64];
  volatile uint64_t uniform[8];
};
Shared* g_shared = nullptr;
HANDLE g_mapping = nullptr;
LONGLONG g_token = 0;

bool attach()
{
  wchar_t name[64];
  swprintf(name, 64, L"Local\\LPDFR.Shared.%lu", GetCurrentProcessId());
  g_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), name);
  if (!g_mapping)
    return false;
  g_shared = static_cast<Shared*>(MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
  return g_shared != nullptr;
}

bool owner()
{
  return g_shared && g_shared->owner == g_token;
}

// Native vehicle selection first. On builds that only list custom channels
// in the wheel, use ViceHook's one-shot radio request and verify playback.
namespace channel
{
constexpr uint32_t station=0xF60CF1EAu;
Vehicle car;
double deadline=0;
bool retried=false, borrowed=false;
bool autoRadio=true;
Vehicle seatedCar;
double settleAt=0,nextScan=0;
bool request(uint32_t key)
{
  const auto dll=GetModuleHandleW(L"ViceHook.dll");
  auto tune=dll ? reinterpret_cast<BOOL (*)(uint32_t)>(GetProcAddress(dll,"radioStationTune")) : nullptr;
  return tune && tune(key);
}
void release()
{
  if (borrowed) request(0);
  borrowed=false;
  deadline=0;
  car=Vehicle{};
}
void check()
{
  if (!radio::voice) return core::notify("Enable Dispatcher voice in Settings first.");
  radio::say(core::fmt("%s, radio check, loud and clear.",radio::callsignSpoken().c_str()),true);
}
void tune()
{
  if (!duty::on()) return core::notify("Go on duty first.");
  const auto vehicle=game::myVehicle();
  if (!game::exists(vehicle)) return core::notify("Enter a vehicle to tune in. Handheld dispatch works on foot.");
  if (!radio::voice) {radio::voice=true;radio::resetVoice();}
  police_air::handheldOnly=false;
  if (!police_air::readyForTune()) {core::notify("PD station unavailable. Using handheld dispatch.");check();return;}
  if (police_air::selected() && police_air::route()==police_air::Route::Station)
  {
    core::notify("Police Dispatch is already tuned.");
    check();
    return;
  }
  release();
  car=vehicle;
  retried=false;
  if (game::has(0x31B01D2DA84EFE7Bull))
    vh::invoke<BOOL>(0x31B01D2DA84EFE7Bull,car,TRUE);
  const bool sent=game::has(0xBB4785FF35F169D8ull) &&
    vh::invoke<BOOL>(0xBB4785FF35F169D8ull,car,int(station),TRUE,FALSE);
  deadline=core::now()+(sent ? 1.4 : 0.4);
  core::log("PD tuning: vehicle station request %d",int(sent));
  core::notify("Tuning Police Dispatch...");
}
void tick(double now)
{
  if(now>=nextScan){
    nextScan=now+.25;
    const bool enabled=autoRadio && duty::on() && radio::voice && radio::volume && !police_air::handheldOnly;
    const Vehicle current=enabled?game::myVehicle():Vehicle{};
    if(!game::exists(current)){
      seatedCar=Vehicle{};settleAt=0;
    }else if(!(current==seatedCar)){
      seatedCar=current;settleAt=now+1.0;
    }else if(settleAt && now>=settleAt && !fleet::building(current) && police_air::readyForTune()){
      settleAt=0;
      constexpr uint64_t law=0x1A222320871FDED3ull;
      if(!deadline && !borrowed && !police_air::selected() &&
         (current==duty::patrolCar() || fleet::madeHere(current) ||
          (game::has(law) && (vh::invoke<uint64_t>(law,current)&0xff)))){
        tune();
      }
    }
  }
  if (!deadline && !borrowed) return;
  if (!duty::on() || police_air::handheldOnly || !game::exists(car) || !(game::myVehicle()==car))
  {
    release();
    return;
  }
  if (!deadline)
  {
    if (police_air::route()!=police_air::Route::Station && !police_air::selected()) release();
    return;
  }
  if (police_air::route()==police_air::Route::Station && police_air::selected())
  {
    deadline=0;
    core::notify("Police Dispatch tuned. Standing by for calls.");
    core::log("PD tuning: confirmed station audio");
    return;
  }
  if (now<deadline) return;
  if (!retried)
  {
    retried=true;
    if (!police_air::selected()) borrowed=request(station);
    core::log("PD tuning: ViceHook request %d",int(borrowed));
    deadline=now+1.8;
    return;
  }
  release();
  core::notify("No PD audio. Turn on the car radio and try again. Dispatch is on your handheld.");
  core::log("PD tuning: no mixer confirmation, using handheld");
  // Keep the channel clear for actual calls after a failed tune.
}
void rows(ui::Items& items)
{
  items.push_back(ui::action("Tune Police Dispatch","Select PD in this vehicle and enable the dispatcher.",tune));
  items.push_back(ui::action("Radio check","Request a spoken transmission from dispatch.",check));
  items.push_back(ui::info("Dispatch audio",[] {
    if (!radio::voice || !radio::volume) return std::string("Muted in Settings");
    if (deadline) return std::string("Tuning...");
    return std::string(police_air::route()==police_air::Route::Station ? "PD station" : "Handheld");
  }));
  items.push_back(ui::toggle("Auto-tune patrol cars",&autoRadio,
    "Tune once on entry while on duty. Handheld only overrides this setting.",[]{}));
  items.push_back(ui::toggle("Handheld only",&police_air::handheldOnly,
    "Use handheld dispatch even with PD selected. Useful when music volume is zero.",[]{
      if (police_air::handheldOnly) release();
    }));
}
}

void shutdownWorld()
{
  channel::release();
  police_air::stop();
  ambient::clear();
  tactics::clear();
  k9::clear();
  partner::clear();
  pursuit::clear();
  transport::clear();
  tow::clear();
  holster::clear();
  weaponparts::clear();
  radar::clear();
  elights::clear();
  scene::clear();
  callouts::clear();
  backup::clear();
  contacts::clearAll();
  if (duty::on())
    duty::set(false);
  duty::shutdown();
  motorpool::shutdown();
}

std::string yesNo(bool b)
{
  return b ? "ON" : "OFF";
}

void openCustodyList()
{
  ui::push({"In custody", [](ui::Items& items) {
              const std::vector<Ped> list = contacts::custody();
              if (list.empty())
                items.push_back(ui::info("Nobody is in custody", [] {
                  return std::string();
                }));
              for (const Ped& p : list)
                items.push_back(ui::link(persona::name(p), "Open this suspect's actions.", [p] {
                  contacts::openFor(p);
                }));
            }});
}

void openReport()
{
  ui::push({"Shift report", [](ui::Items& items) {
              const duty::Stats s = duty::shift();
              const duty::Stats c = duty::career();
              callouts::deskReport(items);
              auto row = [&](const char* label, int v) {
                items.push_back(ui::info(label, [v] {
                  return std::to_string(v);
                }));
              };
              items.push_back(ui::section("This shift"));
              items.push_back(ui::info("Time on duty", [] {
                return duty::shiftTime();
              }));
              row("Arrests", s.arrests);
              row("Convictions (this game)", court::convictions());
              row("Citations", s.citations);
              row("Warnings", s.warnings);
              row("Calls handled", s.callouts);
              row("Pursuits", s.pursuits);
              row("People stopped", s.stops);
              items.push_back(ui::section("Career"));
              row("Shifts", c.shifts);
              row("Arrests", c.arrests);
              row("Citations", c.citations);
              row("Warnings", c.warnings);
              row("Calls handled", c.callouts);
              row("Pursuits", c.pursuits);
              row("People stopped", c.stops);
            }});
}

void openControls()
{
  ui::push({"Controls", [](ui::Items& items) {
              using input::Action;
              if (input::capturing())
              {
                items.push_back(ui::colored(ui::info("Press the new key or button now", [] {
                                              return std::string("Esc cancels");
                                            }),
                                            ui::kAmber));
                return;
              }
              items.push_back(ui::section("Keyboard  (select to change)"));
              for (int i = 0; i < int(Action::Count); ++i)
              {
                const Action a = Action(i);
                items.push_back(ui::action(input::actionName(a), "Select, then press the key you want. Esc cancels.", [a] {
                  input::beginCapture(a, false);
                }));
                items.back().value = [a] {
                  return input::keyName(input::key(a));
                };
              }
              items.push_back(ui::section("Controller  (select to change)"));
              for (int i = 0; i < int(Action::Count); ++i)
              {
                const Action a = Action(i);
                items.push_back(ui::action(input::actionName(a),
                                           "Select, then press the button you want (held together with the modifier, "
                                           "pad_modifier in lpdfr.ini).",
                                           [a] {
                                             input::beginCapture(a, true);
                                           }));
                items.back().value = [a] {
                  return input::padName(a);
                };
              }
              items.push_back(ui::section("In menus"));
              items.push_back(ui::info("Move", [] {
                return std::string("Up/Down, D-pad, left stick");
              }));
              items.push_back(ui::info("Select / back", [] {
                return std::string("U or Num 5, A  /  Backspace, B");
              }));
              items.push_back(ui::info("Change a value", [] {
                return std::string("Left/Right, D-pad");
              }));
            }});
}

// Where LPDFR's time goes each frame: every 30 s the average and worst frame, and the parts that cost the most,
// go to ViceHook.log ("perf: ..."). Measured around each part of the script's loop (not the WAIT).
namespace Perf
{
struct Slot
{
  const char* name;
  double total = 0, worst = 0;
};
std::vector<Slot> g_slots;
LARGE_INTEGER g_freq{}, g_frameStart{};
double g_frameTotal = 0, g_frameWorst = 0, g_nextReport = 0;
int g_frames = 0, g_menuFrames = 0;
const char* g_heavyName = nullptr; // the costliest section of this frame, and its time
double g_heavyMs = 0;

double ms(LARGE_INTEGER a, LARGE_INTEGER b)
{
  return double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_freq.QuadPart);
}

void add(const char* name, double v)
{
  if (v > g_heavyMs)
    g_heavyMs = v, g_heavyName = name;
  for (Slot& s : g_slots)
    if (s.name == name)
    {
      s.total += v;
      s.worst = std::max(s.worst, v);
      return;
    }
  g_slots.push_back({name, v, v});
}

// Long frames: the time from one script frame to the next (the game's whole frame, LPDFR's work and the game's).
// One over 120 ms is logged with what LPDFR did in the frame before it, to tell its spikes from the game's.
LARGE_INTEGER g_lastStart{};
double g_nextSlowLog = 0;

void frameStart()
{
  if (!g_freq.QuadPart)
    QueryPerformanceFrequency(&g_freq);
  QueryPerformanceCounter(&g_frameStart);
  if (g_lastStart.QuadPart)
  {
    const double gap = ms(g_lastStart, g_frameStart);
    const double now = core::now();
    if (gap > 120.0 && now >= g_nextSlowLog)
    {
      g_nextSlowLog = now + 0.5;
      core::log("slow frame: %.0f ms (LPDFR before it: %s %.1f ms)", gap, g_heavyName ? g_heavyName : "-", g_heavyMs);
    }
  }
  g_lastStart = g_frameStart;
  g_heavyName = nullptr;
  g_heavyMs = 0;
}

void frameEnd(double now)
{
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  const double f = ms(g_frameStart, t);
  g_frameTotal += f;
  g_frameWorst = std::max(g_frameWorst, f);
  ++g_frames;
  g_menuFrames += ui::isOpen() ? 1 : 0;
  if (g_nextReport == 0)
    g_nextReport = now + 30.0;
  if (now < g_nextReport || g_frames == 0)
    return;
  std::sort(g_slots.begin(), g_slots.end(), [](const Slot& a, const Slot& b) { return a.total > b.total; });
  std::string top;
  for (size_t i = 0; i < g_slots.size() && i < 5; ++i)
    top += core::fmt(" %s %.2f (worst %.1f)", g_slots[i].name, g_slots[i].total / g_frames, g_slots[i].worst);
  // The game's frame rate too (script frames a second), and how many of them had the menu open, to tell a slow
  // game from a slow menu.
  core::log("perf: %.2f ms a frame on average, worst %.1f ms, over %d frames (%.0f fps, menu open in %d); most:%s",
            g_frameTotal / g_frames, g_frameWorst, g_frames, double(g_frames) / 30.0, g_menuFrames, top.c_str());
  g_slots.clear();
  g_frameTotal = g_frameWorst = 0;
  g_frames = g_menuFrames = 0;
  g_nextReport = now + 30.0;
}

struct Scope
{
  const char* name;
  LARGE_INTEGER t0;
  explicit Scope(const char* n) : name(n)
  {
    QueryPerformanceCounter(&t0);
  }
  ~Scope()
  {
    LARGE_INTEGER t1;
    QueryPerformanceCounter(&t1);
    add(name, ms(t0, t1));
  }
};
}
#define PERF(name, expr)                                                                                               \
  do                                                                                                                   \
  {                                                                                                                    \
    Perf::Scope perfScope_(name);                                                                                      \
    expr;                                                                                                              \
  } while (0)

// Department vehicles: the real cars LPDFR copied (each police car of the game you drive near your station is
// saved, exactly as it looks). Your patrol car, backup and transport are built like one of them.
void openVehicles()
{
  static int s_saved = 0;
  ui::push({"Department vehicles", [](ui::Items& items) {
              // The agency you're on duty for, else the one whose area you're in.
              const std::string dept = duty::departmentKey();
              const std::string name = duty::shortName(duty::department());
              const int count = fleet::savedCount(dept);
              s_saved = count ? std::max(0, std::min(count - 1, s_saved)) : 0;
              items.push_back(ui::info("Agency", [name] { return name; },
                                       duty::on() ? "The agency you're on duty for." : "The agency whose area you're in."));
              items.push_back(ui::info("How it works", [] { return std::string(); },
                                       fleet::agencyKnown(dept)
                                           ? "Your patrol car, backup and transport are built as the game builds this "
                                             "agency's cars: their livery, light bar, lights and siren. A car you save "
                                             "here (copied from one you drive) is used instead."
                                           : "Take one of their police cars: LPDFR copies its exact look, and your "
                                             "patrol car, backup and transport are built like it."));
              if (fleet::agencyKnown(dept))
                items.push_back(ui::action("Show their car", "One of this agency's cars, parked in front of you.",
                                           [] {
                                             if (game::inVehicle(game::me()))
                                               return core::notify("Get out of your vehicle first.");
                                             fleet::preview(duty::departmentKey(), duty::departmentCode(),
                                                            duty::department().find("Sheriff") != std::string::npos);
                                           }));
              items.push_back(ui::section(core::fmt("Saved cars: %d of %d", count, fleet::kMaxLearned)));
              if (count > 0)
              {
                std::vector<std::string> names;
                for (int k = 0; k < count; ++k)
                  names.push_back(core::fmt("%d. %s", k + 1, fleet::savedName(dept, k).c_str()));
                items.push_back(ui::choice("Car", names, &s_saved, "Left/right parks each one in front of you."));
                items.back().adjust = [dept, count](int dir) {
                  s_saved = (s_saved + dir + count) % count;
                  if (!game::inVehicle(game::me()))
                    fleet::labShowSaved(dept, s_saved);
                };
                items.push_back(ui::action("Show it", "Park this car in front of you (on foot).", [dept] {
                  if (game::inVehicle(game::me()))
                    return core::notify("Get out of your vehicle first.");
                  fleet::labShowSaved(dept, s_saved);
                }));
                items.push_back(ui::colored(ui::action("Delete it", "Units stop using this look.", [dept] {
                                              fleet::clearPreview();
                                              fleet::labDeleteSaved(dept, s_saved);
                                              duty::save();
                                              core::notify("Deleted.");
                                            }),
                                            ui::kRed));
              }
              else
                items.push_back(ui::info("None yet", [] { return std::string(); },
                                         "Drive a police car from the station lot and it's saved here."));
              items.push_back(ui::section(""));
              items.push_back(ui::action("Save the car I'm in", "Copy the police car you're sitting in now, wherever "
                                         "you are.",
                                         [dept] {
                                           const Vehicle v = game::myVehicle();
                                           if (!game::exists(v))
                                             return core::notify("Get in the police car first.");
                                           if (fleet::savedCount(dept) >= fleet::kMaxLearned)
                                             return core::notify("%d cars saved already: delete one first.",
                                                                 fleet::kMaxLearned);
                                           if (!fleet::learnRealCar(v, dept))
                                             return core::notify("Not saved: it's already saved, it was made by LPDFR, "
                                                                 "or it isn't a police car LPDFR knows.");
                                           duty::save();
                                           core::notify("Saved (%d saved).", fleet::savedCount(dept));
                                         }));
              items.push_back(ui::action("Swap my patrol car", "A new patrol car built like a saved one, beside you.",
                                         [] {
                                           fleet::clearPreview();
                                           duty::newPatrolCar();
                                         }));
            }});
}

void openSettings()
{
  ui::push({"Settings", [](ui::Items& items) {
              items.push_back(ui::section("Gameplay"));
              items.push_back(ui::toggle("Automatic callouts", &duty::autoCallouts,
                                         "Dispatch sends you calls on its own while you are on duty.", [] {
                                           duty::save();
                                         }));
              items.push_back(ui::number("Time between callouts", &duty::calloutMinutes, 1, 30, 1, " min",
                                         "Roughly how long dispatch waits between calls.", [] {
                                           duty::save();
                                         }));
              items.push_back(ui::toggle("Partner", &partner::enabled,
                                         "An officer of your department rides with you every shift: covers the "
                                         "passenger side on stops, takes on anyone who fights, runs suspects down.",
                                         [] {
                                           partner::saveSettings();
                                           if (partner::enabled && duty::on() && !partner::present())
                                             partner::bring();
                                           else if (!partner::enabled && partner::present())
                                             partner::sendHome();
                                         }));
              items.push_back(ui::toggle("Crimes on patrol", &ambient::enabled,
                                         "Between calls, things happen near you that nobody called in: a speeder, a "
                                         "drunk driver, a fight, a bag snatch, a carjacking. You decide what to do.",
                                         [] { ambient::saveSettings(); }));
              items.push_back(ui::number("Time between patrol crimes", &ambient::minutes, 1, 30, 1, " min",
                                         "Roughly how often something happens near you on patrol.",
                                         [] { ambient::saveSettings(); }));
              items.push_back(ui::choice("Callout distance", {"Near", "Medium", "Far"}, &callouts::distance,
                                         "How far away calls happen: near 300-550 m, medium 550-1100 m, far 1000-1800 m."));
              items.back().adjust = [](int dir) {
                callouts::distance = (callouts::distance + dir + 3) % 3;
                duty::save();
              };
              items.push_back(ui::toggle("No wanted level on duty", &duty::neverWantedOnDuty,
                                         "Other police leave you alone while you are on duty.", [] {
                                           duty::save();
                                         }));
              items.push_back(ui::action("Officer", "Who you play when you go on duty.", [] {
                duty::setGender(duty::gender() + 1);
              }));
              items.back().value = [] {
                const char* k[] = {"Male", "Female", "Random"};
                return "< " + std::string(k[duty::gender()]) + " >";
              };
              items.back().adjust = [](int dir) {
                duty::setGender(duty::gender() + dir);
              };
              items.push_back(ui::toggle("Start with the game", &duty::autoStart,
                                         "OFF: LPDFR waits until you type lpdfr in the ViceHook console.", [] {
                                           duty::save();
                                         }));
              items.push_back(ui::section("Radio & sound"));
              items.push_back(ui::toggle("Dispatcher voice", &radio::voice,
                                         "Speak callouts on Police Dispatch or through your handheld.", [] {
                                           radio::resetVoice();
                                           duty::save();
                                         }));
              items.push_back(ui::toggle("Radio chatter", &radio::chatter,
                                         "Other calls in the county every few minutes while you're free.", [] {
                                           duty::save();
                                         }));
              // Voices on or off (it used to cycle three states, two of them shown as "On"). Off is ped_voices=off;
              // switching on goes back to the default, game (ped_voices=windows from lpdfr.ini also shows as on).
              items.push_back(ui::action("People talk", "Drivers, suspects and officers say their lines out loud: the game's "
                                                         "own voice lines, and a voice of their own each (ElevenLabs or "
                                                         "Windows) where the game has none. OFF: subtitles only.",
                                         [] {
                                           radio::pedVoices = radio::pedVoices == 2 ? 0 : 2;
                                           duty::save();
                                         }));
              items.back().value = [] {
                return std::string(radio::pedVoices == 2 ? "OFF" : "ON");
              };
              items.back().adjust = [](int) {
                radio::pedVoices = radio::pedVoices == 2 ? 0 : 2;
                duty::save();
              };
              items.push_back(ui::section("Voice commands"));
              items.push_back(ui::action("Microphone", "The microphone your voice commands are heard on.", [] {
                const auto mics = voice::micNames();
                voice::setMic((voice::micIndex() + 1) % int(mics.size()));
              }));
              items.back().value = [] {
                const auto mics = voice::micNames();
                const int i = voice::micIndex();
                return "< " + (i < int(mics.size()) ? mics[size_t(i)] : mics[0]) + " >";
              };
              items.back().adjust = [](int dir) {
                const int n = int(voice::micNames().size());
                voice::setMic((voice::micIndex() + dir + n) % n);
              };
              items.push_back(ui::action("Free speech", "ON: say commands in your own words; what you say is matched to "
                                                        "the nearest command. OFF: only the listed wordings.",
                                         [] { voice::setFreeSpeech(!voice::freeSpeech()); }));
              items.back().value = [] { return std::string(voice::freeSpeech() ? "< On >" : "< Off >"); };
              items.back().adjust = [](int) { voice::setFreeSpeech(!voice::freeSpeech()); };
              items.push_back(ui::section("Sounds"));
              items.push_back(ui::toggle("Sounds", &radio::sounds, "Radio chirps, dispatch tones and menu sounds.", [] {
                duty::save();
              }));
              items.push_back(ui::number("Radio volume", &radio::volume, 0, 100, 10, "%",
                                         "Volume of the dispatcher and all LPDFR sounds.", [] {
                                           duty::save();
                                           radio::chirp();
                                         }));
              items.push_back(ui::action("Radio check", "Hear the dispatcher.", [] {
                radio::say(core::fmt("%s, radio check, loud and clear.", radio::callsignSpoken().c_str()), true);
              }));
              items.push_back(ui::section("Screen"));
              items.push_back(ui::toggle("Button prompts", &duty::showPrompts,
                                         "Show what to press along the bottom of the screen.", [] {
                                           duty::save();
                                         }));
              items.push_back(ui::action("Prompts show", "Which buttons the prompts show. Automatic follows what you "
                                                         "used last.",
                                         [] {
                                           input::cyclePromptMode();
                                           duty::save();
                                         }));
              items.back().value = [] {
                return "< " + input::promptModeName() + " >";
              };
              items.back().adjust = [](int) {
                input::cyclePromptMode();
                duty::save();
              };
              items.push_back(ui::link("Controls", "See and change every key and button.", openControls));
              items.push_back(ui::section("World"));
              items.push_back(ui::link("Department vehicles", "The real police cars LPDFR copied: your patrol car and "
                                       "units are built like them.", openVehicles));
              items.push_back(ui::action(core::fmt("Use this vehicle as patrol car (%d on file)", motorpool::modelCount()),
                                         "The motor pool hands out cars of this model.", [] {
                                           motorpool::useCurrentVehicle();
                                         }));
              if (motorpool::modelCount() > 0)
                items.push_back(ui::action("Forget patrol cars", "Clear the motor pool's list of car models.", [] {
                  motorpool::forgetModels();
                }));
              items.push_back(ui::action(core::fmt("Add a police station here (%d)", duty::stationCount()),
                                         "Stand where the duty sergeant should be. You can go on duty and book "
                                         "suspects there.",
                                         [] {
                                           duty::addStationHere();
                                         }));
              items.push_back(ui::action(core::fmt("Reload callouts.ini (%d calls)", callouts::definitionCount()),
                                         "Read mods\\lpdfr\\callouts.ini again after editing it.", [] {
                                           callouts::load();
                                           core::notify("%d callouts loaded.", callouts::definitionCount());
                                         }));
              items.push_back(ui::action("Blip style test", "Debug: shows every known blip style on the map around you.",
                                         [] {
                                           duty::blipTest();
                                         }));
              items.push_back(ui::info("Version", [] {
                return std::string(MOD_VERSION);
              }));
            }});
}

void openRadio()
{
  ui::push({"Radio", [](ui::Items& items) {
              if (!duty::on())
              {
                items.push_back(ui::info("Go on duty to use the radio", [] {
                  return std::string();
                }));
                return;
              }
              callouts::addRows(items);
              channel::rows(items);
              pursuit::addRows(items);
              k9::addRows(items);
              items.push_back(ui::section("Request backup"));
              const char* const desc[] = {
                  "A patrol car with two officers, urgent but no siren.",
                  "A patrol car with two officers, lights and siren.",
                  "A van of four armed tactical officers, lights and siren.",
                  "A police helicopter over you, or over the suspect in a pursuit.",
                  "An ambulance: treats you and takes the dead away."};
              for (int t = 0; t < int(backup::Type::Count); ++t)
                items.push_back(ui::action(backup::typeName(backup::Type(t)), desc[t], [t] {
                  backup::request(backup::Type(t));
                }));
              if (!partner::present())
                items.push_back(ui::action("Partner", "An officer rides with you for the rest of the shift (or turn "
                                                      "on Partner in Settings for every shift).",
                                           [] { partner::bring(); }));
              else
                items.push_back(ui::action("Send your partner home", "They head back to the station.",
                                           [] { partner::sendHome(); }));
              if (!k9::busy())
                items.push_back(ui::action("K9 unit", "A handler and a police dog: sniffs cars you stopped for drugs, "
                                                      "runs down suspects on foot.",
                                           [] { k9::request(); }));
              if (backup::count() > 0)
                items.push_back(ui::action(core::fmt("Release units (%d)", backup::count()),
                                           "Send every unit with you back to patrol.", [] {
                                             backup::dismiss();
                                           }));
              items.push_back(ui::section("Radar"));
              items.push_back(ui::action("Traffic radar",
                                         "Front and rear antennas while you drive: target, fastest and patrol "
                                         "speeds, and a tone over your alert speed. Keyboard: J.",
                                         [] { radar::toggle(); }));
              items.back().value = [] { return std::string(radar::on() ? "ON" : "OFF"); };
              if (radar::on())
                items.push_back(ui::action(game::exists(radar::locked()) ? "Unlock the radar" : "Lock the front target",
                                           "Freezes the speed of the car ahead in the beam (keyboard: L).",
                                           [] { radar::lock(); }));
              items.push_back(ui::section("Traffic control"));
              if (scene::trafficStopped())
                items.push_back(ui::colored(ui::action(core::fmt("Open the road (%.0f m held)", scene::trafficRadius()),
                                                       "Let the stopped traffic drive on.",
                                                       [] { scene::stopTraffic(false); }),
                                            ui::kGreen));
              else
              {
                static int s_radius = 1;
                static const float kRadii[] = {25.f, 50.f, 100.f, 150.f};
                items.push_back(ui::choice("Radius", {"25 m", "50 m", "100 m", "150 m"}, &s_radius,
                                           "How far around you traffic is stopped."));
                items.push_back(ui::action("Stop all traffic",
                                           "Every car within the radius stops and waits, shown on the map. Your "
                                           "units, pursuits and you are left alone.",
                                           [] { scene::stopTraffic(true, kRadii[std::max(0, std::min(3, s_radius))]); }));
              }
              items.push_back(ui::section("Services"));
              if (!tow::busy())
                items.push_back(ui::action("Call a tow truck...",
                                           "Pick the vehicle from the ones around you (numbered on screen): a tow "
                                           "truck comes and takes it away. Police cars can't be towed.",
                                           [] {
                                             tow::openPicker();
                                           }));
              if (contacts::custodyCount() > 0 && !transport::busy())
                items.push_back(ui::action("Request a transport unit",
                                           "Another unit takes everyone in custody to jail.", [] {
                                             transport::request();
                                           }));
              items.push_back(ui::link("Police computer", "People and vehicles you ran this shift.", [] {
                records::open();
              }));
              items.push_back(ui::link("Court cases", "What happened to the people you arrested.", [] {
                court::open();
              }));
            }});
}

void openDesk(){
 ui::push({"Patrol desk",[](ui::Items& rows){
  if(!duty::on())return;
  rows.push_back(ui::section("Traffic and interviews"));
  rows.push_back(ui::action("Start or resume stop","Drive behind a vehicle. Approach the driver on foot for ID, warning or citation.",[]{
    const Ped d=contacts::stoppedDriverNear(60.f);
    if(d.valid()){contacts::openFor(d);return;}
    const Ped p=contacts::interactionTarget();
    if(!p.valid()||!game::inVehicle(p)||contacts::known(p)||pursuit::involves(p))return core::notify("Move behind a vehicle first.");
    contacts::stop(p);ui::close();
  }));
  const Ped driver=contacts::stoppedDriverNear(60.f);
  rows.push_back(ui::info("Next step",[driver]{
    if(!driver.valid()||!game::exists(driver))return std::string("Select a vehicle");
    if(!contacts::plateRun(driver))return std::string("Run plate");
    return std::string(game::distTo(driver)>4.f||game::inVehicle(game::me())?"Approach driver":"Check ID / decide");
  }));
  rows.push_back(ui::action("Run plate","Check the stopped car or the vehicle in front.",[]{
    Ped p=contacts::stoppedDriverNear(60.f);if(!p.valid())p=contacts::interactionTarget();
    if(!p.valid())return core::notify("Face the driver first.");
    contacts::deskPlate(p);
  }));
  rows.push_back(ui::link("ID, warning or citation","Approach the stopped driver to review options.",[]{
    const Ped p=contacts::stoppedDriverNear(5.f);
    if(!p.valid()||game::inVehicle(game::me()))return core::notify("Step out and approach the stopped driver.");
    contacts::openFor(p);
  }));
  rows.push_back(ui::link("Interview nearby person","Face someone within five metres. Stopped contacts keep interview notes.",[]{
    const Ped p=contacts::interactionTarget();
    if(!p.valid()||game::dead(p)||game::distTo(p)>5.f||game::inVehicle(game::me()))return core::notify("On foot, face someone within five metres.");
    contacts::deskInterview(p);
  }));
  rows.push_back(ui::section("Radio"));
  rows.push_back(ui::link("Backup and transport","Choose units or release backup.",openRadio));
  rows.push_back(ui::action(callouts::busy()?"10-8 / Resume calls":"10-6 / Hold calls","Change availability.",[]{callouts::setBusy(!callouts::busy());}));
  rows.push_back(ui::action("Confirm safe","Answer dispatch during a stop.",contacts::checkOK));
  rows.push_back(ui::section("Request a call"));
  auto offer=[&](const char* label,std::string id){
    rows.push_back(ui::action(label,"Request this incident through dispatch.",[id]{
      if(pursuit::active()||callouts::busy())return core::notify("Return to service first.");
      callouts::requestCall(id);
    }));
  };
  offer("Noise complaint","noise");offer("Hit and run","hitrun");offer("Missing person / night porter","cw02");
  rows.push_back(ui::link("Shift report","Average response, last 20 outcomes and shift totals.",openReport));
 }});
}
void buildRoot(ui::Items& items)
{
  const std::string newer = update::latest();
  if (!newer.empty())
    items.push_back(ui::colored(ui::action("Update available: LPDFR " + newer,
                                           core::fmt("You have %s. Select to open the download page in your browser "
                                                     "(github.com/LPDFRMOD/LPDFR/releases).",
                                                     MOD_VERSION),
                                           [] {
                                             update::openDownload();
                                             core::notify("Opened the LPDFR download page in your browser.");
                                           }),
                                ui::kAmber));
  if (!duty::on())
  {
    items.push_back(ui::section("Off duty"));
    items.push_back(ui::colored(ui::action("Quick duty here","On foot, start with the local department in a patrol uniform.",duty::quickDuty),ui::kGreen));
    items.push_back(ui::info(
        "Jurisdiction",
        [] {
          return duty::shortName(duty::jurisdiction());
        },
        "The department whose station is closest: " + duty::jurisdiction() + "."));
    items.push_back(ui::info("Unit", [] {
      return radio::callsign();
    }, "Your callsign on the radio."));
    items.push_back(ui::colored(ui::action("Go on duty...",
                                           "Pick your agency (" + duty::shortName(duty::jurisdiction()) +
                                               " here, or any other), your uniform, and start your shift.",
                                           [] {
                                             duty::openClockIn();
                                           }),
                                ui::kGreen));
    items.push_back(ui::link("Teleport to station", "On foot, travel to a police station without starting a shift.",
                             duty::openStationTravel));
    extras::addLink(items);
    if (duty::atStation())
      items.push_back(ui::action("Choose a uniform and go on duty", "Pick any uniform in the locker room.", [] {
        duty::clockIn();
      }));
    items.push_back(ui::link("Shift report", "Your career statistics.", openReport));
    items.push_back(ui::link("Controls", "Keys and buttons.", openControls));
    items.push_back(ui::link("Settings", "Callouts, prompts and keys.", openSettings));
    return;
  }

  items.push_back(ui::link("Patrol desk","Stops, interviews, backup, callouts and shift outcomes.",openDesk));
  callouts::addRows(items);
  pursuit::addRows(items);

  items.push_back(ui::section("Patrol"));
  extras::addLink(items);
  items.push_back(ui::link("Teleport to station", "On foot, visit a station. Your car stays where you parked it.",
                           duty::openStationTravel));
  items.push_back(ui::action("Tune Police Dispatch","Select the PD channel in your current vehicle.",channel::tune));
  items.push_back(ui::link("Custom fleet","On foot, replace your empty patrol car with a custom unit.",[] {
    ui::push({"Custom fleet",[](ui::Items& list) {
      for (int i=0;i<int(std::size(special::units));++i)
      {
        const auto& unit=special::units[i];
        list.push_back(ui::action(unit.label,unit.details,[i]{duty::customPatrol(i);}));
      }
    }});
  }));
  {
    Vehicle car;
    const Ped owner = contacts::vehicleToSearch(&car);
    if (owner.valid())
      items.push_back(ui::colored(ui::action("Search the vehicle",
                                             "Look through " + persona::name(owner) + "'s car and the trunk.",
                                             [] {
                                               contacts::searchVehicleHere();
                                             }),
                                  ui::kAmber));
  }
  const Ped target = contacts::interactionTarget();
  if (target.valid())
    items.push_back(ui::link(core::fmt("Interact: %s", persona::name(target).c_str()),
                             game::inVehicle(target) ? "The driver in front of you." : "The person you are aiming at or facing.",
                             [target] {
                               contacts::openFor(target);
                             }));
  else
    items.push_back(ui::info(
        "Interact",
        [] {
          return std::string("nobody near");
        },
        "Face a person, aim at them, or drive behind a car to interact."));
  const Ped driver = contacts::stoppedDriverNear(60.f);
  if (driver.valid() && driver != target)
    items.push_back(ui::link(core::fmt("Traffic stop: %s", persona::name(driver).c_str()),
                             "The driver you pulled over.", [driver] {
                               contacts::openFor(driver);
                             }));
  if (contacts::custodyCount() > 0)
    items.push_back(ui::link(core::fmt("In custody (%d)", contacts::custodyCount()), "Suspects you have arrested.",
                             openCustodyList));
  if (contacts::custodyCount() > 0 && duty::canBook())
    items.push_back(ui::colored(ui::action(core::fmt("Book all suspects (%d)", contacts::custodyCount()),
                                           "Hand everyone in custody over at the station.", [] {
                                             contacts::bookAll();
                                           }),
                                ui::kGreen));
  items.push_back(ui::link("Radio", "Backup, pursuit units, transport.", openRadio));
  items.push_back(ui::link("Police computer", "People and vehicles you ran this shift.", [] {
    records::open();
  }));

  items.push_back(ui::section("Shift"));
  items.push_back(ui::link("Shift report", "Arrests, citations, calls and pursuits.", openReport));
  items.push_back(ui::link("Controls", "Keys and buttons.", openControls));
  items.push_back(ui::link("Settings", "Callouts, prompts and keys.", openSettings));
  items.push_back(ui::action("Go off duty", "End your shift and change back into your own clothes.", [] {
    duty::clockOut();
  }));
}

void openInteraction(const Ped& p)
{
  ui::open({"Main", buildRoot});
  contacts::openFor(p);
}

// Hotkeys: interact, traffic stop and radio work with the menu open or closed.
void sprintIntercept() {
  static double next=0;
  if(ui::isOpen() || !duty::on() || !pursuit::active() || !game::keyDown('I') || core::now()<next) return;
  const auto self=game::me();
  if(!game::exists(self) || game::dead(self) || game::inVehicle(self) || game::speed(self)<3.f) return;
  const auto here=game::pos(self),front=game::offset(self,0,1,0);
  for(auto p:pursuit::runnersOnFoot()){
    if(!game::exists(p)||game::dead(p)||game::inVehicle(p)||contacts::inCustody(p)||!game::inSight(p))continue;
    const auto at=game::pos(p);
    const float range=game::dist(here,at);
    if(range>2.15f || (at.x-here.x)*(front.x-here.x)+(at.y-here.y)*(front.y-here.y)<range*.55f)continue;
    next=core::now()+3.5;
    if(core::chance(.24f))return core::notify("Suspect broke away. Stay with them.");
    if(pursuit::forceSurrender(p))core::notify("Suspect stopped. Move in to cuff.");
    return;
  }
}
void handleKeys()
{
  static bool radioDown=false;
  static double suppressUntil=-1;
  const int radioKey=input::key(input::Action::Radio);
  const bool down=radioKey>0 && radioKey!=VK_RETURN && game::keyDown(radioKey);
  const bool edge=down && !radioDown;
  radioDown=down;
  if(duty::on() && callouts::pending() && !input::capturing()){
    const bool queued=input::pressed(input::Action::Radio);
    if(queued || edge){
      core::log("dispatch accept: %s",queued?"radio button":"direct key");
      suppressUntil=core::now()+.35;
      callouts::accept();
      return;
    }
  }
  sprintIntercept();
  if (input::extrasPressed())
  {
    if (extras::showing())
      ui::close();
    else
    {
      ui::open({"Main", buildRoot});
      extras::open();
    }
    return;
  }
  if (!duty::on())
  {
    if (input::pressed(input::Action::Interact) || input::pressed(input::Action::Traffic) ||
        input::pressed(input::Action::Radio))
      core::notify("Go on duty first. Open %s, choose Go on duty, then Start shift here or Start at station.",
                   input::prompt(input::Action::Menu).c_str());
    return;
  }
  const Ped self = game::me();
  if (input::pressed(input::Action::Interact))
  {
    if(ambient::callerInteract())return;
    const Ped target = contacts::interactionTarget();
    const Ped driver = contacts::stoppedDriverNear(25.f);
    if (target.valid())
      openInteraction(target);
    else if (driver.valid())
      openInteraction(driver);
    else
      core::notify("Nobody to talk to: face a person, aim at them, or drive behind a car.");
  }
  if (input::pressed(input::Action::Traffic))
  {
    const Ped target = contacts::interactionTarget();
    const Ped driver = contacts::stoppedDriverNear(game::inVehicle(self) ? 60.f : 25.f);
    if (target.valid() && game::inVehicle(target) && !contacts::known(target) && !pursuit::involves(target))
      contacts::stop(target);
    else if (target.valid() && contacts::isStopped(target))
      openInteraction(target);
    else if (driver.valid())
      openInteraction(driver);
    else
      core::notify(game::inVehicle(self) ? "No car in front of you to pull over." : "No traffic stop near you.");
  }
  if (input::pressed(input::Action::Radio) && core::now()>=suppressUntil)
  {
    if (callouts::pending())
      callouts::accept();
    else
    {
      ui::open({"Main", buildRoot});
      openRadio();
    }
  }
}

// Hold LT (or the right mouse button) on someone close: LPDFR's command list for them on the right of the
// screen. D-pad up / down (arrows) picks a command, A (3) does it, d-pad right opens the full menu.
void handleContext()
{
  static Ped s_for;
  static int s_selected = 0;
  const Ped self = game::me();

  Ped facing;
  if (duty::on() && !ui::isOpen() && !game::inVehicle(self) && input::contextHeld())
  {
    const Ped t = contacts::interactionTarget();
    if (t.valid() && game::distTo(t) < 20.f)
      facing = t;
  }
  input::setContextMode(facing.valid());
  if (facing != s_for)
  {
    s_for = facing;
    s_selected = 0;
  }
  if (!facing.valid())
    return;

  const std::vector<contacts::ContextAction> acts = contacts::contextActions(facing);
  const int n = int(acts.size()) + 1; // the commands, then "More..."
  s_selected = std::max(0, std::min(n - 1, s_selected));
  if (input::contextPressed(0) || input::contextPressed(1))
  {
    s_selected = (s_selected + n - 1) % n;
    radio::sfx(radio::Sfx::Move);
  }
  if (input::contextPressed(4))
  {
    s_selected = (s_selected + 1) % n;
    radio::sfx(radio::Sfx::Move);
  }
  const bool doIt = input::contextPressed(2);
  const bool more = input::contextPressed(3);

  std::vector<std::pair<std::string, std::string>> rows;
  for (const auto& a : acts)
    rows.push_back({"", a.label});
  rows.push_back({"", "More..."});
  ui::commandPanel(persona::name(facing), contacts::status(facing), rows, s_selected);
  const bool pad = input::device() == input::Device::Pad;
  ui::hintRaw(pad ? "D-pad up/down" : "Up/Down", "Choose");
  ui::hintRaw(pad ? input::padLabel("A") : "3", "Do it");
  ui::hintRaw(pad ? "D-pad right" : "Right", "Full menu");

  if (more || (doIt && s_selected == n - 1))
  {
    radio::sfx(radio::Sfx::Open);
    openInteraction(facing);
  }
  else if (doIt)
  {
    radio::sfx(radio::Sfx::Select);
    acts[size_t(s_selected)].run();
  }
}

// The person you'd talk to gets a marker over their head (on foot, on duty).
// Name plates: over the person you'd talk to, and over everyone on the call you're on (on the edge of the
// screen when they're out of view), so you can find who you're meant to deal with.
void drawTargetMarker()
{
  if (!duty::on() || ui::isOpen())
    return;
  const Ped self = game::me();
  const bool driving = game::inVehicle(self);
  const Ped t = driving ? Ped{} : contacts::interactionTarget();
  auto people = callouts::people();
  const Ped caller=ambient::caller();
  if(caller.valid())people.push_back({caller,"CALLER",ambient::callerStep(),ui::kGreen});

  auto plateFor = [&](const Ped& p, const callouts::Person* cp) {
    ui::Plate pl;
    pl.name = persona::name(p);
    pl.distance = game::distTo(p);
    pl.focus = p == t;
    if (cp)
    {
      pl.tag = cp->tag;
      pl.sub = cp->sub;
      pl.accent = cp->accent;
    }
    else if (contacts::inCustody(p))
      pl.tag = "CUSTODY", pl.sub = contacts::status(p), pl.accent = ui::kGrey;
    else if (pursuit::involves(p))
      pl.tag = "FLEEING", pl.sub = "Stop them", pl.accent = ui::kRed;
    else if (contacts::known(p))
      pl.sub = contacts::status(p), pl.accent = ui::kAmber;
    else
      pl.key = input::prompt(input::Action::Interact), pl.sub = "Talk";
    if(caller.valid() && p==caller){
      pl.focus=!driving && pl.distance<=4.f;
      if(pl.focus)pl.key=input::prompt(input::Action::Interact);
    } else if (pl.focus && cp)
      pl.key = input::prompt(input::Action::Interact), pl.sub = "Talk  \xC2\xB7  " + pl.sub;
    return pl;
  };

  // Above the head, a little higher than the hair.
  auto draw = [&](const Ped& p, const ui::Plate& pl) {
    float x = 0, y = 0;
    if (game::screenPos(game::offset(p, 0.f, 0.f, 1.05f), &x, &y))
    {
      ui::nameplate(x, y, pl);
      return true;
    }
    return false;
  };

  bool targetDrawn = false;
  const Vector3 cam = game::camPos(), fwd = game::camForward();
  for (const callouts::Person& cp : people)
  {
    const float d = game::distTo(cp.ped);
    if (d > 250.f)
      continue;
    const ui::Plate pl = plateFor(cp.ped, &cp);
    if (cp.ped == t)
      targetDrawn = true;
    if (d < 120.f && draw(cp.ped, pl))
      continue;
    // Out of view (or far): a chip on the screen's edge in their direction.
    const Vector3 at = game::pos(cp.ped);
    const float dx = at.x - cam.x, dy = at.y - cam.y;
    const float fx = fwd.x, fy = fwd.y;
    const float angle = std::atan2(fx * dy - fy * dx, fx * dx + fy * dy); // anticlockwise from ahead
    ui::edgeMarker(-angle, pl);
  }
  if (!targetDrawn && t.valid() && game::distTo(t) <= 25.f)
    draw(t, plateFor(t, nullptr));
}

// Your light bar stays on when you get out. The game switches it off as you start getting out, so the
// state is remembered from the last few seconds you sat in the car, and the car is told to keep its
// engine running and its siren without a driver.
void keepLightBar(double now)
{
  constexpr uint64_t kSirenNoDriver = 0x4691430DE010F97Cull, kKeepEngine = 0x17C5DC7CEAB64580ull,
                     kMutedSirens = 0xA8F21F3C1960BF50ull;
  static Vehicle s_car;
  static bool s_inside = false;
  static double s_lastOn = -100, s_reapplyUntil = 0, s_nextReapply = 0;
  const Vehicle v = game::myVehicle();
  if (game::exists(v))
  {
    if (!s_inside || v != s_car)
    {
      // Getting in: your car keeps its engine and lights when you leave it, and its siren is yours to sound.
      if (game::has(kKeepEngine))
        VEHICLE::SET_VEHICLE_KEEP_ENGINE_ON_WHEN_ABANDONED(v, TRUE);
      if (game::has(kSirenNoDriver))
        AUDIO::SET_SIREN_WITH_NO_DRIVER(v, TRUE);
      // With the light bar stages on, the mute is theirs (muted while off, so the next tap is lights only).
      if (game::has(kMutedSirens) && !lightbar::active())
        vh::invoke<void>(kMutedSirens, v, FALSE);
      s_lastOn = -100;
    }
    s_inside = true;
    s_car = v;
    if (game::sirenOn(v))
      s_lastOn = now;
    return;
  }
  if (s_inside)
  {
    s_inside = false;
    if (now - s_lastOn < 5.0 && game::exists(s_car))
    {
      s_reapplyUntil = now + 3.0;
      core::log("light bar: on when you got out, kept on");
    }
  }
  if (now < s_reapplyUntil && now >= s_nextReapply && game::exists(s_car))
  {
    s_nextReapply = now + 0.3;
    if (game::has(kSirenNoDriver))
      AUDIO::SET_SIREN_WITH_NO_DRIVER(s_car, TRUE);
    game::engine(s_car, true);
    fleet::lightsOnly(s_car);
  }
}

void addHints()
{
  // Only what isn't on screen already: the status bar shows the respond key for a waiting call and where to book
  // prisoners, so neither is repeated here, and the menu key isn't shown all the time (only when it has something
  // for you here). One hint per key.
  if (!duty::showPrompts || ui::isOpen())
    return;
  if (!duty::on())
    return;
  const Ped self = game::me();
  if (pursuit::active() && pursuit::unitCount() < 4 && !callouts::pending())
    ui::hint(input::Action::Radio, "Pursuit units");
  const Ped target = contacts::interactionTarget();
  bool trafficHint = false;
  if (game::inVehicle(self))
  {
    if (target.valid() && game::inVehicle(target) && !contacts::known(target) && !pursuit::involves(target))
    {
      ui::hint(input::Action::Traffic, "Pull over " + persona::name(target));
      trafficHint = true;
    }
  }
  else if (target.valid() && !pursuit::involves(target) && game::distTo(target) < 20.f)
  {
    if (input::contextHeld())
      return; // the command panel is showing
    // The panel opens within 20 m (handleContext): no hint for someone it wouldn't open for.
    ui::hintRaw(input::device() == input::Device::Pad ? input::padLabel("Hold LT") : "Hold right mouse", "Commands: " + persona::name(target));
  }
  const Ped driver = contacts::stoppedDriverNear(25.f);
  if (!trafficHint && driver.valid() && driver != target)
    ui::hint(input::Action::Traffic, "Traffic stop");
  Vehicle car;
  if (!(contacts::custodyCount() > 0 && duty::canBook()) && contacts::vehicleToSearch(&car).valid())
    ui::hint(input::Action::Menu, "Police menu: search the vehicle");
}

// The status bar along the top (hud.cpp): who you are, what you're doing, the call or chase, your shift.
void drawStatusBar()
{
  hud::Status s;
  s.unit = duty::shortName(duty::department());
  s.callsign = radio::callsign();
  s.shift = duty::shiftTime();
  s.custody = contacts::custodyCount();
  s.backup = backup::count();
  const Vector3 here = game::pos(game::me());
  uint32_t color = 0;
  const std::string chase = pursuit::hudLine(&color);
  std::string title, where;
  float dist = 0.f;
  bool code3 = false;
  const int call = callouts::status(&title, &dist, &where, &code3);
  std::string chaseTitle, chaseDetail;
  if (!chase.empty() && pursuit::status(&chaseTitle, &chaseDetail))
  {
    s.state = hud::State::Pursuit;
    s.title = chaseTitle + "  \xC2\xB7  " + radio::district(here);
    s.where = chaseDetail;
  }
  else if (call == 1)
  {
    s.state = hud::State::Dispatch;
    s.title = title;
    s.where = core::fmt("%s  \xC2\xB7  %.0f m", where.c_str(), dist);
    s.key = input::prompt(input::Action::Radio);
    s.code3 = code3;
  }
  else if (call >= 2)
  {
    s.state = call == 3 ? hud::State::OnScene : hud::State::EnRoute;
    s.title = title;
    s.where = core::fmt("%s  \xC2\xB7  %.0f m", where.c_str(), dist);
    s.code3 = code3;
  }
  else if (bool traffic = false; contacts::stoppedCount(&traffic) > 0)
  {
    // 10-11 on a traffic stop; a felony stop or someone detained on foot otherwise. Dispatch holds your calls.
    s.state = hud::State::TrafficStop;
    const Ped driver = contacts::stoppedDriverNear(150.f);
    if (driver.valid() && contacts::highRisk(driver))
      s.title = "Felony stop: " + persona::name(driver);
    else if (traffic)
      s.title = driver.valid() ? "Traffic stop: " + persona::name(driver) : std::string("Traffic stop");
    else
    {
      const Ped who = contacts::voiceTarget();
      s.title = who.valid() && contacts::isStopped(who) ? "Detained: " + persona::name(who) : std::string("Person detained");
    }
    s.where = radio::district(here) + "  \xC2\xB7  calls held";
  }
  else if (contacts::custodyCount() > 0 && !transport::busy())
  {
    // 10-15: prisoners in custody (the hint line says where to book them).
    s.state = hud::State::Custody;
    s.title = contacts::custodyCount() == 1 ? std::string("Prisoner in custody")
                                            : core::fmt("%d prisoners in custody", contacts::custodyCount());
    s.where = radio::district(here) + "  \xC2\xB7  calls held";
  }
  else if (callouts::busy())
  {
    s.state = hud::State::Busy;
    s.title = "Busy: dispatch is holding your calls";
    s.where = radio::district(here);
  }
  else
  {
    s.state = hud::State::Patrol;
    s.title = "Patrolling " + radio::district(here);
    s.where = "Available for calls";
  }
  const std::string trans = transport::hudLine(), towing = tow::hudLine();
  if (s.custody && !transport::busy())
  {
    s.hint = duty::canBook() ? core::fmt("At the station: book your suspects in the menu (%s)",
                                         input::prompt(input::Action::Menu).c_str())
                             : core::fmt("Take your suspects to %s (%s) or call a transport",
                                         duty::stationName().c_str(), duty::stationDistance().c_str());
    s.hintColor = duty::canBook() ? ui::kGreen : ui::kAmber;
  }
  else if (!trans.empty())
    s.hint = trans, s.hintColor = ui::kGrey;
  else if (!towing.empty())
    s.hint = towing, s.hintColor = ui::kGrey;
  else if (std::string crime; ambient::status(&crime))
    s.hint = crime, s.hintColor = ui::kAmber;
  hud::statusBar(s);
}

void drawHud()
{
  if (duty::on())
    drawStatusBar();
}

// Started with the game (auto_start=1, the default), or by typing lpdfr in the ViceHook console (` key).
// ViceHook writes every console line to ViceConsole.log, which is read here.
bool g_active = false;
long long g_consoleRead = -1;
double g_nextConsole = 0;

std::wstring consoleLog()
{
  return core::dataDir() + L"..\\ViceConsole.log";
}

// Returns the console commands typed since the last call.
std::vector<std::string> consoleCommands()
{
  std::vector<std::string> out;
  HANDLE h = CreateFileW(consoleLog().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE)
    return out;
  LARGE_INTEGER size{};
  GetFileSizeEx(h, &size);
  if (g_consoleRead < 0 || size.QuadPart < g_consoleRead)
    g_consoleRead = size.QuadPart; // start at the end: only lines typed from now on count
  if (size.QuadPart > g_consoleRead)
  {
    std::string text(size_t(size.QuadPart - g_consoleRead), '\0');
    LARGE_INTEGER at{};
    at.QuadPart = g_consoleRead;
    SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
    DWORD got = 0;
    ReadFile(h, &text[0], DWORD(text.size()), &got, nullptr);
    text.resize(got);
    const size_t lastNl = text.find_last_of(char(10));
    if (lastNl != std::string::npos)
    {
      g_consoleRead += (long long)(lastNl + 1);
      size_t start = 0;
      while (start <= lastNl)
      {
        const size_t end = text.find(char(10), start);
        std::string line = text.substr(start, end - start);
        start = end + 1;
        const size_t prompt = line.find("] > ");
        if (prompt == std::string::npos)
          continue;
        std::string cmd = line.substr(prompt + 4);
        while (!cmd.empty() && (cmd.back() == '\r' || cmd.back() == ' '))
          cmd.pop_back();
        for (char& c : cmd)
          c = char(tolower(static_cast<unsigned char>(c)));
        out.push_back(cmd);
      }
    }
  }
  CloseHandle(h);
  return out;
}

void stopWorld()
{
  radio::clearLater();
  shutdownWorld();
  uniform::takeOff();
  ui::close();
}

void scriptMain()
{
  if (!g_shared && !attach())
  {
    core::log("could not create the shared block: this copy does nothing");
    for (;;)
      WAIT(1000);
  }
  InterlockedExchange64(&g_shared->owner, g_token);
  game::blipRegistry(g_shared->blips, 64);
  {
    core::Ini ini;
    ini.load(core::iniPath());
    g_active = ini.geti("auto_start", 1) != 0;
  }

  bool running = false;
  for (;;)
  {
    if (!owner())
    {
      if (running)
      {
        core::log("another LPDFR copy took over: this copy stops");
        shutdownWorld();
        ui::close();
        running = false;
      }
      g_consoleRead = -1;
      if (g_shared->owner == 0)
        InterlockedCompareExchange64(&g_shared->owner, g_token, 0);
      WAIT(250);
      continue;
    }
    const double t = core::now();
    if (t >= g_nextConsole)
    {
      g_nextConsole = t + 0.5;
      for (const std::string& cmd : consoleCommands())
      {
        if (cmd == "lpdfr" || cmd == "lpdfr on" || cmd == "lpdfr start")
        {
          if (!g_active)
            core::log("console: started");
          g_active = true;
        }
        else if (cmd == "lpdfr off" || cmd == "lpdfr stop")
        {
          if (g_active)
          {
            core::log("console: stopped");
            if (running)
              stopWorld();
            running = false;
            showNotification("LPDFR stopped. Type lpdfr in the console to start it again.");
          }
          g_active = false;
        }
        else if (cmd == "lpdfr reload" && running)
        {
          duty::load();
          callouts::load();
          core::notify("LPDFR settings and %d callouts reloaded.", callouts::definitionCount());
        }
      }
    }
    if (!g_active)
    {
      static bool told = false;
      if (!told)
      {
        told = true;
        game::removeLeftoverBlips();
        core::log("v%s idle: type lpdfr in the ViceHook console (` key) to start", MOD_VERSION);
      }
      WAIT(0);
      continue;
    }
    if (!running)
    {
      // Wait for the player to be in the world (story mode loaded).
      if (!game::exists(game::me()))
      {
        WAIT(250);
        continue;
      }
      running = true;
      game::removeLeftoverBlips();
      duty::load();
      police_air::start(core::dataDir());
      partner::load();
      motorpool::load();
      callouts::load();
      ui::open({"Main", buildRoot});
      ui::close();
      core::log("v%s ready (game %u, ViceHook %06X): %s opens the menu", MOD_VERSION, getGameVersion(),
                getHookVersion(), input::keyName(input::key(input::Action::Menu)).c_str());
      core::notify("%s %s ready. %s (keyboard) or %s (controller) opens the police menu.", MOD_NAME, MOD_VERSION,
                   input::keyName(input::key(input::Action::Menu)).c_str(),
                   input::padName(input::Action::Menu).c_str());
    }

    const double now = core::now();
    input::tick(now, ui::isOpen());
    if (input::captureFinished())
    {
      duty::save();
      core::notify("Binding saved.");
    }
    Perf::frameStart();
    if (game::exists(game::me()))
    {
      PERF("lightbar", lightbar::tick(now));
      PERF("uniform", uniform::tick(now));
      PERF("duty", duty::tick(now));
      PERF("motorpool", motorpool::tick(now));
      PERF("contacts", contacts::tick(now));
      PERF("callouts", callouts::tick(now));
      PERF("pursuit", pursuit::tick(now));
      PERF("transport", transport::tick(now));
      PERF("tow", tow::tick(now));
      PERF("holster", holster::tick(now));
      PERF("aimlight", weaponparts::aimTick(now));
      PERF("radar", radar::tick(now));
      PERF("scene", scene::tick(now));
      PERF("voice", voice::tick(now));
      PERF("fleet", fleet::upkeep(now));
      PERF("elights", elights::tick(now));
      PERF("vparts", vparts::tick());
      PERF("backup", backup::tick(now));
      PERF("discord", discord::tick(now));
      PERF("update", update::tick(now));
      PERF("court", court::tick(now));
      PERF("ambient", ambient::tick(now));
      PERF("tactics", tactics::tick(now));
      PERF("k9", k9::tick(now));
      PERF("partner", partner::tick(now));
      PERF("chatter", radio::chatterTick(now, duty::on(),
                                         callouts::active() || pursuit::active() || callouts::pending() ||
                                             contacts::stoppedCount() > 0 || contacts::custodyCount() > 0 ||
                                             voice::transmitting()));
      PERF("context", handleContext());
      PERF("keys", handleKeys());
      PERF("hints", addHints());
      PERF("keeplights", keepLightBar(now));
    }
    if (game::exists(game::me()))
    {
      police_air::tick(game::inVehicle(game::me()), duty::on());
      channel::tick(now);
    }
    PERF("radio", radio::tick(now));
    if (game::exists(game::me()) && !ui::isOpen())
      PERF("marker", drawTargetMarker());
    PERF("ui", ui::tick(now));
    PERF("hud", drawHud());
    PERF("hudDraw", hud::draw(now));
    PERF("hintsDraw", ui::drawHints());
    Perf::frameEnd(now);
    WAIT(0);
  }
}
}

// Loader steps go straight to lpdfr.log (no ViceHook calls under the loader lock), so a crash
// during a reload shows how far this plugin got.
void loaderNote(HMODULE module, const char* what)
{
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
  if (!n || n >= MAX_PATH)
    return;
  std::wstring file(path, n);
  file = file.substr(0, file.find_last_of(L"\\/") + 1) + L"lpdfr";
  CreateDirectoryW(file.c_str(), nullptr);
  file += L"\\lpdfr.log";
  HANDLE h = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE)
    return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  char line[160];
  const int len = snprintf(line, sizeof(line), "[%02d:%02d:%02d.%03d] loader: %s (module %p)\r\n", t.wHour,
                           t.wMinute, t.wSecond, t.wMilliseconds, what, static_cast<void*>(module));
  DWORD written = 0;
  if (len > 0)
    WriteFile(h, line, DWORD(len), &written, nullptr);
  CloseHandle(h);
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved)
{
  switch (reason)
  {
  case DLL_PROCESS_ATTACH:
    loaderNote(module, "loading");
    g_module = module;
    g_token = LONGLONG(reinterpret_cast<uintptr_t>(module));
    DisableThreadLibraryCalls(module);
    if (attach())
    {
      game::blipRegistry(g_shared->blips, 64);
      uniform::bind(g_shared->uniform);
    }
    scriptRegister(module, scriptMain);
    // ViceHook 0.10.0+: a handler run just before a reload, outside the loader lock.
    if (auto reg = reinterpret_cast<void (*)(HMODULE, void (*)())>(
            GetProcAddress(GetModuleHandleW(L"ViceHook.dll"), "unloadHandlerRegister")))
      reg(module, [] {
        // Inside the game's frame: tell the threads to stop, never wait for them (each holds a reference to this
        // module and lets go of it as its very last step, so nothing is unmapped under them).
        channel::release();
        police_air::stop();
        radio::shutdown(false);
        voice::shutdown(false);
        discord::shutdown(false);
        update::shutdown(false);
      });
    keyboardHandlerRegister(input::onKeyboard);
    loaderNote(module, "loaded");
    break;
  case DLL_PROCESS_DETACH:
    loaderNote(module, "unloading");
    radio::shutdown(reserved != nullptr);
    voice::shutdown(false);
    discord::shutdown(false);
    update::shutdown(false);
    if (g_shared)
    {
      InterlockedCompareExchange64(&g_shared->owner, 0, g_token);
      UnmapViewOfFile(g_shared);
      g_shared = nullptr;
    }
    if (g_mapping)
      CloseHandle(g_mapping);
    keyboardHandlerUnregister(input::onKeyboard);
    scriptUnregister(module);
    loaderNote(module, "unloaded");
    break;
  }
  return TRUE;
}
