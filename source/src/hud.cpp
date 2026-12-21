namespace callouts {int offerSeconds();}
#include "air_scope.h"
// LPDFR's on-screen pieces outside the menu: the status bar along the top, radio transmissions on a handheld-radio
// card, conversations as subtitles, notification cards and the Leonida driver license a person hands you.
// Everything slides and fades in and out, and text types itself out as it's said.
#include "hud.h"

#include "police.h"
#include "ui.h"

#include <cctype>
#include <cmath>
#include <deque>

namespace voice {std::string pushKey();}
namespace patrolStyle {
extern int mode,brightness;void sheen(float,float,float,float,double,float,float);
void load();
double phase(double);
uint32_t glass(double,double);
uint32_t accent(double,double);
void bloom(float,float,float,float,double,int);
}
namespace duty {
 extern bool officerHUD,vehicleHUD,plateHUD;
 int experience();
 void officerStats(std::string&,std::string&,float&,int&,int&,int&,int&);
}
namespace radar {bool metricDisplay();Vehicle scanAhead(const Vehicle&);}
namespace duty {extern bool lightHUD;}
namespace extras {bool panelPage();void lightReadout(std::string&,std::string&,std::string&,bool&);}
namespace lightbar {bool panelReady();int responseStage(const Vehicle&);}
namespace contacts {std::string scanRecord(const Vehicle&,const Ped&,std::string&);}
namespace pursuit {bool telemetry(float&,float&,bool&);}
namespace patrolStyle {extern bool overlay;}
namespace hud
{
namespace
{
// ---- Helpers ----
float aspect() // window height over width
{
  static float s_aspect = 9.f / 16.f;
  static double s_next = 0;
  const double now = core::now();
  if (now >= s_next)
  {
    s_next = now + 2.0;
    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg)
      GetWindowThreadProcessId(fg, &pid);
    RECT r{};
    if (fg && pid == GetCurrentProcessId() && GetClientRect(fg, &r) && r.right > 0 && r.bottom > 0)
      s_aspect = float(r.bottom) / float(r.right);
  }
  return s_aspect;
}

float tw(const std::string& s, float size, int font = 0)
{
  const float w = font == 0 ? getTextWidth(s.c_str(), size) : 0.f;
  return w > 0.f ? w : float(s.size()) * size * (font == 2 ? 0.27f : 0.31f);
}

uint32_t fade(uint32_t c, float a)
{
  a = std::max(0.f, std::min(1.f, a));
  const uint32_t al = uint32_t(float(c & 0xFF) * a);
  return al == 0 ? 0 : (c & 0xFFFFFF00u) | al;
}

float ease(float t) // ease-out cubic, 0..1
{
  t = std::max(0.f, std::min(1.f, t));
  return 1.f - (1.f - t) * (1.f - t) * (1.f - t);
}

void text(const std::string& s, float x, float y, float size, uint32_t c, int align = 0, int font = 0)
{
  if (!(c & 0xFF) || s.empty())
    return;
  if (font)
    drawTextFont(s.c_str(), x, y, size, c, align, font);
  else
    drawText(s.c_str(), x, y, size, c, align);
}

// The first `n` characters of a text (whole UTF-8 characters).
std::string firstChars(const std::string& s, size_t n)
{
  size_t i = 0, count = 0;
  while (i < s.size() && count < n)
  {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    ++count;
  }
  return s.substr(0, std::min(i, s.size()));
}

// Words into lines no wider than `width` at `size`.
std::vector<std::string> wrap(const std::string& s, float size, float width, int font = 0)
{
  std::vector<std::string> out;
  std::string line, word;
  auto flush = [&] {
    if (word.empty())
      return;
    const std::string trial = line.empty() ? word : line + " " + word;
    if (!line.empty() && tw(trial, size, font) > width)
    {
      out.push_back(line);
      line = word;
    }
    else
      line = trial;
    word.clear();
  };
  for (char c : s)
  {
    if (c == ' ')
      flush();
    else
      word += c;
  }
  flush();
  if (!line.empty())
    out.push_back(line);
  return out;
}

void poly(std::initializer_list<float> xy, uint32_t c)
{
  if (!(c & 0xFF))
    return;
  std::vector<float> v(xy);
  drawPoly(v.data(), int(v.size() / 2), c);
}

void circle(float cx, float cy, float rh, uint32_t c, int n = 20)
{
  if (!(c & 0xFF))
    return;
  float pts[64 * 2];
  const float rw = rh * aspect();
  for (int i = 0; i < n; ++i)
  {
    const float a = 6.2831853f * float(i) / float(n);
    pts[i * 2] = cx + std::cos(a) * rw;
    pts[i * 2 + 1] = cy + std::sin(a) * rh;
  }
  drawPoly(pts, n, c);
}

// A rectangle with rounded corners (r as a fraction of the window's height).
void rounded(float x, float y, float w, float h, float r, uint32_t c)
{
  if (!(c & 0xFF))
    return;
  const float rw = std::min(r * aspect(), w * 0.5f), rh = std::min(r, h * 0.5f);
  float pts[20 * 2];
  const float cx[4] = {x + w - rw, x + rw, x + rw, x + w - rw}, cy[4] = {y + rh, y + rh, y + h - rh, y + h - rh};
  for (int i = 0; i < 20; ++i)
  {
    const int k = i / 5;
    const float a = 1.5707963f * float(k) + 1.5707963f * float(i % 5) / 4.f;
    pts[i * 2] = cx[k] + std::cos(a) * rw;
    pts[i * 2 + 1] = cy[k] - std::sin(a) * rh;
  }
  drawPoly(pts, 20, c);
}

void vgrad(float x, float y, float w, float h, uint32_t top, uint32_t bottom, int steps = 8)
{
  auto ch = [](uint32_t c, int s) { return int((c >> s) & 0xFF); };
  for (int i = 0; i < steps; ++i)
  {
    const float t = float(i) / float(std::max(1, steps - 1));
    uint32_t c = 0;
    for (int s : {24, 16, 8, 0})
      c |= uint32_t(int(float(ch(top, s)) + (float(ch(bottom, s)) - float(ch(top, s))) * t) & 0xFF) << s;
    drawRect(x, y + h * float(i) / float(steps), w, h / float(steps) + 0.0006f, c);
  }
}

uint32_t spectrum(double a){
 auto ch=[](double t){return uint32_t(161.+94.*std::cos(t));};
 return (ch(a)<<24)|(ch(a-2.0943951)<<16)|(ch(a+2.0943951)<<8)|255u;
}
void crest(float cx,float cy,float h,double wave){
 const float ax=aspect(),w=h*ax;
 const uint32_t left=spectrum(wave),right=spectrum(wave+1.9);
 const float intensity=patrolStyle::brightness*.01f;
 circle(cx,cy,h*.72f,fade(left,.10f*intensity),16);
 circle(cx,cy,h*.57f,fade(right,.19f*intensity),16);
 auto half=[&](float scale,uint32_t col){
   const float a=w*scale,b=h*std::abs(scale);
   const float shape[]={cx,cy-.5f*b,cx+.45f*a,cy-.34f*b,cx+.39f*a,cy+.14f*b,cx+.26f*a,cy+.32f*b,cx,cy+.51f*b};
   float pts[10];for(int i=0;i<5;i++){int j=scale>0?i:4-i;pts[2*i]=shape[2*j];pts[2*i+1]=shape[2*j+1];}
   drawPoly(pts,5,col);
 };
 half(1,left);half(-1,right);half(.84f,0x0A1228FF);half(-.84f,0x0A1228FF);
 const float sy=cy-h*.036f;
 for(int i=0;i<5;i++){
   float a=i*1.25663706f-1.57079633f;
   float tri[]={cx+w*.115f*std::cos(a-.62832f),sy+h*.115f*std::sin(a-.62832f),
                cx+w*.287f*std::cos(a),sy+h*.287f*std::sin(a),
                cx+w*.115f*std::cos(a+.62832f),sy+h*.115f*std::sin(a+.62832f)};
   drawPoly(tri,3,0xF1FBFFFF);
 }
 circle(cx,sy,h*.118f,0xF1FBFFFF,10);
 circle(cx,sy,h*.058f,right,8);
 poly({cx-w*.15f,cy+h*.225f,cx+w*.15f,cy+h*.225f,cx,cy+h*.35f},left);
}

// ---- Status bar ----
struct BarState
{
  State last = State::Patrol;
  double changedAt = -10.0;
  std::string lastHint;
  double hintAt = -10.0;
};
BarState g_bar;

const char* stateName(State s)
{
  switch (s)
  {
  case State::Patrol: return "ON DUTY";
  case State::Dispatch: return "DISPATCH";
  case State::EnRoute: return "EN ROUTE";
  case State::OnScene: return "ON SCENE";
  case State::Pursuit: return "PURSUIT";
  case State::Busy: return "10-6";
  case State::TrafficStop: return "10-11";
  case State::Custody: return "10-15";
  }
  return "";
}

uint32_t stateColor(State s)
{
  switch (s)
  {
  case State::Patrol: return 0x2FBF71FF;
  case State::Dispatch: return 0xFFB020FF;
  case State::EnRoute: return 0x3D7BFFFF;
  case State::OnScene: return 0xFF4B4BFF;
  case State::Pursuit: return 0xFF2D2DFF;
  case State::Busy: return 0x8A96A8FF;
  case State::TrafficStop: return 0xFFB020FF;
  case State::Custody: return 0xB07CFFFF;
  }
  return 0xFFFFFFFF;
}

// ---- Radio transmissions ----
struct Transmission
{
  std::string from, text;
  double at;
};
std::deque<Transmission> g_radio;
constexpr float kRadioCps = 55.f;

// ---- Conversation ----
struct Line
{
  std::string speaker, line, you;
  std::vector<std::string> notes;
  int mood = 0;
  double at = -100.0;
};
Line g_line;
constexpr float kTalkCps = 48.f;

// ---- Push to talk ----
struct Ptt
{
  std::string to;
  int level = 0;
  double seen = -100.0, since = -100.0; // last frame it was held, when it started
  std::string heard;
  bool understood = false;
  double heardAt = -100.0;
  float levels[16] = {};
};
Ptt g_ptt;

// ---- Notifications ----
struct Note
{
  std::string text;
  double at;
};
std::deque<Note> g_notes;

// ---- License plate ----
PlateCard g_plate;
double g_plateAt = -100.0, g_plateFor = 0.0;

// ---- ID card ----
IdCard g_card;
double g_cardAt = -100.0, g_cardFor = 0.0;
float g_dialogueTop = 1.f; // the subtitle's top edge last frame (1: none showing)
struct Dock{
 const wchar_t* key;
 const char* label;
 float x,y,w,h;
 bool moved=false;
 void move(float u,float v){
   x=std::clamp(u,.007f,.993f-w);
   y=std::clamp(v,.068f,.984f-h);
   moved=true;
 }
};

Dock defaults[]={{L"Dispatch","DISPATCH",.012f,.085f,.265f,.345f},
 {L"Officer","OFFICER",.012f,.438f,.216f,.163f},
 {L"Car","VEHICLE",.750f,.757f,.235f,.180f},
 {L"Lights","POLICE LIGHTS",.750f,.638f,.235f,.110f}};
Dock docks[]={defaults[0],defaults[1],defaults[2],defaults[3]};
void loadDocks(){
 static bool done=false;if(done)return;done=true;
 auto file=core::dataDir()+L"PatrolStyle.ini";
 for(auto& p:docks){
   auto read=[&](const wchar_t* axis){return GetPrivateProfileIntW(p.key,axis,10001,file.c_str());};
   auto x=read(L"X"),y=read(L"Y");
   if(x<=10000&&y<=10000)p.move(x*.0001f,y*.0001f);
 }
}
float radioBottom=.085f;
float g_radioX = 0.012f;   // the radio cards' left edge: beside the police menu while it's open

// ===================================================================================================================
// Same wall-clock phase and saved palette as the M and F4 menus.
struct RadioGlass {
  double now, wave;
  explicit RadioGlass(double t):now(t) {
    patrolStyle::load();
    wave=patrolStyle::phase(t);
  }
  uint32_t color(double u) const {
    return patrolStyle::mode==0 ? patrolStyle::glass(wave,u) : patrolStyle::accent(now,u*.6);
  }
  void band(float x,float y,float w,float h,float opacity,int steps) const {
    for(int j=0;j<steps;j++)
      drawRect(x+w*j/steps,y,w/steps+.00008f,h,fade(color(double(j)/(steps-1)),opacity));
  }
};
void drawRadio(double now)
{
  while (!g_radio.empty())
  {
    const Transmission& t = g_radio.front();
    if(g_radio.size()==1 && airscope::progress.load())break;
    const double life = double(t.text.size()) / kRadioCps + 5.5;
    if (now - t.at > life)
      g_radio.pop_front();
    else
      break;
  }
  // The police menu covers the left edge (x .015-.287): the cards slide over beside it while it's open.
  const float wantX = ui::isOpen() ? std::max(.300f,docks[0].x) : docks[0].x;
  g_radioX += (wantX - g_radioX) * 0.2f;
  if (std::fabs(wantX - g_radioX) < 0.001f)
    g_radioX = wantX;
  radioBottom=callouts::pending()?.124f:.085f;
  if(g_radio.empty())return;
  const RadioGlass glow(now);
  const unsigned cursor=airscope::progress.load();
  const float w=.265f;
  float y=std::max(radioBottom,docks[0].y);
  for(auto it=g_radio.rbegin();it!=g_radio.rend();++it){
    auto& t=*it;
    const bool top=it==g_radio.rbegin(),live=top && cursor!=0;
    const float age=float(now-t.at);
    if(live)t.at=std::max(t.at,now-double(t.text.size())/kRadioCps-3.0);
    const float life=float(t.text.size())/kRadioCps+5.5f;
    const float a=std::clamp(std::min(ease(age/.2f),live?1.f:(life-age)*2.f),0.f,1.f)*(top?1.f:.76f);
    if(a<.01f)continue;
    const float x=g_radioX-.028f*(1.f-ease(age/.2f));
    const float size=top?.016f:.014f,lh=top?.021f:.018f;
    const auto lines=wrap(t.text,size,w-.025f,3);
    const float header=top?.038f:.026f;
    const float h=header+lh*float(lines.size())+(top?.051f:.009f);
    if(y+h>(docks[0].moved?.984f:.83f))break;
    rounded(x+.002f,y+.004f,w,h,.010f,fade(0x00000070,a));
    rounded(x,y,w,h,.010f,fade(0x090B15CF,a));
    patrolStyle::sheen(x,y,w,h,now,aspect(),a);
    if(top){
      patrolStyle::bloom(x,y-.006f,w,.054f,glow.wave,int(31*a));
      glow.band(x+.005f,y+.001f,w-.010f,.0018f,a,24);
      for(int i=0;i<4;++i){
        float bh=.005f+i*.0035f;
        drawRect(x+.011f+i*.0035f,y+.025f-bh,.0022f,bh,fade(glow.color(i*.25),a));
      }
      text("CHANNEL 01",x+.029f,y+.012f,.013f,fade(0xD7E8FFFF,a),0,3);
      text(t.from,x+.103f,y+.010f,.016f,fade(0xFFFFFFFF,a),0,2);
      rounded(x+w-.054f,y+.009f,.044f,.019f,.008f,fade(live?0x12403EFF:0x232839FF,a));
      circle(x+w-.046f,y+.0185f,.003f,fade(live?0x5FFFD3FF:0x98A8C2FF,a));
      text(live?"LIVE":"TEXT",x+w-.028f,y+.012f,.012f,fade(live?0x98FFE4FF:0xCCD4E3FF,a),1,2);
    }else{
      text(t.from,x+.012f,y+.006f,.0125f,fade(0xBCD6FFFF,a),0,2);
      text("PREVIOUS",x+w-.012f,y+.006f,.0115f,fade(0xAFB7CEFF,a),2,3);
    }
    float ty=y+header;
    for(auto& line:lines){
      text(line,x+.012f,ty,size,fade(0xF2F5FFFF,a),0,3);
      ty+=lh;
    }
    if(top){
      float wy=y+h-.025f;
      const float width=w-.069f;
      patrolStyle::bloom(x+.009f,wy-.022f,width,.044f,glow.wave,int((live?29:12)*a));
      drawRect(x+.012f,wy,width,.0009f,fade(0xE3DBFF40,a));
      if(live)for(unsigned j=0;j<airscope::count;++j){
        const float level=airscope::level(cursor,j);
        if(level<.006f)continue;
        const float bh=.001f+.032f*level;
        drawRect(x+.012f+j*width/airscope::count,wy-bh*.5f,width*.62f/airscope::count,bh,
                 fade(glow.color(j/35.),a));
      }
      text(live?core::fmt("%02d:%02d",int(cursor/3000),int(cursor/50%60)):"--:--",x+w-.012f,wy-.007f,.013f,fade(0xDEDFFFFF,a),2,3);
    }
    y+=h+.007f;radioBottom=y;
  }

}

void drawDialogue(double now)
{
  g_dialogueTop = 1.f;
  if (g_line.at < 0.0)
    return;
  const float age = float(now - g_line.at);
  const float typeTime = float(g_line.line.size()) / kTalkCps;
  const float life = typeTime + 4.5f + 0.8f * float(g_line.notes.size());
  if (age > life)
    return;
  const float a = std::min(ease(age / 0.2f), std::min(1.f, (life - age) / 0.45f));
  const float w = 0.46f, size = 0.0195f, lineH = 0.026f;
  const std::vector<std::string> lines = wrap(g_line.line, size, w - 0.04f);
  const float youH = g_line.you.empty() ? 0.f : 0.024f;
  const float h = 0.012f + youH + 0.026f + lineH * float(lines.size()) + 0.018f * float(g_line.notes.size()) + 0.010f;
  const float x = 0.5f - w * 0.5f;
  const float y = 0.865f - h - (1.f - ease(age / 0.25f)) * 0.02f;
  g_dialogueTop = 0.865f - h;
  const uint32_t moodColor = g_line.mood == 2 ? 0xFF5A4BFF : g_line.mood == 1 ? 0xFFC43DFF : g_line.mood < 0 ? 0x6FA8FFFF : 0x4BE38AFF;
  const char* moodTag = g_line.mood == 2 ? "HOSTILE" : g_line.mood == 1 ? "NERVOUS" : g_line.mood < 0 ? "OFFICER" : "CALM";
  drawRect(x + 0.003f, y + 0.005f, w, h, fade(0x00000060, a));
  vgrad(x, y, w, h, fade(0x0E1628E8, a), fade(0x060A14E8, a), 6);
  drawRect(x, y, 0.0035f, h, fade(moodColor, a));
  drawRect(x, y, w, 0.0012f, fade(0xFFFFFF1C, a));
  float ty = y + 0.008f;
  if (!g_line.you.empty())
  {
    text("YOU", x + 0.016f, ty + 0.002f, 0.0115f, fade(0x6FA8FFFF, a), 0, 2);
    text("\xE2\x80\x9C" + g_line.you + "\xE2\x80\x9D", x + 0.040f, ty, 0.0148f, fade(0xA9B6C8FF, a), 0, 4);
    ty += youH;
  }
  circle(x + 0.020f, ty + 0.010f, 0.0045f, fade(moodColor, a));
  text(g_line.speaker, x + 0.030f, ty, 0.0195f, fade(moodColor, a), 0, 2);
  const float nameW = tw(g_line.speaker, 0.0195f, 2);
  const float tagW = tw(moodTag, 0.0105f) + 0.010f;
  rounded(x + 0.036f + nameW, ty + 0.003f, tagW, 0.016f, 0.004f, fade((moodColor & 0xFFFFFF00u) | 0x40u, a));
  text(moodTag, x + 0.036f + nameW + tagW * 0.5f, ty + 0.0045f, 0.0105f, fade(moodColor, a), 1);
  ty += 0.026f;
  const size_t shown = size_t(std::max(0.f, age) * kTalkCps);
  size_t used = 0;
  for (const std::string& l : lines)
  {
    if (used >= shown)
      break;
    text(firstChars(l, shown - used), x + 0.020f, ty, size, fade(0xFFFFFFFF, a));
    used += l.size() + 1;
    ty += lineH;
  }
  if (age >= typeTime)
    for (const std::string& n : g_line.notes)
    {
      text(n, x + 0.020f, ty, 0.0145f, fade(0xFFC43DFF, a));
      ty += 0.018f;
    }
}

void drawPtt(double now)
{
  const bool held = now - g_ptt.seen < 0.15;
  const bool processing = !held && now - g_ptt.seen < 1.2 && g_ptt.heardAt < g_ptt.seen;
  const bool result = !held && now - g_ptt.heardAt < 2.6 && g_ptt.heardAt >= g_ptt.seen - 0.2;
  if (!held && !processing && !result)
    return;
  const float in = held ? ease(float(now - g_ptt.since) / 0.18f) : 1.f;
  const float a = result ? std::min(1.f, float(2.6 - (now - g_ptt.heardAt)) / 0.4f) : in;
  const bool radioMode = g_ptt.to.empty();
  const uint32_t accent = radioMode ? 0xFF4B4BFF : 0x3D7BFFFF;
  const float w = 0.26f, h = 0.050f, x = 0.5f - w * 0.5f, y = 0.098f - (1.f - in) * 0.01f;
  rounded(x + 0.003f, y + 0.005f, w, h, h * 0.5f, fade(0x00000070, a));
  rounded(x, y, w, h, h * 0.5f, fade(0x0A1224F0, a));
  rounded(x + 0.002f, y + 0.002f, w - 0.004f, h * 0.45f, h * 0.45f, fade(0xFFFFFF0C, a));
  // The mic in a disc: it pulses with your voice while you hold the button.
  const float cx = x + h * 0.5f * aspect() + 0.006f, cy = y + h * 0.5f;
  const float lvl = float(g_ptt.level) / 100.f;
  if (held)
    circle(cx, cy, h * 0.42f + 0.010f * lvl, fade((accent & 0xFFFFFF00u) | 0x40u, a));
  circle(cx, cy, h * 0.36f, fade(result ? (g_ptt.understood ? 0x2FBF71FF : 0xFF4B4BFF) : accent, a));
  const uint32_t ink = fade(0x0A1224FF, a);
  if (result)
  {
    if (g_ptt.understood)
    {
      drawLine(cx - 0.006f * aspect() * 1.8f, cy, cx - 0.0015f, cy + 0.006f, 0.0035f, ink);
      drawLine(cx - 0.0015f, cy + 0.006f, cx + 0.008f * aspect() * 1.8f, cy - 0.007f, 0.0035f, ink);
    }
    else
    {
      drawLine(cx - 0.0045f, cy - 0.007f, cx + 0.0045f, cy + 0.007f, 0.0035f, ink);
      drawLine(cx + 0.0045f, cy - 0.007f, cx - 0.0045f, cy + 0.007f, 0.0035f, ink);
    }
  }
  else
  {
    rounded(cx - 0.0042f * aspect() * 1.7f, cy - 0.011f, 0.0084f * aspect() * 1.7f, 0.014f, 0.006f, ink);
    drawLine(cx - 0.006f * aspect() * 1.7f, cy + 0.003f, cx - 0.006f * aspect() * 1.7f, cy + 0.006f, 0.0018f, ink);
    drawLine(cx + 0.006f * aspect() * 1.7f, cy + 0.003f, cx + 0.006f * aspect() * 1.7f, cy + 0.006f, 0.0018f, ink);
    drawLine(cx - 0.006f * aspect() * 1.7f, cy + 0.006f, cx + 0.006f * aspect() * 1.7f, cy + 0.006f, 0.0018f, ink);
    drawLine(cx, cy + 0.006f, cx, cy + 0.011f, 0.0018f, ink);
  }
  // What's happening.
  const float tx = cx + h * 0.42f * aspect() + 0.010f;
  std::string top, bottom;
  uint32_t topColor = 0xFFFFFFFF;
  if (result)
  {
    top = g_ptt.understood ? "HEARD" : "DIDN'T CATCH THAT";
    topColor = g_ptt.understood ? 0x4BE38AFF : 0xFF6A5AFF;
    bottom = g_ptt.understood ? "\xE2\x80\x9C" + g_ptt.heard + "\xE2\x80\x9D" : "Hold the button and say it again";
  }
  else if (processing)
  {
    const int dots = int(now * 4.0) % 4;
    top = "PROCESSING" + std::string(size_t(dots), '.');
    bottom = radioMode ? "CH 1  \xC2\xB7  DISPATCH" : "Talking to " + g_ptt.to;
  }
  else
  {
    top = radioMode ? "TRANSMITTING" : "TALKING TO " + g_ptt.to;
    for (char& c : top)
      c = char(std::toupper(static_cast<unsigned char>(c)));
    topColor = radioMode ? 0xFF8A80FF : 0xA9C8FFFF;
    bottom = radioMode ? "CH 1  \xC2\xB7  DISPATCH  \xC2\xB7  speak now" : "Speak now: ask, order or just talk";
  }
  const float barsW = 0.050f;
  std::string b2 = bottom;
  const float room2 = w - (tx - x) - barsW - 0.018f;
  if (tw(b2, 0.0128f) > room2)
  {
    // Shortened on whole characters (quotes, "Ã‚Â·" and accents are more than one byte).
    while (!b2.empty() && tw(b2 + "...", 0.0128f) > room2)
    {
      size_t n = b2.size() - 1;
      while (n > 0 && (static_cast<unsigned char>(b2[n]) & 0xC0) == 0x80)
        --n;
      b2.erase(n);
    }
    b2 += "...";
  }
  text(top, tx, y + 0.008f, 0.0155f, fade(topColor, a), 0, 2);
  text(b2, tx, y + 0.027f, 0.0128f, fade(0xB8C4D6FF, a), 0, 3);
  // The level meter: your microphone, live.
  const float bx = x + w - barsW - 0.016f, by = y + h * 0.5f;
  for (int i = 0; i < 12; ++i)
  {
    float target = 0.f;
    if (held)
      target = lvl * (0.55f + 0.45f * std::sin(float(now) * 17.f + float(i) * 1.3f)) + 0.05f;
    g_ptt.levels[i] += (target - g_ptt.levels[i]) * 0.35f;
    const float bh = 0.002f + 0.022f * std::max(0.f, g_ptt.levels[i]);
    drawRect(bx + float(i) * 0.0042f, by - bh * 0.5f, 0.0026f, bh, fade(held ? accent : 0x5B6478FF, a));
  }
}

void drawNotes(double now)
{
  constexpr double kLife = 5.5;
  while (!g_notes.empty() && now - g_notes.front().at > kLife)
    g_notes.pop_front();
  while (g_notes.size() > 4)
    g_notes.pop_front();
  const float w = 0.235f, size = 0.0148f, lineH = 0.0195f;
  float y = patrolStyle::overlay&&duty::on()?.122f:.085f;
  for (auto it = g_notes.rbegin(); it != g_notes.rend(); ++it)
  {
    const float age = float(now - it->at);
    const float in = ease(age / 0.25f), a = std::min(in, std::min(1.f, float(kLife - age) / 0.5f));
    const std::vector<std::string> lines = wrap(it->text, size, w - 0.03f);
    const float h = lineH * float(lines.size()) + 0.014f;
    const float x = 0.988f - w + (1.f - in) * 0.06f;
    drawRect(x + 0.003f, y + 0.004f, w, h, fade(0x00000060, a));
    drawRect(x, y, w, h, fade(0x0B1220EA, a));
    drawRect(x, y, 0.0028f, h, fade(0x3D7BFFFF, a));
    circle(x + 0.011f, y + 0.007f + lineH * 0.5f, 0.0028f, fade(0x3D7BFFFF, a));
    float ly = y + 0.007f;
    for (const std::string& l : lines)
    {
      text(l, x + 0.019f, ly, size, fade(0xFFFFFFFF, a));
      ly += lineH;
    }
    y += h + 0.006f;
  }
}

void drawPlate(double now)
{
  const float age = float(now - g_plateAt);
  if (age < 0.f || age > float(g_plateFor))
    return;
  const float in = ease(age / 0.35f), a = std::min(in * 1.2f, std::min(1.f, (float(g_plateFor) - age) / 0.5f));
  // 12 x 6 inches on this screen; below the ID card when both show.
  const float w = 0.235f, H = w / (2.f * aspect());
  const bool idShowing = now - g_cardAt < g_cardFor;
  const float x = 0.725f + (1.f - in) * 0.30f, y = idShowing ? 0.64f : 0.36f;
  rounded(x + 0.004f, y + 0.007f, w, H, 0.010f, fade(0x00000070, a));
  rounded(x, y, w, H, 0.010f, fade(0x9AA3ADFF, a)); // the stamped rim
  rounded(x + 0.003f, y + 0.004f, w - 0.006f, H - 0.008f, 0.008f, fade(0xF7F8F4FF, a));
  // a sunset wash behind the middle, as Leonida's plates have
  for (int i = 0; i < 10; ++i)
  {
    const float t = float(i) / 9.f;
    const uint32_t c = t < 0.5f ? 0xFFD9A8FF : 0xFFE9C8FF;
    drawRect(x + 0.012f, y + H * 0.28f + float(i) * H * 0.045f, w - 0.024f, H * 0.045f, fade((c & 0xFFFFFF00u) | uint32_t(60 - 5 * i), a));
  }
  // bolt holes
  for (float bx : {x + 0.030f, x + w - 0.030f})
    circle(bx, y + H * 0.12f, 0.0035f, fade(0x8A939CFF, a));
  // top: LEONIDA; bottom: the county and the motto
  text("LEONIDA", x + w * 0.5f, y + H * 0.06f, H * 0.20f, fade(0x0B6B45FF, a), 1, 2);
  text(g_plate.county, x + w * 0.5f, y + H * 0.79f, H * 0.11f, fade(0x0B6B45FF, a), 1, 2);
  text("THE VICE STATE", x + 0.016f, y + H * 0.205f, H * 0.068f, fade(0xD9692AFF, a), 0, 3);
  // the characters, split by the orange sun
  const std::string t = g_plate.text;
  const size_t space = t.find(' ');
  const std::string left = space == std::string::npos ? t : t.substr(0, space);
  const std::string right = space == std::string::npos ? std::string() : t.substr(space + 1);
  const float cs = H * 0.44f, cy = y + H * 0.30f;
  text(left, x + w * 0.5f - 0.016f, cy, cs, fade(0x0B4F33FF, a), 2, 1);
  circle(x + w * 0.5f, cy + cs * 0.52f, H * 0.075f, fade(0xF08A24FF, a));
  poly({x + w * 0.5f - 0.0015f, cy + cs * 0.52f - H * 0.075f, x + w * 0.5f + 0.004f, cy + cs * 0.52f - H * 0.13f,
        x + w * 0.5f + 0.0045f, cy + cs * 0.52f - H * 0.075f},
       fade(0x2E8B3CFF, a)); // a leaf on the sun
  text(right, x + w * 0.5f + 0.016f, cy, cs, fade(0x0B4F33FF, a), 0, 1);
  // the registration sticker, top right
  const float sw = 0.034f, sh = H * 0.22f, sx = x + w - sw - 0.012f, sy = y + H * 0.05f;
  const uint32_t sticker = g_plate.expired ? 0xC8342BFF : (g_plate.year % 2 ? 0x2F6FD6FF : 0x2FA05AFF);
  rounded(sx, sy, sw, sh, 0.003f, fade(sticker, a));
  text(g_plate.month, sx + sw * 0.5f, sy + sh * 0.08f, sh * 0.40f, fade(0xFFFFFFFF, a), 1, 2);
  text(core::fmt("%02d", g_plate.year % 100), sx + sw * 0.5f, sy + sh * 0.48f, sh * 0.44f, fade(0xFFFFFFFF, a), 1, 2);
  // a sheen across the plate
  const float sweep = float(std::fmod(now, 3.2) / 3.2);
  const float shx = x - 0.05f + sweep * (w + 0.10f);
  for (int i = 0; i < 5; ++i)
  {
    const float bx = shx + float(i) * 0.004f;
    const float l = std::max(x + 0.004f, bx), r = std::min(x + w - 0.004f, bx + 0.004f);
    if (r > l)
      drawRect(l, y + 0.005f, r - l, H - 0.010f, fade(0xFFFFFF22, a));
  }
}

void drawCard(double now)
{
  const float age = float(now - g_cardAt);
  if (age < 0.f || age > float(g_cardFor))
    return;
  const float in = ease(age / 0.35f), a = std::min(in * 1.2f, std::min(1.f, (float(g_cardFor) - age) / 0.5f));
  // A card's shape (85.6 x 54 mm) on this screen.
  const float w = 0.275f;
  const float H = std::min(0.36f, w / (1.586f * aspect()));
  const float x = 0.70f + (1.f - in) * 0.30f, y = 0.30f;
  const bool idOnly = g_card.cls == "ID";
  // shadow and card
  rounded(x + 0.004f, y + 0.007f, w, H, 0.012f, fade(0x00000070, a));
  rounded(x, y, w, H, 0.012f, fade(0xE3EFF4FF, a));
  // a faint wave pattern across the card
  for (int i = 0; i < 9; ++i)
  {
    const float yy = y + 0.07f + float(i) * 0.03f;
    if (yy > y + H - 0.01f)
      break;
    for (int s = 0; s < 22; ++s)
    {
      const float xx = x + 0.008f + float(s) * (w - 0.016f) / 22.f;
      const float o = std::sin(float(s) * 0.7f + float(i)) * 0.004f;
      drawRect(xx, yy + o, (w - 0.016f) / 22.f + 0.001f, 0.0012f, fade(0x9CC6D640, a));
    }
  }
  // header band: a sunset over the water, a palm, LEONIDA
  const float hh = 0.058f;
  vgrad(x, y + 0.006f, w, hh - 0.006f, fade(0x0F6E8CFF, a), fade(0x0A4A6EFF, a), 6);
  rounded(x, y, w, 0.016f, 0.012f, fade(0x0F6E8CFF, a));
  circle(x + 0.034f, y + 0.040f, 0.022f, fade(0xFF9A3CFF, a));
  for (int i = 0; i < 4; ++i)
    drawRect(x + 0.016f, y + 0.038f + float(i) * 0.0045f, 0.036f, 0.0018f, fade(0x0B5578FF, a));
  // palm: a trunk and fronds
  const float px = x + 0.056f, py = y + hh;
  poly({px, py, px + 0.002f, py, px + 0.007f, py - 0.040f, px + 0.005f, py - 0.040f}, fade(0x0B3A2EFF, a));
  const float tx = px + 0.006f, tyy = py - 0.040f;
  poly({tx, tyy, tx - 0.018f, tyy + 0.010f, tx - 0.016f, tyy + 0.004f}, fade(0x0B3A2EFF, a));
  poly({tx, tyy, tx + 0.018f, tyy + 0.010f, tx + 0.016f, tyy + 0.004f}, fade(0x0B3A2EFF, a));
  poly({tx, tyy, tx - 0.012f, tyy - 0.008f, tx - 0.004f, tyy - 0.006f}, fade(0x0B3A2EFF, a));
  poly({tx, tyy, tx + 0.012f, tyy - 0.008f, tx + 0.004f, tyy - 0.006f}, fade(0x0B3A2EFF, a));
  text("LEONIDA", x + 0.080f, y + 0.008f, 0.032f, fade(0xFFFFFFFF, a), 0, 1);
  text(idOnly ? "IDENTIFICATION CARD" : "DRIVER LICENSE", x + w - 0.010f, y + 0.012f, 0.0125f, fade(0xFFE2B0FF, a), 2, 2);
  text("USA", x + w - 0.010f, y + 0.032f, 0.0115f, fade(0xFFFFFFC0, a), 2, 2);
  // portrait
  const float phx = x + 0.010f, phy = y + hh + 0.010f, pw = 0.068f, ph = H - hh - 0.062f;
  vgrad(phx, phy, pw, ph, fade(0x9DB3C2FF, a), fade(0x7F97A8FF, a), 6);
  circle(phx + pw * 0.5f, phy + ph * 0.36f, ph * 0.17f, fade(0x34485AFF, a));
  poly({phx + pw * 0.12f, phy + ph, phx + pw * 0.20f, phy + ph * 0.66f, phx + pw * 0.80f, phy + ph * 0.66f,
        phx + pw * 0.88f, phy + ph},
       fade(0x34485AFF, a));
  // signature under the portrait
  text(g_card.first + " " + g_card.last, phx, phy + ph + 0.008f, 0.020f, fade(0x1C2E5AFF, a), 0, 5);
  // fields
  const float fx = phx + pw + 0.012f;
  float fy = phy - 0.002f;
  auto field = [&](const char* num, const char* label, const std::string& value, float vx, float vy, float vsize,
                   uint32_t vcol) {
    text(core::fmt("%s %s", num, label), vx, vy, 0.0095f, fade(0xB3261EFF, a), 0, 2);
    text(value, vx, vy + 0.011f, vsize, fade(vcol, a), 0, 2);
  };
  field("4d", idOnly ? "ID NO" : "DL", g_card.number, fx, fy, 0.0175f, 0xB3261EFF);
  fy += 0.034f;
  text(g_card.last, fx, fy, 0.0175f, fade(0x0B1A38FF, a), 0, 2);
  text(g_card.first, fx, fy + 0.019f, 0.0165f, fade(0x0B1A38FF, a), 0, 2);
  fy += 0.042f;
  text(g_card.street, fx, fy, 0.0125f, fade(0x0B1A38FF, a), 0, 2);
  text(g_card.city, fx, fy + 0.015f, 0.0125f, fade(0x0B1A38FF, a), 0, 2);
  fy += 0.036f;
  field("3", "DOB", g_card.dob, fx, fy, 0.0145f, 0xB3261EFF);
  field("4b", "EXP", g_card.expires, fx + 0.068f, fy, 0.0145f, 0x0B1A38FF);
  fy += 0.032f;
  field("15", "SEX", g_card.sex, fx, fy, 0.0135f, 0x0B1A38FF);
  field("16", "HGT", g_card.height, fx + 0.030f, fy, 0.0135f, 0x0B1A38FF);
  field("18", "EYES", g_card.eyes, fx + 0.068f, fy, 0.0135f, 0x0B1A38FF);
  field("9", "CLASS", g_card.cls, fx + 0.110f, fy, 0.0135f, 0x0B1A38FF);
  fy += 0.032f;
  field("4a", "ISS", g_card.issued, fx, fy, 0.0125f, 0x0B1A38FF);
  if (g_card.donor)
  {
    circle(fx + 0.074f, fy + 0.016f, 0.0040f, fade(0xD8262BFF, a));
    text("DONOR", fx + 0.080f, fy + 0.010f, 0.0115f, fade(0xD8262BFF, a), 0, 2);
  }
  // ghost portrait, bottom right
  const float gx = x + w - 0.030f, gy = y + H - 0.050f;
  circle(gx + 0.010f, gy + 0.012f, 0.008f, fade(0x34485A50, a));
  poly({gx, gy + 0.040f, gx + 0.003f, gy + 0.024f, gx + 0.017f, gy + 0.024f, gx + 0.020f, gy + 0.040f}, fade(0x34485A50, a));
  // a hologram sheen sliding across
  const float t = float(std::fmod(now, 3.0) / 3.0);
  const float sx = x - 0.06f + t * (w + 0.12f);
  for (int i = 0; i < 6; ++i)
  {
    const float bx = sx + float(i) * 0.004f;
    const float left = std::max(x + 0.004f, bx), right = std::min(x + w - 0.004f, bx + 0.004f);
    if (right > left)
      drawRect(left, y + 0.004f, right - left, H - 0.008f, fade(0xFFFFFF14, a));
  }
}
} // namespace

// ===================================================================================================================
void statusBar(const Status& s)
{
  const double now = core::now();
  if (s.state != g_bar.last)
  {
    g_bar.last = s.state;
    g_bar.changedAt = now;
  }
  const float w = 0.50f, h = 0.050f, x = 0.5f - w * 0.5f, y = 0.010f;

  // body
  drawRect(x + 0.003f, y + 0.005f, w, h, 0x00000060);
  const RadioGlass glow(now);
  vgrad(x,y,w,h,0x181827F4,0x090A12ED,6);
  patrolStyle::bloom(x,y-.012f,w,h+.022f,glow.wave,24);
  patrolStyle::bloom(x,y+h-.026f,w,.046f,glow.wave,32);
  drawRect(x, y, w, 0.0015f, 0xFFFFFF2E);
  // left: the badge, department and callsign
  const float lw = 0.112f;
  drawRect(x,y,lw,h,0x080A1370);
  drawRect(x+lw,y+.006f,.0009f,h-.012f,fade(glow.color(.22),.65f));
  crest(x+.0155f,y+.024f,.037f,glow.wave);
  text(s.unit, x + 0.031f, y + 0.006f, 0.021f, 0xFFFFFFFF, 0, 2);
  text(s.callsign, x + 0.031f, y + 0.030f, 0.0125f, 0xA9C1E6FF, 0, 3);
  const char* name=stateName(s.state);
  const bool urgent=s.state==State::Pursuit || s.code3;
  uint32_t pc=s.state==State::Busy?stateColor(s.state):spectrum(glow.wave+.84);
  const float pw = tw(name, 0.0155f, 2) + 0.020f, px = x + lw + 0.010f, py = y + 0.012f;
  rounded(px, py, pw, 0.026f, 0.006f, pc);
  text(name, px + pw * 0.5f, py + 0.0045f, 0.0155f, s.state == State::Busy ? 0xFFFFFFFF : 0x08101FFF, 1, 2);
  // the call or the chase, and where
  const float tx = px + pw + 0.012f, right = x + w - 0.010f;
  float chipsW = 0.f;
  std::vector<std::pair<std::string, uint32_t>> chips;
  if (s.custody)
    chips.push_back({core::fmt("CUSTODY %d", s.custody), 0xFFC43DFF});
  if (s.backup)
    chips.push_back({core::fmt("UNITS %d", s.backup), 0x6FA8FFFF});
  for (const auto& c : chips)
    chipsW += tw(c.first, 0.0105f) + 0.016f;
  const float clockW = tw(s.shift, 0.0145f, 3) + 0.020f;
  const float room = right - clockW - chipsW - tx - 0.006f;
  // Shortened to fit, on whole characters (a cut "\xC2\xB7" would show as a box).
  auto fitTo = [](std::string t, float size, float width) {
    if (tw(t, size) <= width)
      return t;
    while (!t.empty() && tw(t + "...", size) > width)
    {
      size_t n = t.size() - 1;
      while (n > 0 && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80)
        --n;
      t.erase(n);
    }
    while (!t.empty() && (t.back() == ' ' || t.back() == ','))
      t.pop_back();
    return t + "...";
  };
  const std::string title = fitTo(s.title.empty() ? "Available for calls" : s.title, 0.0165f, room-(s.code3?tw("CODE 3  \xC2\xB7  ",.0165f):0.f));
  text((s.code3 ? "CODE 3  \xC2\xB7  " : "") + title, tx, y + 0.008f, 0.0165f, 0xFFFFFFFF);
  const std::string where = fitTo(s.where, 0.0122f, room - (s.state == State::Dispatch ? 0.06f : 0.f));
  if (!s.key.empty() && s.state == State::Dispatch)
  {
    const float iw = ui::buttonIcons(s.key, tx, y + 0.029f, 0.015f, true);
    text(fitTo("Accept  /  "+where,.0122f,room-iw-.004f), tx + iw + 0.004f, y + 0.0295f, 0.0122f, 0xA9B6C8FF);
  }
  else
    text(where, tx, y + 0.0295f, 0.0122f, 0xA9B6C8FF);
  // right: chips, then the shift clock
  float cx = right - clockW - chipsW;
  for (const auto& c : chips)
  {
    const float cw = tw(c.first, 0.0105f) + 0.012f;
    rounded(cx, y + 0.016f, cw, 0.018f, 0.004f, fade(c.second, 0.22f));
    text(c.first, cx + cw * 0.5f, y + 0.0195f, 0.0105f, c.second, 1);
    cx += cw + 0.004f;
  }
  const float kx = right - clockW + 0.008f, ky = y + h * 0.5f;
  circle(kx, ky, 0.0075f, 0xA9C1E6FF);
  circle(kx, ky, 0.0058f, 0x0D1B36FF);
  drawLine(kx, ky, kx, ky - 0.0045f, 0.0012f, 0xA9C1E6FF);
  drawLine(kx, ky, kx + 0.0028f * aspect() * 1.6f, ky, 0.0012f, 0xA9C1E6FF);
  text(s.shift, kx + 0.008f, y + 0.017f, 0.0145f, 0xE8EEF8FF, 0, 3);
  const float intensity=patrolStyle::brightness*.01f;
  for(int i=0;i<32;i++){
    const uint32_t rgb=spectrum(glow.wave+i*.151f);
    const float start=x+i*w/32.f;
    drawRect(start,y+h-.008f,w/32.f+.00001f,.012f,fade(rgb,intensity*(urgent?.22f:.13f)));
    drawRect(start,y+h-.002f,w/32.f+.00001f,urgent?.003f:.002f,fade(rgb,.55f+intensity*.42f));
  }
  if(callouts::pending() && !ui::isOpen()){
    const auto key=input::prompt(input::Action::Radio);
    const auto hint=core::fmt("%s  ACCEPT     /     F4  ACCEPT DISPATCH     /     HOLD %s  VOICE     /     %ds",key.c_str(),voice::pushKey().c_str(),callouts::offerSeconds());
    const float width=tw(hint,.014f,2)+.025f;
    rounded(.5f-width*.5f,.091f,width,.026f,.008f,0x080C19F4);
    text(hint,.5f,.097f,.014f,0x9AFFF0FF,1,2);
  }
  // the hint under the bar, sliding down when it changes
  // Animated when it's a different hint, not when its numbers change (a distance counting down).
  std::string kind;
  for (char c : s.hint)
    if (!std::isdigit(static_cast<unsigned char>(c)))
      kind += c;
  if (kind != g_bar.lastHint)
  {
    // Slides in when a hint appears or a different one replaces it, never for a changed number.
    if (g_bar.lastHint.empty() || kind.empty() || kind.substr(0, 10) != g_bar.lastHint.substr(0, 10))
      g_bar.hintAt = now;
    g_bar.lastHint = kind;
  }
  if (!s.hint.empty())
  {
    const float in = ease(float(now - g_bar.hintAt) / 0.3f);
    const float hw = tw(s.hint, 0.0135f) + 0.030f, hx = 0.5f - hw * 0.5f, hy = y + h + 0.004f - (1.f - in) * 0.012f;
    drawRect(hx, hy, hw, 0.024f, fade(0x0B1220E6, in));
    drawRect(hx, hy, 0.0028f, 0.024f, fade(s.hintColor, in));
    text(s.hint, hx + 0.016f, hy + 0.005f, 0.0135f, fade(s.hintColor, in));
  }
}

void listening(const std::string& to, int level)
{
  const double now = core::now();
  if (now - g_ptt.seen > 0.3)
    g_ptt.since = now;
  g_ptt.seen = now;
  g_ptt.to = to;
  g_ptt.level = std::max(0, std::min(100, level));
}

void heard(const std::string& text, bool understood)
{
  g_ptt.heard = text;
  g_ptt.understood = understood;
  g_ptt.heardAt = core::now();
}

void radio(const std::string& from, const std::string& text)
{
  if (text.empty())
    return;
  g_radio.push_back({from, text, core::now()});
  while (g_radio.size() > 3)
    g_radio.pop_front();
}

void dialogue(const std::string& speaker, int mood, const std::string& line, const std::string& you,
              const std::vector<std::string>& notes)
{
  const double now = core::now();
  // The same line again (said, then shown with your question): update the one showing, don't restart it.
  if (g_line.speaker == speaker && g_line.line == line && now - g_line.at < 1.5)
  {
    if (!you.empty())
      g_line.you = you;
    if (!notes.empty())
      g_line.notes = notes;
    g_line.mood = mood;
    return;
  }
  g_line = Line{speaker, line, you, notes, mood, now};
}

void notify(const std::string& s)
{
  // Dispatch's notices go on the notification cards like the rest: the radio card is for what dispatch says out
  // loud (radio::say), which comes with its own card (two cards for one event otherwise, one of them silent).
  if (!g_notes.empty() && g_notes.back().text == s && core::now() - g_notes.back().at < 2.0)
    return;
  g_notes.push_back({s, core::now()});
}

// LPDFR's notifications go to its own cards from the start.
struct RegisterSink
{
  RegisterSink() { core::setNotifySink(&notify); }
} g_registerSink;

void plateCard(const PlateCard& p, double seconds)
{
  g_plate = p;
  g_plateAt = core::now();
  g_plateFor = seconds;
}

void idCard(const IdCard& c, double seconds)
{
  g_card = c;
  g_cardAt = core::now();
  g_cardFor = seconds;
}

// ---- Reports ----
struct Report
{
  std::string tag, title;
  std::vector<std::string> lines;
  uint32_t accent = 0x3D7BFFFF;
  double at = -100, life = 0;
};
Report g_report;

void drawReport(double now)
{
  const Report& r = g_report;
  const float age = float(now - r.at);
  if (age < 0.f || age > float(r.life))
    return;
  const float in = ease(age / 0.3f), a = std::min(in * 1.3f, std::min(1.f, (float(r.life) - age) / 0.45f));
  const float w = 0.30f, size = 0.0152f, lineH = 0.0205f, headH = 0.034f;
  std::vector<std::string> lines;
  for (const std::string& l : r.lines)
    for (const std::string& part : wrap(l, size, w - 0.034f))
      lines.push_back(part);
  if (lines.size() > 9)
    lines.resize(9);
  const float bodyH = lineH * float(lines.size()) + 0.020f, h = headH + bodyH;
  // Above the subtitle (a one or two line subtitle starts about .765 down; a taller one showing, above that).
  const float bottom = std::min(0.755f, g_dialogueTop - 0.010f);
  const float x = 0.5f - w * 0.5f, y = std::min(0.585f, bottom - h) + (1.f - in) * 0.03f;
  rounded(x + 0.003f, y + 0.006f, w, h, 0.008f, fade(0x00000070, a));
  rounded(x, y, w, h, 0.008f, fade(0x0B1220F0, a));
  // header: a dark band, a tag in the accent colour, the title
  vgrad(x, y, w, headH, fade(0x16294FF0, a), fade(0x0C1A36F0, a), 4);
  drawRect(x, y, w, 0.0012f, fade(0xFFFFFF22, a));
  const float tagW = tw(r.tag, 0.0118f, 2) + 0.014f;
  rounded(x + 0.010f, y + 0.0085f, tagW, 0.018f, 0.004f, fade(r.accent, a));
  text(r.tag, x + 0.010f + tagW * 0.5f, y + 0.0095f, 0.0118f, fade(0x0B1220FF, a), 1, 2);
  text(r.title, x + 0.010f + tagW + 0.008f, y + 0.0085f, 0.0158f, fade(0xFFFFFFFF, a), 0, 2);
  // body: the accent down the left, the lines
  drawRect(x, y + headH, 0.0028f, bodyH, fade(r.accent, a));
  float ly = y + headH + 0.010f;
  for (const std::string& l : lines)
  {
    const bool bullet = l.rfind("- ", 0) == 0;
    if (bullet)
      circle(x + 0.016f, ly + lineH * 0.42f, 0.0024f, fade(r.accent, a));
    text(bullet ? l.substr(2) : l, x + (bullet ? 0.024f : 0.014f), ly, size, fade(0xE8EEF7FF, a));
    ly += lineH;
  }
  // how long it stays: a thin line along the bottom that runs out
  const float left = std::max(0.f, 1.f - age / float(r.life));
  drawRect(x + 0.0028f, y + h - 0.0022f, (w - 0.0028f) * left, 0.0022f, fade((r.accent & 0xFFFFFF00u) | 0x90u, a));
}

void report(const std::string& title, const std::vector<std::string>& lines, double seconds, uint32_t accent)
{
  // "Court: Ana Ruiz" -> tag COURT, title Ana Ruiz; "Vehicle search" -> tag REPORT, title Vehicle search.
  Report r;
  const size_t colon = title.find(": ");
  if (colon != std::string::npos && colon < 20)
    r.tag = title.substr(0, colon), r.title = title.substr(colon + 2);
  else
    r.tag = "REPORT", r.title = title;
  for (char& c : r.tag)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  std::string all = title;
  for (const std::string& l : lines)
    all += " " + l;
  for (char& c : all)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  if (accent)
    r.accent = accent;
  else if (all.find("positive") != std::string::npos || all.find("contraband") != std::string::npos ||
           all.find("found") != std::string::npos || all.find("over the legal") != std::string::npos ||
           all.find("weapon") != std::string::npos)
    r.accent = 0xFF5A4AFF; // something found: red
  else if (r.tag == "COURT" || r.tag == "BOOKED" || r.tag == "END OF WATCH")
    r.accent = 0xE8C25AFF; // gold
  else if (r.tag == "ON PATROL")
    r.accent = 0xFFB23DFF; // amber
  else
    r.accent = 0x2FBF71FF; // green: nothing found, all clear
  r.lines = lines;
  r.at = core::now();
  r.life = seconds;
  g_report = r;
}

bool cardShowing()
{
  const double now = core::now();
  return now - g_cardAt < g_cardFor || now - g_plateAt < g_plateFor;
}

namespace {
float healthPercent(float h){
 if(!std::isfinite(h))return -1;
 return std::clamp(h<=1.f?h*100.f:h*.1f,0.f,100.f);
}
float fuelAfter(float percent,float speed,double dt){
 if(dt<=0||dt>2||!std::isfinite(speed))return percent;
 return std::max(0.f,percent-float(dt)*std::clamp(speed,0.f,120.f)/800.f);
}
int roadSpeed(float ms,bool metric){
 return std::isfinite(ms)?int(std::round(std::clamp(ms,0.f,220.f)*(metric?3.6f:2.23694f))):0;
}

struct Tank {Vehicle car;float percent=100;};
std::deque<Tank> tanks;
Tank& tank(const Vehicle& car){
 for(auto& t:tanks)if(t.car==car)return t;
 if(tanks.size()>=24)tanks.pop_front();
 tanks.push_back({car,100.f});return tanks.back();
}
constexpr uint32_t ice=0xEEFAFFFF,soft=0xB8C7DEFF,aqua=0x55EDD4FF,amber=0xFFBF64FF,red=0xFF748CFF;
void glassPanel(float x,float y,float w,float h,const RadioGlass& g){
 rounded(x+.002f,y+.004f,w,h,.011f,0x00000054);
 rounded(x,y,w,h,.011f,0x0B0F1CD2);
 patrolStyle::sheen(x,y,w,h,g.now,aspect(),1);
 patrolStyle::bloom(x,y-.006f,w,.053f,g.wave,25);
 g.band(x+.005f,y+.001f,w-.010f,.0017f,.86f,22);
}
void meter(float x,float y,float width,float value,uint32_t col){
 drawRect(x,y,width,.004f,0x52607877);
 if(value>0)drawRect(x,y,width*std::min(1.f,value),.004f,col);
}
void gauge(float x,float y,float width,const char* name,int amount,uint32_t col){
 uint32_t ink=amount<0?soft:amount<=10?red:amount<=25?amber:col;
 text(name,x,y,.013f,soft,0,2);
 text(amount<0?"--":core::fmt("%d%%",amount),x+width,y,.013f,ink,2,2);
 meter(x,y+.019f,width,amount*.01f,ink);
}
void officerPanel(double now,const RadioGlass& g){
 static double update=0;
 static std::string rank,promotion,timer,pay,bank;
 static float fill=0;
 static int food=0,water=0,hp=-1,energy=-1;
 if(now>=update){
   int rate=0,money=0;
   duty::officerStats(rank,promotion,fill,rate,money,food,water);
   const auto me=game::me();
   auto percent=[](float v,float cap){
     if(!std::isfinite(v)||!std::isfinite(cap)||cap<=0||v<0)return -1;
     return int(std::clamp(v/cap,0.f,1.f)*100.f+.5f);
   };
   hp=energy=-1;
   if(game::exists(me)){
     if(game::has(0x158C3F087DC97878ull)&&game::has(0x92E8F3C3EA28A89Full))
       hp=percent(float(ENTITY::GET_ENTITY_HEALTH(me)),float(ENTITY::GET_ENTITY_MAX_HEALTH(me,FALSE)));
     if(game::has(0x76C5574A88A5E358ull)&&game::has(0x49EC11AA34BD501Dull))
       energy=percent(PED::_GET_PED_STAMINA(me),PED::_GET_PED_MAX_STAMINA(me));
   }
   pay=core::fmt("$%d / MIN",rate);bank=core::fmt("BANK  $%d",money);
   timer=duty::shiftTime();update=now+.2;
 }
 const float x=docks[1].x,w=.216f;
 static float y=.108f;
 float target=std::max(.108f,docks[0].x<x+w+.005f?radioBottom+.008f:.108f);
 y=target>y?target:target+(y-target)*.90f;
 y=docks[1].moved?docks[1].y:std::min(y,.819f);
 glassPanel(x,y,w,.163f,g);
 crest(x+.020f,y+.019f,.028f,g.wave);
 text(rank,x+.035f,y+.008f,.016f,ice,0,2);
 text(timer,x+w-.010f,y+.008f,.015f,ice,2,3);
 text("MERIT",x+.011f,y+.030f,.012f,soft,0,2);
 meter(x+.055f,y+.035f,.070f,fill,g.color(.50));
 text(promotion,x+w-.010f,y+.030f,.012f,soft,2,3);
 drawRect(x+.1075f,y+.049f,.0006f,.051f,0xDAE8FF26);
 gauge(x+.011f,y+.047f,.089f,"HEALTH",hp,0x62F2B1FF);
 gauge(x+.116f,y+.047f,.089f,"ENERGY",energy,0xC4A3FFFF);
 gauge(x+.011f,y+.076f,.089f,"FOOD",food,0xFFBE76FF);
 gauge(x+.116f,y+.076f,.089f,"WATER",water,0x56DFFFFF);
 text(pay,x+.011f,y+.105f,.013f,aqua,0,2);
 text(bank,x+w-.010f,y+.105f,.013f,ice,2,2);
 bool rec=patrolStyle::overlay;
 circle(x+.014f,y+.128f,.003f,rec?red:soft,10);
 text(rec?"BODYCAM   /   SIM REC":"BODYCAM   /   OFF",x+.022f,y+.122f,.0115f,rec?red:soft,0,2);
 int total=duty::experience();
 text(core::fmt("LV %d",1+total/500),x+.011f,y+.139f,.012f,ice,0,2);
 meter(x+.055f,y+.144f,.076f,(total%500)/500.f,g.color(.22));
 text(core::fmt("%d / 500 XP",total%500),x+w-.010f,y+.139f,.012f,soft,2,3);
 text("F4   /   MEALS",x+w-.010f,y+.115f,.012f,soft,2,2);
}
struct Dash {
 Vehicle car;
 double last=0,scan=0,slow=0;
 std::string speed,plate,flag,chase;
 int engine=-1,body=-1,fuel=100;
 bool lit=false,loud=false,metric=false;
};
Dash dash;
void refreshDash(double now,const Vehicle& car){
 if(dash.car!=car){dash=Dash{};dash.car=car;}
 if(now-dash.last<.09)return;
 const float speed=game::speed(car);
 auto& fuel=tank(car);
 fuel.percent=fuelAfter(fuel.percent,speed,now-dash.last);
 dash.last=now;dash.fuel=int(std::ceil(fuel.percent));
 dash.metric=radar::metricDisplay();
 dash.speed=core::fmt("%03d",roadSpeed(speed,dash.metric));
 const int stage=lightbar::responseStage(car);
 dash.lit=stage>0||game::sirenOn(car);
 dash.loud=stage==2||(game::has(0xC32047AEEAF9E21Bull)&&VEHICLE::IS_VEHICLE_SIREN_AUDIO_ON(car));
 if(now>=dash.slow){
   dash.slow=now+.5;
   dash.body=-1;
   if(game::has(0x81CC3E91BDEEC47Aull)){
     const float health=healthPercent(VEHICLE::GET_VEHICLE_BODY_HEALTH(car));
     if(health>=0)dash.body=100-int(std::round(health));
   }
   dash.engine=game::has(0xBC4DDF7E6F240053ull)?int(std::round(healthPercent(game::engineHealth(car)))):-1;
 }
 if(now>=dash.scan){
   dash.scan=now+.33;dash.plate.clear();dash.flag.clear();
   if(duty::plateHUD){
     auto v=radar::scanAhead(car);
     if(game::exists(v)){
       auto p=game::driverOf(v);
       if(game::exists(p)&&!game::dead(p))dash.plate=contacts::scanRecord(v,p,dash.flag);
     }
   }
 }
 float pace=0,dist=0;bool driving=false;
 dash.chase.clear();
 if(pursuit::active()){
   if(pursuit::telemetry(pace,dist,driving))
     dash.chase=core::fmt("%s    %d %s    /    %.0f m",driving?"VEHICLE":"ON FOOT",roadSpeed(pace,dash.metric),dash.metric?"KM/H":"MPH",dist);
   else dash.chase="SEARCHING";
 }
}
bool customAudio=false;
void lightPanel(double now,const RadioGlass& g,bool menu){
 static std::string bar,fx,tone;
 static double next=0;
 if(now>=next){
   next=now+.24;extras::lightReadout(bar,fx,tone,customAudio);
 }
 if((!duty::lightHUD&&!menu)||cardShowing())return;
 const auto car=game::myVehicle();
 int stage=lightbar::responseStage(car);
 bool on=stage>0||game::sirenOn(car);
 bool loud=customAudio||stage==2||(game::has(0xC32047AEEAF9E21Bull)&&VEHICLE::IS_VEHICLE_SIREN_AUDIO_ON(car));
 auto p=docks[3];float x=menu?.750f:p.x,y=menu?.638f:p.y,w=p.w;
 glassPanel(x,y,w,p.h,g);
 text("LIGHT CONTROL",x+.011f,y+.010f,.014f,ice,0,2);
 text(!on?"OFF":loud?"LIGHTS + SIREN":"LIGHTS ONLY",x+w-.010f,y+.010f,.014f,on?0x61E6FAFF:soft,2,2);
 for(int i=0;i<10;i++){
   float pulse=.64f+.23f*float(std::sin(now*4.5+(i<5?0:3.14159)));
   drawRect(x+.011f+i*.0214f,y+.032f,.019f,.0045f,on?fade(i<5?0xFF4455FF:0x358BFFFF,pulse):0x50627A99);
 }
 text(bar.empty()?"BAR  --":"BAR  "+bar,x+.011f,y+.044f,.013f,soft,0,2);
 text(fx.empty()?"F4   /   SELECT EFFECT":fx,x+w-.010f,y+.044f,.013f,ice,2,2);
 text(customAudio?"PLAYING":"TONE",x+.011f,y+.064f,.013f,customAudio?aqua:soft,0,2);
 text(tone.empty()?"--":tone,x+w-.010f,y+.064f,.013f,ice,2,2);
 text("G  STAGE     ,  BAR     .  TONE     O  OFF",x+.011f,y+.085f,.012f,soft,0,2);
}
void vehiclePanel(double now,const RadioGlass& g){
 auto car=game::myVehicle();
 if(!game::exists(car)||game::driverOf(car)!=game::me()){dash=Dash{};return;}
 refreshDash(now,car);
 if(cardShowing())return;
 const float x=docks[2].x,y=docks[2].y,w=.235f;
 bool chase=!dash.chase.empty();
 glassPanel(x,y,w,.146f+(chase?.034f:0.f),g);
 text(dash.speed,x+.011f,y+.007f,.047f,ice,0,2);
 text(dash.metric?"KM/H":"MPH",x+.075f,y+.030f,.013f,g.color(.08),0,2);
 auto signal=[&](float ty,const char* key,bool active,uint32_t tint){
   text(key,x+.129f,ty,.013f,soft,0,2);
   text(active?"ON":"OFF",x+w-.012f,ty,.013f,active?tint:soft,2,2);
   circle(x+.119f,ty+.007f,.004f,active?tint:0x52637DFF,10);
 };
 signal(y+.013f,"LIGHTS",dash.lit,0x59DFFFFF);
 signal(y+.035f,"SIREN",dash.loud||customAudio,red);
 gauge(x+.010f,y+.064f,.057f,"ENG",dash.engine,aqua);
 text("DMG",x+.077f,y+.064f,.013f,soft,0,2);
 auto damageColor=dash.body>=60?red:dash.body>=25?amber:soft;
 text(dash.body<0?"--":core::fmt("%d%%",dash.body),x+.134f,y+.064f,.013f,damageColor,2,2);
 meter(x+.077f,y+.083f,.057f,dash.body*.01f,damageColor);
 gauge(x+.144f,y+.064f,.081f,"FUEL EST.",dash.fuel,g.color(.69));
 drawRect(x+.010f,y+.098f,w-.020f,.001f,0xFFFFFF30);
 bool hit=dash.flag=="STOLEN"||dash.flag=="BOLO";
 auto color=dash.flag=="CLEAR"?aqua:hit?red:amber;
 text("ALPR",x+.012f,y+.114f,.014f,soft,0,2);
 if(!duty::plateHUD||dash.plate.empty())text(duty::plateHUD?"SCANNING":"OFF",x+w-.012f,y+.114f,.014f,soft,2,2);
 else{
    rounded(x+.053f,y+.107f,.077f,.029f,.005f,hit?red:0xEAF1FAFF);
    text(dash.plate,x+.0915f,y+.111f,.018f,0x101624FF,1,2);
    text(dash.flag,x+w-.012f,y+.114f,.014f,color,2,2);
 }
 if(chase){
   drawRect(x+.008f,y+.145f,w-.016f,.027f,0xFF477425);
   text("PURSUIT",x+.013f,y+.151f,.013f,red,0,2);
   text(dash.chase,x+w-.013f,y+.150f,.014f,ice,2,2);
 }
}
}
void topUp(){
 auto car=game::myVehicle();
 if(!duty::on()||!game::exists(car)||game::driverOf(car)!=game::me()||game::speed(car)>.5f||!duty::canBook())
    return core::notify("Park in the driver seat at a police station to refuel.");
 tank(car).percent=100;dash.last=0;
 core::notify("Estimated patrol fuel restored to 100%%.");
}
bool editing=false;
int dragging=-1,selected=0;
unsigned buttons=0;
void finishLayout(){
 dragging=-1;buttons=0;
 auto file=core::dataDir()+L"PatrolStyle.ini";
 for(auto& p:docks){
   auto write=[&](const wchar_t* key,float value){
     auto str=std::to_wstring(int(value*10000+.5f));
     WritePrivateProfileStringW(p.key,key,p.moved?str.c_str():nullptr,file.c_str());
   };
   write(L"X",p.x);write(L"Y",p.y);
 }
}
void editLayout(int dx,int dy,bool next){
 loadDocks();
 RadioGlass glow(core::now());
 static float ox=0,oy=0;
 VhMouse m{};m.size=sizeof(m);
 bool active=getMouseState(&m)&&m.inside;
 unsigned held=active?m.buttons:0,pressed=held&~buttons;buttons=held;
 if(next)selected=(selected+1)%4;
 if(!(held&1))dragging=-1;
 if(pressed&3)for(int i=3;i>=0;i--){
   auto& p=docks[i];
   if(m.x<p.x||m.x>p.x+p.w||m.y<p.y||m.y>p.y+p.h)continue;
   selected=i;
   if(pressed&2){p=defaults[i];dragging=-1;}
   else{dragging=i;ox=m.x-p.x;oy=m.y-p.y;}
   break;
 }
 if(dragging>=0)docks[dragging].move(m.x-ox,m.y-oy);
 else if(dx||dy){
   auto& p=docks[selected];p.move(p.x+dx*.016f*aspect(),p.y+dy*.016f);
 }
 drawRect(0,0,1,1,0x03071680);
 rounded(.18f,.009f,.64f,.047f,.009f,0x090D1FEE);
 text("DRAG   /   U next panel    /    Arrows move    /    Right click reset    /    Backspace save",.50f,.022f,.017f,0xFFFFFFFF,1,2);
 for(int i=0;i<4;i++){
   auto& p=docks[i];
   glassPanel(p.x,p.y,p.w,p.h,glow);
   text(p.label,p.x+.012f,p.y+.016f,.020f,0xFFFFFFFF,0,2);
   text(i==selected?"SELECTED":p.moved?"SAVED POSITION":"AUTO",p.x+.012f,p.y+.05f,.014f,i==selected?glow.color(.24):0x99BEDDFF,0,2);
   if(i==selected)drawRect(p.x+.002f,p.y+.012f,.002f,p.h-.024f,glow.color(.2));
 }
 if(active){
   drawRect(m.x-.011f*aspect(),m.y-.001f,.022f*aspect(),.002f,0xFFFFFFFF);
   drawRect(m.x-.001f*aspect(),m.y-.011f,.002f*aspect(),.022f,0xFFFFFFFF);
 }
}
void draw(double now)
{
  if(editing)return;
  loadDocks();
  drawRadio(now);
  bool menu=ui::isOpen()&&extras::panelPage();
  if((menu||(duty::on()&&!ui::isOpen()))&&lightbar::panelReady())lightPanel(now,RadioGlass(now),menu);
  else customAudio=false;
  if(duty::on()&&!ui::isOpen()&&game::exists(game::me())){
    const RadioGlass glow(now);
    if(duty::officerHUD)officerPanel(now,glow);
    if(duty::vehicleHUD)vehiclePanel(now,glow);
  }
  drawReport(now);
  drawNotes(now);
  drawDialogue(now);
  drawCard(now);
  drawPlate(now);
  drawPtt(now);
}
} // namespace hud
