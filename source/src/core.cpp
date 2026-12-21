#include "core.h"

#include <mutex>
#include <random>

namespace core
{
namespace
{
std::string vformat(const char* f, va_list ap)
{
  char buf[1024];
  vsnprintf(buf, sizeof(buf), f, ap);
  return buf;
}

std::mt19937& rng()
{
  static std::mt19937 r(GetTickCount() ^ GetCurrentProcessId());
  return r;
}
}

std::string fmt(const char* f, ...)
{
  va_list ap;
  va_start(ap, f);
  std::string s = vformat(f, ap);
  va_end(ap);
  return s;
}

namespace
{
// The log file stays open (opening and closing it for every line cost the game thread a file open each time), and
// worker threads log too: one lock around it. Lines are buffered and written out every 250 ms at most (flushLog
// from the game's frame and at shutdown), so a crash loses a quarter of a second of log at worst.
std::mutex g_logMx;
FILE* g_logFile = nullptr;
bool g_logClosed = false;
double g_logFlushed = 0;

void flushLocked()
{
  if (g_logFile)
    fflush(g_logFile);
  g_logFlushed = now();
}

// Closes the file when the plugin is unloaded (static objects go after every thread holding the module is done).
struct LogCloser
{
  ~LogCloser()
  {
    std::lock_guard<std::mutex> lock(g_logMx);
    if (g_logFile)
      fclose(g_logFile);
    g_logFile = nullptr;
    g_logClosed = true;
  }
} g_logCloser;
}

void log(const char* f, ...)
{
  va_list ap;
  va_start(ap, f);
  const std::string s = vformat(f, ap);
  va_end(ap);
  logLine(("[" MOD_NAME "] " + s).c_str());
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::lock_guard<std::mutex> lock(g_logMx);
  if (!g_logFile && !g_logClosed)
  {
    g_logFile = _wfopen((dataDir() + L"lpdfr.log").c_str(), L"a");
    if (g_logFile)
      setvbuf(g_logFile, nullptr, _IOFBF, 16384);
  }
  if (!g_logFile)
    return;
  fprintf(g_logFile, "[%02d:%02d:%02d.%03d] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, s.c_str());
  if (now() - g_logFlushed > 0.25)
    flushLocked();
}

void flushLog(bool force)
{
  std::lock_guard<std::mutex> lock(g_logMx);
  if (force || now() - g_logFlushed > 0.25)
    flushLocked();
}

namespace
{
void (*g_notifySink)(const std::string&) = nullptr;
}

void setNotifySink(void (*sink)(const std::string&))
{
  g_notifySink = sink;
}

void notify(const char* f, ...)
{
  va_list ap;
  va_start(ap, f);
  const std::string s = vformat(f, ap);
  va_end(ap);
  if (g_notifySink)
    g_notifySink(s);
  else
    showNotification(s.c_str());
  log("notify: %s", s.c_str());
}

double now()
{
  static LARGE_INTEGER freq = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f;
  }();
  LARGE_INTEGER c;
  QueryPerformanceCounter(&c);
  return double(c.QuadPart) / double(freq.QuadPart);
}

int randInt(int lo, int hi)
{
  if (hi <= lo)
    return lo;
  return std::uniform_int_distribution<int>(lo, hi)(rng());
}

float randFloat(float lo, float hi)
{
  if (hi <= lo)
    return lo;
  return std::uniform_real_distribution<float>(lo, hi)(rng());
}

bool chance(float p)
{
  return randFloat(0.f, 1.f) < p;
}

uint32_t joaat(const char* s)
{
  uint32_t h = 0;
  for (; *s; ++s)
  {
    char c = *s;
    if (c >= 'A' && c <= 'Z')
      c = char(c + 32);
    h += uint8_t(c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

uint64_t mix64(uint64_t x)
{
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdull;
  x ^= x >> 33;
  x *= 0xc4ceb9fe1a85ec53ull;
  x ^= x >> 33;
  return x;
}

std::string toUtf8(const std::wstring& w)
{
  if (w.empty())
    return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string out(size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), &out[0], n, nullptr, nullptr);
  return out;
}

std::wstring dataDir()
{
  static std::wstring dir;
  if (dir.empty())
  {
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(g_module, buf, MAX_PATH);
    std::wstring path(buf, n < MAX_PATH ? n : 0);
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring base = slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
    dir = base + MOD_DIR L"\\";
    CreateDirectoryW(dir.c_str(), nullptr);
    // First run after VCPDFR: carry the career over (settings and keys start fresh, the old menu key
    // F5 is VODKA's on-foot mode key).
    const std::wstring ini = dir + L"lpdfr.ini", old = base + L"vcpdfr\\vcpdfr.ini";
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
      Ini from, to;
      from.load(old);
      for (const char* k : {"career_arrests", "career_citations", "career_callouts", "career_shifts",
                            "career_stops", "patrol_car_models"})
        if (!from.get(k).empty())
          to.set(k, from.get(k));
      to.save(ini);
    }
  }
  return dir;
}

std::wstring iniPath()
{
  return dataDir() + L"lpdfr.ini";
}

bool Ini::load(const std::wstring& path)
{
  kv.clear();
  FILE* fp = _wfopen(path.c_str(), L"r");
  if (!fp)
    return false;
  // Lines of any length (a saved police car's full part list runs past 2,000 characters: a 1,024-byte buffer cut it
  // and turned the rest into junk lines).
  std::string s;
  char chunk[1024];
  auto takeLine = [&](std::string& out) {
    out.clear();
    bool any = false;
    while (fgets(chunk, sizeof(chunk), fp))
    {
      any = true;
      out += chunk;
      if (!out.empty() && out.back() == '\n')
        break;
    }
    return any;
  };
  while (takeLine(s))
  {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
      s.pop_back();
    if (s.empty() || s[0] == '#' || s[0] == ';')
      continue;
    const size_t eq = s.find('=');
    if (eq == std::string::npos)
      continue;
    // The pieces of a line an older version cut: their "key" holds part-list characters. Dropped.
    const std::string key = s.substr(0, eq);
    if (key.find_first_of(",:;|") != std::string::npos)
      continue;
    auto trim = [](std::string v) {
      const size_t a = v.find_first_not_of(" \t");
      const size_t b = v.find_last_not_of(" \t");
      return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
    };
    kv.emplace_back(trim(s.substr(0, eq)), trim(s.substr(eq + 1)));
  }
  fclose(fp);
  return true;
}

bool Ini::save(const std::wstring& path) const
{
  FILE* fp = _wfopen(path.c_str(), L"w");
  if (!fp)
    return false;
  fprintf(fp, "# " MOD_NAME " settings, key bindings and career stats. Edit while the game is closed.\n");
  for (const auto& p : kv)
    fprintf(fp, "%s=%s\n", p.first.c_str(), p.second.c_str());
  fclose(fp);
  return true;
}

std::string Ini::get(const std::string& k, const std::string& def) const
{
  for (const auto& p : kv)
    if (p.first == k)
      return p.second;
  return def;
}

int Ini::geti(const std::string& k, int def) const
{
  const std::string v = get(k);
  return v.empty() ? def : atoi(v.c_str());
}

float Ini::getf(const std::string& k, float def) const
{
  const std::string v = get(k);
  return v.empty() ? def : float(atof(v.c_str()));
}

void Ini::set(const std::string& k, const std::string& v)
{
  for (auto& p : kv)
    if (p.first == k)
    {
      p.second = v;
      return;
    }
  kv.emplace_back(k, v);
}

void Ini::seti(const std::string& k, int v)
{
  set(k, std::to_string(v));
}

void Ini::setf(const std::string& k, float v)
{
  set(k, fmt("%.3f", v));
}
}
