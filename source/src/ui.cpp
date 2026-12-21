#include "police.h"
#include "ui.h"

#include "radio.h"
#include "hud.h"

namespace hud { void editLayout(int,int,bool); void finishLayout(); extern bool editing; }
namespace duty {bool mealDue();}
namespace patrolStyle {
int mode=0,tempo=1,brightness=60,red=48,green=216,blue=255;
uint32_t custom(){return (uint32_t(red)<<24)|(uint32_t(green)<<16)|(uint32_t(blue)<<8)|255u;}
bool overlay=false;
void load(){
  static bool loaded=false;if(loaded)return;
  loaded=true;
  auto path=core::dataDir()+L"PatrolStyle.ini";
  mode=int(GetPrivateProfileIntW(L"Display",L"Theme",0,path.c_str()));
  tempo=int(GetPrivateProfileIntW(L"Display",L"Speed",1,path.c_str()));
  brightness=std::clamp(int(GetPrivateProfileIntW(L"Display",L"brightness",brightness,path.c_str())),0,100);
  red=std::clamp(int(GetPrivateProfileIntW(L"Display",L"red",red,path.c_str())),0,255);
  green=std::clamp(int(GetPrivateProfileIntW(L"Display",L"green",green,path.c_str())),0,255);
  blue=std::clamp(int(GetPrivateProfileIntW(L"Display",L"blue",blue,path.c_str())),0,255);
  if(mode<0||mode>7)mode=0;
  if(tempo<0||tempo>2)tempo=1;
}
void save(){
  auto path=core::dataDir()+L"PatrolStyle.ini";
  WritePrivateProfileStringW(L"Display",L"brightness",std::to_wstring(brightness).c_str(),path.c_str());
  WritePrivateProfileStringW(L"Display",L"red",std::to_wstring(red).c_str(),path.c_str());
  WritePrivateProfileStringW(L"Display",L"green",std::to_wstring(green).c_str(),path.c_str());
  WritePrivateProfileStringW(L"Display",L"blue",std::to_wstring(blue).c_str(),path.c_str());
  WritePrivateProfileStringW(L"Display",L"Theme",std::to_wstring(mode).c_str(),path.c_str());
  WritePrivateProfileStringW(L"Display",L"Speed",std::to_wstring(tempo).c_str(),path.c_str());
}
double phase(double seconds){
  double cycle=tempo==0?32.:tempo==1?16.:8.;
  return 6.283185307179586*std::fmod(seconds,cycle)/cycle;
}
uint32_t glass(double a,double x){
  const double v=std::clamp(x+.13*std::sin(a+2*x)+.045*std::sin(2*a-3*x),0.,1.);
  const double q=v<.5?v*2.:v*2.-1.;
  const double t=q*q*(3.-2.*q);
  const uint32_t lo=v<.5?0x18ECFFFF:0xAC62FFFF, hi=v<.5?0xAC62FFFF:0xFF52B9FF;
  uint32_t result=255;
  for(int j=8;j<=24;j+=8)result|=uint32_t(((lo>>j)&255)*(1-t)+((hi>>j)&255)*t+.5)<<j;
  return result;
}
uint32_t accent(double,double);
uint32_t accentForBloom(double a,int i){return accent(a*(tempo==0?32.:tempo==1?16.:8.)/6.283185307,i*.2);}
void sheen(float x,float y,float w,float h,double now,float ratio,float opacity){
 auto color=[&](double off,int alpha){return (accent(now,off)&0xffffff00u)|uint32_t(alpha*opacity);};
 float t=.0014f*ratio;
 drawRect(x,y+.010f,t,h-.020f,color(0,145));
 drawRect(x+w-t,y+.010f,t,h-.020f,color(.42,145));
 drawRect(x+.006f,y+h-.0013f,w-.012f,.0013f,color(.7,125));
 drawRect(x+.006f,y+.0005f,w-.012f,.0014f,color(.1,210));
 float spot=.5f+.28f*float(std::sin(phase(now)));
 drawRect(x+w*(spot-.15f),y+.001f,w*.30f,.0016f,0xFFFFFF00u|uint32_t(128*opacity));
 for(int i=0;i<4;i++)drawRect(x+.003f,y+.004f+i*h*.045f,w-.006f,h*.045f,0xECFAFF00u|uint32_t((15-i*4)*opacity));
}
void bloom(float x,float y,float w,float h,double a,int strength){
  if(!brightness||strength<=0)return;
  static int texture=[](){
    auto file=core::dataDir()+L"EndlessGlow.png";
    char path[2048]{};
    if(!WideCharToMultiByte(CP_UTF8,0,file.c_str(),-1,path,sizeof(path),nullptr,nullptr))return -1;
    return createTexture(path);
  }();
  if(texture<0)return;
  constexpr uint32_t hues[]={0x00EDFF00,0xA337FF00,0xFF289F00};
  for(int i=0;i<3;i++){
    float center=.18f+.32f*i+.086f*float(std::sin(a+i*2.094));
    float cy=.5f+.12f*float(std::cos(a*2+i*2.094));
    drawImageAdd(texture,x+(center-.35f)*w,y+(cy-.5f)*h,w*.70f,h,(mode==0?hues[i]:((mode==7?custom():accentForBloom(a,i))&0xffffff00u))|uint32_t(std::min(255,(strength*brightness+37)/75)));
  }
}
uint32_t accent(double seconds,double offset=0.0){
  constexpr uint32_t fixed[]={0,0x58B9FFFF,0xFF676FFF,0xC69BFFFF,0xFFCA65FF,0x55E2CAFF};
  if(mode==0)return glass(phase(seconds),.5+.42*std::sin(phase(seconds)+offset*6.28));
  if(mode==7)return custom();
  if(mode<6)return fixed[mode];
  const double cycle=tempo==0?32.:tempo==1?16.:8.;
  const double a=6.283185307*(std::fmod(seconds,cycle)/cycle+offset);
  auto c=[](double t){return uint32_t(164.+90.*std::cos(t));};
  return (c(a)<<24)|(c(a-2.0943951)<<16)|(c(a+2.0943951)<<8)|255u;
}
void camera(){
  if(!overlay || !duty::on())return;
  SYSTEMTIME t{}; GetLocalTime(&t);
  const auto label=core::fmt("BWC   %s    %04d-%02d-%02d   %02d:%02d:%02d",radio::callsign().c_str(),
     t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
  drawTextFont(label.c_str(),.980f,.096f,.015f,0x000000FF,2,2);
  drawTextFont(label.c_str(),.979f,.095f,.015f,0xFFFFFFFF,2,2);
}
}
namespace ui
{
namespace
{
struct Level
{
  Page page;
  int sel = 0;
  int scroll = 0;
};
std::vector<Level> g_stack;
Page g_root;
bool g_open = false;

constexpr float kX = 0.015f, kY = 0.20f, kW = 0.272f;
constexpr float kHeaderH = 0.064f, kSubH = 0.030f, kRowH = 0.031f;
constexpr int kVisible = 13;
constexpr float kText = 0.0205f;

constexpr uint32_t kNavy = 0x0A1A3FF2;
constexpr uint32_t kBar = 0x070B16F2;
constexpr uint32_t kRow = 0x0B1220D8;
constexpr uint32_t kRowLine = 0xFFFFFF10;
constexpr uint32_t kSel = 0xEEF3FAF8;
constexpr uint32_t kSelText = 0x0A1A3FFF;
constexpr uint32_t kHeadRow = 0x0E1A33E6;
constexpr uint32_t kShadow = 0x00000070;
constexpr uint32_t kPanel = 0x0B1220E0;

struct Hint
{
  std::string button, text;
};
std::vector<Hint> g_hints;


// Roughly how wide text is on screen (window widths) at this height: average glyph of the overlay font.
float textWidth(const std::string& s, float size)
{
  return float(s.size()) * size * 0.31f;
}

// Shortens text to fit a width, ending in "..".
std::string fit(const std::string& s, float size, float width)
{
  if (textWidth(s, size) <= width)
    return s;
  size_t keep = size_t(std::max(1, int(width / (size * 0.31f)) - 2));
  while (keep > 0 && keep < s.size() && (static_cast<unsigned char>(s[keep]) & 0xC0) == 0x80)
    --keep; // don't cut a UTF-8 character in half
  return s.substr(0, keep) + "..";
}

void textAt(const std::string& s, float x, float rowY, float rowH, uint32_t rgba, int align)
{
  drawText(s.c_str(), x, rowY + (rowH - kText) * 0.5f, kText, rgba, align);
}

// A soft shadow under a card: two dark rectangles a little down and to the right.
void shadow(float x, float y, float w, float h)
{
  drawRect(x + 0.0045f, y + 0.006f, w, h, 0x00000040);
  drawRect(x + 0.0025f, y + 0.0035f, w, h, kShadow);
}

// A vertical gradient from `top` to `bottom` in thin bands.
void gradient(float x, float y, float w, float h, uint32_t top, uint32_t bottom, int steps = 10)
{
  auto ch = [](uint32_t c, int s) { return int((c >> s) & 0xFF); };
  for (int i = 0; i < steps; ++i)
  {
    const float t = float(i) / float(steps - 1);
    uint32_t c = 0;
    for (int s : {24, 16, 8, 0})
      c |= uint32_t(int(float(ch(top, s)) + (float(ch(bottom, s)) - float(ch(top, s))) * t) & 0xFF) << s;
    drawRect(x, y + h * float(i) / float(steps), w, h / float(steps) + 0.0005f, c);
  }
}

// The light bar: red and blue halves that flash in turn, like a patrol car's.
void lightBar(float x, float y, float w, float h)
{
  const double t = core::now();
  const bool phase = std::fmod(t, 0.9) < 0.45;
  const uint32_t red = phase ? 0xFF3B3BFF : 0x7A1C1CFF, blue = phase ? 0x24408CFF : 0x3D7BFFFF;
  drawRect(x, y, w * 0.5f, h, red);
  drawRect(x + w * 0.5f, y, w * 0.5f, h, blue);
}

Items current(Level& lv)
{
  Items items;
  if (lv.page.build)
    lv.page.build(items);
  return items;
}

void fixSelection(Level& lv, const Items& items, int dir)
{
  const int n = int(items.size());
  if (n == 0)
  {
    lv.sel = 0;
    return;
  }
  lv.sel = std::max(0, std::min(n - 1, lv.sel));
  for (int tries = 0; tries < n && items[size_t(lv.sel)].header; ++tries)
    lv.sel = (lv.sel + (dir >= 0 ? 1 : -1) + n) % n;
}

void move(Level& lv, const Items& items, int dir)
{
  const int n = int(items.size());
  if (n == 0)
    return;
  for (int tries = 0; tries < n; ++tries)
  {
    lv.sel = (lv.sel + dir + n) % n;
    if (!items[size_t(lv.sel)].header)
      break;
  }
}

std::vector<std::string> wrap(const std::string& d, size_t perLine)
{
  std::vector<std::string> lines;
  std::string line, word;
  auto flush = [&] {
    if (!line.empty())
      lines.push_back(line);
    line.clear();
  };
  for (size_t i = 0; i <= d.size(); ++i)
  {
    if (i == d.size() || d[i] == ' ' || d[i] == '\n')
    {
      if (!line.empty() && line.size() + word.size() + 1 > perLine)
        flush();
      if (!word.empty())
        line += (line.empty() ? "" : " ") + word;
      word.clear();
      if (i < d.size() && d[i] == '\n')
        flush();
    }
    else
      word += d[i];
  }
  flush();
  return lines;
}
}

Item action(std::string label, std::string desc, std::function<void()> fn)
{
  Item it;
  it.label = std::move(label);
  it.desc = std::move(desc);
  it.select = std::move(fn);
  return it;
}

Item info(std::string label, std::function<std::string()> value, std::string desc)
{
  Item it;
  it.label = std::move(label);
  it.desc = std::move(desc);
  it.value = std::move(value);
  return it;
}

Item toggle(std::string label, bool* v, std::string desc, std::function<void()> changed)
{
  Item it;
  it.label = std::move(label);
  it.desc = std::move(desc);
  it.value = [v] {
    return std::string(*v ? "ON" : "OFF");
  };
  it.select = [v, changed] {
    *v = !*v;
    if (changed)
      changed();
  };
  it.adjust = [v, changed](int) {
    *v = !*v;
    if (changed)
      changed();
  };
  return it;
}

Item number(std::string label, int* v, int lo, int hi, int step, const char* unit, std::string desc,
            std::function<void()> changed)
{
  Item it;
  it.label = std::move(label);
  it.desc = std::move(desc);
  const std::string u = unit ? unit : "";
  it.value = [v, u] {
    return "< " + std::to_string(*v) + u + " >";
  };
  it.adjust = [v, lo, hi, step, changed](int dir) {
    *v = std::max(lo, std::min(hi, *v + dir * step));
    if (changed)
      changed();
  };
  return it;
}

Item choice(std::string label, std::vector<std::string> options, int* index, std::string desc,
            std::function<void(int)> chosen)
{
  Item it;
  it.label = std::move(label);
  it.desc = std::move(desc);
  const int n = int(options.size());
  it.value = [options, index, n] {
    if (n == 0)
      return std::string();
    *index = std::max(0, std::min(n - 1, *index));
    return "< " + options[size_t(*index)] + " >";
  };
  it.adjust = [index, n](int dir) {
    if (n > 0)
      *index = (*index + dir + n) % n;
  };
  if (chosen)
    it.select = [index, chosen] {
      chosen(*index);
    };
  return it;
}

Item link(std::string label, std::string desc, std::function<void()> openFn)
{
  Item it;
  it.label = std::move(label);
  it.desc = std::move(desc);
  it.select = std::move(openFn);
  it.value = [] {
    return std::string(">");
  };
  return it;
}

Item section(std::string label)
{
  Item it;
  it.label = std::move(label);
  it.header = true;
  return it;
}

Item colored(Item it, uint32_t color)
{
  it.color = color;
  return it;
}

void open(const Page& root)
{
  g_root = root;
  g_stack.clear();
  g_stack.push_back({root, 0, 0});
  g_open = true;
}

void show(const Page& page)
{
  g_stack.clear();
  g_stack.push_back({page, 0, 0});
  g_open = true;
}

void push(const Page& page)
{
  g_stack.push_back({page, 0, 0});
  g_open = true;
}

void pop()
{
  if (g_stack.size() > 1)
    g_stack.pop_back();
  else
    close();
}

void close()
{
  g_open = false;
}

bool isOpen()
{
  return g_open;
}

std::string pageTitle()
{
  return g_open && !g_stack.empty() ? g_stack.back().page.title : std::string();
}

int selectedRow()
{
  return g_open && !g_stack.empty() ? g_stack.back().sel : -1;
}

void toggle()
{
  core::log("menu: toggle %s",g_open?"close":"open");
  if (!g_open)
  {
    g_stack.clear();
    g_stack.push_back({g_root, 0, 0});
  }
  g_open = !g_open;
  radio::sfx(g_open ? radio::Sfx::Open : radio::Sfx::Close);
}

void panel(float x, float y, float w, const std::vector<std::pair<std::string, uint32_t>>& lines, float size)
{
  if (lines.empty())
    return;
  const float lineH = size * 1.35f;
  const float h = lineH * float(lines.size()) + size * 0.7f;
  size_t longest = 0;
  for (const auto& l : lines)
    longest = std::max(longest, l.first.size());
  w = std::max(w, float(longest) * size * 0.31f + 0.02f);
  if (x < 0.f)
    x = 0.5f - w * 0.5f;
  shadow(x, y, w, h);
  drawRect(x, y, w, h, kPanel);
  drawRect(x, y, 0.003f, h, kBlue);
  drawRect(x, y, w, 0.0015f, 0xFFFFFF18);
  float ly = y + size * 0.35f;
  for (const auto& l : lines)
  {
    drawText(l.first.c_str(), x + 0.008f, ly, size, l.second, 0);
    ly += lineH;
  }
}

void hint(input::Action a, const std::string& text)
{
  hintRaw(input::prompt(a), text);
}

void hintRaw(const std::string& button, const std::string& text)
{
  for (const Hint& h : g_hints)
    if (h.button == button && h.text == text)
      return;
  g_hints.push_back({button, text});
}

// ---- Button icons ----
// Controller buttons drawn as the pad shows them (Xbox: coloured A B X Y, bumpers, triggers, sticks, D-pad,
// View and Menu; PlayStation: cross, circle, square, triangle, L1/R1, L2/R2), keyboard keys as key caps and the
// mouse as a mouse. Labels joined with " + " draw as a row; "Hold " in front draws as a word.
namespace
{
// Window height over width: circles stay round on any screen.
float aspect()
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

void circle(float cx, float cy, float rh, uint32_t c, int n = 24)
{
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

void ring(float cx, float cy, float rh, float th, uint32_t c, int n = 24)
{
  const float rw = rh * aspect();
  for (int i = 0; i < n; ++i)
  {
    const float a0 = 6.2831853f * float(i) / float(n), a1 = 6.2831853f * float(i + 1) / float(n);
    drawLine(cx + std::cos(a0) * rw, cy + std::sin(a0) * rh, cx + std::cos(a1) * rw, cy + std::sin(a1) * rh, th, c);
  }
}

// A rectangle with rounded corners (radius r as a fraction of the window's height).
void rounded(float x, float y, float w, float h, float r, uint32_t c)
{
  const float rw = std::min(r * aspect(), w * 0.5f), rh = std::min(r, h * 0.5f);
  float pts[40 * 2];
  int n = 0;
  const float cx[4] = {x + w - rw, x + rw, x + rw, x + w - rw}, cy[4] = {y + rh, y + rh, y + h - rh, y + h - rh};
  n = 20;
  // Corners anticlockwise from the top right, five points each.
  for (int i = 0; i < n; ++i)
  {
    const int k = i / 5;
    const float a = 1.5707963f * float(k) + 1.5707963f * float(i % 5) / 4.f;
    pts[i * 2] = cx[k] + std::cos(a) * rw;
    pts[i * 2 + 1] = cy[k] - std::sin(a) * rh;
  }
  drawPoly(pts, n, c);
}

constexpr uint32_t kKeyFace = 0xE9EEF5FF, kKeyEdge = 0x9AA6B8FF, kKeyInk = 0x0E1626FF;
constexpr uint32_t kPadBody = 0x1A1F2BFF, kPadRim = 0x5B6478FF;

bool is(const std::string& s, std::initializer_list<const char*> l)
{
  for (const char* k : l)
    if (s == k)
      return true;
  return false;
}

std::string upperOf(std::string s)
{
  for (char& c : s)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

// One icon. Returns its width; draws it only when draw is true. y is the top, h the height.
float glyph(const std::string& t, float x, float y, float h, bool draw)
{
  const float a = aspect();
  const float cw = h * a; // a circle's width
  const float cx = x + cw * 0.5f, cy = y + h * 0.5f, r = h * 0.5f;
  // Xbox face buttons
  if (is(t, {"A", "B", "X", "Y"}))
  {
    if (draw)
    {
      const uint32_t col = t == "A" ? 0x5DC24BFF : t == "B" ? 0xE5483DFF : t == "X" ? 0x3B8FE8FF : 0xF2C230FF;
      circle(cx, cy, r, kPadBody);
      ring(cx, cy, r * 0.92f, h * 0.07f, col);
      drawTextFont(t.c_str(), cx, cy - h * 0.36f, h * 0.68f, col, 1, 2);
    }
    return cw;
  }
  // PlayStation face buttons
  if (is(t, {"Cross", "Circle", "Square", "Triangle"}))
  {
    if (draw)
    {
      circle(cx, cy, r, kPadBody);
      const float s = r * 0.48f, sw = s * a, th = h * 0.075f;
      if (t == "Cross")
      {
        const uint32_t c = 0x7DB4EBFF;
        drawLine(cx - sw, cy - s, cx + sw, cy + s, th, c);
        drawLine(cx - sw, cy + s, cx + sw, cy - s, th, c);
      }
      else if (t == "Circle")
        ring(cx, cy, s, th, 0xFF6B6BFF);
      else if (t == "Square")
      {
        const uint32_t c = 0xE896CCFF;
        drawLine(cx - sw, cy - s, cx + sw, cy - s, th, c);
        drawLine(cx + sw, cy - s, cx + sw, cy + s, th, c);
        drawLine(cx + sw, cy + s, cx - sw, cy + s, th, c);
        drawLine(cx - sw, cy + s, cx - sw, cy - s, th, c);
      }
      else
      {
        const uint32_t c = 0x48DDB2FF;
        drawLine(cx, cy - s, cx + sw, cy + s * 0.75f, th, c);
        drawLine(cx + sw, cy + s * 0.75f, cx - sw, cy + s * 0.75f, th, c);
        drawLine(cx - sw, cy + s * 0.75f, cx, cy - s, th, c);
      }
    }
    return cw;
  }
  // Bumpers: a flat rounded bar
  if (is(t, {"LB", "RB", "L1", "R1"}))
  {
    const float w = cw * 1.75f;
    if (draw)
    {
      rounded(x, y + h * 0.18f, w, h * 0.64f, h * 0.2f, kPadRim);
      rounded(x + h * 0.05f * a, y + h * 0.22f, w - h * 0.1f * a, h * 0.56f, h * 0.18f, kPadBody);
      drawTextFont(t.c_str(), x + w * 0.5f, y + h * 0.5f - h * 0.27f, h * 0.5f, kWhite, 1, 2);
    }
    return w;
  }
  // Triggers: taller, rounded on top
  if (is(t, {"LT", "RT", "L2", "R2"}))
  {
    const float w = cw * 1.25f;
    if (draw)
    {
      rounded(x, y, w, h, h * 0.42f, kPadRim);
      rounded(x + h * 0.05f * a, y + h * 0.05f, w - h * 0.1f * a, h * 0.9f, h * 0.38f, kPadBody);
      drawRect(x + h * 0.05f * a, y + h * 0.6f, w - h * 0.1f * a, h * 0.35f, kPadBody);
      drawTextFont(t.c_str(), x + w * 0.5f, y + h * 0.5f - h * 0.25f, h * 0.48f, kWhite, 1, 2);
    }
    return w;
  }
  // Sticks: a ring with L / R and a dot
  if (is(t, {"L3", "R3", "LS", "RS"}))
  {
    if (draw)
    {
      circle(cx, cy, r, kPadRim);
      circle(cx, cy, r * 0.8f, kPadBody);
      const std::string l(1, t[0]);
      drawTextFont(l.c_str(), cx, cy - h * 0.3f, h * 0.56f, kWhite, 1, 2);
    }
    return cw;
  }
  // View / Create: two small overlapping squares; Menu / Options: three lines
  if (is(t, {"View", "Create", "Menu", "Options"}))
  {
    if (draw)
    {
      circle(cx, cy, r, kPadBody);
      ring(cx, cy, r * 0.92f, h * 0.05f, kPadRim);
      const float s = r * 0.32f, sw = s * a, th = h * 0.05f;
      if (t == "View" || t == "Create")
      {
        drawRect(cx - sw * 1.3f, cy - s * 1.1f, sw * 1.6f, s * 1.5f, 0xFFFFFFC0);
        drawRect(cx - sw * 0.3f, cy - s * 0.4f, sw * 1.6f, s * 1.5f, kWhite);
      }
      else
        for (int i = -1; i <= 1; ++i)
          drawLine(cx - sw * 1.3f, cy + float(i) * s * 0.8f, cx + sw * 1.3f, cy + float(i) * s * 0.8f, th, kWhite);
    }
    return cw;
  }
  // D-pad: a cross, the arms you press lit
  if (t.rfind("D-pad", 0) == 0)
  {
    if (draw)
    {
      const std::string dir = t.size() > 6 ? t.substr(6) : "";
      const float arm = h * 0.34f, armW = arm * a;
      drawRect(cx - armW * 0.5f, y + h * 0.04f, armW, h * 0.92f, kPadRim);
      drawRect(cx - cw * 0.46f, cy - arm * 0.5f, cw * 0.92f, arm, kPadRim);
      const uint32_t lit = kWhite;
      auto has = [&](const char* d) { return dir.find(d) != std::string::npos; };
      if (has("up"))
        drawRect(cx - armW * 0.5f, y + h * 0.04f, armW, h * 0.3f, lit);
      if (has("down"))
        drawRect(cx - armW * 0.5f, y + h * 0.66f, armW, h * 0.3f, lit);
      if (has("left"))
        drawRect(cx - cw * 0.46f, cy - arm * 0.5f, cw * 0.3f, arm, lit);
      if (has("right"))
        drawRect(cx + cw * 0.16f, cy - arm * 0.5f, cw * 0.3f, arm, lit);
    }
    return cw;
  }
  // The mouse
  if (is(t, {"right mouse", "left mouse", "middle mouse", "Right mouse", "Left mouse", "RMB", "LMB", "Mouse"}))
  {
    const float w = cw * 0.72f;
    if (draw)
    {
      rounded(x, y, w, h, h * 0.36f, kKeyFace);
      const bool right = t[0] == 'r' || t[0] == 'R';
      const bool left = t[0] == 'l' || t[0] == 'L';
      if (right || left)
        drawRect(right ? x + w * 0.5f : x + w * 0.12f, y + h * 0.1f, w * 0.38f, h * 0.34f, kBlue);
      drawLine(x + w * 0.5f, y + h * 0.05f, x + w * 0.5f, y + h * 0.45f, h * 0.04f, kKeyEdge);
      drawLine(x + w * 0.08f, y + h * 0.45f, x + w * 0.92f, y + h * 0.45f, h * 0.04f, kKeyEdge);
    }
    return w;
  }
  // A keyboard key: a key cap with its name (arrows as arrows)
  std::string label = t;
  if (t == "Up")
    label = "\xE2\x86\x91";
  else if (t == "Down")
    label = "\xE2\x86\x93";
  else if (t == "Left")
    label = "\xE2\x86\x90";
  else if (t == "Right")
    label = "\xE2\x86\x92";
  else if (t.size() <= 3)
    label = upperOf(t);
  const float size = h * 0.56f;
  const float tw = getTextWidth(label.c_str(), size);
  const float w = std::max(cw, (tw > 0.f ? tw : textWidth(label, size)) + cw * 0.55f);
  if (draw)
  {
    rounded(x, y + h * 0.02f, w, h * 0.98f, h * 0.18f, kKeyEdge);
    rounded(x, y, w, h * 0.9f, h * 0.18f, kKeyFace);
    drawText(label.c_str(), x + w * 0.5f, y + h * 0.45f - size * 0.55f, size, kKeyInk, 1);
  }
  return w;
}
} // namespace

float buttonIcons(const std::string& label, float x, float y, float h, bool draw)
{
  float cur = x;
  std::string rest = label;
  const float gap = h * aspect() * 0.18f;
  // "Hold X": the word, then the button
  if (rest.rfind("Hold ", 0) == 0)
  {
    const float size = h * 0.55f;
    if (draw)
      drawText("Hold", cur, y + (h - size) * 0.45f, size, kWhite, 0);
    const float tw = getTextWidth("Hold", size);
    cur += (tw > 0.f ? tw : textWidth("Hold", size)) + gap;
    rest = rest.substr(5);
  }
  // "Up/Down", "D-pad up/down": one icon for a D-pad pair, two keys for the arrows
  size_t at = 0;
  bool first = true;
  while (at <= rest.size())
  {
    const size_t plus = rest.find(" + ", at);
    const std::string part = rest.substr(at, plus == std::string::npos ? std::string::npos : plus - at);
    if (!first)
    {
      const float size = h * 0.55f;
      if (draw)
        drawText("+", cur + gap * 0.5f, y + (h - size) * 0.45f, size, kGrey, 0);
      cur += gap * 2.f + h * aspect() * 0.3f;
    }
    first = false;
    if (part.find('/') != std::string::npos && part.rfind("D-pad", 0) != 0)
    {
      // "Up/Down", "Left/Right": a key for each
      size_t s = 0;
      while (s <= part.size())
      {
        const size_t slash = part.find('/', s);
        cur += glyph(part.substr(s, slash == std::string::npos ? std::string::npos : slash - s), cur, y, h, draw) + gap;
        if (slash == std::string::npos)
          break;
        s = slash + 1;
      }
      cur -= gap;
    }
    else
      cur += glyph(part, cur, y, h, draw);
    if (plus == std::string::npos)
      break;
    at = plus + 3;
  }
  return cur - x;
}

void drawHints()
{
  // One capsule along the bottom of the screen: each prompt is its button (the pad's own, or the key / mouse on
  // keyboard and mouse) and what it does, divided by thin lines. It fades and rises in when the prompts change.
  static std::string s_key;
  static double s_since = 0;
  if (g_hints.empty())
  {
    s_key.clear();
    return;
  }
  std::string key;
  for (const Hint& hn : g_hints)
    key += hn.button + "|" + hn.text + ";";
  const double now = core::now();
  // Fades in when it appears: changes while it's showing (a name, a distance) never restart it (no flashing).
  if (s_key.empty())
    s_since = now;
  s_key = key;
  const float t = std::min(1.f, float(now - s_since) / 0.22f);
  const float in = 1.f - (1.f - t) * (1.f - t) * (1.f - t);
  auto fadeA = [&](uint32_t c) {
    const uint32_t al = uint32_t(float(c & 0xFF) * in);
    return (c & 0xFFFFFF00u) | al;
  };
  constexpr float size = 0.0168f, icon = 0.025f, h = 0.042f, pad = 0.012f, gap = 0.007f;
  auto textW = [&](const std::string& s) {
    const float w = getTextWidth(s.c_str(), size);
    return w > 0.f ? w * 0.94f : textWidth(s, size);
  };
  float total = pad;
  for (const Hint& hn : g_hints)
    total += buttonIcons(hn.button, 0.f, 0.f, icon, false) + gap + textW(hn.text) + pad * 2.f;
  total -= pad;
  const float x0 = 0.5f - total * 0.5f, y = 0.902f + (1.f - in) * 0.012f;
  rounded(x0 + 0.003f, y + 0.005f, total, h, 0.012f, fadeA(0x00000070));
  rounded(x0, y, total, h, 0.012f, fadeA(0x090B12EB));
  patrolStyle::load();
  patrolStyle::bloom(x0,y-.003f,total,h+.006f,patrolStyle::phase(now),int(18*in));
  rounded(x0 + 0.002f, y + 0.002f, total - 0.004f, h * 0.48f, 0.010f, fadeA(0xFFFFFF0A));
  float x = x0 + pad;
  for (size_t i = 0; i < g_hints.size(); ++i)
  {
    const Hint& hn = g_hints[i];
    if (i > 0)
      drawRect(x - pad, y + h * 0.24f, 0.0011f, h * 0.52f, fadeA(0xFFFFFF26));
    const float iw = buttonIcons(hn.button, x, y + (h - icon) * 0.5f, icon, in > 0.4f);
    drawTextFont(hn.text.c_str(), x + iw + gap, y + (h - size) * 0.5f - 0.001f, size, fadeA(0xE6ECF5FF), 0, 3);
    x += iw + gap + textW(hn.text) + pad * 2.f;
  }
  g_hints.clear();
}

void commandPanel(const std::string& title, const std::string& status,
                  const std::vector<std::pair<std::string, std::string>>& rows, int selected)
{
  // The commands for the person you hold LT on: a card on the right, as the HUD looks. The driver license and the
  // plate take the right side (x .70-.975, y .30-.85): while one shows, the panel stands just left of them.
  constexpr float w = 0.205f, size = 0.0185f, rowH = 0.036f, headH = 0.062f;
  const bool card = hud::cardShowing();
  const float x = card ? 0.70f - w - 0.012f : 0.775f;
  float y = card ? 0.30f : 0.54f;
  const float h = headH + 0.006f + rowH * float(rows.size()) + 0.010f;
  rounded(x + 0.004f, y + 0.006f, w, h, 0.012f, 0x00000070);
  patrolStyle::load();
  const double clockNow=core::now(), wave=patrolStyle::phase(clockNow);
  const uint32_t accent=patrolStyle::accent(clockNow);
  rounded(x, y, w, h, 0.012f, 0x090B12CC);
  // header
  rounded(x, y, w, headH, 0.012f, 0x11111BEF);
  drawRect(x, y + headH * 0.5f, w, headH * 0.5f, 0x11111BEF);
  patrolStyle::sheen(x,y,w,h,clockNow,aspect(),1);
  patrolStyle::bloom(x,y-.006f,w,headH+.016f,wave,26);
  patrolStyle::bloom(x,y+headH-.020f,w,.036f,wave,34);
  drawRect(x, y + 0.002f, 0.0032f, headH - 0.002f, accent);
  drawTextFont(fit(title, 0.024f, w - 0.024f).c_str(), x + 0.012f, y + 0.007f, 0.024f, kWhite, 0, 2);
  drawText(fit(status, 0.0145f, w - 0.024f).c_str(), x + 0.012f, y + 0.036f, 0.0145f, 0xA9C1E6FF, 0);
  for(int j=0;j<24;++j){
    const double u=j/23.;
    auto color=patrolStyle::mode==0?patrolStyle::glass(wave,u):patrolStyle::accent(clockNow,u*.6);
    drawRect(x+j*w/24.f,y+headH-.002f,w/24.f+.00004f,.002f,color);
  }
  y += headH + 0.006f;
  for (size_t i = 0; i < rows.size(); ++i)
  {
    const auto& r = rows[i];
    const bool sel = int(i) == selected;
    if (sel)
    {
      rounded(x + 0.006f, y + 0.002f, w - 0.012f, rowH - 0.004f, 0.007f, 0x242134ED);
      patrolStyle::bloom(x+.009f,y-.006f,w-.018f,rowH+.012f,wave+1.4,32);
      drawRect(x+.007f,y+.005f,.0023f,rowH-.010f,accent);
      rounded(x + 0.006f, y + 0.002f, w - 0.012f, (rowH - 0.004f) * 0.5f, 0.007f, 0xFFFFFF14);
    }
    float tx = x + 0.018f;
    if (!r.first.empty())
    {
      const float iw = buttonIcons(r.first, tx, y + (rowH - 0.022f) * 0.5f, 0.022f, true);
      tx += iw + 0.008f;
    }
    drawTextFont(fit(r.second, size, x + w - tx - 0.024f).c_str(), tx, y + (rowH - size) * 0.5f - 0.001f, size,
                 sel ? 0xFFFFFFFF : 0xC2CCDAFF, 0, 3);
    if (sel)
      drawTextFont(">", x + w - 0.016f, y + (rowH - size) * 0.5f - 0.001f, size, accent, 1, 2);
    y += rowH;
  }
}

void worldMarker(float x, float y, const std::string& label)
{
  // A diamond pointing down at the person, with the name above it.
  const float s = 0.010f;
  for (int i = 0; i < 4; ++i)
  {
    const float w = s * float(4 - i) * 0.5f;
    drawRect(x - w * 0.5f - 0.0012f, y - 0.004f - float(i) * 0.004f, w + 0.0024f, 0.0045f, 0x000000A0);
    drawRect(x - w * 0.5f, y - 0.0035f - float(i) * 0.004f, w, 0.0035f, i == 0 ? 0xFFFFFFFF : kBlue);
  }
  if (!label.empty())
  {
    const float size = 0.0165f, tw = textWidth(label, size) + 0.012f, h = 0.026f, ty = y - 0.022f - h;
    shadow(x - tw * 0.5f, ty, tw, h);
    drawRect(x - tw * 0.5f, ty, tw, h, kPanel);
    drawRect(x - tw * 0.5f, ty + h - 0.002f, tw, 0.002f, kBlue);
    drawText(label.c_str(), x, ty + (h - size) * 0.5f, size, kWhite, 1);
  }
}

namespace
{
// Text width from the overlay itself when it can tell, else the estimate.
float measure(const std::string& s, float size)
{
  const float w = getTextWidth(s.c_str(), size);
  return w > 0.f ? w : textWidth(s, size);
}

// The colour with its alpha scaled (0..1).
uint32_t fade(uint32_t c, float a)
{
  const uint32_t al = uint32_t(std::clamp(float(c & 0xFF) * a, 0.f, 255.f));
  return al == 0 ? 0 : (c & 0xFFFFFF00u) | std::max(1u, al);
}

// Dark text for a light pill.
constexpr uint32_t kInk = 0x0A1220FF;
}

void nameplate(float x, float y, const Plate& p)
{
  // Near: full size and colour; far: down to 80% and 55% opacity.
  const float d = std::max(0.f, p.distance);
  const float scale = std::clamp(1.1f - d / 70.f, 0.8f, 1.1f);
  const float a = p.focus ? 1.f : std::clamp(1.15f - d / 60.f, 0.55f, 1.f);

  const float nameSize = 0.019f * scale, subSize = 0.0138f * scale, tagSize = 0.0112f * scale;
  const float pad = 0.008f * scale, gap = 0.006f * scale;
  const std::string name = fit(p.name, nameSize, 0.20f);
  const std::string sub = fit(p.sub, subSize, 0.24f);
  const float nameW = measure(name, nameSize) * 0.92f;
  const float tagW = p.tag.empty() ? 0.f : measure(p.tag, tagSize) * 0.92f + 0.011f * scale;
  const float keyH = subSize * 1.3f;
  const float keyW = p.key.empty() ? 0.f : buttonIcons(p.key, 0.f, 0.f, keyH, false) + 0.005f;
  const float subW = (sub.empty() ? 0.f : measure(sub, subSize) * 0.94f) + keyW;
  const float lineW = nameW + (tagW > 0.f ? gap + tagW : 0.f);
  const float w = pad * 2.f + 0.003f + std::max(lineW, subW);
  const bool twoLines = !sub.empty() || !p.key.empty();
  const float h = pad * 1.5f + nameSize * 1.08f + (twoLines ? subSize * 1.35f : 0.f);
  const float pointerH = 0.010f * scale;
  const float left = x - w * 0.5f, top = y - pointerH - h;
  const float r = 0.007f * scale;

  // The one you're facing: a soft glow round the card that breathes.
  if (p.focus)
  {
    patrolStyle::load();
    const float breathe = 0.5f + 0.5f * float(std::sin(patrolStyle::phase(core::now())));
    const float g = 0.004f + 0.002f * breathe;
    rounded(left - g * aspect() * 1.6f, top - g, w + 2.f * g * aspect() * 1.6f, h + 2.f * g, r + g,
            fade((p.accent & 0xFFFFFF00u) | 0x50u, a * (0.6f + 0.4f * breathe)));
  }
  // Card: shadow, body, a glass highlight on the top half, the accent on the left.
  rounded(left + 0.002f, top + 0.004f, w, h, r, fade(0x00000070, a));
  rounded(left, top, w, h, r, fade(p.focus?0x11111BEF:0x0A1224EC, a));
  if(p.focus)patrolStyle::bloom(left,top-.002f,w,h+.004f,patrolStyle::phase(core::now()),int(22*a));
  rounded(left + 0.0015f, top + 0.0015f, w - 0.003f, h * 0.46f, r, fade(0xFFFFFF0C, a));
  drawRect(left, top + r * 0.6f, 0.0028f * scale, h - r * 1.2f, fade(p.accent, a));

  // Name, then the tag as a rounded pill.
  const float tx = left + pad + 0.003f;
  const float ny = top + pad * 0.7f;
  drawTextFont(name.c_str(), tx, ny, nameSize, fade(kWhite, a), 0, 2);
  if (tagW > 0.f)
  {
    const float px = tx + nameW + gap, ph = tagSize * 1.45f, py = ny + (nameSize - ph) * 0.5f + 0.0012f;
    rounded(px, py, tagW, ph, ph * 0.5f, fade(p.accent, a));
    drawTextFont(p.tag.c_str(), px + tagW * 0.5f, py + (ph - tagSize) * 0.5f - 0.0004f, tagSize, fade(kInk, a), 1, 2);
  }
  // The line under: the button (its icon) and what's going on.
  if (twoLines)
  {
    const float ly = ny + nameSize * 1.08f;
    float lx = tx;
    if (!p.key.empty())
      lx += buttonIcons(p.key, lx, ly - subSize * 0.12f, keyH, a > 0.5f) + 0.005f;
    if (!sub.empty())
      drawTextFont(sub.c_str(), lx, ly, subSize, fade(0xB8C4D6FF, a), 0, 3);
  }
  // Pointer: a small triangle down at them.
  const float pw = 0.011f * scale;
  const float pts[6] = {x - pw * 0.5f, top + h - 0.0005f, x + pw * 0.5f, top + h - 0.0005f, x, top + h + pointerH};
  drawPoly(pts, 3, fade(p.focus ? kWhite : p.accent, a));
}

void edgeMarker(float angle, const Plate& p)
{
  // Round the screen's middle on an oval, kept inside the edges; behind you it sits at the bottom.
  const float sx = std::sin(angle), cy = std::cos(angle);
  const float x = std::clamp(0.5f + sx * 0.44f, 0.06f, 0.94f);
  const float y = std::clamp(0.5f - cy * 0.40f, 0.10f, 0.88f);
  const float size = 0.0138f;
  const std::string label = p.tag.empty() ? p.name : p.tag;
  const std::string dist = core::fmt("%.0f m", p.distance);
  const float h = 0.030f, disc = h * 0.5f;
  const float discW = disc * aspect() * 2.f;
  const float w = discW + 0.010f + measure(label, size) * 0.92f + 0.008f + measure(dist, size) * 0.92f + 0.012f;
  const float left = std::clamp(x - w * 0.5f, 0.01f, 0.99f - w), top = y - h * 0.5f;
  rounded(left + 0.002f, top + 0.004f, w, h, h * 0.5f, 0x00000070);
  rounded(left, top, w, h, h * 0.5f, 0x0A1224EC);
  // A disc in the marker's colour with an arrow pointing the way to them.
  const float cxd = left + discW * 0.5f + 0.002f, cyd = top + h * 0.5f;
  {
    float pts[40];
    for (int i = 0; i < 20; ++i)
    {
      const float t = 6.2831853f * float(i) / 20.f;
      pts[i * 2] = cxd + std::cos(t) * (disc - 0.002f) * aspect();
      pts[i * 2 + 1] = cyd + std::sin(t) * (disc - 0.002f);
    }
    drawPoly(pts, 20, p.accent);
  }
  const float ax = sx, ay = -cy; // the screen direction to them
  const float len = disc * 0.62f;
  const float tipX = cxd + ax * len * aspect(), tipY = cyd + ay * len;
  const float bx = cxd - ax * len * 0.55f * aspect(), by = cyd - ay * len * 0.55f;
  const float px = -ay, py = ax; // across the arrow
  const float tri[6] = {tipX, tipY, bx + px * len * 0.6f * aspect(), by + py * len * 0.6f, bx - px * len * 0.6f * aspect(),
                        by - py * len * 0.6f};
  drawPoly(tri, 3, kInk);
  const float tx = left + discW + 0.010f;
  drawTextFont(label.c_str(), tx, top + (h - size) * 0.5f - 0.0006f, size, kWhite, 0, 2);
  drawTextFont(dist.c_str(), tx + measure(label, size) * 0.92f + 0.008f, top + (h - size) * 0.5f - 0.0006f, size,
               0xB8C4D6FF, 0, 3);
}

void toast(const std::string& title, const std::vector<std::string>& lines, double seconds)
{
  // Drawn by the HUD as a report card (the old centred box is gone).
  hud::report(title, lines, seconds);
}

void tick(double)
{
  patrolStyle::camera();
  if (input::pressed(input::Action::Menu) && !g_stack.empty())
    toggle();
  static double closed=-10,opened=-10;
  static float lastHeight=0;
  static bool visible=false;
  double clock=core::now();
  bool edit=g_open&&!g_stack.empty()&&g_stack.back().page.title=="Edit HUD layout";
  if(hud::editing&&!edit)hud::finishLayout();
  hud::editing=edit;
  if (!g_open || g_stack.empty()){
    if(visible){closed=clock;visible=false;}
    float p=std::clamp(float((clock-closed)/.16),0.f,1.f);
    if(p<1 && lastHeight>.10f){
      float f=1-p*p*(3-2*p),w=kW*(.72f+.28f*f),h=lastHeight*(.65f+.35f*f);
      rounded(kX,kY,w,h,.012f,0x090B1200u|uint32_t(195*f));
      patrolStyle::bloom(kX,kY,w,kHeaderH,patrolStyle::phase(clock),int(30*f));
      patrolStyle::sheen(kX,kY,w,h,clock,aspect(),f);
      drawTextFont("AURA GLOW PATROL  v1.0.0",kX+.020f,kY+.010f,.0165f,0xffffff00u|uint32_t(255*f),0,2);
    }
    return;
  }
  if(!visible){opened=clock;visible=true;}

  // Only reserve navigation while the panel is open. Enter belongs to the game.
  blockGameInput(VH_BLOCK_PAD_NAV);
  constexpr int menuKeys[] = {VK_UP,VK_DOWN,VK_LEFT,VK_RIGHT,VK_BACK,VK_ESCAPE,
      VK_NUMPAD0,VK_NUMPAD2,VK_NUMPAD4,VK_NUMPAD5,VK_NUMPAD6,VK_NUMPAD8,'U',VK_F4};
  for (int vk : menuKeys) blockGameKey(vk);
  const int menuKey=input::key(input::Action::Menu);
  if (menuKey>0 && menuKey!=VK_RETURN) blockGameKey(menuKey);
  if (input::pressed(input::Action::Menu)) core::log("menu: navigation ready");
  const input::Nav in = input::nav();

  if(edit){
    blockGameInput(VH_BLOCK_MOUSE|VH_BLOCK_PAD_NAV);
    if(in.back){pop();return;}
    hud::editLayout(int(in.right)-int(in.left),int(in.down)-int(in.up),in.ok);
    return;
  }
  Level& lv = g_stack.back();
  Items items = current(lv);
  if (input::pressed(input::Action::Menu)) core::log("menu: built %d rows",int(items.size()));
  fixSelection(lv, items, 1);
  for (int i = 0; i < std::min(in.upN, 8); ++i)
    move(lv, items, -1);
  for (int i = 0; i < std::min(in.downN, 8); ++i)
    move(lv, items, 1);
  bool changed = false; // a value changed or an action ran: the page is built again to show it
  if (in.up || in.down)
    radio::sfx(radio::Sfx::Move);
  if (!items.empty())
  {
    Item& it = items[size_t(lv.sel)];
    if ((in.left || in.right) && it.adjust)
    {
      it.adjust(in.left ? -1 : 1);
      radio::sfx(radio::Sfx::Move);
      changed = true;
    }
    if (in.ok && it.select)
    {
      radio::sfx(radio::Sfx::Select);
      const size_t depth = g_stack.size();
      const Level* before = &g_stack.back();
      it.select();
      changed = true;
      if (g_stack.size() != depth || !g_open || before != &g_stack.back())
        return;
    }
  }
  if (in.back)
  {
    radio::sfx(g_stack.size() > 1 ? radio::Sfx::Back : radio::Sfx::Close);
    pop();
    return;
  }

  Level& top = g_stack.back();
  if (changed)
  {
    items = current(top);
    fixSelection(top, items, 1);
  }
  const int n = int(items.size());
  if (top.sel < top.scroll)
    top.scroll = top.sel;
  if (top.sel >= top.scroll + kVisible)
    top.scroll = top.sel - kVisible + 1;
  top.scroll = std::max(0, std::min(top.scroll, std::max(0, n - kVisible)));

  // ---- Drawing ----
  const double now = core::now();
  static double s_lastFrame = 0, s_openAt = 0;
  static float s_selY = -1.f;
  static std::string s_page;
  float elapsed=std::clamp(float(now-s_lastFrame),0.f,.12f);
  if(opened>s_lastFrame||s_lastFrame==0)
    s_openAt = now, s_selY = -1.f; // just opened: slide in, put the highlight in place
  s_lastFrame = now;
  const float openT = std::min(1.f, float(now - s_openAt) / 0.2f);
  const float slide = 1.f - (1.f - openT) * (1.f - openT) * (1.f - openT);
  const float X = kX - (1.f - slide) * .065f;
  const int shown = std::min(n, kVisible);
  const float footH = 0.032f;
  const float rowsTop = kY + kHeaderH + kSubH;
  const float totalH = kHeaderH + kSubH + kRowH * float(shown) + 0.006f + footH;
  const float r = 0.012f;

  // Card and its shadow.
  rounded(X + 0.004f, kY + 0.007f, kW, totalH, r, 0x00000070);
  rounded(X, kY, kW, totalH, r, 0x090B12CC);
  lastHeight=totalH;

  patrolStyle::load();
  const double wave=patrolStyle::phase(now);
  const uint32_t rgb=patrolStyle::accent(now);
  const uint32_t muted=((rgb&0xFCFCFC00u)>>2)|0xFFu;
  const bool dutyOn=duty::on();
  const bool chase=dutyOn && pursuit::active();
  const char* state=!dutyOn?"OFF DUTY":chase?"PURSUIT":callouts::pending()?"NEW CALL":
      callouts::active()?"ASSIGNED":contacts::stoppedCount()?"ON STOP":duty::mealDue()?"MEAL DUE":callouts::busy()?"BUSY":"AVAILABLE";
  const uint32_t tint=!dutyOn?0xA9BDD1FF:chase?0xFF8475FF:callouts::pending()?0xFFCB72FF:0x59E6C1FF;
  rounded(X,kY,kW,kHeaderH,r,0x11111BEF);
  patrolStyle::sheen(X,kY,kW,totalH,now,aspect(),1);
  patrolStyle::bloom(X,kY-.008f,kW,kHeaderH+.025f,wave,28);
  drawRect(X+.011f,kY+.012f,.0024f,.038f,rgb);
  drawTextFont("AURA GLOW PATROL  v1.0.0",X+.020f,kY+.010f,.0165f,kWhite,0,2);
  const std::string unit=dutyOn?radio::callsign():"LPDFR";
  drawTextFont(fit(unit,.014f,.125f).c_str(),X+.020f,kY+.036f,.014f,0xABCCD6FF,0,3);
  drawTextFont(state,X+kW-.013f,kY+.012f,.014f,tint,2,2);
  const std::string units=dutyOn?core::fmt("BACKUP   %02d",backup::count()):"STANDBY";
  drawTextFont(units.c_str(),X+kW-.013f,kY+.036f,.0125f,0xABCCD6FF,2,3);
  patrolStyle::bloom(X,kY+kHeaderH-.022f,kW,.040f,wave,45);
  for(int j=0;j<32;++j){
    uint32_t edge=patrolStyle::mode==0?patrolStyle::glass(wave,j/31.):patrolStyle::accent(now,j/52.);
    drawRect(X+kW*j/32.f,kY+kHeaderH-.002f,kW/32.f+.0001f,.002f,edge);
  }

  // Where you are: the pages you came through, the count as a pill.
  float y = kY + kHeaderH;
  drawRect(X, y, kW, kSubH, 0x090913E8);
  patrolStyle::bloom(X,y-.013f,kW,.029f,wave,24);
  {
    int selectable = 0, selIndex = 0;
    for (int i = 0; i < n; ++i)
      if (!items[size_t(i)].header)
      {
        ++selectable;
        if (i <= top.sel)
          selIndex = selectable;
      }
    const std::string count = core::fmt("%d / %d", selIndex, selectable);
    const float cw = textWidth(count, 0.0135f) + 0.012f;
    rounded(X + kW - cw - 0.010f, y + (kSubH - 0.020f) * 0.5f, cw, 0.020f, 0.010f, 0x1C2A44FF);
    drawText(count.c_str(), X + kW - 0.010f - cw * 0.5f, y + (kSubH - 0.0135f) * 0.5f, 0.0135f, 0xA9B6C8FF, 1);
    std::string crumbs;
    for (size_t k = 0; k + 1 < g_stack.size(); ++k)
      crumbs += g_stack[k].page.title + "  \xE2\x80\xBA  ";
    const float room = kW - cw - 0.034f;
    const std::string title = fit(top.page.title, 0.0165f, room);
    std::string trail = crumbs;
    while (!trail.empty() && textWidth(trail + title, 0.0165f) > room)
    {
      // Cut from the front on a whole character (the "ÃƒÂ¢Ã¢â€šÂ¬Ã‚Âº" between pages is three bytes).
      size_t cut = std::min(trail.size(), size_t(6));
      while (cut < trail.size() && (static_cast<unsigned char>(trail[cut]) & 0xC0) == 0x80)
        ++cut;
      trail = trail.size() > 8 ? ".." + trail.substr(cut) : std::string();
    }
    drawTextFont(trail.c_str(), X + 0.012f, y + (kSubH - 0.0165f) * 0.5f, 0.0165f, 0x7F8DA3FF, 0, 3);
    drawTextFont(title.c_str(), X + 0.012f + (trail.empty() ? 0.f : getTextWidth(trail.c_str(), 0.0165f) * 0.92f),
                 y + (kSubH - 0.0165f) * 0.5f, 0.0165f, kWhite, 0, 2);
  }
  y += kSubH;

  // The highlight glides to the selected row (it jumps on a new page).
  const float selTarget = rowsTop + kRowH * float(top.sel - top.scroll);
  if (s_page != top.page.title || s_selY < 0.f)
    s_selY = selTarget, s_page = top.page.title;
  s_selY += (selTarget-s_selY)*(1.f-std::exp(-23.f*elapsed));
  if (n > 0 && top.sel >= top.scroll && top.sel < top.scroll + kVisible && !items[size_t(top.sel)].header)
  {
    rounded(X + 0.006f, s_selY + 0.003f, kW - 0.012f - (n > kVisible ? 0.006f : 0.f), kRowH - 0.006f, 0.008f, patrolStyle::mode==0?0x242134ED:muted);
    patrolStyle::bloom(X+.01f,s_selY-.009f,kW-.02f,kRowH+.018f,wave+1.4,37);
    drawRect(X+.006f,s_selY+.005f,.0025f,kRowH-.010f,rgb);
    rounded(X + 0.006f, s_selY + 0.003f, kW - 0.012f - (n > kVisible ? 0.006f : 0.f), (kRowH - 0.006f) * 0.48f, 0.008f,
            0xFFFFFF16);
  }

  for (int i = top.scroll; i < n && i < top.scroll + kVisible; ++i)
  {
    const Item& it = items[size_t(i)];
    const bool sel = i == top.sel;
    if (it.header)
    {
      // A section: small caps and a fine rule.
      std::string caps = it.label;
      for (char& c : caps)
        c = char(std::toupper(static_cast<unsigned char>(c)));
      const float hs = 0.0128f;
      if (!caps.empty())
      {
        drawTextFont(caps.c_str(), X + 0.014f, y + (kRowH - hs) * 0.5f + 0.002f, hs, rgb, 0, 2);
        const float lx = X + 0.020f + textWidth(caps, hs) * 0.85f;
        drawRect(lx, y + kRowH * 0.5f + 0.002f, X + kW - 0.014f - lx, 0.0010f, (rgb&0xFFFFFF00u)|0x45u);
      }
      else
        drawRect(X + 0.014f, y + kRowH * 0.5f, kW - 0.028f, 0.0010f, 0xFFFFFF14);
    }
    else
    {
      const uint32_t col = sel ? kWhite : (it.color ? it.color : 0xD6DEEAFF);
      const float right = X + kW - (n > kVisible ? 0.016f : 0.012f);
      const float room = right - (X + 0.014f);
      std::string value = it.value ? it.value() : std::string();
      if(value=="On") value="ON"; else if(value=="Off") value="OFF";
      const bool toggle = value == "ON" || value == "OFF";
      const bool link = value == ">";
      const bool choice = value.size() > 4 && value.front() == '<' && value.back() == '>';
      if (choice)
        value = "\xE2\x80\xB9 " + value.substr(2, value.size() - 4) + " \xE2\x80\xBA";
      float valueW = 0.f;
      if (toggle)
        valueW = 0.040f;
      else if (link)
        valueW = 0.012f;
      else if (!value.empty())
      {
        valueW = std::min(textWidth(value, kText), std::max(room * 0.36f, room - textWidth(it.label, kText)));
        value = fit(value, kText, valueW);
      }
      const std::string label = fit(it.label, kText, room - valueW - 0.010f);
      textAt(label, X + 0.014f, y, kRowH, col, 0);
      if (toggle)
      {
        const bool onv = value == "ON";
        const float pw = 0.036f, ph = 0.019f, px = right - pw, py = y + (kRowH - ph) * 0.5f;
        rounded(px, py, pw, ph, ph * 0.5f, onv ? 0x2FBF71FF : 0x3A4456FF);
        drawTextFont(value.c_str(), px + pw * 0.5f, py + (ph - 0.0118f) * 0.5f - 0.0004f, 0.0118f,
                     onv ? 0x06140CFF : 0xB8C4D6FF, 1, 2);
      }
      else if (link)
      {
        const float cx = right - 0.004f, cy = y + kRowH * 0.5f, k = 0.0055f;
        drawLine(cx - k * aspect() * 1.2f, cy - k, cx, cy, 0.0022f, sel ? kWhite : 0x7F8DA3FF);
        drawLine(cx, cy, cx - k * aspect() * 1.2f, cy + k, 0.0022f, sel ? kWhite : 0x7F8DA3FF);
      }
      else if (!value.empty())
        textAt(value, right, y, kRowH, sel ? 0xE6ECF5FF : 0x9FB0C8FF, 2);
    }
    y += kRowH;
  }
  // A slim scrollbar when the page runs past the screen.
  if (n > kVisible)
  {
    const float trackY = rowsTop + 0.004f, trackH = kRowH * float(kVisible) - 0.008f;
    drawRect(X + kW - 0.007f, trackY, 0.0022f, trackH, 0xFFFFFF14);
    const float thumbH = std::max(0.02f, trackH * float(kVisible) / float(n));
    const float thumbY = trackY + (trackH - thumbH) * float(top.scroll) / float(std::max(1, n - kVisible));
    rounded(X + kW - 0.0075f, thumbY, 0.0032f, thumbH, 0.002f, rgb);
  }
  y = rowsTop + kRowH * float(shown) + 0.006f;

  // Button help for the device you're using.
  const bool canAdjust = n > 0 && items[size_t(top.sel)].adjust;
  std::vector<std::pair<std::string, const char*>> help = {{input::promptOk(), "select"}, {input::promptBack(), "back"}};
  if (canAdjust)
    help.push_back({input::promptAdjust(), "change"});
  {
    constexpr float icon = 0.020f, size = 0.0145f;
    drawRect(X + 0.010f, y, kW - 0.020f, 0.0010f, 0xFFFFFF14);
    auto textW = [&](const char* t) {
      const float w = getTextWidth(t, size);
      return w > 0.f ? w : textWidth(t, size);
    };
    float total = 0.f;
    for (const auto& hp : help)
      total += buttonIcons(hp.first, 0.f, 0.f, icon, false) + 0.004f + textW(hp.second) + 0.014f;
    total -= 0.014f;
    float hx = X + (kW - total) * 0.5f;
    for (const auto& hp : help)
    {
      hx += buttonIcons(hp.first, hx, y + (footH - icon) * 0.5f, icon, true) + 0.004f;
      drawTextFont(hp.second, hx, y + (footH - size) * 0.5f, size, 0x9FB0C8FF, 0, 3);
      hx += textW(hp.second) + 0.014f;
    }
    y += footH;
  }

  // What the selected row does, on a card below.
  if (n > 0 && !items[size_t(top.sel)].desc.empty())
  {
    const std::vector<std::string> lines = wrap(items[size_t(top.sel)].desc, 46);
    const float lh = 0.019f;
    const float h = lh * float(lines.size()) + 0.016f;
    y += 0.008f;
    rounded(X + 0.003f, y + 0.005f, kW, h, 0.010f, 0x00000060);
    rounded(X, y, kW, h, 0.010f, 0x10121BEC);
    patrolStyle::bloom(X,y-.012f,kW,.034f,wave+2.,21);
    const float ix = X + 0.016f, iy = y + 0.009f + 0.0065f;
    {
      float pts[40];
      for (int k = 0; k < 20; ++k)
      {
        const float t = 6.2831853f * float(k) / 20.f;
        pts[k * 2] = ix + std::cos(t) * 0.0075f * aspect();
        pts[k * 2 + 1] = iy + std::sin(t) * 0.0075f;
      }
      drawPoly(pts, 20, rgb);
    }
    drawTextFont("i", ix, iy - 0.0062f, 0.0125f, kWhite, 1, 2);
    float ly = y + 0.008f;
    for (const std::string& l : lines)
    {
      drawText(l.c_str(), X + 0.030f, ly, 0.0158f, 0xB8C4D6FF, 0);
      ly += lh;
    }
  }
}
}
