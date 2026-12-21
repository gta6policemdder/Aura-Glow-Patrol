#pragma once

// Input: rebindable keyboard keys and controller chords for every LPDFR action, menu navigation from the
// keyboard, the d-pad and the left stick, and which device you used last (for on-screen prompts).
//
// Keys come from ViceHook's keyboard handler: GetAsyncKeyState goes quiet while the game's keyboard input
// is blocked, the handler keeps receiving every transition. Pads come from getPadState (XInput, and SDL 3
// under larp/VODKA), which is never blocked.

#include "core.h"

namespace input
{
enum class Action
{
  Menu,     // open / close the police menu
  Interact, // talk to the person you face, aim at, or the driver in front of you
  Traffic,  // pull over the car in front of you / start a pursuit / end a traffic stop
  Radio,    // quick dispatch: backup, pursuit units, transport
  Context,  // world prompts: locker room, motor pool
  Count
};

enum class Device
{
  Keyboard,
  Pad
};

struct Nav
{
  bool up = false, down = false, left = false, right = false, ok = false, back = false;
  // How many steps up / down this frame: every press counts, even several between two frames (the game can run
  // at 15-20 frames a second, and taps between frames used to be merged into one or lost).
  int upN = 0, downN = 0;
};

void load(const core::Ini& ini);
void save(core::Ini& ini);

void onKeyboard(DWORD key, WORD repeats, BYTE scan, BOOL ext, BOOL alt, BOOL wasDown, BOOL isUp);

// Once per frame, before anything asks for input.
void tick(double now, bool menuOpen);

// TRUE once in the frame the action was triggered.
bool pressed(Action a);
bool extrasPressed();
// Menu navigation for this frame (only filled in while the menu is open).
Nav nav();

Device device();
// What to press for an action on the device you use: "Y" or "RB + D-pad up".
std::string prompt(Action a);
std::string promptOk();
std::string promptBack();
std::string promptAdjust();
const char* actionName(Action a);

// Rebinding in game: the next key (or pad button) pressed becomes the action's binding. Escape cancels.
void beginCapture(Action a, bool pad);
bool capturing();
// TRUE once after a capture ended with a new binding (save the settings then).
bool captureFinished();
std::string promptModeName();
void cyclePromptMode();

// Commands on a person: while you hold LT (or the right mouse button) with someone in front of you, the
// buttons of Interact, Traffic and Action (d-pad up, left, A; keys 1, 2, 3) pick commands for that person
// and Menu (d-pad right; key 4) opens their full menu. main sets the mode from the frame before.
void setContextMode(bool on);
// FALSE while the game's own prompts show LPDFR's commands: they may need the d-pad, A and B.
void setBlockWhileHeld(bool on);
bool contextHeld();          // LT / right mouse held
// A key is down, or was a moment ago: pad buttons now may be VODKA turning keys into pad buttons, not a pad.
bool keyboardEcho();
bool contextPressed(int slot); // 0..3, once
std::string contextPrompt(int slot);

int key(Action a);
std::string keyName(int vk);
int parseKey(const std::string& s);
std::string padName(Action a);
// A pad button's Xbox name ("A", "LT") as the pad in use calls it: Cross, L2 ... on a PlayStation pad.
std::string padLabel(const std::string& xbox);
}
