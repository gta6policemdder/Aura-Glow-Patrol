#pragma once
#include <atomic>
#include <cmath>
#include <vector>
#include <cstdint>
namespace airscope {
constexpr unsigned count=36;
inline std::atomic<unsigned> bars[count]{};
inline std::atomic<unsigned> progress{0};
inline void reset(){
 progress.store(0);
 for(auto& v:bars)v.store(0);
}
// Only the dispatch worker reads PCM. Publish 20 ms RMS buckets at the playback cursor.
struct Meter {
 unsigned done=0;
 void update(const std::vector<int16_t>& pcm,size_t cursor){
  if(cursor>pcm.size())cursor=pcm.size();
  const unsigned end=unsigned(cursor/441);
  if(end<=done)return;
  if(end-done>count)done=end-count;
  while(done<end){
   double sum=0;
   for(size_t i=size_t(done)*441;i<size_t(done+1)*441;i++){
    double v=pcm[i]/32768.;sum+=v*v;
   }
   double rms=std::sqrt(sum/441.);
   bars[done%count].store(unsigned(1000.*(1.-std::exp(-7.*rms))));
   ++done;
  }
  progress.store(done);
 }
};
inline float level(unsigned end,unsigned index){
 if(index>=count || end+index<count)return 0.f;
 return bars[(end+index-count)%count].load()*.001f;
}
}
