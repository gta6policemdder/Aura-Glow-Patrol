#pragma once

// Police radio: a dispatcher's voice (Windows text-to-speech, filtered to sound like a handheld radio,
// with the key-up chirp and squelch tail), menu sounds, ambient chatter, district names and your callsign.
// GTA VI has no script sound natives, so everything plays through Windows audio, mixed with the game.
//
// Speech is rendered and played on short-lived background threads; nothing here blocks the game. ElevenLabs
// speech is fetched ahead, as soon as a line is queued, so a slow request never holds up the other voices.

#include "game.h"

namespace radio
{
void load(const core::Ini& ini);
void save(core::Ini& ini);

// The dispatcher says this (queued; one line at a time).
// force: said even if the same line went out in the last 30 s (an answer to something you just did).
void say(const std::string& spoken, bool force = false);
void sayClips(const std::string& spoken, std::vector<std::string> clips, bool force = false, bool county = false);
// A person near you says this out loud (their own voice: male or female from the model, a pitch of their own;
// quieter with distance, silent past 35 m).
void pedSay(const Ped& p, const std::string& line, bool fallback = false);

enum class Line
{
  PulledOver,  // driver as you walk up
  Stopped,     // pedestrian stopped
  HandsUp,
  Arrested,
  Cited,
  Warned,
  Released,
  Fleeing,
  Fighting,
  Surrender,
  PatDown,
  OrderedOut,
  EngineOff,
  Breathalyzer,
  Booked,
  TransportOfficer, // the transport officer to the suspect
  TransportArrive,  // the transport officer to you on arrival
  BackupOfficer     // a backup officer arriving
};
// A random line for this moment, in this person's mood (0 calm, 1 nervous, 2 hostile).
std::string line(Line l, int attitude);
// Says a line for this moment in the person's own mood.
void react(const Ped& p, Line l);

// The key-up chirp alone (you keying your radio).
void chirp();

enum class Sfx
{
  Move,
  Select,
  Back,
  Open,
  Close,
  Alert // dispatch tone before a call
};
void sfx(Sfx s);

void tick(double now);
// From DLL_PROCESS_DETACH: stops every sound thread (they must not outlive the plugin).
void shutdown(bool processExit);
// Just before a plugin reload, on the script thread: stops every sound and lets their threads finish.
void drain();
// Gives the voice another try after it failed (switching it on in Settings).
void resetVoice();
// Background dispatch traffic every few minutes while you are on duty and not busy.
void chatterTick(double now, bool onDuty, bool busy);

// Where something is: "Ocean Beach", "Little Cuba", "Kelly County" (nearest district) or "Leonida".
std::string district(Vector3 at);
// "north", "south-west"... from a heading (game headings: 0 north, 90 west).
const char* headingWord(float heading);
const char* directionWord(Vector3 from, Vector3 to);

// Your unit's callsign, kept across shifts: "2-Adam-14" on screen, "2 Adam 14" spoken.
std::string callsign();
std::string callsignSpoken();

// "a male in his 30s" for a ped (from the model's sex and their record's age).
std::string describe(const Ped& p, int age);

// Runs fn on the script fiber after this many seconds (for dispatch replies that take a moment).
void later(double seconds, std::function<void()> fn);
void clearLater();

extern bool voice, sounds, chatter;
// How people talk: 0 the game's own voice lines, 1 Windows voices, 2 silent.
extern int pedVoices;
extern int volume; // 0..100
}
