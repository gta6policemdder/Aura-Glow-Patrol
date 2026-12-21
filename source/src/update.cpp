// Update check: once per game start, a thread of its own asks GitHub for LPDFR's newest release. When it is newer
// than this build, the game thread tells the player (a notification once they are in the world) and the log says
// where to get it. Nothing is downloaded or changed. lpdfr.ini: check_updates=0 turns it off.
#include "police.h"

#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>

#include <atomic>
#include <cstdlib>
#include <mutex>

namespace update
{
namespace
{
std::atomic<int> g_state{0}; // 0 not started, 1 checking, 2 done
std::atomic<bool> g_running{false};
std::mutex g_mx;
std::string g_latest; // the newer version's tag ("v0.5.0"), under g_mx; empty: up to date or unknown
HANDLE g_thread = nullptr;

// "v0.4.10" -> {0,4,10}; compares part by part.
bool newer(const std::string& tag, const std::string& mine)
{
  auto parts = [](const std::string& v) {
    std::vector<long> out;
    const char* c = v.c_str();
    while (*c && !(*c >= '0' && *c <= '9'))
      ++c;
    while (*c)
    {
      char* end = nullptr;
      out.push_back(std::strtol(c, &end, 10));
      if (end == c || *end != '.')
        break;
      c = end + 1;
    }
    return out;
  };
  const std::vector<long> a = parts(tag), b = parts(mine);
  for (size_t i = 0; i < a.size() || i < b.size(); ++i)
  {
    const long x = i < a.size() ? a[i] : 0, y = i < b.size() ? b[i] : 0;
    if (x != y)
      return x > y;
  }
  return false;
}

bool fetch(std::string* out)
{
  bool ok = false;
  HINTERNET s = WinHttpOpen(L"LPDFR-update-check", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s)
    return false;
  WinHttpSetTimeouts(s, 5000, 5000, 8000, 10000);
  HINTERNET c = WinHttpConnect(s, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
  // All releases, newest first (LPDFR's are pre-releases, which /releases/latest leaves out).
  HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", L"/repos/LPDFRMOD/LPDFR/releases?per_page=5", nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                  : nullptr;
  if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0,
                              0, 0) &&
      WinHttpReceiveResponse(r, nullptr))
  {
    DWORD code = 0, len = sizeof(code);
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code,
                        &len, WINHTTP_NO_HEADER_INDEX);
    for (;;)
    {
      DWORD avail = 0, got = 0;
      if (!WinHttpQueryDataAvailable(r, &avail) || avail == 0 || out->size() > (2u << 20))
        break;
      const size_t at = out->size();
      out->resize(at + avail);
      if (!WinHttpReadData(r, &(*out)[at], avail, &got))
        break;
      out->resize(at + got);
    }
    ok = code == 200;
    if (!ok)
      core::log("update: GitHub answered %lu", code);
  }
  if (r)
    WinHttpCloseHandle(r);
  if (c)
    WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  return ok;
}

void check()
{
  std::string body;
  if (!fetch(&body))
  {
    core::log("update: could not reach GitHub, no update check this time");
    return;
  }
  // The newest release that is not a draft: the first "tag_name" of the list.
  const std::string key = "\"tag_name\"";
  const size_t k = body.find(key);
  const size_t q1 = k == std::string::npos ? k : body.find('"', body.find(':', k) + 1);
  const size_t q2 = q1 == std::string::npos ? q1 : body.find('"', q1 + 1);
  if (q2 == std::string::npos)
  {
    core::log("update: no release found");
    return;
  }
  const std::string tag = body.substr(q1 + 1, q2 - q1 - 1);
  if (newer(tag, MOD_VERSION))
  {
    std::lock_guard<std::mutex> lock(g_mx);
    g_latest = tag;
    core::log("update: %s is out (you have %s): https://github.com/LPDFRMOD/LPDFR/releases", tag.c_str(),
              MOD_VERSION);
  }
  else
    core::log("update: up to date (%s, newest release %s)", MOD_VERSION, tag.c_str());
}
} // namespace

void tick(double now)
{
  static double tellAt = 0;
  static bool told = false;
  if (g_state == 0)
  {
    g_state = 1;
    core::Ini ini;
    ini.load(core::iniPath());
    if (ini.geti("check_updates", 1) == 0)
    {
      g_state = 2;
      return;
    }
    tellAt = now + 12; // after the "ready" notice, not on top of it
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&update::tick), &self))
      return;
    g_running = true;
    // Holds a reference to this module until its very last step, so a reload never unmaps running code.
    g_thread = CreateThread(
        nullptr, 0,
        [](LPVOID m) -> DWORD {
          check();
          g_state = 2;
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
    return;
  }
  if (told || g_state != 2 || now < tellAt)
    return;
  told = true;
  std::string tag;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    tag = g_latest;
  }
  if (!tag.empty())
    core::notify("LPDFR %s is out (you have %s). Get it at github.com/LPDFRMOD/LPDFR/releases", tag.c_str(),
                 MOD_VERSION);
}

void openDownload()
{
  ShellExecuteW(nullptr, L"open", L"https://github.com/LPDFRMOD/LPDFR/releases", nullptr, nullptr, SW_SHOWNORMAL);
}

std::string latest()
{
  std::lock_guard<std::mutex> lock(g_mx);
  return g_latest;
}

void shutdown(bool wait)
{
  for (int waited = 0; wait && g_running && waited < 2000; waited += 10)
    Sleep(10);
  if (g_thread)
  {
    CloseHandle(g_thread);
    g_thread = nullptr;
  }
}
} // namespace update
