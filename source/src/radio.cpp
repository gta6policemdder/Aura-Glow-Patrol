#include "air_scope.h"
#include "radio.h"
#include "police_air.h"
#include "eleven.h"
#include "hud.h"
#include "police.h"
#include "realism.h"

#include <mmsystem.h>
#include <objbase.h>
#include <sapi.h>

#include <deque>
#include <memory>
#include <mutex>

namespace radio
{
bool voice = true, sounds = true, chatter = true;
int pedVoices = 0;
int volume = 80;

namespace
{
constexpr int kRate = 22050;

// GUIDs written out here so no SAPI import library is needed.
const GUID kClsidSpVoice = {0x96749377, 0x3391, 0x11D2, {0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}};
const GUID kIidSpVoice = {0x6C44DF74, 0x72B9, 0x4992, {0xA1, 0xEC, 0xEF, 0x99, 0x6E, 0x04, 0x22, 0xD4}};
const GUID kClsidSpStream = {0x715D9C59, 0x4442, 0x11D2, {0x96, 0x05, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0x28}};
const GUID kIidSpStream = {0x12E3CCA9, 0x7518, 0x44C5, {0xA5, 0xE7, 0xBA, 0x5A, 0x79, 0xCB, 0x92, 0x9E}};
const GUID kWaveFormatEx = {0xC31ADBAE, 0x527F, 0x4FF5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}};

// ElevenLabs speech for a queued line, fetched ahead on its own thread as soon as the line is queued (a request
// can take seconds: fetching it while holding the one audio channel kept every other voice waiting). The line
// plays it when its turn comes; still not there 2 s later, the Windows voice says it instead.
struct Fetch
{
  std::string text;
  uint64_t seed = 0;
  bool male = false, dispatcher = false;
  volatile LONG done = 0;    // words are filled in (empty: ElevenLabs couldn't); read with isDone
  volatile LONG dropped = 0; // the line went stale or was played without it: no need to fetch
  std::vector<float> words;
};
using FetchPtr = std::shared_ptr<Fetch>;

// Local LPDFR dispatch pack. Clip references travel with their caption.
#include "patrol_updates.inc"
struct Transmission
{
  std::string text;
  std::vector<std::string> clips;
  bool county = false;
};
Transmission lastCall;
std::string lastCallName;
double lastOfferAt=-1e6;
std::deque<Transmission> g_queue;
std::deque<double> g_queueAt; // when each radio line was queued (one audio channel: the oldest line goes first)
std::deque<FetchPtr> g_queueFetch; // its ElevenLabs speech being fetched (null: none)
struct PedLine
{
  std::string localKey;
  std::string xml, text; // SAPI markup (pitch, pace), and the plain words for ElevenLabs
  float gain;
  uint64_t seed;
  bool male;
  double at = 0;  // when it was queued
  std::string who; // their subtitle (shown when the voice starts): name, mood (-1 an officer); "" none (too far)
  int mood = 0;
  FetchPtr fetch;
};
// Lately said, to drop repeats: radio lines (30 s) and a person's lines (20 s, by who and what).
std::deque<std::pair<std::string, double>> g_recentSaid;
double g_gapUntil = 0;   // a breath between two lines (no line starts on top of the end of another)
bool g_wasTalking = false;
std::deque<PedLine> g_pedQueue;
volatile LONG g_pedBusy = 0;
volatile LONG g_voiceBusy = 0;
volatile LONG g_sfxThreads = 0;
volatile LONG g_ttsFails = 0;  // in a row; after 3 the voice stays off until you switch it on again
volatile LONG g_stop = 0;      // set when the plugin unloads: workers stop playing and finish
volatile LONG g_workers = 0;   // worker threads still running code in this module
double g_nextChatter = 0;
double g_quietUntil = 0; // the dispatcher waits for your chirp or an alert tone to finish
std::string g_callsign;

struct Later
{
  double at;
  std::function<void()> fn;
};
std::vector<Later> g_later;

// ---- Sound synthesis (22 kHz mono, floats -1..1) ----
struct Rng
{
  uint32_t s = 0x1234567u;
  float next()
  {
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return float(s & 0xFFFF) / 32767.5f - 1.f;
  }
};

void tone(std::vector<float>& out, float hz, float seconds, float amp)
{
  const int n = int(seconds * kRate);
  const int fade = std::min(n / 4, kRate / 400);
  for (int i = 0; i < n; ++i)
  {
    float env = 1.f;
    if (i < fade)
      env = float(i) / float(fade);
    else if (i > n - fade)
      env = float(n - i) / float(fade);
    out.push_back(amp * env * std::sin(6.2831853f * hz * float(i) / kRate));
  }
}

void noise(std::vector<float>& out, float seconds, float amp, bool decay, Rng& rng)
{
  const int n = int(seconds * kRate);
  float lp = 0;
  for (int i = 0; i < n; ++i)
  {
    lp += 0.35f * (rng.next() - lp);
    const float env = decay ? std::pow(1.f - float(i) / float(n), 2.f) : 1.f;
    out.push_back(amp * env * lp * 1.8f);
  }
}

void silence(std::vector<float>& out, float seconds)
{
  out.insert(out.end(), size_t(seconds * kRate), 0.f);
}

// A handheld radio: narrow band (about 350-2800 Hz), driven a little hard, with a hiss under it.
void radioFilter(std::vector<float>& s, Rng& rng)
{
  const float dt = 1.f / kRate;
  const bool dash=police_air::route()==police_air::Route::Station;
  const float rcHp = 1.f / (6.2831853f * (dash?180.f:285.f)), aHp = rcHp / (rcHp + dt);
  const float rcLp = 1.f / (6.2831853f * (dash?4300.f:3400.f)), aLp = dt / (rcLp + dt);
  float hpY = 0, hpX = 0, lp1 = 0, lp2 = 0;
  for (float& x : s)
  {
    hpY = aHp * (hpY + x - hpX);
    hpX = x;
    lp1 += aLp * (hpY - lp1);
    lp2 += aLp * (lp1 - lp2);
    float y = std::tanh(lp2 * 2.15f) * 0.91f;
    y += rng.next() * 0.005f;
    y = std::round(y * 750.f) / 750.f; // a touch of grit
    x = y;
  }
}

std::vector<int16_t> toPcm(const std::vector<float>& s, float gain)
{
  std::vector<int16_t> pcm(s.size());
  for (size_t i = 0; i < s.size(); ++i)
    pcm[i] = int16_t(std::max(-1.f, std::min(1.f, s[i] * gain)) * 32000.f);
  return pcm;
}

void play(const std::vector<int16_t>& pcm,bool dispatch=false)
{
  if (pcm.empty())
    return;
  WAVEFORMATEX wf{};
  wf.wFormatTag = WAVE_FORMAT_PCM;
  wf.nChannels = 1;
  wf.nSamplesPerSec = kRate;
  wf.wBitsPerSample = 16;
  wf.nBlockAlign = 2;
  wf.nAvgBytesPerSec = kRate * 2;
  HWAVEOUT h = nullptr;
  if (waveOutOpen(&h, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
    return;
  WAVEHDR hdr{};
  hdr.lpData = reinterpret_cast<LPSTR>(const_cast<int16_t*>(pcm.data()));
  hdr.dwBufferLength = DWORD(pcm.size() * 2);
  if (waveOutPrepareHeader(h, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR)
  {
    airscope::Meter meter;
    if (waveOutWrite(h, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR)
      for (int waited = 0; !(hdr.dwFlags & WHDR_DONE) && waited < 30000 && !g_stop; waited += 10)
      {
        if(dispatch){
          MMTIME pos{}; pos.wType=TIME_SAMPLES;
          size_t cursor=size_t(waited)*kRate/1000;
          if(waveOutGetPosition(h,&pos,sizeof(pos))==MMSYSERR_NOERROR){
            if(pos.wType==TIME_SAMPLES)cursor=pos.u.sample;
            else if(pos.wType==TIME_BYTES)cursor=pos.u.cb/2;
            else if(pos.wType==TIME_MS)cursor=size_t(pos.u.ms)*kRate/1000;
          }
          meter.update(pcm,cursor);
        }
        Sleep(10);
      }
    waveOutReset(h);
    waveOutUnprepareHeader(h, &hdr, sizeof(hdr));
  }
  waveOutClose(h);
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

// Text to 22 kHz mono samples through SAPI. Empty when Windows has no voice.
std::vector<float> speak(const std::string& text, bool xml = false)
{
  std::vector<float> out;
  ISpVoice* v = nullptr;
  ISpStream* sp = nullptr;
  IStream* mem = nullptr;
  if (FAILED(CoCreateInstance(kClsidSpVoice, nullptr, CLSCTX_ALL, kIidSpVoice, reinterpret_cast<void**>(&v))))
    return out;
  WAVEFORMATEX wf{};
  wf.wFormatTag = WAVE_FORMAT_PCM;
  wf.nChannels = 1;
  wf.nSamplesPerSec = kRate;
  wf.wBitsPerSample = 16;
  wf.nBlockAlign = 2;
  wf.nAvgBytesPerSec = kRate * 2;
  if (SUCCEEDED(CoCreateInstance(kClsidSpStream, nullptr, CLSCTX_ALL, kIidSpStream, reinterpret_cast<void**>(&sp))) &&
      SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &mem)) && SUCCEEDED(sp->SetBaseStream(mem, kWaveFormatEx, &wf)) &&
      SUCCEEDED(v->SetOutput(sp, TRUE)))
  {
    v->SetRate(2);
    v->SetVolume(100);
    const std::wstring w = widen(text);
    if (SUCCEEDED(v->Speak(w.c_str(), xml ? DWORD(SPF_IS_XML) : DWORD(SPF_DEFAULT), nullptr)))
    {
      LARGE_INTEGER zero{};
      ULARGE_INTEGER end{};
      mem->Seek(zero, STREAM_SEEK_CUR, &end);
      HGLOBAL g = nullptr;
      if (SUCCEEDED(GetHGlobalFromStream(mem, &g)) && g)
      {
        const int16_t* p = static_cast<const int16_t*>(GlobalLock(g));
        const size_t n = size_t(end.QuadPart / 2);
        if (p)
        {
          out.reserve(n);
          for (size_t i = 0; i < n; ++i)
            out.push_back(float(p[i]) / 32768.f);
          GlobalUnlock(g);
        }
      }
    }
  }
  if (sp)
    sp->Release();
  if (mem)
    mem->Release();
  v->Release();
  return out;
}

std::vector<float> keyUp(Rng& rng)
{
  std::vector<float> s;
  tone(s, 1450.f, 0.075f, 0.28f);
  silence(s, 0.02f);
  noise(s, 0.06f, 0.22f, false, rng);
  return s;
}

std::vector<float> squelchTail(Rng& rng)
{
  std::vector<float> s;
  silence(s, 0.05f);
  noise(s, 0.20f, 0.32f, true, rng);
  return s;
}

// Background threads. Each one holds a reference to this module and lets go of it as its very last step
// (FreeLibraryAndExitThread), so a plugin reload can never unmap code a sound thread is about to run (a
// thread created just before the unload can't even start until the unload finishes: waiting for it there
// would never work). g_stop ends playback early when the plugin is going away.
template <typename Fn> bool runDetached(Fn fn)
{
  if (g_stop)
    return false;
  HMODULE self = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&radio::tick), &self))
    return false;
  struct Job
  {
    Fn fn;
    HMODULE self;
  };
  Job* job = new Job{fn, self};
  InterlockedIncrement(&g_workers);
  HANDLE t = CreateThread(
      nullptr, 0,
      [](LPVOID p) -> DWORD {
        Job* j = static_cast<Job*>(p);
        HMODULE m = j->self;
        if (!g_stop)
          j->fn();
        delete j;
        InterlockedDecrement(&g_workers);
        FreeLibraryAndExitThread(m, 0);
        return 0;
      },
      job, 0, nullptr);
  if (!t)
  {
    delete job;
    InterlockedDecrement(&g_workers);
    FreeLibrary(self);
    return false;
  }
  CloseHandle(t);
  return true;
}

// ---- ElevenLabs prefetch ----
std::mutex g_fetchMx;
std::deque<FetchPtr> g_fetchJobs; // under g_fetchMx
int g_fetchWorkers = 0;           // under g_fetchMx
constexpr int kMaxFetchWorkers = 2; // two at once: one slow request doesn't hold up the next line's

bool isDone(const FetchPtr& f)
{
  // A full barrier: the words written before done was set are seen once it reads 1.
  return InterlockedCompareExchange(&f->done, 0, 0) != 0;
}

void dropFetch(const FetchPtr& f)
{
  if (f)
    InterlockedExchange(&f->dropped, 1);
}

void fetchWorker()
{
  for (;;)
  {
    FetchPtr f;
    {
      std::lock_guard<std::mutex> lock(g_fetchMx);
      if (g_fetchJobs.empty() || g_stop)
      {
        --g_fetchWorkers;
        return;
      }
      f = g_fetchJobs.front();
      g_fetchJobs.pop_front();
    }
    if (!f->dropped && !g_stop && eleven::enabled())
    {
      const std::string id = f->dispatcher ? eleven::dispatcherVoice() : eleven::voiceFor(f->seed, f->male);
      f->words = eleven::speak(f->text, id);
    }
    InterlockedExchange(&f->done, 1);
  }
}

// Starts fetching a line's ElevenLabs speech; null when ElevenLabs is off (the Windows voice says it).
FetchPtr prefetch(const std::string& text, bool dispatcher, uint64_t seed = 0, bool male = false)
{
  if (g_stop || !eleven::enabled())
    return nullptr;
  FetchPtr f = std::make_shared<Fetch>();
  f->text = text;
  f->dispatcher = dispatcher;
  f->seed = seed;
  f->male = male;
  bool start = false;
  {
    std::lock_guard<std::mutex> lock(g_fetchMx);
    // A backlog (the network is down): the oldest jobs are given up, their lines get the Windows voice.
    while (g_fetchJobs.size() >= 8)
    {
      InterlockedExchange(&g_fetchJobs.front()->done, 1);
      g_fetchJobs.pop_front();
    }
    g_fetchJobs.push_back(f);
    if (g_fetchWorkers < kMaxFetchWorkers && g_fetchWorkers < int(g_fetchJobs.size()))
      ++g_fetchWorkers, start = true;
  }
  if (start && !runDetached([] { fetchWorker(); }))
  {
    std::lock_guard<std::mutex> lock(g_fetchMx);
    --g_fetchWorkers;
  }
  return f;
}

// On a play thread when the line's turn has come: its ElevenLabs words, waiting up to 2 s for them; empty when
// there were none (or not in time: the Windows voice then).
std::vector<float> awaitFetch(const FetchPtr& f)
{
  if (!f)
    return {};
  for (int waited = 0; !isDone(f) && !g_stop && waited < 2000; waited += 10)
    Sleep(10);
  if (!isDone(f))
  {
    dropFetch(f);
    return {};
  }
  return f->words;
}

std::string xmlEscape(const std::string& s)
{
  std::string out;
  for (char c : s)
  {
    if (c == '&')
      out += "&amp;";
    else if (c == '<')
      out += "&lt;";
    else if (c == '>')
      out += "&gt;";
    else
      out += c;
  }
  return out;
}

// A person talking in front of you: plain voice (no radio), their own pitch, quieter farther away.
std::vector<float> localWords(const std::vector<std::string>& clips);
void startPed(const PedLine& line)
{
  const float gain = line.gain * float(volume) / 100.f;
  const PedLine l = line;
  if (!runDetached([l, gain] {
        // ElevenLabs first (their own voice from your account, fetched when the line was queued), the Windows
        // voice when it can't.
        std::vector<float> words = l.localKey.empty()?awaitFetch(l.fetch):localWords({l.localKey});
        if (words.empty() && g_ttsFails < 3 && !g_stop)
        {
          const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
          words = SUCCEEDED(co) ? speak(l.xml, true) : std::vector<float>{};
          if (SUCCEEDED(co))
            CoUninitialize();
        }
        if (!words.empty() && !g_stop)
          play(toPcm(words, gain));
        InterlockedExchange(&g_pedBusy, 0);
      }))
    InterlockedExchange(&g_pedBusy, 0);
}

// Pre-rendered signed PCM, mono, 22050 Hz. Only called on the playback worker.
// Fail the entire sequence to normal speech on any missing or malformed part.
std::vector<float> localWords(const std::vector<std::string>& clips)
{
  if (clips.empty() || clips.size() > 6)
    return {};
  std::vector<float> out;
  const auto folder = core::dataDir() + L"PatrolDispatch\\";
  for (const auto& key : clips)
  {
    if (key.empty() || key.size() > 64 || key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos)
      return {};
    const std::wstring file = folder + std::wstring(key.begin(), key.end()) + L".pcm";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f)
      return {};
    const long bytes = std::fseek(f, 0, SEEK_END) ? -1 : std::ftell(f);
    if (bytes < 800 || bytes % 2 || bytes > 22 * kRate || out.size()+bytes/2 > size_t(24*kRate) ||
        std::fseek(f, 0, SEEK_SET))
    {
      std::fclose(f);
      return {};
    }
    std::vector<int16_t> buf(size_t(bytes) / 2);
    const size_t n = std::fread(buf.data(), sizeof(int16_t), buf.size(), f);
    std::fclose(f);
    if (n != buf.size())
      return {};
    if (!out.empty())
      silence(out, key.rfind("d_",0)==0 || key.rfind("rp_d_",0)==0 ? .035f : .103f);
    for (int16_t sample : buf)
      out.push_back(float(sample)/32768.f);
  }
  return out;
}

void startVoice(const std::string& text, const FetchPtr& fetch, const std::vector<std::string>& clips)
{
  const float gain = float(volume) / 100.f;
  const bool tts = voice;
  if (!runDetached([text, gain, tts, fetch, clips] {
        Rng rng;
        rng.s ^= GetTickCount();
        std::vector<float> s = keyUp(rng);
        std::vector<float> words;
        if (tts)
          words = clips.empty() ? awaitFetch(fetch) : localWords(clips);
        if (tts && words.empty() && g_ttsFails < 3 && !g_stop)
        {
          words = localWords({"desk_request"});
          if (words.empty())
            InterlockedIncrement(&g_ttsFails);
          else
            InterlockedExchange(&g_ttsFails, 0);
        }
        if (!words.empty())
        {
          // Slightly quicker delivery on urgent traffic, on the playback worker.
          if (!clips.empty() && (clips.front()=="adv_s" || clips.front()=="adv_p" || clips.front()=="desk_down") && words.size()>2){
            const double rate=clips.front()=="adv_s"?1.045:1.025;
            size_t out=0;
            while(true){
              const double pos=out*rate;
              const size_t i=size_t(pos);
              if(i+1>=words.size()) break;
              const float v=words[i]+float(pos-i)*(words[i+1]-words[i]);
              words[out++]=v;
            }
            words.resize(out);
          }
          radioFilter(words, rng);
          s.insert(s.end(), words.begin(), words.end());
        }
        const std::vector<float> tail = squelchTail(rng);
        s.insert(s.end(), tail.begin(), tail.end());
        const auto path = police_air::route();
        if (path != police_air::Route::Quiet)
        {
          const auto pcm = toPcm(s, gain);
          if (path == police_air::Route::Handheld ||
              (!police_air::broadcast(pcm) && police_air::route() != police_air::Route::Quiet))
            {airscope::reset();play(pcm,true);}
        }
        airscope::reset();
        InterlockedExchange(&g_voiceBusy, 0);
      }))
    InterlockedExchange(&g_voiceBusy, 0);
}

struct District
{
  const char* name;
  float x, y;
};
// Centres of the named districts in the GTA VI landmarks data (map.gtadb.org, CC BY 4.0).
const District kDistricts[] = {
    {"the Airport", -2578, -564},      {"Ambrosia", -2753, 4076},        {"Balsero", -2269, 536},
    {"Bayside", -416, 970},            {"Belville", -1300, 2833},        {"Buckskin", -3842, 717},
    {"Capri", -6799, 148},             {"Crosstown", -582, 1298},        {"the Decor District", -252, 2195},
    {"Downtown", -607, -156},          {"Emerald Springs", -4084, 2311}, {"Grayson", -5679, 6766},
    {"Hamlet", -2614, -3248},          {"Kelly County", -5268, 3844},    {"Key Lento", -2453, -5787},
    {"La Perle", -1047, 1344},         {"Leonard County", -1011, 3950},  {"Little Cuba", -1192, 76},
    {"Lummox County", -3194, 7006},    {"Mariana County", -4356, -3791}, {"Millport", -1041, 6498},
    {"Ocean Beach", 1746, 782},        {"Peacock Bay", -1162, -1836},    {"Peregrine Bay", -1593, -3547},
    {"Port Gellhorn", -6598, 3742},    {"Rockridge", -1259, 907},        {"Salton", -1521, -348},
    {"Shoreline", -171, 79},           {"Southside", -1831, -2139},      {"Southwind", -6376, -6394},
    {"Stockyard", -356, 1793},         {"Tequesta Retreat", -183, -1069}, {"Tequesta", -873, -1061},
    {"Vice-Dale County", 90, 209},     {"Waning Sands", -158, 4197},     {"Washington Beach", 1787, 1870},
    {"Washington Island", 1536, 2086}, {"Watson Bay", -4980, -3283},
};

const char* const kPhonetic[] = {"Adam", "Boy",  "Charles", "David",  "Edward", "Frank", "George", "Henry",
                                 "John", "King", "Lincoln", "Mary",   "Nora",   "Ocean", "Paul",   "Robert",
                                 "Sam",  "Tom",  "Union",   "Victor", "William"};

// What dispatch says to other units now and then (radio_chatter): the everyday traffic of a South Florida
// county, some serious, some only in Leonida. %s is a district away from you.
const char* const kChatter[] = {
    "Any unit in %s, report of a loud party. Caller is a neighbor.",
    "All units, be on the lookout for a dark sedan, last seen in %s, wanted in connection with a robbery.",
    "Any unit available, alarm activation at a business in %s. Keyholder is en route.",
    "Units in %s, traffic hazard reported, debris in the roadway.",
    "Any unit in %s, report of a suspicious vehicle parked for several hours.",
    "All units, missing juvenile, last seen in %s, wearing a red shirt.",
    "Any unit near %s, caller reports a man shouting at traffic.",
    "Units in %s, minor traffic collision, no injuries reported.",
    "All units, be advised, power outage reported in %s. Traffic signals are out.",
    "Any unit in %s, report of shoplifting, suspect has left the area on foot.",
    "Any unit in %s, caller reports an alligator in a backyard pool. Wildlife has been notified. Do not attempt to remove it yourselves.",
    "Units in %s, report of an iguana fell from a tree onto a parked car. Owner is requesting a report for insurance.",
    "Any unit in %s, a caller says a man is walking a goat on a leash down the middle of the road.",
    "All units, shots fired reported in %s. Multiple callers. Use caution, no further description at this time.",
    "Any unit in %s, armed robbery just occurred at a gas station. Suspect fled on foot with a black backpack.",
    "Units in %s, report of a male on a jet ski in a canal, wake is damaging docks. Marine unit is tied up.",
    "Any unit in %s, caller reports a golf cart driving on the shoulder of the highway. Occupants are not wearing shirts.",
    "All units, silver alert. Elderly male with memory problems, last seen leaving a care home in %s in a white minivan.",
    "Any unit in %s, noise complaint, rooster crowing since four a.m. Caller says this is the third week.",
    "Units in %s, report of a vehicle in a canal. Fire rescue is en route. Unknown if occupied.",
    "Any unit in %s, a caller reports her neighbor is grilling on a balcony and the smoke alarm will not stop.",
    "All units, be on the lookout for a stolen center console boat, white hull, twin outboards, last seen leaving a marina in %s.",
    "Any unit in %s, possible overdose in a parked car. Fire rescue is staging.",
    "Units in %s, report of a fight in a nightclub parking lot. Security is holding one party.",
    "Any unit in %s, caller reports a man selling coconuts in traffic at a red light. He is reportedly very aggressive about it.",
    "All units, hit and run in %s, gray pickup with front end damage, headed toward the causeway.",
    "Any unit in %s, report of a python in a laundry room. Caller is standing on the dryer.",
    "Units in %s, street flooding at the underpass. Several vehicles stalled. Advise traffic to use an alternate route.",
    "Any unit in %s, domestic disturbance, caller hung up. Callback went to voicemail.",
    "Any unit in %s, a caller says a flamingo lawn ornament was stolen from her yard. She would like it dusted for prints.",
    "All units, be advised, a cruise ship is unloading at the port. Expect heavy traffic and tourists on foot downtown.",
    "Units in %s, report of juveniles setting off fireworks on a rooftop.",
    "Any unit in %s, residential burglary alarm, rear door. No response from the homeowner.",
    "Any unit in %s, caller reports a manatee in distress near a boat ramp. Wildlife has been notified.",
    "Units in %s, suspicious person checking car door handles in a parking garage.",
    "All units, attempt to locate a white sports car racing on the expressway near %s, speeds over one hundred.",
    "Any unit in %s, a caller states a man in a cape is directing traffic. He is reportedly doing a good job.",
    "Units in %s, a tourist reports his rental scooter was stolen while he was in the ocean.",
    "Any unit in %s, caller says her ex is sitting outside in a car and will not leave. Restraining order on file.",
    "All units, heat advisory in effect. Check on anyone sleeping outside in %s.",
    "Any unit in %s, report of a vehicle on fire in a parking lot. Fire rescue is en route.",
    "Units in %s, a bar is refusing to let a patron leave until he pays his tab. Patron says the drinks were watered down.",
    "Any unit in %s, possible drowning at the beach. Lifeguards are on scene. Fire rescue is en route.",
    "All units, be on the lookout for a red motorcycle, no plate, fled from a traffic stop in %s.",
    "Any unit in %s, caller reports a raccoon has taken over a food truck. Owner is outside and very upset.",
    "Units in %s, two drivers fighting over a parking spot at the beach. One is holding a boogie board.",
    "Any unit in %s, report of a man fishing off the bridge with a cast net. Caller states he is catching nothing.",
    "Any unit in %s, a caller says someone is flying a drone outside her window. Third call tonight.",
    "All units, a gas leak reported in %s. Fire rescue is on scene. Avoid the area.",
    "Units in %s, check the welfare of a man sleeping on a bus bench for several hours.",
    "Any unit in %s, a vendor reports someone paid for a hot dog with a fake bill and then ate it in front of him.",
    "Any unit in %s, burglary to a vehicle. Window smashed, a laptop taken. Happened within the last ten minutes.",
    "All units, be advised, hurricane watch issued for the coast. Expect evacuations to start in %s if it upgrades.",
    "Units in %s, report of a male on a bicycle snatching purses. Last seen headed toward the boardwalk.",
    "Any unit in %s, caller reports her neighbor has been mowing the lawn at three in the morning.",
    "Any unit in %s, a wedding party is blocking the road for photos. Bride says she has a permit. She does not.",
    "Units in %s, armed subject barricaded inside a residence. SWAT has been notified. Set up a perimeter only.",
    "Any unit in %s, a caller says a parrot has been yelling for help for an hour. Callback states the parrot does this.",
    "All units, the stolen vehicle from earlier has been recovered in %s. Abandoned, no suspects.",
    "Any unit in %s, report of a strong-arm robbery at an ATM. Victim is a tourist, minor injuries.",
    "Units in %s, traffic light out at a major intersection. Request a unit to direct traffic until public works arrives.",
    "Any unit in %s, caller states a man is riding a horse through a drive-thru. The restaurant will not serve him.",
    "Any unit in %s, report of kids jumping off the drawbridge while it is opening.",
    "All units, be on the lookout for a gray van involved in catalytic converter thefts in %s.",
    "Any unit in %s, caller reports a small boat taking on water close to shore. Coast Guard has been notified.",
    "Units in %s, a man is refusing to get off a city bus. He says it is his bus now.",
    "Any unit in %s, report of a car on the sidewalk outside a nightclub. Driver is asleep at the wheel. Engine is running.",
    "All units, be advised, the expressway is shut down in both directions near %s for a crash with injuries.",
    "Any unit in %s, a caller says someone stole his entire boat trailer. The boat was still on it.",
    "Units in %s, two men arguing over a lottery ticket outside a convenience store.",
    "Any unit in %s, juvenile with a pellet gun reported in a park. Caller states it looks real. Use caution.",
    "Any unit in %s, report of a cat stuck in a palm tree. Fire rescue states the cat will come down on its own.",
    "All units, ten-four, radio check complete. Disregard the previous traffic.",
    "All units, a reminder, roll call for the next shift has been moved to the main station.",
};
}

void load(const core::Ini& ini)
{
  voice = ini.geti("radio_voice", 1) != 0;
  sounds = ini.geti("sounds", 1) != 0;
  chatter = ini.geti("radio_chatter", 1) != 0;
  {
    const std::string v = ini.get("ped_voices", "game");
    pedVoices = v == "windows" ? 1 : v == "off" || v == "0" ? 2 : 0;
  }
  volume = std::max(0, std::min(100, ini.geti("radio_volume", 80)));
  eleven::load(ini);
  const std::string saved = ini.get("callsign");
  if (!saved.empty())
    g_callsign = saved;
  if (g_callsign.empty())
    g_callsign = core::fmt("%d-%s-%d", core::randInt(1, 9),
                           kPhonetic[core::randInt(0, int(sizeof(kPhonetic) / sizeof(kPhonetic[0])) - 1)],
                           core::randInt(10, 39));
}

void save(core::Ini& ini)
{
  ini.seti("radio_voice", voice ? 1 : 0);
  ini.seti("sounds", sounds ? 1 : 0);
  ini.seti("radio_chatter", chatter ? 1 : 0);
  ini.set("ped_voices", pedVoices == 1 ? "windows" : pedVoices == 2 ? "off" : "game");
  ini.seti("radio_volume", volume);
  ini.set("callsign", g_callsign);
}

void resetVoice()
{
  InterlockedExchange(&g_ttsFails, 0);
}

void shutdown(bool)
{
  // Under the loader lock: never wait here. Running sounds stop within 10 ms; the threads keep the module
  // loaded until they are done.
  InterlockedExchange(&g_stop, 1);
  core::flushLog(true);
}

void drain()
{
  // Before a reload (not under the loader lock): stop sounds and let the threads finish.
  InterlockedExchange(&g_stop, 1);
  for (int waited = 0; g_workers > 0 && waited < 1500; waited += 5)
    Sleep(5);
  core::flushLog(true);
}

bool lineFree(){
 return !g_pedBusy&&!g_voiceBusy&&g_queue.empty()&&g_pedQueue.empty()&&
   core::now()>=std::max(g_gapUntil,g_quietUntil)&&!voice::transmitting();
}
std::string callerSpeech(const std::string& text,int mood,int style){
 const bool quiet=mood==3;
 const int base=style%3-1;
 std::string xml=style<3?"<voice optional=\"Name=Microsoft Zira Desktop\">":"<voice optional=\"Name=Microsoft Hazel Desktop\">";
 size_t from=0;
 int part=0;
 while(from<text.size()){
   auto end=text.find_first_of(".,?!",from);
   if(end==std::string::npos)end=text.size()-1;
   auto phrase=text.substr(from,end-from+1);
   const bool rush=part%2==0;
   int speed=quiet?(rush?-1:0):mood==2?(rush?4:2):mood==1?(rush?2:1):1;
   int pitch=base+(quiet?-1:mood==2?(rush?4:2):mood==1?(rush?2:1):0);
   if(phrase.back()=='?')++pitch;
   xml+="<rate absspeed=\""+std::to_string(speed)+"\"><pitch absmiddle=\""+std::to_string(pitch)+"\">"+xmlEscape(phrase)+"</pitch></rate>";
   if(end+1<text.size()&&mood&&part<3){
     int pause=quiet?280:mood==2?(rush?85:190):135;
     xml+="<silence msec=\""+std::to_string(pause)+"\"/>";
   }
   from=end+1;while(from<text.size()&&text[from]==' ')++from;
   ++part;
 }
 return xml+"</voice>";
}
void patchLine(const std::string& who,const std::string& text,bool officer,int mood,int style){
 if(!voice||pedVoices==2){hud::dialogue(who,officer?-1:1,text);return;}
 PedLine l{};
 l.text=text;l.who=who;l.at=core::now();l.mood=officer?-1:1;l.gain=.86f;l.male=officer;
 l.xml=core::fmt("<voice optional=\"Gender=%s\"><rate absspeed=\"1\"><pitch absmiddle=\"%d\">%s</pitch></rate></voice>",
    officer?"Male":"Female",officer?-3:3,xmlEscape(text).c_str());
 if(!officer){
   l.xml=callerSpeech(text,mood,style);
   l.gain=mood==3?.64f:mood==2?.91f:.84f;
 }
 g_pedQueue.push_back(l);
}
void pedSay(const Ped& p, const std::string& line, bool fallback)
{
  if (line.empty() || !game::exists(p))
    return;
  core::log("%s says: %s", game::ref(p).c_str(), line.c_str());
  // Said near you: a subtitle with their name and mood (officers in blue): shown when the voice starts (with no
  // voice, at once).
  const bool caption = game::distTo(p) < 40.f;
  const std::string who = caption ? (p==game::me()?std::string("YOU"):persona::name(p)) : std::string();
  const int mood = (p==game::me()||game::isCop(p)) ? -1 : persona::of(p).attitude;
  // Windows voices: always. Game voices: only when the game had no line for this (fallback).
  const float d = game::distTo(p);
  if (pedVoices == 2 || (pedVoices == 0 && !fallback) || d > 35.f)
  {
    if (caption)
      hud::dialogue(who, mood, line);
    return;
  }
  constexpr uint64_t kIsPedMale = 0x8B7745B99260A055ull;
  const bool male = !game::has(kIsPedMale) || PED::IS_PED_MALE(p) != FALSE;
  // Each person keeps their own pitch and pace.
  const uint64_t seed = core::mix64(p.a ^ core::mix64(p.b));
  const int pitch = int(seed % 13) - 6;   // -6 .. +6
  const int rate = int((seed >> 8) % 5) - 1; // -1 .. +3
  PedLine l;
  l.xml = core::fmt("<voice required=\"Gender=%s\"><rate absspeed=\"%d\"><pitch absmiddle=\"%d\">%s</pitch></rate></voice>",
                    male ? "Male" : "Female", rate, pitch, xmlEscape(line).c_str());
  l.gain = std::max(0.25f, 1.f - d / 40.f);
  l.text = line;
  l.seed = seed;
  l.male = male;
  // The same person saying the same thing again within 20 s: once is enough.
  const double now = core::now();
  const std::string key = core::fmt("%016llX:", (unsigned long long)seed) + line;
  for (const auto& r : g_recentSaid)
    if (r.first == key && now - r.second < 20.0)
      return;
  g_recentSaid.push_back({key, now});
  l.at = now;
  l.who = who;
  l.mood = mood;
  for(size_t i=0;i<sizeof(rp::citizens)/sizeof(*rp::citizens);++i)
    if(line==rp::citizens[i]) { l.localKey=std::string(male?"rp_m":"rp_f")+std::to_string(i); break; }
  if(l.localKey.empty()) l.fetch = prefetch(line, false, seed, male);
  if (g_pedQueue.size() >= 3)
    dropFetch(g_pedQueue.front().fetch), g_pedQueue.pop_front();
  g_pedQueue.push_back(l);
}

// Channel 1 uses short original takes. Keep the complete dispatch text on the radio card.
static std::vector<std::string> chOne(const std::string& line){
  using V=std::vector<std::string>;
  auto has=[&](const std::string& text){return line.find(text)!=std::string::npos;};
  auto districtKey=[&]()->std::string{
    for(const auto& district:kDistricts)
      if(has(std::string(" ")+district.name+".") || has(std::string(" ")+district.name+",") ||
         has(std::string(" ")+district.name+"!"))return rp::area(district.name);
    return has(" Leonida.")||has(" Leonida,")||has(" Leonida!")?"rp_d_leonida":"";
  };
  auto place=[&](const std::string& key)->V{
    auto location=districtKey();if(location.empty())return {};
    return {key,location};
  };
  if(has(", vehicle comes back registered to ")){
    V result={rp::unit(),has("registration Expired")?"ch1_reglate":has("registration Unregistered")?"ch1_regnone":"ch1_regok"};
    if(has("no insurance on file"))result.push_back("ch1_ins");
    result.push_back(has("reported stolen")?"ch1_stolen":"ch1_clean");return result;
  }
  if(has(" comes back ")&&(has("no wants")||has("active warrant"))){
    return {rp::unit(),has("no license on file")?"ch1_none":has("Suspended license")?"ch1_suspended":
      has("Expired license")?"ch1_expired":"ch1_valid",has("active warrant")?"ch1_warrant":has("prior arrests")?"ch1_prior":"ch1_clear"};
  }
  if(has(" in pursuit of ")||has("bound in ")&&has("suspect vehicle")){
    std::string area=districtKey(); if(area.empty())return {};
    V result;
    bool first=has(" in pursuit of ");
    if(first){
      result={rp::unit(),has("suspect on foot")?"ch1_foot":"ch1_veh"};
      for(const std::string age:{"late teens","20s","30s","40s","50s","60s"})
        if(has(" "+age+",") && (has("a female in ")||has("a male in ")))
          result.push_back(std::string(has("a female in ")?"ch1_female":"ch1_male")+(age=="late teens"?"lateteens":age));
    }
    for(const std::string dir:{"north-west","south-west","south-east","north-east","north","south","east","west"}){
      auto word=dir;word.erase(std::remove(word.begin(),word.end(),'-'),word.end());
      if(has("heading "+dir+" in ")||has("vehicle "+word+"bound in ")){
        result.push_back("ch1_"+word);result.push_back(area);return result;
      }
    }
    return {};
  }
  if(has("joining the pursuit"))for(int n=1;n<=4;++n)
    if(has(", "+std::to_string(n)+" unit"))return {"ch1_cover"+std::to_string(n)};
  if(has("last seen in ")&&(has("suspect lost,")||has("suspect out of sight,"))){
    auto result=place("ch1_lost");if(result.empty())return {};
    result.push_back(has("begin a search")?"ch1_search":"ch1_resume");return result;
  }
  if(has("officer needs assistance in "))return place("ch1_shots");
  if(has("SWAT is rolling to "))return place("ch1_swat");
  if(has("medic unit responding to "))return place("ch1_ems");
  if(has("tow truck en route to "))return place("ch1_tow");
  if(has("transport unit responding code three"))return place("ch1_transport");
  if(has("unit is deploying spikes"))return place("ch1_strips");
  if(has("have a roadblock up ahead"))return place("ch1_roadblock");
  if(has("suspect vehicle has slowed"))return place("ch1_slow");
  if(has("units back in service."))return {rp::unit(),"rp_d28"};
  if(has("Suspect in custody."))return {"rp_d27"};
  static const std::pair<const char*,const char*> match[]={
    {"suspect stopped. All units","halt"},{"no units available","nounits"},{"air one is en route","air"},
    {"All units, officer down!","down"},{"officer down, officer down!","down"},
    {"Medic unit on scene.","paramedics"},{"patient resuscitated","stable"},{"SWAT on scene.","team"},
    {" booked at ","book"},{"ten seven, end of watch","off"},{"no transport available","notransport"},
    {"unit on scene will transport","transporthere"},{"Transport unit en route to county jail","jail"},
    {"no tow available","notow"},{"tow is clear","towed"},{"traffic is held","traffic"},{"traffic is moving again","reopen"},
    {"spikes deployed at","stripsout"},{"spikes were effective","rims"},{"requesting PIT","pitrequest"},
    {"negative on the PIT","pitno"},{"PIT is authorized","pityes"},{"PIT successful","pitok"}};
  for(const auto& pair:match)if(has(pair.first))return {std::string("ch1_")+pair.second};
  return {};
}
void say(const std::string& spoken, bool force)
{
  const std::string unit = callsignSpoken();
  const bool home = unit == "9 Henry 21";
  std::string clip;
  if (spoken == unit + ", radio check, loud and clear.")
    clip = home ? "check" : "check_any";
  else if (spoken == "Copy " + unit + ", show you en route.")
    clip = home ? "copy2" : "copy2_any";
  else if (spoken == "Copy " + unit + ", show you en route, code three.")
    clip = home ? "copy3" : "copy3_any";
  else if (spoken == "Copy " + unit + ", code four, back in service.") clip = "clear";
  else if (spoken == "Copy, call reassigned.") clip = "decline";
  else if (spoken == unit + ", disregard, that call is closed.") clip = "cancel";
  else if (spoken == "Copy " + unit + ", ten six.") clip = "busy";
  else if (spoken == "Copy " + unit + ", ten eight, back in service.") clip = "available";
  else if (spoken == "Copy " + unit + ", one in custody.") clip = "singlecustody";
  else if (spoken == "Backup unit on scene.") clip = "arrived";
  else if (spoken.rfind("Copy " + unit + ", on scene at ",0)==0) clip = "onscene";
  else if (home && spoken.find(", copy " + unit + ", ten eight, in service in ")!=std::string::npos) clip = "service";
  else
    for (const auto& line : kUpdateAudio)
      if (spoken == line.first) { clip = line.second; break; }
  std::vector<std::string> clips;
  // Preserve the full incident text on the radio card. Vary the spoken acknowledgement.
  static bool flip[34]={};
  int take=-1;
  if(clip=="busy")take=0;
  if(clip=="available")take=1;
  if(clip=="decline")take=2;
  if(clip=="clear")take=4;
  if(clip=="copy2"||clip=="copy2_any")take=6;
  if(clip=="copy3"||clip=="copy3_any")take=8;
  if(clip=="onscene")take=10;
  if(clip=="arrived")take=12;
  if(clip=="singlecustody")take=27;
  if(clip=="check"||clip=="check_any")take=29;
  if(take>=0){
    if(take==6||take==8||take==10||take==29) clips.push_back(rp::unit());
    if(take>=2 && take<=12){flip[take]=!flip[take];if(!flip[take])++take;}
    clips.push_back(rp::key(take));
  } else if (!clip.empty()) clips.push_back(clip);
  if(clips.empty()) clips=chOne(spoken);
  sayClips(spoken, std::move(clips), force);
}

void sayClips(const std::string& spoken, std::vector<std::string> clips, bool force, bool county)
{
  // Not twice: a line already waiting, or said in the last 30 s, isn't said (or shown) again (unless it's an answer
  // to something you just did: force).
  const double now = core::now();
  while (!g_recentSaid.empty() && now - g_recentSaid.front().second > 60.0)
    g_recentSaid.pop_front();
  if (std::any_of(g_queue.begin(), g_queue.end(), [&](const Transmission& t){ return t.text == spoken; }))
    return;
  if (!force)
    for (const auto& r : g_recentSaid)
      if (r.first == spoken && now - r.second < 30.0)
        return;
  g_recentSaid.push_back({spoken, now});
  core::log("radio: %s", spoken.c_str());
  // On the radio card as the voice starts (typed as it comes in); with no voice, at once.
  if (!voice && !sounds)
  {
    hud::radio(county ? "COUNTY INFO" : "DISPATCH", spoken);
    return;
  }
  bool urgentCall=clips.size()>=4 && clips[1].rfind("i_",0)==0 && clips[3]=="code3";
  bool safety=!clips.empty()&&clips[0]=="adv_s";
  if(g_queue.size()>=4){
    size_t i=0;
    for(;i<g_queue.size();++i){
      const auto& q=g_queue[i].clips;
      if(q.empty()||(q[0]!="adv_p"&&q[0]!="adv_s"&&!(q.size()>=4&&q[1].rfind("i_",0)==0)))break;
    }
    if(i==g_queue.size()){if(!urgentCall&&!safety)return;--i;}
    dropFetch(g_queueFetch[i]);g_queue.erase(g_queue.begin()+i);g_queueAt.erase(g_queueAt.begin()+i);g_queueFetch.erase(g_queueFetch.begin()+i);
  }
  if(clips.empty()){
    static const std::pair<const char*,const char*> recorded[]={
      {"All units, the subject is a known flight risk.","u_6"},
      {"All units, robbery suspects are armed and dangerous.","u_7"},
      {"EMS has been dispatched to the victim. Find that car.","u_8"},
      {"The organizer says all badge numbers were retired in May.","u_9"},
      {"No removal permit was issued for this block.","u_10"},
      {"The clinic has a driver waiting for a location.","u_11"},
      {"All valid passes today are digital.","u_12"},
      {"The company owner denies sending a crew.","u_13"},
      {"The passenger has a photograph of the bag's repair patch.","u_14"},
      {"Family says the missing hearing aid may explain the silence.","u_15"},
      {"The subject has a sibling with the same first initial.","u_16"},
      {"A friend is trying to arrange a ride.","u_17"},
      {"The station has the lens serial numbers on file.","u_18"},
      {"Utility control reports an unscheduled emergency repair nearby.","u_19"},
      {"The supervisor can verify a staff ID by phone.","u_20"},
      {"A witness is uncertain whether the object was a weapon.","u_21"},
      {"The venue suspended its valet service last week.","u_22"},
      {"The shelter registered several people under a family name.","u_23"},
      {"The permit office reports a second complaint this hour.","u_24"},
      {"The sheriff requests confirmation before pickup.","u_25"},
      {"The clinic says the original drop point moved this afternoon.","u_26"},
      {"The witness has withdrawn to a safer location.","u_27"},
      {"A second motorist has since reported tire damage.","u_28"},
      {"The account holder denies extending the rental.","u_29"},
      {"The caller followed at a distance for three blocks.","u_30"},
      {"The guard has a clear photo of the vehicle.","u_31"},
      {"The witness is waiting at a location agreed with dispatch.","u_32"},
      {"The lot confirms that both original keys are accounted for.","u_33"},
      {"The vehicle missed two green signals before moving off.","u_34"},
      {"The attendant recorded the full plate.","u_35"},
      {"Staff report the driver was slurring their words.","u_36"},
      {"The dealer may have submitted a renewal late.","u_37"},
      {"The customer is reporting from another city.","u_38"},
      {"The medical crew has cleared the entrance.","u_39"},
      {"The caller saved footage of the last two incidents.","u_40"},
      {"The road crew reports the driver ignored verbal warnings.","u_41"},
      {"The salesperson was left behind with the customer paperwork.","u_42"},
      {"The driver left the meter running during the argument.","u_43"},
      {"The caller reports the performer tried to walk away twice.","u_44"},
      {"The parcel was signed for at a different address.","u_45"},
      {"The original fight ended before this call was made.","u_46"},
      {"The caller says the two people know each other.","u_47"},
      {"The vehicle owner is still on the line with dispatch.","u_48"},
      {"A witness reports the phone was dropped during the struggle.","u_49"},
      {"A teammate has called for medical help.","u_50"},
      {"There was an earlier noise complaint on the same block.","u_51"},
      {"The coordinator is moving the rest of the line away.","u_52"},
      {"The organizer says there was a scoring error.","u_53"},
      {"The host has asked both families to leave.","u_54"},
      {"A site manager is available to identify the crews.","u_55"},
      {"Staff are directing other guests away.","u_56"},
      {"One crew reported the same equipment missing yesterday.","u_57"},
      {"Only one tow company received an official request.","u_58"},
      {"The original complainant is waiting away from the group.","u_59"},
      {"The permit office confirms duplicate paperwork.","u_60"},
      {"Witnesses say the drivers slowed down to line up again.","u_61"},
      {"A caller reports that other traffic is braking sharply.","u_62"},
      {"The organizer has asked the rest of the convoy to stop.","u_63"},
      {"The dispatcher has the times of both pickups.","u_64"},
      {"The crew reports a near miss at the lane shift.","u_65"},
      {"The officer's last transmission cut out mid-sentence.","u_66"},
      {"A transit supervisor is keeping passengers clear.","u_67"},
      {"The court desk is checking the escort roster.","u_68"},
      {"A nearby unit confirms hearing a struggle over the radio.","u_69"},
      {"The other driver left before the assault began.","u_70"},
      {"The transport crew is waiting for confirmation the scene is safe.","u_71"},
      {"We hear traffic in the background. No second voice on the line.","u_72"},
      {"Caller has doorbell video and is available by phone.","u_73"},
      {"Family confirms the driver has been on the road for three hours.","u_74"},
      {"Records has two matching names. Verify the date of birth.","u_75"},
      {"Witness says the second driver is bleeding from the lip.","u_76"},
      {"Loss prevention has a camera angle on the initial contact.","u_77"},
      {"Registration may be one digit off. Confirm before proceeding.","u_78"},
      {"The reporting driver has pulled over and will give a statement.","u_79"},
      {"Staff report one person fell and hit the pavement.","u_80"},
      {"Officer is still transmitting. Subject is resisting on foot.","u_81"},
      {"Last caller reports a near miss with a pedestrian.","u_82"},
      {"Utility control confirms they do not collect cash at the door.","u_83"},
      {"The courier confirms two customers were sent the same pickup code.","cw_u01"},
      {"A coworker says the porter left after taking a difficult phone call.","cw_u02"},
      {"The maintenance foreman has no crew assigned to this block.","cw_u03"},
      {"The owner can identify a photograph behind the license.","cw_u04"},
      {"A second renter just called about the same apartment.","cw_u05"},
      {"Fire prevention says the door must stay clear during business hours.","cw_u06"},
      {"The promoter says the only paid security team is inside.","cw_u07"},
      {"Staff have moved patients away from the entrance. No injuries reported.","cw_u08"},
      {"The owner just confirmed a cleaning appointment for tomorrow morning.","cw_u09"},
      {"Animal services has a matching dog. They need the handler's name.","cw_u10"},
      {"The bus has moved away. The subject was last seen on foot.","cw_u11"},
      {"A volunteer spotted two people carrying it toward the road.","cw_u12"},
      {"Another driver saw metal fragments come off on a turn.","cw_u13"},
      {"The caller says the driver briefly sat up and kept going.","cw_u14"},
      {"The first caller is unsure which of two vehicles left the trail.","cw_u15"},
      {"Dispatch has two different vehicle colors for the same registration.","cw_u16"},
      {"The witness now says the driver may have picked up a passenger.","cw_u17"},
      {"The crew has a partial plate and a dash camera recording.","cw_u18"},
      {"The owner says the driver had permission to use it until noon.","cw_u19"},
      {"The courier confirms the keys were taken during a delivery.","cw_u20"},
      {"The last caller also noticed the rear lights cutting in and out.","cw_u21"},
      {"Staff can identify the driver and are available for a statement.","cw_u22"},
      {"A witness has supplied a direction of travel. Check for a matching vehicle.","cw_u23"},
      {"The finance company confirms a recent payment is still being processed.","cw_u24"},
      {"The caller says the argument started over access to a locked room.","cw_u25"},
      {"Both animals have been secured by a neighbor.","cw_u26"},
      {"A bystander says a second person was watching the exchange.","cw_u27"},
      {"A supervisor reports that the worker's radio was knocked away.","cw_u28"},
      {"The original patient is with another witness and is conscious.","cw_u29"},
      {"Staff say the dispute began when a family was moved to another line.","cw_u30"},
      {"The vendor says a customer threw the first punch and another joined in.","cw_u31"},
      {"A coach is asking for help separating the groups.","cw_u32"},
      {"The site supervisor is available to identify the workers involved.","cw_u33"},
      {"A caller reports both drivers accelerated as a pedestrian stepped back.","cw_u34"},
      {"The recovery driver reports one vehicle crossed onto the shoulder.","cw_u35"},
      {"The second officer is outside with the occupants. The first still needs help.","cw_u36"},
      {"Dispatch confirms an active warrant on the person being detained.","cw_u37"},
      {"The officer reports the crowd has moved away. One subject is still fighting.","cw_u38"},
      {"Copy that. I'll keep the channel clear for you.","rp_d0"},
      {"All right, I've got you back in service.","rp_d1"},
      {"Ten four. I'll find another unit for that one.","rp_d2"},
      {"Understood. I'll pass it on to the next car.","rp_d3"},
      {"Copy. You're clear of that call.","rp_d4"},
      {"All right, that's closed out. Thanks for the update.","rp_d5"},
      {"Copy, you're on your way. Let me know when you get there.","rp_d6"},
      {"Got it. I'll show you responding.","rp_d7"},
      {"Copy, code three. I'll keep the air clear.","rp_d8"},
      {"Ten four. You're responding code three.","rp_d9"},
      {"Copy, I have you on scene.","rp_d10"},
      {"Got you there. Let me know if you need another car.","rp_d11"},
      {"Your cover unit just pulled up.","rp_d12"},
      {"Second car's there with you now.","rp_d13"},
      {"Just checking in. How are you doing on that stop?","rp_d14"},
      {"Everything all right over there? Give me a status when you can.","rp_d15"},
      {"Copy, you're okay. I'll let you finish up.","rp_d16"},
      {"Ten four. I'll stay on the air if you need me.","rp_d17"},
      {"Someone's trying to flag you down. Looks like they need directions.","rp_d18"},
      {"There's a caller nearby with some found property. Can you take a look?","rp_d19"},
      {"Copy. I'll close that out as a public assist.","rp_d20"},
      {"Got it. I'll log the property for the front desk.","rp_d21"},
      {"I've got you on a traffic stop in","rp_d22"},
      {"Copy, traffic stop in","rp_d23"},
      {"Another car's headed your way. Code two,","rp_d24"},
      {"Copy. I'm sending a second unit, code three,","rp_d25"},
      {"You're clear. No calls holding for you right now.","rp_d26"},
      {"One in custody. Copy that.","rp_d27"},
      {"Your cover units are clear. I'll put them back in service.","rp_d28"},
      {"Go ahead. I read you loud and clear.","rp_d29"},
      {"Copy. You're still on that traffic stop.","rp_d30"},
      {"You're tied up. I'll hold the next call.","rp_d31"},
      {"Checking the notes now. Stand by.","rp_d32"},
      {"Nothing else from the caller yet. I'll let you know if that changes.","rp_d33"},
      {"Ambrosia.","rp_d_ambrosia"},
      {"Balsero.","rp_d_balsero"},
      {"Bayside.","rp_d_bayside"},
      {"Belville.","rp_d_belville"},
      {"Buckskin.","rp_d_buckskin"},
      {"Capri.","rp_d_capri"},
      {"Crosstown.","rp_d_crosstown"},
      {"Downtown.","rp_d_downtown"},
      {"Emerald Springs.","rp_d_emerald_springs"},
      {"Grayson.","rp_d_grayson"},
      {"Hamlet.","rp_d_hamlet"},
      {"Kelly County.","rp_d_kelly_county"},
      {"Key Lento.","rp_d_key_lento"},
      {"La Perle.","rp_d_la_perle"},
      {"Leonard County.","rp_d_leonard_county"},
      {"Leonida.","rp_d_leonida"},
      {"Little Cuba.","rp_d_little_cuba"},
      {"Lummox County.","rp_d_lummox_county"},
      {"Mariana County.","rp_d_mariana_county"},
      {"Millport.","rp_d_millport"},
      {"Ocean Beach.","rp_d_ocean_beach"},
      {"Peacock Bay.","rp_d_peacock_bay"},
      {"Peregrine Bay.","rp_d_peregrine_bay"},
      {"Port Gellhorn.","rp_d_port_gellhorn"},
      {"Rockridge.","rp_d_rockridge"},
      {"Salton.","rp_d_salton"},
      {"Shoreline.","rp_d_shoreline"},
      {"Southside.","rp_d_southside"},
      {"Southwind.","rp_d_southwind"},
      {"Stockyard.","rp_d_stockyard"},
      {"Tequesta Retreat.","rp_d_tequesta_retreat"},
      {"Tequesta.","rp_d_tequesta"},
      {"The Airport.","rp_d_the_airport"},
      {"The Decor District.","rp_d_the_decor_district"},
      {"Vice Dale County.","rp_d_vice_dale_county"},
      {"Waning Sands.","rp_d_waning_sands"},
      {"Washington Beach.","rp_d_washington_beach"},
      {"Washington Island.","rp_d_washington_island"},
      {"Watson Bay.","rp_d_watson_bay"},
      {"Check your screen for the full update.","desk_info"},
      {"Possible match to an earlier incident. Verify identification.","desk_case"},
      {"Copy. All units, an officer needs assistance. Can you take that?","desk_unit"},
      {"Copy. Help is on the way.","desk_roll"},
      {"Officer down. All units stand by.","desk_down"},
      {"Copy. Sending you another officer to ride with you.","desk_ride"},
      {"Nine one one. Where do you need help?","desk_more6"},
      {"Only speak if it's safe. Can you stay on the line?","desk_more7"},
      {"Stay with me. Are you somewhere safe?","desk_more8"},
      {"Keep your distance. Are you safe there?","desk_more9"},
      {"Okay, thank you. Can you stay on the line?","desk_more10"},
      {"Can you tell me what happened?","desk_more11"},
      {"Confirm your location for the responding unit.","desk_location"},
      {"Copy. An update is on your screen.","desk_request"},
    };
    for(auto& entry:recorded)if(spoken==entry.first){clips.push_back(entry.second);break;}
    if(clips.empty()){
      auto has=[&](const char* t){return spoken.find(t)!=std::string::npos;};
      clips.push_back(has("Possible match to an earlier incident")?"desk_case":
       has("can you take that?")?"desk_unit":has(" is responding.")?"desk_roll":
       has("officer down")?"desk_down":has("ride with you")?"desk_ride":"desk_info");
    }
  }
  const bool local = !clips.empty();
  if(clips.size()>=4 && clips[1].rfind("i_",0)==0) {
    bool urgent=false;float distance=0;std::string areaName;
    callouts::status(&lastCallName,&distance,&areaName,&urgent);
    lastCall={spoken,clips,false};lastOfferAt=now;
  }
  if(urgentCall||safety){
    if(urgentCall)clips.insert(clips.begin(),"adv_p");
    g_queue.push_front({"PRIORITY / "+spoken,std::move(clips),county});
    g_queueAt.push_front(now);
    g_queueFetch.push_front(voice && !local ? prefetch(spoken,true):nullptr);
    return;
  }
  g_queue.push_back({spoken, std::move(clips), county});
  g_queueAt.push_back(now);
  g_queueFetch.push_back(voice && !local ? prefetch(spoken, true) : nullptr);
}

void chirp()
{
  g_quietUntil = std::max(g_quietUntil, core::now() + 0.45);
  if (!sounds || g_sfxThreads >= 3)
    return;
  const float gain = float(volume) / 100.f;
  InterlockedIncrement(&g_sfxThreads);
  if (!runDetached([gain] {
        Rng rng;
        std::vector<float> s = keyUp(rng);
        play(toPcm(s, gain * 0.8f));
        InterlockedDecrement(&g_sfxThreads);
      }))
    InterlockedDecrement(&g_sfxThreads);
}

void sfx(Sfx kind)
{
  if (kind == Sfx::Alert)
    g_quietUntil = std::max(g_quietUntil, core::now() + 1.3);
  if (!sounds || g_sfxThreads >= 3)
    return;
  const float gain = float(volume) / 100.f;
  InterlockedIncrement(&g_sfxThreads);
  if (!runDetached([kind, gain] {
        std::vector<float> s;
        switch (kind)
        {
        case Sfx::Move:
          tone(s, 1900.f, 0.018f, 0.10f);
          break;
        case Sfx::Select:
          tone(s, 1000.f, 0.03f, 0.16f);
          tone(s, 1500.f, 0.04f, 0.16f);
          break;
        case Sfx::Back:
          tone(s, 1500.f, 0.03f, 0.14f);
          tone(s, 1000.f, 0.04f, 0.14f);
          break;
        case Sfx::Open:
          tone(s, 1200.f, 0.035f, 0.15f);
          tone(s, 1800.f, 0.05f, 0.15f);
          break;
        case Sfx::Close:
          tone(s, 1800.f, 0.035f, 0.13f);
          tone(s, 1200.f, 0.05f, 0.13f);
          break;
        case Sfx::Alert:
          for (int i = 0; i < 3; ++i)
          {
            tone(s, 880.f, 0.09f, 0.22f);
            tone(s, 1320.f, 0.09f, 0.22f);
          }
          break;
        }
        play(toPcm(s, gain));
        InterlockedDecrement(&g_sfxThreads);
      }))
    InterlockedDecrement(&g_sfxThreads);
}

void tick(double now)
{
  core::flushLog();
  // A single check-in tells the player the new channel is live, even if
  // dispatch is between offers. Real calls and PTT always take priority.
  static bool tuned = false;
  static double nextCheck = 0;
  const bool onChannel = police_air::route() == police_air::Route::Station;
  if (onChannel && !tuned && now >= nextCheck && duty::on() && voice && !voice::transmitting() &&
      !g_voiceBusy && !g_pedBusy && g_queue.empty() && !callouts::pending() && !callouts::active())
  {
    say(core::fmt("%s, radio check, loud and clear.", callsignSpoken().c_str()), true);
    nextCheck = now + 60.0;
  }
  tuned = onChannel;
  for (size_t i = 0; i < g_later.size();)
  {
    if (now >= g_later[i].at)
    {
      std::function<void()> fn = std::move(g_later[i].fn);
      g_later.erase(g_later.begin() + long(i));
      fn(); // may add more
      continue;
    }
    ++i;
  }
  // One voice at a time: the radio and the people around you (your partner, suspects) take turns, the line queued
  // first going first, and none starts until the last has finished (and a breath after it).
  const bool talking = g_pedBusy != 0 || g_voiceBusy != 0;
  if (g_wasTalking && !talking)
  {
    g_gapUntil = now + core::randFloat(.31f,.49f);
    police_air::title("Standing by");
  }
  g_wasTalking = talking;
  // You're on push to talk: the channel is yours (nothing plays over you, nor into your microphone).
  if (voice::transmitting())
    g_gapUntil = std::max(g_gapUntil, now + 0.8);
  // Lines that waited too long are stale: dispatch after 20 s, a person after 8 s.
  while (!g_queue.empty() && now - g_queueAt.front() > 20.0)
    dropFetch(g_queueFetch.front()), g_queue.pop_front(), g_queueAt.pop_front(), g_queueFetch.pop_front();
  while (!g_pedQueue.empty() && now - g_pedQueue.front().at > 8.0)
    dropFetch(g_pedQueue.front().fetch), g_pedQueue.pop_front();
  if (talking || now < g_gapUntil)
    return;
  const bool radioReady = !g_queue.empty() && now >= g_quietUntil;
  const bool pedReady = !g_pedQueue.empty();
  if (!radioReady && !pedReady)
    return;
  const bool radioFirst = radioReady && (!pedReady || g_queueAt.front() <= g_pedQueue.front().at);
  if (radioFirst)
  {
    if (InterlockedCompareExchange(&g_voiceBusy, 1, 0) != 0)
      return;
    const auto line = std::move(g_queue.front());
    const std::string& text = line.text;
    const FetchPtr fetch = g_queueFetch.front();
    g_queue.pop_front();
    g_queueAt.pop_front();
    g_queueFetch.pop_front();
    g_wasTalking = true;
    const bool officer=!line.clips.empty()&&(line.clips[0].rfind("adv_m",0)==0||line.clips[0].rfind("adv_f",0)==0);
    hud::radio(officer?"BACKUP":line.county ? "COUNTY INFO" : "DISPATCH", text);
    if (!(officer && pedVoices==2) && (voice || sounds) && police_air::route() != police_air::Route::Quiet)
    {
      const bool isCall = line.clips.size() >= 4 && (line.clips[1].rfind("i_",0)==0 || line.clips[0]=="adv_p");
      police_air::title(line.county ? "County information" : isCall ? "Incoming call" : "Live dispatch");
      startVoice(text, fetch, line.clips);
    }
    else
      dropFetch(fetch), InterlockedExchange(&g_voiceBusy, 0);
  }
  else if (InterlockedCompareExchange(&g_pedBusy, 1, 0) == 0)
  {
    const PedLine line = g_pedQueue.front();
    g_pedQueue.pop_front();
    g_wasTalking = true;
    if (!line.who.empty())
      hud::dialogue(line.who, line.mood, line.text); // the subtitle as the voice starts
    startPed(line);
  }
}

void chatterTick(double now, bool onDuty, bool busy)
{
  if (g_nextChatter == 0)
    g_nextChatter = now + core::randFloat(60.f, 120.f);
  if (now < g_nextChatter)
    return;
  g_nextChatter = now + core::randFloat(60.f, 150.f);
  if (!onDuty || busy || !chatter || !voice || !g_queue.empty() || !g_pedQueue.empty() || g_pedBusy || g_voiceBusy || contacts::stoppedCount()>0 || contacts::custodyCount()>0 || pursuit::active() || voice::transmitting())
    return;
  const Vector3 here = game::pos(game::me());
  // Somewhere else in the county, not where you stand.
  const Vector3 elsewhere = game::vec(here.x + core::randFloat(-2500.f, 2500.f), here.y + core::randFloat(-2500.f, 2500.f), 0.f);
  // Not one of the last 30 lines.
  static std::vector<int> s_recent;
  const int count = int(sizeof(kChatter) / sizeof(kChatter[0]));
  int pick = core::randInt(0, count - 1);
  for (int tries = 0; tries < 20 && std::find(s_recent.begin(), s_recent.end(), pick) != s_recent.end(); ++tries)
    pick = core::randInt(0, count - 1);
  s_recent.push_back(pick);
  if (int(s_recent.size()) > std::min(30, count / 2))
    s_recent.erase(s_recent.begin());
  // A call for someone else is given to another unit by its callsign ("3 Mary 14, Ocean Beach, report of..."),
  // so "any unit" never sounds like it's meant for you. "All units" lines (lookouts, advisories) stay as they are.
  static const char* roster[]={"3 Adam 14","6 Mary 12","2 Lincoln 30","5 David 16","8 George 20","4 Paul 28","7 Baker 19","1 Charlie 22"};
  std::vector<std::string> clips;
  const std::string region=district(elsewhere);
  int car=core::randInt(0,7);
  auto otherUnit=[&]()->std::string{
    if(callsignSpoken()==roster[car])car=(car+1)%8;
    int id=car;car=(car+1)%8;
    clips.push_back("ch1_car"+std::to_string(id));return roster[id];
  };
  std::string line=kChatter[pick],id="ch1_c"+std::to_string(pick);
  const std::pair<const char*,int> prefixes[]={{"Any unit available, ",0},{"Any unit in %s, ",1},{"Any unit near %s, ",1},{"Units in %s, ",2}};
  bool first=false;
  for(auto p:prefixes) if(line.rfind(p.first,0)==0){
    std::string who=otherUnit();if(p.second==2)who+=" and "+otherUnit();
    first=p.second>0;
    line=who+", "+(first?std::string("%s, "):std::string())+line.substr(strlen(p.first));break;
  }
  if(first)clips.push_back(rp::area(region));
  clips.push_back(id);
  if(!first && line.find("%s")!=std::string::npos){
    clips.push_back(rp::area(region));
    switch(pick){case 1:case 2:case 5:case 8:case 13:case 17:case 25:case 35:case 48:case 52:case 58:case 67: clips.push_back(id+"b");break;default:break;}
  }
  sayClips(core::fmt(line.c_str(),region.c_str()),std::move(clips),false,true);
}

std::string district(Vector3 at)
{
  const District* best = nullptr;
  float bestD = 1700.f;
  for (const District& d : kDistricts)
  {
    const float dx = d.x - at.x, dy = d.y - at.y;
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < bestD)
      bestD = dist, best = &d;
  }
  return best ? best->name : "Leonida";
}

const char* headingWord(float h)
{
  // Game headings turn anticlockwise from north: 90 is west.
  static const char* const k[] = {"north", "north-west", "west", "south-west",
                                  "south", "south-east", "east", "north-east"};
  if (!std::isfinite(h))
    h = 0.f;
  h = std::fmod(h, 360.f);
  if (h < 0)
    h += 360.f;
  return k[int((h + 22.5f) / 45.f) % 8];
}

const char* directionWord(Vector3 from, Vector3 to)
{
  static const char* const k[] = {"north", "north-east", "east", "south-east",
                                  "south", "south-west", "west", "north-west"};
  float deg = std::atan2(to.x - from.x, to.y - from.y) * 57.29578f;
  if (deg < 0)
    deg += 360.f;
  return k[int((deg + 22.5f) / 45.f) % 8];
}

std::string callsign()
{
  return g_callsign;
}

std::string callsignSpoken()
{
  std::string s = g_callsign;
  for (char& c : s)
    if (c == '-')
      c = ' ';
  return s;
}

std::string describe(const Ped& p, int age)
{
  constexpr uint64_t kIsPedMale = 0x8B7745B99260A055ull;
  const bool knowSex = game::has(kIsPedMale);
  const bool male = knowSex && PED::IS_PED_MALE(p) != FALSE;
  const int decade = std::max(2, std::min(6, age / 10));
  const char* teen = age < 20 ? "late teens" : nullptr;
  if (!knowSex)
    return teen ? core::fmt("a person in their %s", teen) : core::fmt("a person in their %d0s", decade);
  if (teen)
    return core::fmt("a %s in %s %s", male ? "male" : "female", male ? "his" : "her", teen);
  return core::fmt("a %s in %s %d0s", male ? "male" : "female", male ? "his" : "her", decade);
}

void later(double seconds, std::function<void()> fn)
{
  g_later.push_back({core::now() + seconds, std::move(fn)});
}

void replayDispatch(){
  std::string name,where;float distance=0;bool urgent=false;
  int state=callouts::status(&name,&distance,&where,&urgent);
  if(!state) {
    if(contacts::stoppedCount()>0)rp::send(30,true);
    else if(callouts::busy())rp::send(31,true);
    else rp::send(26,true);
    return;
  }
  std::string summary=core::fmt("%s | %s | %.0f m | %s",name.c_str(),where.c_str(),distance,urgent?"Code 3":"Code 2");
  ui::toast("Dispatch notes",{summary},8.0);
  if(!lastCall.text.empty() && lastCallName==name && core::now()-lastOfferAt<1800.0){
    auto clip=lastCall.clips;
    sayClips(lastCall.text,clip,true);
  } else sayClips(summary,{rp::unit(),state==1?"rp_offer":state==2?"rp_way":"rp_here",rp::area(where),urgent?"rp_priority":"rp_routine"},true);
}
void clearLater()
{
  lastCall={};lastCallName.clear();
  g_later.clear();
}
}
