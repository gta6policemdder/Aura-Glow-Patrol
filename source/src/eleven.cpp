#include "eleven.h"

#include <winhttp.h>

#include <cstdio>

namespace eleven
{
namespace
{
SRWLOCK g_lock = SRWLOCK_INIT;
std::string g_key, g_model = "eleven_flash_v2_5", g_dispatcher;
std::vector<std::string> g_male, g_female, g_all; // voice ids
bool g_on = true, g_listed = false;
volatile LONG g_fails = 0; // in a row; after 3 ElevenLabs rests until the settings are loaded again

struct Locked
{
  explicit Locked(bool write) : w(write)
  {
    w ? AcquireSRWLockExclusive(&g_lock) : AcquireSRWLockShared(&g_lock);
  }
  ~Locked()
  {
    w ? ReleaseSRWLockExclusive(&g_lock) : ReleaseSRWLockShared(&g_lock);
  }
  bool w;
};

std::vector<std::string> splitList(const std::string& s)
{
  std::vector<std::string> out;
  std::string cur;
  for (char c : s + ",")
    if (c == ',' || c == ' ' || c == ';')
    {
      if (!cur.empty())
        out.push_back(cur);
      cur.clear();
    }
    else
      cur += c;
  return out;
}

std::wstring widen(const std::string& s)
{
  if (s.empty())
    return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), &w[0], n);
  return w;
}

std::string jsonEscape(const std::string& s)
{
  std::string out;
  for (unsigned char c : s)
  {
    if (c == '"' || c == '\\')
      out += '\\', out += char(c);
    else if (c == '\n')
      out += "\\n";
    else if (c < 0x20)
      out += ' ';
    else
      out += char(c);
  }
  return out;
}

// One HTTPS request to api.elevenlabs.io. The status code, 0 when it never got an answer.
int request(const wchar_t* verb, const std::wstring& path, const std::string& body, std::string* out)
{
  int status = 0;
  HINTERNET s = WinHttpOpen(L"LPDFR", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s)
    return 0;
  WinHttpSetTimeouts(s, 5000, 5000, 8000, 15000);
  HINTERNET c = WinHttpConnect(s, L"api.elevenlabs.io", INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET r = c ? WinHttpOpenRequest(c, verb, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                  : nullptr;
  if (r)
  {
    std::string key;
    {
      Locked l(false);
      key = g_key;
    }
    const std::wstring headers = L"xi-api-key: " + widen(key) + L"\r\nContent-Type: application/json\r\n";
    if (WinHttpSendRequest(r, headers.c_str(), DWORD(-1), body.empty() ? nullptr : const_cast<char*>(body.data()),
                           DWORD(body.size()), DWORD(body.size()), 0) &&
        WinHttpReceiveResponse(r, nullptr))
    {
      DWORD code = 0, len = sizeof(code);
      WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code,
                          &len, WINHTTP_NO_HEADER_INDEX);
      status = int(code);
      for (;;)
      {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(r, &avail) || avail == 0)
          break;
        const size_t at = out->size();
        out->resize(at + avail);
        DWORD got = 0;
        if (!WinHttpReadData(r, &(*out)[at], avail, &got))
          break;
        out->resize(at + got);
      }
    }
    WinHttpCloseHandle(r);
  }
  if (c)
    WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  return status;
}

// The voices in your account, by the gender ElevenLabs labels them with.
void listVoices()
{
  {
    Locked l(false);
    if (g_listed)
      return;
  }
  std::string json;
  const int status = request(L"GET", L"/v1/voices", "", &json);
  std::vector<std::string> male, female, all;
  if (status == 200)
  {
    const std::string idKey = "\"voice_id\":";
    size_t at = json.find(idKey);
    while (at != std::string::npos)
    {
      const size_t q1 = json.find('"', at + idKey.size());
      const size_t q2 = q1 == std::string::npos ? q1 : json.find('"', q1 + 1);
      if (q2 == std::string::npos)
        break;
      const std::string id = json.substr(q1 + 1, q2 - q1 - 1);
      const size_t next = json.find(idKey, q2);
      const std::string rest = json.substr(q2, (next == std::string::npos ? json.size() : next) - q2);
      all.push_back(id);
      if (rest.find("\"gender\":\"female\"") != std::string::npos || rest.find("\"gender\": \"female\"") != std::string::npos)
        female.push_back(id);
      else if (rest.find("\"gender\":\"male\"") != std::string::npos || rest.find("\"gender\": \"male\"") != std::string::npos)
        male.push_back(id);
      at = next;
    }
  }
  core::log("elevenlabs: voices %d (%d male, %d female)%s", int(all.size()), int(male.size()), int(female.size()),
            status == 200 ? "" : core::fmt(", the list failed: HTTP %d", status).c_str());
  Locked l(true);
  g_listed = true;
  if (g_male.empty())
    g_male = male;
  if (g_female.empty())
    g_female = female;
  g_all = all;
  for (const std::string& v : g_male)
    g_all.push_back(v);
  for (const std::string& v : g_female)
    g_all.push_back(v);
}

std::wstring cachePath(const std::string& voiceId, const std::string& model, const std::string& text)
{
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : voiceId + "|" + model + "|" + text)
    h = (h ^ c) * 1099511628211ull;
  wchar_t name[40];
  swprintf(name, 40, L"%016llx.pcm", static_cast<unsigned long long>(h));
  const std::wstring dir = core::dataDir() + L"\\voices";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\" + name;
}

bool readFile(const std::wstring& path, std::string* out)
{
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f)
    return false;
  char buf[16384];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
    out->append(buf, n);
  fclose(f);
  return !out->empty();
}

// Written to a file of its own first, then moved into place in one step: two threads fetching the same line at
// once (or one reading it while the other writes) never see half a clip.
void writeFile(const std::wstring& path, const std::string& data)
{
  wchar_t suffix[32];
  swprintf(suffix, 32, L".%lu.tmp", static_cast<unsigned long>(GetCurrentThreadId()));
  const std::wstring tmp = path + suffix;
  FILE* f = _wfopen(tmp.c_str(), L"wb");
  if (!f)
    return;
  const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
  if (fclose(f) != 0 || !ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
    DeleteFileW(tmp.c_str());
}

std::vector<float> toSamples(const std::string& pcm)
{
  std::vector<float> out(pcm.size() / 2);
  for (size_t i = 0; i < out.size(); ++i)
  {
    const int16_t v = int16_t(uint8_t(pcm[i * 2]) | (uint16_t(uint8_t(pcm[i * 2 + 1])) << 8));
    out[i] = float(v) / 32768.f;
  }
  return out;
}
}

void load(const core::Ini& ini)
{
  Locked l(true);
  g_key = ini.get("elevenlabs_key");
  g_on = ini.geti("elevenlabs", 1) != 0;
  g_model = ini.get("elevenlabs_model", "eleven_flash_v2_5");
  g_dispatcher = ini.get("elevenlabs_dispatcher_voice");
  g_male = splitList(ini.get("elevenlabs_male_voices"));
  g_female = splitList(ini.get("elevenlabs_female_voices"));
  g_listed = false;
  InterlockedExchange(&g_fails, 0);
}

bool enabled()
{
  Locked l(false);
  return g_on && !g_key.empty() && g_fails < 3;
}

std::vector<float> speak(const std::string& text, const std::string& voiceId)
{
  if (text.empty() || voiceId.empty() || !enabled())
    return {};
  std::string model;
  {
    Locked l(false);
    model = g_model;
  }
  const std::wstring file = cachePath(voiceId, model, text);
  std::string pcm;
  if (readFile(file, &pcm))
    return toSamples(pcm);
  const std::string body = "{\"text\":\"" + jsonEscape(text) + "\",\"model_id\":\"" + jsonEscape(model) + "\"}";
  const int status =
      request(L"POST", L"/v1/text-to-speech/" + widen(voiceId) + L"?output_format=pcm_22050", body, &pcm);
  if (status != 200 || pcm.size() < 64)
  {
    const LONG n = InterlockedIncrement(&g_fails);
    core::log("elevenlabs: speech failed (HTTP %d%s)%s", status,
              status == 401 ? ": check elevenlabs_key" : status == 429 ? ": too many requests or out of credits" : "",
              n >= 3 ? "; Windows voices until the settings are loaded again" : "");
    return {};
  }
  InterlockedExchange(&g_fails, 0);
  writeFile(file, pcm);
  return toSamples(pcm);
}

std::string voiceFor(uint64_t seed, bool male)
{
  listVoices();
  Locked l(false);
  const std::vector<std::string>& pool = male ? (g_male.empty() ? g_all : g_male) : (g_female.empty() ? g_all : g_female);
  return pool.empty() ? std::string() : pool[size_t(seed % pool.size())];
}

std::string dispatcherVoice()
{
  {
    Locked l(false);
    if (!g_dispatcher.empty())
      return g_dispatcher;
  }
  listVoices();
  Locked l(false);
  if (!g_female.empty())
    return g_female.front();
  return g_all.empty() ? std::string() : g_all.front();
}
}
