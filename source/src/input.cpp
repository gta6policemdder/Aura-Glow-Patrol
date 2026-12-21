#include "input.h"

#include "game.h"

#include <algorithm>

namespace input
{
namespace
{
// XInput button bits (same layout as XINPUT_GAMEPAD, as getPadState reports them).
// The triggers count as two more buttons (pressed past half way), above the XInput bits.
using Buttons = uint32_t;
constexpr Buttons kDpadUp = 0x0001, kDpadDown = 0x0002, kDpadLeft = 0x0004, kDpadRight = 0x0008;
constexpr Buttons kMenuBtn = 0x0010, kView = 0x0020, kLS = 0x0040, kRS = 0x0080;
constexpr Buttons kLB = 0x0100, kRB = 0x0200, kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000;
constexpr Buttons kLT = 0x10000, kRT = 0x20000;

Buttons buttonsOf(const VhPad& pad)
{
  return Buttons(pad.buttons) | (pad.leftTrigger > 110 ? kLT : 0u) | (pad.rightTrigger > 110 ? kRT : 0u);
}

struct PadButton
{
  const char* name;
  const char* label;
  Buttons bit;
};
const PadButton kPadButtons[] = {
    {"NONE", "", 0},
    {"A", "A", kA},
    {"B", "B", kB},
    {"X", "X", kX},
    {"Y", "Y", kY},
    {"LB", "LB", kLB},
    {"RB", "RB", kRB},
    {"LT", "LT", kLT},
    {"RT", "RT", kRT},
    {"LS", "L3", kLS},
    {"RS", "R3", kRS},
    {"VIEW", "View", kView},
    {"MENU", "Menu", kMenuBtn},
    {"DPAD_UP", "D-pad up", kDpadUp},
    {"DPAD_DOWN", "D-pad down", kDpadDown},
    {"DPAD_LEFT", "D-pad left", kDpadLeft},
    {"DPAD_RIGHT", "D-pad right", kDpadRight},
};

const char* const kActionNames[] = {"Police menu", "Interact", "Traffic stop / pursuit", "Radio (dispatch)",
                                    "Action (world prompts)"};
const char* const kIniKey[] = {"key_menu", "key_interact", "key_traffic", "key_radio", "key_action"};
const char* const kIniPad[] = {"pad_menu", "pad_interact", "pad_traffic", "pad_radio", "pad_action"};

// Defaults avoid what VODKA, larp and the other installed mods already use: F1-F12 are taken by
// emulators and menus, and VODKA maps arrows, E, Q, R, F, G, H, N, X, C, V, Tab and Space to pad buttons.
// On a pad every action is held LT (aim) + a button: RB is the game's cover button and RB + D-pad left
// opens Kerosene. While LT is held the d-pad, A and B are kept from the game.
int g_keys[int(Action::Count)] = {'M', 'Y', 'B', 'T', 'E'};
Buttons g_pad[int(Action::Count)] = {kDpadRight, kDpadUp, kDpadLeft, kDpadDown, kA};
Buttons g_modifier = kLT;
constexpr int kPadLayout = 2; // bump when the pad defaults change: older saved pad bindings are dropped
int g_promptMode = 0; // 0 auto, 1 keyboard, 2 pad

volatile bool g_down[256] = {};
volatile LONG g_presses[256] = {};
double g_repeatAt[256] = {};
volatile LONG g_keysDown = 0;
double g_lastKeyboard = -10;
volatile LONG g_kbTouched = 0; // a key went down since the last poll: prompts show keys
float g_mouseX = -1.f, g_mouseY = -1.f;
uint32_t g_mouseButtons = 0;

Device g_device = Device::Keyboard;
bool g_contextMode = false, g_contextHeld = false, g_blockWhileHeld = true;
bool g_ctx[5] = {};
// Context slots in button order: the Interact, Traffic and Action buttons, Menu ("more"), then Radio
// (the next command when scrolling).
constexpr Action kCtxActions[5] = {Action::Interact, Action::Traffic, Action::Context, Action::Menu, Action::Radio};
constexpr int kCtxKeys[5] = {'1', '2', '3', '4', '5'};
bool g_fired[int(Action::Count)] = {};
bool g_extras = false;
Nav g_nav;

int g_capture = -1;      // action being rebound, -1 none
bool g_capturePad = false;
double g_captureUntil = 0;
bool g_captureDone = false;

Buttons g_padPrev = 0;
double g_padRepeatAt = 0;
// Pad presses as ViceHook reports them (VK_GAMEPAD_A ... as key events, the moment they happen), counted between
// frames, so a quick tap is never missed at a low frame rate. Used once any have come in.
volatile LONG g_padTaps[0xDA - 0xC3 + 1] = {};
volatile LONG g_padEvents = 0;
constexpr DWORD kVkPadA = 0xC3, kVkPadB = 0xC4, kVkDpadUp = 0xCB, kVkDpadDown = 0xCC, kVkDpadLeft = 0xCD,
                kVkDpadRight = 0xCE;
int g_stickPrevY = 0, g_stickPrevX = 0;
double g_stickRepeatAt = 0;

using PadFn = BOOL (*)(VhPad*);
PadFn padFn()
{
  static PadFn fn = reinterpret_cast<PadFn>(GetProcAddress(GetModuleHandleW(L"ViceHook.dll"), "getPadState"));
  return fn;
}

bool isGamepadVk(DWORD k)
{
  return k >= 0xC3 && k <= 0xDA; // VK_GAMEPAD_A ... VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT
}

// Presses of a key since the last frame (each one counts), or 1 for a held key's repeat.
int kbCount(int vk, double now, bool repeat)
{
  vk &= 0xFF;
  if (vk == 0)
    return 0;
  const LONG n = InterlockedExchange(&g_presses[vk], 0);
  if (n > 0)
  {
    g_repeatAt[vk] = now + 0.35;
    return int(std::min<LONG>(n, 8));
  }
  if (repeat && g_down[vk] && now >= g_repeatAt[vk])
  {
    // Only while it's really still down: a key-up lost to Alt-Tab or the console must not scroll on and on.
    if (!game::keyDown(vk))
    {
      g_down[vk] = false;
      return 0;
    }
    g_repeatAt[vk] = now + 0.07;
    return 1;
  }
  return 0;
}

bool kbPressed(int vk, double now, bool repeat)
{
  vk &= 0xFF;
  if (vk == 0)
    return false;
  if (InterlockedExchange(&g_presses[vk], 0) > 0)
  {
    g_repeatAt[vk] = now + 0.35;
    return true;
  }
  if (repeat && g_down[vk] && now >= g_repeatAt[vk])
  {
    if (!game::keyDown(vk))
    {
      g_down[vk] = false;
      return false;
    }
    g_repeatAt[vk] = now + 0.07;
    return true;
  }
  return false;
}

const PadButton* padButton(Buttons bit)
{
  for (const PadButton& b : kPadButtons)
    if (b.bit == bit)
      return &b;
  return &kPadButtons[0];
}

Buttons parsePad(const std::string& s, Buttons def)
{
  std::string u;
  for (char c : s)
    if (c != ' ' && c != '-')
      u += char(toupper(static_cast<unsigned char>(c)));
  if (u.empty())
    return def;
  for (const PadButton& b : kPadButtons)
  {
    std::string n;
    for (const char* p = b.name; *p; ++p)
      if (*p != '_')
        n += *p;
    std::string v;
    for (char c : u)
      if (c != '_')
        v += c;
    if (v == n)
      return b.bit;
  }
  return def;
}

// The pad last used is a PlayStation one (ViceHook 0.12.0+ says so; older ones never do).
bool playStationPad()
{
  using Fn = int (*)();
  static Fn fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleA("ViceHook.dll"), "getPadKind"));
  return fn && fn() == 2; // VH_PAD_PLAYSTATION
}
}

std::string padLabel(const std::string& xbox)
{
  if (!playStationPad())
    return xbox;
  static const std::pair<const char*, const char*> kPs[] = {
      {"A", "Cross"}, {"B", "Circle"}, {"X", "Square"}, {"Y", "Triangle"},  {"LB", "L1"},
      {"RB", "R1"},   {"LT", "L2"},    {"RT", "R2"},    {"View", "Create"}, {"Menu", "Options"}};
  for (const auto& m : kPs)
    if (xbox == m.first)
      return m.second;
  if (xbox.rfind("Hold LT", 0) == 0)
    return "Hold L2" + xbox.substr(7);
  return xbox;
}

void load(const core::Ini& ini)
{
  const bool padLayoutOk = ini.geti("pad_layout", 1) >= kPadLayout;
  for (int i = 0; i < int(Action::Count); ++i)
  {
    const std::string k = ini.get(kIniKey[i]);
    if (!k.empty())
    {
      const int vk = parseKey(k);
      if (vk >= 0 && vk != VK_RETURN)
        g_keys[i] = vk;
    }
    if (padLayoutOk)
      g_pad[i] = parsePad(ini.get(kIniPad[i]), g_pad[i]);
  }
  if (padLayoutOk)
    g_modifier = parsePad(ini.get("pad_modifier"), g_modifier);
  const std::string mode = ini.get("prompts", "auto");
  g_promptMode = mode == "keyboard" ? 1 : mode == "pad" ? 2 : 0;
}

void save(core::Ini& ini)
{
  for (int i = 0; i < int(Action::Count); ++i)
  {
    ini.set(kIniKey[i], keyName(g_keys[i]));
    ini.set(kIniPad[i], padButton(g_pad[i])->name);
  }
  ini.set("pad_modifier", padButton(g_modifier)->name);
  ini.seti("pad_layout", kPadLayout);
  ini.set("prompts", g_promptMode == 1 ? "keyboard" : g_promptMode == 2 ? "pad" : "auto");
}

void onKeyboard(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDown, BOOL isUp)
{
  if (isGamepadVk(key))
  {
    if (!isUp && !wasDown)
    {
      InterlockedIncrement(&g_padTaps[key - kVkPadA]);
      InterlockedExchange(&g_padEvents, 1);
    }
    return;
  }
  // Ignore both Enter keys, but identify the emulated pad A echo.
  if (key == VK_RETURN) {g_lastKeyboard=core::now();return;}
  if (key >= 256)
    return;
  if (g_capture >= 0 && !g_capturePad && !isUp && !wasDown)
  {
    if (key != VK_ESCAPE && key != VK_F4)
    {
      g_keys[g_capture] = int(key);
      g_captureDone = true;
    }
    g_capture = -1;
    g_lastKeyboard = core::now();
    g_down[key] = true;
    InterlockedIncrement(&g_keysDown);
    return;
  }
  const bool was = g_down[key];
  g_down[key] = !isUp;
  if (!isUp && !was)
    InterlockedIncrement(&g_keysDown);
  else if (isUp && was && g_keysDown > 0)
    InterlockedDecrement(&g_keysDown);
  if (!isUp && !wasDown)
  {
    InterlockedIncrement(&g_presses[key]);
    InterlockedExchange(&g_kbTouched, 1);
  }
  g_lastKeyboard = core::now();
}

void tick(double now, bool menuOpen)
{
  for (bool& f : g_fired)
    f = false;
  for (bool& f : g_ctx)
    f = false;
  g_contextHeld = false;
  g_extras = false;
  g_nav = Nav{};
  if (g_capture >= 0)
  {
    const bool escape = InterlockedExchange(&g_presses[VK_ESCAPE], 0) > 0;
    if (now >= g_captureUntil || escape)
      g_capture = -1;
    // Keys VODKA turns into pad buttons (Esc is Menu) must not be taken for a button press.
    const bool echo = now - g_lastKeyboard < 0.3;
    if (g_capture >= 0 && g_capturePad && !echo)
    {
      VhPad pad{};
      PadFn fn = padFn();
      if (fn && fn(&pad))
      {
        const Buttons now_ = buttonsOf(pad);
        const Buttons fresh = now_ & ~g_padPrev;
        g_padPrev = now_;
        for (const PadButton& b : kPadButtons)
          if (b.bit && b.bit != g_modifier && (fresh & b.bit))
          {
            g_pad[g_capture] = b.bit;
            g_captureDone = true;
            g_capture = -1;
            break;
          }
      }
    }
    for (int k = 0; k < 256; ++k)
      InterlockedExchange(&g_presses[k], 0);
    return;
  }

  // Keyboard. Action keys are read every frame (an unread press is dropped, so it cannot fire later).
  bool kbAny = false;
  const bool rmb = !menuOpen && game::keyDown(VK_RBUTTON);
  if (rmb)
  {
    g_contextHeld = true;
    for (int i = 0; i < 5; ++i)
      if (kbPressed(kCtxKeys[i], now, false) && g_contextMode)
        g_ctx[i] = kbAny = true;
    // Arrows scroll the commands too: up = slot 0, down = slot 4, right = more.
    if (g_contextMode)
    {
      if (kbPressed(VK_UP, now, false))
        g_ctx[0] = kbAny = true;
      if (kbPressed(VK_DOWN, now, false))
        g_ctx[4] = kbAny = true;
      if (kbPressed(VK_RIGHT, now, false))
        g_ctx[3] = kbAny = true;
    }
  }
  else
    for (int k : kCtxKeys)
      InterlockedExchange(&g_presses[k], 0);
  g_extras = kbPressed(VK_F4, now, false) && !game::keyDown(VK_MENU);
  if (g_extras) kbAny = true;
  // kbPressed consumes the queued edge. While a menu is open its controls
  // must read first, even if a gameplay action also uses U or an arrow.
  if (menuOpen)
  {
    g_nav.upN = kbCount(VK_UP, now, true) + kbCount(VK_NUMPAD8, now, true);
    g_nav.downN = kbCount(VK_DOWN, now, true) + kbCount(VK_NUMPAD2, now, true);
    g_nav.up = g_nav.upN > 0;
    g_nav.down = g_nav.downN > 0;
    g_nav.left = kbPressed(VK_LEFT, now, true) | kbPressed(VK_NUMPAD4, now, true);
    g_nav.right = kbPressed(VK_RIGHT, now, true) | kbPressed(VK_NUMPAD6, now, true);
    g_nav.ok = kbPressed('U', now, false) | kbPressed(VK_NUMPAD5, now, false);
    g_nav.back = kbPressed(VK_BACK, now, false) | kbPressed(VK_NUMPAD0, now, false) |
                 kbPressed(VK_ESCAPE, now, false);
  }
  for (int i = 0; i < int(Action::Count); ++i)
    if (kbPressed(g_keys[i], now, false))
      g_fired[i] = kbAny = true;
  if (!menuOpen)
    for (int vk : {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 0x55, VK_BACK, VK_ESCAPE, VK_NUMPAD0, VK_NUMPAD2,
                   VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6, VK_NUMPAD8})
      InterlockedExchange(&g_presses[vk], 0);
  if (kbAny || g_nav.up || g_nav.down || g_nav.left || g_nav.right || g_nav.ok || g_nav.back)
    g_device = Device::Keyboard;
  // Any key, or the mouse moved or clicked: you're on keyboard and mouse (the prompts show keys).
  if (InterlockedExchange(&g_kbTouched, 0))
    g_device = Device::Keyboard;
  {
    VhMouse m{};
    m.size = sizeof(m);
    if (getMouseState(&m) && m.inside)
    {
      const bool moved = g_mouseX >= 0.f && (std::fabs(m.x - g_mouseX) > 0.01f || std::fabs(m.y - g_mouseY) > 0.01f);
      if (moved || (m.buttons & ~g_mouseButtons))
        g_device = Device::Keyboard;
      g_mouseX = m.x, g_mouseY = m.y, g_mouseButtons = m.buttons;
    }
  }

  // Pad. VODKA turns keys into pad buttons too (arrows are the d-pad, Enter is A, ...): pad input that
  // shows up while a key is down, or just after one, is the keyboard's echo and is left alone.
  // The pad taps since the last frame (taken every frame, so none is left to fire later).
  LONG taps[0xDA - 0xC3 + 1];
  for (int k = 0; k <= 0xDA - 0xC3; ++k)
    taps[k] = InterlockedExchange(&g_padTaps[k], 0);
  auto tapsOf = [&](DWORD vk) { return int(std::min<LONG>(taps[vk - kVkPadA], 8)); };
  const bool padEvents = g_padEvents != 0;
  if (g_keysDown > 0 && now - g_lastKeyboard > 5.0)
  {
    // A key-up went missing (focus lost): forget every held key, or menus keep scrolling. (Before the pad is
    // read: without a pad the code below returns early.)
    InterlockedExchange(&g_keysDown, 0);
    for (int k = 0; k < 256; ++k)
      g_down[k] = false;
  }
  VhPad pad{};
  PadFn fn = padFn();
  if (!fn || !fn(&pad))
  {
    g_padPrev = 0;
    return;
  }
  // A key held down repeats about every 30 ms after half a second; a missed key-up (focus lost) must not
  // keep the pad blocked for good, so "a key is down" only counts within a second of the last key event.
  const bool echo = (g_keysDown > 0 && now - g_lastKeyboard < 1.0) || now - g_lastKeyboard < 0.3;
  const Buttons b = buttonsOf(pad), was = g_padPrev;
  g_padPrev = b;
  if (echo)
    return;
  // Any pad button pressed, a stick pushed or a trigger pulled: you're on the pad (the prompts show its buttons).
  auto pushed = [](SHORT v) { return v > 16000 || v < -16000; };
  if ((b & ~was) || pushed(pad.thumbLX) || pushed(pad.thumbLY) || pushed(pad.thumbRX) || pushed(pad.thumbRY) ||
      pad.leftTrigger > 100 || pad.rightTrigger > 100)
    g_device = Device::Pad;
  // Holding the modifier: the d-pad, A and B belong to LPDFR, not the game (no phone or weapon wheel).
  if (g_modifier && (b & g_modifier) && g_blockWhileHeld)
    blockGameInput(VH_BLOCK_PAD_NAV);
  auto edge = [&](Buttons bit) {
    return bit && (b & bit) && !(was & bit);
  };
  auto held = [&](Buttons bit) {
    if (edge(bit))
    {
      g_padRepeatAt = now + 0.35;
      return true;
    }
    if ((b & bit) && now >= g_padRepeatAt)
    {
      g_padRepeatAt = now + 0.08;
      return true;
    }
    return false;
  };

  const bool modHeld = g_modifier == 0 || (b & g_modifier);
  if (g_modifier && (b & g_modifier) && !menuOpen)
    g_contextHeld = true;
  bool chord = false;
  for (int i = 0; i < int(Action::Count); ++i)
    if (modHeld && edge(g_pad[i]))
    {
      int slot = -1;
      for (int k = 0; k < 5; ++k)
        if (kCtxActions[k] == Action(i))
          slot = k;
      if (g_contextMode && slot >= 0 && !menuOpen)
        g_ctx[slot] = true;
      else
        g_fired[i] = true;
      chord = true;
    }
  if (chord)
    g_device = Device::Pad;
  if (!menuOpen || (g_modifier && (b & g_modifier)))
    return;

  Nav p;
  if (padEvents)
  {
    // From the button events: every tap counts; a held d-pad repeats after a moment.
    auto steps = [&](DWORD vk, Buttons bit) {
      const int n = tapsOf(vk);
      if (n > 0)
      {
        g_padRepeatAt = now + 0.35;
        return n;
      }
      if ((b & bit) && (was & bit) && now >= g_padRepeatAt)
      {
        g_padRepeatAt = now + 0.08;
        return 1;
      }
      return 0;
    };
    p.upN = steps(kVkDpadUp, kDpadUp);
    p.downN = steps(kVkDpadDown, kDpadDown);
    p.up = p.upN > 0;
    p.down = p.downN > 0;
    p.left = tapsOf(kVkDpadLeft) > 0;
    p.right = tapsOf(kVkDpadRight) > 0;
    p.ok = tapsOf(kVkPadA) > 0;
    p.back = tapsOf(kVkPadB) > 0;
  }
  else
  {
    p.up = held(kDpadUp);
    p.down = held(kDpadDown);
    p.upN = p.up, p.downN = p.down;
    p.left = edge(kDpadLeft);
    p.right = edge(kDpadRight);
    p.ok = edge(kA);
    p.back = edge(kB);
  }

  // Left stick: up / down repeat like the d-pad, left / right change a value once per push.
  const int sy = pad.thumbLY > 20000 ? 1 : pad.thumbLY < -20000 ? -1 : 0;
  const int sx = pad.thumbLX > 20000 ? 1 : pad.thumbLX < -20000 ? -1 : 0;
  if (sy != 0)
  {
    if (sy != g_stickPrevY)
    {
      g_stickRepeatAt = now + 0.35;
      (sy > 0 ? p.up : p.down) = true;
      ++(sy > 0 ? p.upN : p.downN);
    }
    else if (now >= g_stickRepeatAt)
    {
      g_stickRepeatAt = now + 0.09;
      (sy > 0 ? p.up : p.down) = true;
      ++(sy > 0 ? p.upN : p.downN);
    }
  }
  if (sx != 0 && sx != g_stickPrevX)
    (sx > 0 ? p.right : p.left) = true;
  g_stickPrevY = sy;
  g_stickPrevX = sx;

  if (p.up || p.down || p.left || p.right || p.ok || p.back)
    g_device = Device::Pad;
  g_nav.up |= p.up;
  g_nav.down |= p.down;
  g_nav.upN += p.upN;
  g_nav.downN += p.downN;
  g_nav.left |= p.left;
  g_nav.right |= p.right;
  g_nav.ok |= p.ok;
  g_nav.back |= p.back;
}

bool pressed(Action a)
{
  const int i = int(a);
  const bool f = g_fired[i];
  g_fired[i] = false;
  return f;
}

Nav nav()
{
  return g_nav;
}

bool extrasPressed()
{
  return g_extras;
}

Device device()
{
  if (g_promptMode == 1)
    return Device::Keyboard;
  if (g_promptMode == 2)
    return Device::Pad;
  return g_device;
}

std::string padName(Action a)
{
  const PadButton* b = padButton(g_pad[int(a)]);
  if (!b->bit)
    return "none";
  if (!g_modifier)
    return padLabel(b->label);
  return padLabel(padButton(g_modifier)->label) + " + " + padLabel(b->label);
}

std::string prompt(Action a)
{
  return device() == Device::Pad ? padName(a) : keyName(g_keys[int(a)]);
}

std::string promptOk()
{
  return device() == Device::Pad ? padLabel("A") : "U";
}

std::string promptBack()
{
  return device() == Device::Pad ? padLabel("B") : "Backspace";
}

std::string promptAdjust()
{
  return device() == Device::Pad ? "D-pad left/right" : "Left/Right";
}

const char* actionName(Action a)
{
  return kActionNames[int(a)];
}

void setBlockWhileHeld(bool on)
{
  g_blockWhileHeld = on;
}

void setContextMode(bool on)
{
  g_contextMode = on;
}

bool keyboardEcho()
{
  const double now = core::now();
  return (g_keysDown > 0 && now - g_lastKeyboard < 1.0) || now - g_lastKeyboard < 0.3;
}

bool contextHeld()
{
  return g_contextHeld;
}

bool contextPressed(int slot)
{
  if (slot < 0 || slot > 4)
    return false;
  const bool f = g_ctx[slot];
  g_ctx[slot] = false;
  return f;
}

std::string contextPrompt(int slot)
{
  if (slot < 0 || slot > 4)
    return "";
  if (device() == Device::Pad)
    return padLabel(padButton(g_pad[int(kCtxActions[slot])])->label);
  return std::string(1, char(kCtxKeys[slot]));
}

void beginCapture(Action a, bool pad)
{
  g_capture = int(a);
  g_capturePad = pad;
  g_captureUntil = core::now() + 10.0;
  g_captureDone = false;
  VhPad p{};
  if (PadFn fn = padFn(); fn && fn(&p))
    g_padPrev = buttonsOf(p); // a button held right now (the A that picked this) doesn't count
}

bool capturing()
{
  return g_capture >= 0;
}

bool captureFinished()
{
  const bool d = g_captureDone;
  g_captureDone = false;
  return d;
}

std::string promptModeName()
{
  return g_promptMode == 1 ? "Keyboard" : g_promptMode == 2 ? "Controller" : "Automatic";
}

void cyclePromptMode()
{
  g_promptMode = (g_promptMode + 1) % 3;
}

int key(Action a)
{
  return g_keys[int(a)];
}

std::string keyName(int vk)
{
  if (vk == 0)
    return "none";
  if (vk >= VK_F1 && vk <= VK_F24)
    return "F" + std::to_string(vk - VK_F1 + 1);
  if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z'))
    return std::string(1, char(vk));
  if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
    return "Num" + std::to_string(vk - VK_NUMPAD0);
  switch (vk)
  {
  case VK_RETURN: return "Enter";
  case VK_BACK: return "Backspace";
  case VK_TAB: return "Tab";
  case VK_SPACE: return "Space";
  case VK_INSERT: return "Insert";
  case VK_DELETE: return "Delete";
  case VK_HOME: return "Home";
  case VK_END: return "End";
  case VK_PRIOR: return "PageUp";
  case VK_NEXT: return "PageDown";
  case VK_UP: return "Up";
  case VK_DOWN: return "Down";
  case VK_LEFT: return "Left";
  case VK_RIGHT: return "Right";
  case VK_MULTIPLY: return "Num*";
  case VK_DIVIDE: return "Num/";
  case VK_ADD: return "Num+";
  case VK_SUBTRACT: return "Num-";
  case VK_DECIMAL: return "Num.";
  case VK_PAUSE: return "Pause";
  case VK_SCROLL: return "ScrollLock";
  default: return core::fmt("0x%02X", vk);
  }
}

// "M", "F6", "Num5", "PageUp", "none", 77 or 0x4D. -1 when the name is unknown.
int parseKey(const std::string& raw)
{
  std::string s;
  for (char c : raw)
    if (c != ' ')
      s += char(toupper(static_cast<unsigned char>(c)));
  if (s.empty())
    return -1;
  if (s == "NONE")
    return 0;
  if (s.size() == 1 && ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= '0' && s[0] <= '9')))
    return s[0];
  if (s.size() > 2 && s[0] == '0' && s[1] == 'X')
    return int(std::strtol(s.c_str() + 2, nullptr, 16)) & 0xFF;
  if (std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
    return atoi(s.c_str()) & 0xFF;
  if (s[0] == 'F' && s.size() <= 3)
  {
    const int n = atoi(s.c_str() + 1);
    if (n >= 1 && n <= 24)
      return VK_F1 + n - 1;
  }
  for (const char* pre : {"NUMPAD", "NUM"})
  {
    const size_t len = strlen(pre);
    if (s.compare(0, len, pre) == 0 && s.size() == len + 1 && s[len] >= '0' && s[len] <= '9')
      return VK_NUMPAD0 + (s[len] - '0');
  }
  static const std::pair<const char*, int> kNames[] = {
      {"ENTER", VK_RETURN}, {"RETURN", VK_RETURN}, {"BACK", VK_BACK},       {"BACKSPACE", VK_BACK},
      {"TAB", VK_TAB},      {"SPACE", VK_SPACE},   {"INSERT", VK_INSERT},   {"DELETE", VK_DELETE},
      {"HOME", VK_HOME},    {"END", VK_END},       {"PAGEUP", VK_PRIOR},    {"PAGEDOWN", VK_NEXT},
      {"UP", VK_UP},        {"DOWN", VK_DOWN},     {"LEFT", VK_LEFT},       {"RIGHT", VK_RIGHT},
      {"NUM*", VK_MULTIPLY}, {"NUM/", VK_DIVIDE},  {"NUM+", VK_ADD},        {"NUM-", VK_SUBTRACT},
      {"NUM.", VK_DECIMAL}, {"PAUSE", VK_PAUSE},   {"SCROLLLOCK", VK_SCROLL}};
  for (const auto& n : kNames)
    if (s == n.first)
      return n.second;
  return -1;
}
}
