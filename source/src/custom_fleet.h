#pragma once
#include <string>
#include <iterator>

namespace duty {void customPatrol(int index);}
namespace special
{
struct Unit
{
  const char *key, *label, *details;
  int row;
  int primary[3], secondary[3];
  unsigned long long model=0; unsigned preset=0;
};
// Negative rows use the model and police preset directly.
inline constexpr Unit units[] = {
  {"CW_Buffalo","Midnight Buffalo","Highway Patrol / midnight blue and ice white.",13,{11,19,43},{222,236,245}},
  {"CW_Gauntlet","Coastal Gauntlet","Vice Beach PD / racing blue and silver.",42,{9,61,117},{184,195,209}},
  {"CW_Granger","Harbor K9 Granger","Hamlet PD / forest green and white. Use the K9 menu for your dog.",10,{23,54,47},{231,231,222}},
  {"CW_Montagne","Freeway Montagne","Highway Patrol / graphite and champagne.",14,{42,47,55},{197,173,126}},
  {"CW_Landstalker","Airport Landstalker","Vice Dale PD / white and navy.",53,{234,235,231},{15,33,68}},
  {"CW_Stanier","Classic Stanier","Vice City PD / black and white.",47,{11,11,12},{242,241,231}},
  {"CW_Lowline","County Lowline","Leonard County / burgundy and tan.",25,{78,18,29},{192,162,124}},
  {"CW_Bison","Trail Bison 1800","Factory police kit. Wait for the lights to load.",33,{175,150,112},{46,56,35}},
  {"CW_Blast","Beach Blast","Vice Beach PD / light silver and marine blue.",40,{199,213,220},{17,81,133}},
  {"CW_Riot","Tactical Riot","Vice Dale PD / charcoal and black.",56,{38,40,44},{7,8,10}},
  {"CW_coquette4","Coquette D10","Highway interceptor. Factory police preset.",-1,{},{},0x96F79E5E3405B7E9ull,0x5E3E0034u},
  {"CW_tempesta","Tempesta","High-speed pursuit. Factory police preset.",-1,{},{},0xC5DFEB180225A12Aull,0xAA5C6802u},
  {"CW_buffalo","Buffalo Classic","Classic patrol. Factory police preset.",-1,{},{},0x4A107770FE63D53Aull,0x1FD2CC6Cu},
  {"CW_verus","Verus ATV","Beach and trail patrol. Factory police preset.",-1,{},{},0x4B82320CC5293143ull,0xB129588Au},
  {"CW_brigade","Brigade","Heavy rescue. Factory police preset.",-1,{},{},0x813B4B530E463889ull,0x86A3B6EDu},
};
inline const Unit* find(const std::string& key)
{
  for (const auto& unit : units) if (key == unit.key) return &unit;
  return nullptr;
}
}
