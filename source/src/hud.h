#pragma once
// LPDFR's on-screen pieces outside the menu (hud.cpp): the status bar along the top, radio transmissions,
// conversations, notifications and the Leonida driver license a person hands you.
#include "core.h"

#include <string>
#include <vector>

namespace hud
{
// The status bar along the top of the screen.
enum class State
{
  Patrol,   // on patrol, free for calls
  Dispatch, // a call waiting for you
  EnRoute,
  OnScene,
  Pursuit,
  Busy,       // 10-6
  TrafficStop, // 10-11: on a traffic stop (no calls)
  Custody      // 10-15: prisoners in custody
};
struct Status
{
  std::string unit, callsign, shift; // "VCPD", "1-Robert-27", "1:24"
  State state = State::Patrol;
  std::string title;                 // the call or the chase
  std::string where;                 // district / distance
  bool code3 = false;
  int custody = 0, backup = 0;
  std::string hint;                  // a line under the bar ("Take suspects to ...")
  uint32_t hintColor = 0xFFC43DFF;
  std::string key;                   // a button to show with the hint or the call (respond...)
};
void statusBar(const Status& s);

// A radio transmission: from ("DISPATCH", your callsign...), what was said. Typed out on a handheld-radio card.
void radio(const std::string& from, const std::string& text);

// Someone talking to you: their name, mood (0 calm, 1 nervous, 2 hostile, -1 an officer), the line; what you
// said to them first and notes under it ("They confess.") are optional. The same line from the same person within
// a moment updates the one showing.
void dialogue(const std::string& speaker, int mood, const std::string& line, const std::string& you = "",
              const std::vector<std::string>& notes = {});

// Push to talk: call each frame while it's held. to: the person you're talking to ("" the radio); level: the
// microphone's level, 0..100.
void listening(const std::string& to, int level);
// What push to talk heard (understood false: it couldn't make it out).
void heard(const std::string& text, bool understood);

// A notification. Dispatch's go out as radio transmissions, the rest as cards on the right.
void notify(const std::string& text);

// A Leonida driver license, as the person hands it over.
struct IdCard
{
  std::string first, last, number, street, city, dob, issued, expires, sex, height, eyes, cls;
  bool donor = false;
  std::string status; // "Valid", "Suspended"... (not printed: read through dispatch)
};
void idCard(const IdCard& c, double seconds = 10.0);

// A Leonida license plate, as you run it.
struct PlateCard
{
  std::string text;      // "QWE 4RT"
  std::string county;    // "VICE-DALE COUNTY"
  std::string month;     // the sticker: "DEC"
  int year = 2027;
  bool expired = false;
};
void plateCard(const PlateCard& p, double seconds = 9.0);
// The driver license or the plate is on screen (they take the right side: other panels move out of their way).
bool cardShowing();

// A report: the result of something you did (a search, a breathalyzer, a booking, a K9 sniff, a court case),
// on a card in the HUD's style: a header with a coloured tag and the title, then the lines. accent 0: picked from
// the title. One at a time; a new one replaces the last.
void report(const std::string& title, const std::vector<std::string>& lines, double seconds = 8.0, uint32_t accent = 0);

// Draws everything above that's showing (each frame).
void draw(double now);
} // namespace hud
