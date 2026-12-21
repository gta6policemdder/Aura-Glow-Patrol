// Discord Rich Presence: your friends see what you're doing on shift ("On scene: Armed robbery", "In pursuit",
// "Traffic stop"...), where, for how long, and your arrests. The game thread only decides the text (tick); a
// thread of its own talks to the Discord app over its local pipe (\\.\pipe\discord-ipc-N), so a slow or closed
// Discord never stalls the game. Closing the pipe clears the status.
//
// lpdfr.ini: discord_presence=0 turns it off, discord_off_duty=0 hides it while off duty, discord_app_id= the
// Discord application whose name shows ("Playing LPDFR"); its pictures come from the repo by URL.
#include "police.h"
#include "radio.h"

#include <windows.h>

#include <atomic>
#include <cctype>
#include <ctime>
#include <mutex>

namespace discord
{
namespace
{
const char* kDefaultAppId = "1583932418304512012";
const char* kArt = "https://raw.githubusercontent.com/LPDFRMOD/LPDFR/master/docs/discord/";
const char* kRepo = "https://github.com/LPDFRMOD/LPDFR";

struct Activity
{
  std::string details, state, large, largeText, small, smallText;
  long long start = 0;
  bool operator==(const Activity& o) const
  {
    return details == o.details && state == o.state && large == o.large && largeText == o.largeText &&
           small == o.small && smallText == o.smallText && start == o.start;
  }
};

std::mutex g_mx;
Activity g_want;        // what the game wants shown (under g_mx)
bool g_show = false;    // FALSE: nothing (clear it)
unsigned g_version = 0; // bumps with every change
std::string g_appId;
std::atomic<bool> g_quit{false}, g_running{false};
HANDLE g_thread = nullptr;

std::string esc(const std::string& s)
{
  std::string o;
  o.reserve(s.size() + 8);
  for (unsigned char c : s)
  {
    if (c == '"' || c == '\\')
      o += '\\', o += char(c);
    else if (c == '\n')
      o += "\\n";
    else if (c < 0x20)
      o += ' ';
    else
      o += char(c);
  }
  return o;
}

// Discord wants 2..128 characters (bytes) in each line; cut on a UTF-8 boundary.
std::string fit(std::string s)
{
  if (s.size() > 120)
  {
    size_t n = 117;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80)
      --n;
    s = s.substr(0, n) + "...";
  }
  while (!s.empty() && s.size() < 2)
    s += ' ';
  return s;
}

// --- the pipe (worker thread only) ---
HANDLE g_pipe = INVALID_HANDLE_VALUE;

void closePipe()
{
  if (g_pipe != INVALID_HANDLE_VALUE)
    CloseHandle(g_pipe);
  g_pipe = INVALID_HANDLE_VALUE;
}

bool writeFrame(uint32_t op, const std::string& json)
{
  std::string buf(8, '\0');
  const uint32_t len = uint32_t(json.size());
  memcpy(&buf[0], &op, 4);
  memcpy(&buf[4], &len, 4);
  buf += json;
  DWORD done = 0;
  return WriteFile(g_pipe, buf.data(), DWORD(buf.size()), &done, nullptr) && done == buf.size();
}

// Reads exactly n bytes, waiting at most `ms` (polls, so a silent Discord can't hang the thread or a reload).
bool readExact(void* out, DWORD n, int ms)
{
  char* p = static_cast<char*>(out);
  while (n)
  {
    DWORD avail = 0;
    if (!PeekNamedPipe(g_pipe, nullptr, 0, nullptr, &avail, nullptr))
      return false;
    if (!avail)
    {
      if (ms <= 0 || g_quit)
        return false;
      Sleep(20);
      ms -= 20;
      continue;
    }
    DWORD got = 0;
    if (!ReadFile(g_pipe, p, n < avail ? n : avail, &got, nullptr) || !got)
      return false;
    p += got;
    n -= got;
  }
  return true;
}

bool readFrame(uint32_t* op, std::string* json, int ms = 5000)
{
  uint32_t head[2];
  if (!readExact(head, 8, ms) || head[1] > (1u << 20))
    return false;
  json->assign(head[1], '\0');
  if (head[1] && !readExact(&(*json)[0], head[1], ms))
    return false;
  *op = head[0];
  return true;
}

bool connect()
{
  for (int i = 0; i < 10 && !g_quit; ++i)
  {
    const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
    g_pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (g_pipe == INVALID_HANDLE_VALUE)
      continue;
    uint32_t op = 0;
    std::string reply;
    if (writeFrame(0, "{\"v\":1,\"client_id\":\"" + esc(g_appId) + "\"}") && readFrame(&op, &reply) && op == 1 &&
        reply.find("\"READY\"") != std::string::npos)
    {
      core::log("discord: connected (discord-ipc-%d)", i);
      return true;
    }
    core::log("discord: discord-ipc-%d refused the handshake: %.200s", i, reply.c_str());
    closePipe();
  }
  return false;
}

std::string activityJson(const Activity& a)
{
  std::string j = "{\"type\":0";
  if (!a.details.empty())
    j += ",\"details\":\"" + esc(fit(a.details)) + "\"";
  if (!a.state.empty())
    j += ",\"state\":\"" + esc(fit(a.state)) + "\"";
  if (a.start)
    j += ",\"timestamps\":{\"start\":" + std::to_string(a.start) + "}";
  j += ",\"assets\":{\"large_image\":\"" + esc(a.large) + "\",\"large_text\":\"" + esc(fit(a.largeText)) + "\"";
  if (!a.small.empty())
    j += ",\"small_image\":\"" + esc(a.small) + "\",\"small_text\":\"" + esc(fit(a.smallText)) + "\"";
  // Discord allows two buttons: the latest release's download page, and the mod's page.
  j += "},\"buttons\":[{\"label\":\"Download LPDFR\",\"url\":\"" + std::string(kRepo) +
       "/releases/latest\"},{\"label\":\"About the mod\",\"url\":\"" + std::string(kRepo) + "\"}]}";
  return j;
}

bool send(const Activity* a)
{
  static unsigned nonce = 0;
  const std::string json = "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) +
                           ",\"activity\":" + (a ? activityJson(*a) : std::string("null")) +
                           "},\"nonce\":\"lpdfr-" + std::to_string(++nonce) + "\"}";
  if (!writeFrame(1, json))
    return false;
  for (int i = 0; i < 4; ++i)
  {
    uint32_t op = 0;
    std::string reply;
    if (!readFrame(&op, &reply))
      return false;
    if (op == 3) // ping
    {
      writeFrame(4, reply);
      continue;
    }
    if (op == 2) // closed
      return false;
    if (reply.find("\"ERROR\"") != std::string::npos)
    {
      static int told = 0;
      if (told++ < 3)
        core::log("discord: status refused: %.300s", reply.c_str());
    }
    return true;
  }
  return true;
}

void worker()
{
  unsigned sent = ~0u;
  double nextTry = 0, lastSend = -100;
  while (!g_quit)
  {
    Sleep(250);
    const double t = GetTickCount64() / 1000.0;
    if (g_pipe == INVALID_HANDLE_VALUE)
    {
      if (t < nextTry)
        continue;
      nextTry = t + 20; // Discord not running: look again now and then
      if (!connect())
        continue;
      sent = ~0u;
    }
    Activity a;
    bool show;
    unsigned version;
    {
      std::lock_guard<std::mutex> lock(g_mx);
      a = g_want, show = g_show, version = g_version;
    }
    // Discord takes about five updates every 20 s; changes come at most every 4 s and the latest one wins.
    if (version == sent || t - lastSend < 4)
      continue;
    if (!send(show ? &a : nullptr))
    {
      core::log("discord: lost the connection, will reconnect");
      closePipe();
      nextTry = t + 10;
      continue;
    }
    sent = version, lastSend = t;
  }
  closePipe(); // Discord clears the status when the pipe closes
}

void start()
{
  HMODULE self = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&discord::tick), &self))
    return;
  g_running = true;
  // Holds a reference to this module and lets go as its very last step, so a reload never unmaps running code.
  g_thread = CreateThread(
      nullptr, 0,
      [](LPVOID m) -> DWORD {
        worker();
        g_running = false;
        FreeLibraryAndExitThread(static_cast<HMODULE>(m), 0);
        return 0;
      },
      self, 0, nullptr);
  if (!g_thread)
  {
    g_running = false;
    FreeLibrary(self);
  }
}

std::string art(const char* name)
{
  return std::string(kArt) + name + ".png";
}

std::string plural(int n, const char* one)
{
  return core::fmt("%d %s%s", n, one, n == 1 ? "" : "s");
}
} // namespace

void tick(double now)
{
  static int enabled = -1;
  static bool offDuty = true;
  static double next = 0;
  if (enabled < 0)
  {
    core::Ini ini;
    ini.load(core::iniPath());
    enabled = ini.geti("discord_presence", 1) != 0;
    offDuty = ini.geti("discord_off_duty", 1) != 0;
    g_appId = ini.get("discord_app_id", kDefaultAppId);
    if (enabled && g_appId.empty())
    {
      enabled = 0;
      core::log("discord: no discord_app_id in lpdfr.ini, Rich Presence is off");
    }
    if (enabled)
      start();
  }
  if (!enabled || now < next || g_quit)
    return;
  next = now + 2;

  static long long sessionStart = time(nullptr), shiftStart = 0;
  static bool wasOn = false;
  const bool on = duty::on();
  if (on && !wasOn)
    shiftStart = time(nullptr);
  wasOn = on;

  Activity a;
  a.large = art("lpdfr");
  a.largeText = core::fmt("LPDFR %s \xC2\xB7 Leonida Police Department First Response", MOD_VERSION);
  const Vector3 here = game::pos(game::me());
  const std::string area = radio::district(here);
  bool show = true;
  if (!on)
  {
    show = offDuty;
    a.details = "Off duty";
    a.state = "In " + area;
    a.start = sessionStart;
    const duty::Stats& c = duty::career();
    if (c.shifts)
    {
      a.small = art("badge");
      a.smallText = core::fmt("Career: %s, %s, %s", plural(c.shifts, "shift").c_str(),
                              plural(c.arrests, "arrest").c_str(), plural(c.callouts, "call").c_str());
    }
  }
  else
  {
    a.start = shiftStart;
    const std::string unit = duty::shortName(duty::department());
    const std::string sign = radio::callsign();
    uint32_t color = 0;
    std::string title, where;
    float dist = 0.f;
    bool code3 = false;
    const int call = callouts::status(&title, &dist, &where, &code3);
    const std::string chase = pursuit::active() ? pursuit::hudLine(&color) : std::string();
    const bool inCar = game::inVehicle(game::me());
    const Ped talk = contacts::voiceTarget();
    const std::string towing = tow::hudLine();
    const int custody = contacts::custodyCount();
    if (!chase.empty())
    {
      const int units = pursuit::unitCount();
      const std::string with = units > 0 ? " \xC2\xB7 " + plural(units, "unit") : std::string();
      if (chase.rfind("AIR SEARCH", 0) == 0)
        a.details = "Air search for a suspect", a.smallText = "Air One searching";
      else if (chase.find("on foot") != std::string::npos)
        a.details = inCar ? "Chasing a suspect on foot" : "Foot chase", a.smallText = "Suspect running";
      else
        a.details = "Vehicle pursuit", a.smallText = "Suspect fleeing in a vehicle";
      if (call >= 2 && !title.empty())
        a.details += ": " + title;
      a.state = area + with;
      a.small = art("pursuit");
    }
    else if (call == 3)
    {
      a.details = "On scene: " + title;
      a.state = where.empty() ? area : where;
      a.small = art("scene"), a.smallText = "On scene";
    }
    else if (call == 2)
    {
      a.details = "Responding: " + title;
      a.state = (code3 ? "Code 3 to " : "Code 2 to ") + (where.empty() ? area : where);
      a.small = art("call"), a.smallText = code3 ? "Lights and siren" : "En route";
    }
    else if (call == 1)
    {
      a.details = "Dispatch: " + title;
      a.state = "Call waiting \xC2\xB7 " + (where.empty() ? area : where);
      a.small = art("call"), a.smallText = "New call";
    }
    else if (custody > 0 && duty::canBook())
    {
      a.details = custody == 1 ? "Booking a suspect" : core::fmt("Booking %d suspects", custody);
      a.state = "At " + duty::stationName();
      a.small = art("custody"), a.smallText = "At the station";
    }
    else if (std::string crime; ambient::status(&crime) && crime.find("nearby") != std::string::npos)
    {
      // A crime on patrol you're dealing with: "A fight nearby: break it up" -> "Patrol: a fight nearby".
      std::string what = crime.substr(0, crime.find(':'));
      if (!what.empty())
        what[0] = char(std::tolower(static_cast<unsigned char>(what[0])));
      a.details = "On patrol: " + what;
      a.state = "In " + area;
      a.small = art("stop"), a.smallText = "Saw it happen";
    }
    else if (contacts::stoppedDriverNear(40.f).valid())
    {
      a.details = custody > 0 ? "Traffic stop: making an arrest" : "Traffic stop";
      a.state = "In " + area;
      a.small = art("stop"), a.smallText = "Traffic stop";
    }
    else if (talk.valid() && contacts::isStopped(talk))
    {
      a.details = "Stopped someone on foot";
      a.state = "In " + area;
      a.small = art("stop"), a.smallText = "Questioning";
    }
    else if (custody > 0)
    {
      a.details = transport::busy() ? "Waiting for prisoner transport"
                                    : core::fmt("Transporting %s", custody == 1 ? "a suspect" : "suspects");
      a.state = transport::busy() ? "In " + area : "To " + duty::stationName();
      a.small = art("custody"), a.smallText = "Suspect in custody";
    }
    else if (!towing.empty())
    {
      a.details = "Clearing the scene";
      a.state = towing.find("en route") != std::string::npos ? "Waiting for the tow truck" : "Tow truck on scene";
      a.small = art("stop"), a.smallText = "Tow requested";
    }
    else if (callouts::busy())
    {
      a.details = "On patrol (10-6, busy)";
      a.state = "In " + area;
      a.small = art("patrol"), a.smallText = "Busy";
    }
    else
    {
      const Vehicle car = inCar ? game::vehicleOf(game::me()) : Vehicle();
      const bool lights = inCar && elights::lit(car);
      a.details = !inCar ? "Foot patrol \xC2\xB7 " + unit
                         : lights ? "Lights on \xC2\xB7 " + unit : "On patrol \xC2\xB7 " + unit;
      a.state = "Patrolling " + area;
      a.small = art("patrol"), a.smallText = "Available for calls";
    }
    const duty::Stats& s = duty::shift();
    std::string who = sign.empty() ? unit : sign + " \xC2\xB7 " + unit;
    if (partner::present())
      who += " \xC2\xB7 with Officer " + persona::realName(partner::ped());
    if (k9::onScene())
      who += " \xC2\xB7 K9 unit";
    a.smallText = core::fmt("%s \xC2\xB7 %s \xC2\xB7 this shift: %s, %s, %s", a.smallText.c_str(), who.c_str(),
                            plural(s.arrests, "arrest").c_str(), plural(s.stops, "stop").c_str(),
                            plural(s.callouts, "call").c_str());
  }
  std::lock_guard<std::mutex> lock(g_mx);
  if (!(a == g_want) || show != g_show)
  {
    g_want = a, g_show = show;
    ++g_version;
  }
}

void shutdown(bool wait)
{
  g_quit = true;
  for (int waited = 0; wait && g_running && waited < 2000; waited += 10)
    Sleep(10);
  if (g_thread)
  {
    CloseHandle(g_thread);
    g_thread = nullptr;
  }
}
} // namespace discord
