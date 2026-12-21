#pragma once
#include "radio.h"
#include <cctype>
namespace rp {
inline const char* citizens[]={"Hi, Officer. My phone's dead. Do you know where I can get a cab?",
"I've been walking in circles. Is there a bus stop near here?",
"Thanks. I'll ask inside and see if they'll call one for me.",
"Okay, I'll check the route map. Thanks for stopping.",
"Officer, I found this wallet by the curb. I didn't want to leave it there.",
"Excuse me, somebody left these keys on a bench. Can I turn them in to you?",
"Yeah, right over there. I haven't seen anyone come back for it.",
"I waited a few minutes. Nobody came looking for them.",
"Sure, Officer. My wallet's in my back pocket. Can I reach for it?",
"Okay. Just give me a second, my hands are shaking a little.",
"Look, I'm stopped. Can you just tell me what's going on?",
"Yeah, the car's mine. The paperwork should be in the glove box.",
"It's borrowed. I can call the owner if that helps.",
"I know it's out of date. I thought I had another week.",
"I've got the insurance card on my phone. Let me pull it up.",
"I don't have a current policy. I know, I should've sorted that out.",
"I'm okay. I just get nervous when I see those lights.",
"I'm fine, thanks. Was there something wrong with the car?",
"I'm not going to answer any more questions right now.",
"All right. I'll wait here while you check.",
"Okay, I'll keep my hands where you can see them.",
"I don't have my license with me. Can I give you my name?",
"I've got the passenger side.",
"I'll stay back here and watch traffic.",
"You're good. I'll stay with the car.",
"I'll keep an eye on this side.",
"Officer, I already told you what happened.",
"Sorry, can you give me a second to think?"};
inline const char* dispatch[]={"Copy that. I'll keep the channel clear for you.",
"All right, I've got you back in service.",
"Ten four. I'll find another unit for that one.",
"Understood. I'll pass it on to the next car.",
"Copy. You're clear of that call.",
"All right, that's closed out. Thanks for the update.",
"Copy, you're on your way. Let me know when you get there.",
"Got it. I'll show you responding.",
"Copy, code three. I'll keep the air clear.",
"Ten four. You're responding code three.",
"Copy, I have you on scene.",
"Got you there. Let me know if you need another car.",
"Your cover unit just pulled up.",
"Second car's there with you now.",
"Just checking in. How are you doing on that stop?",
"Everything all right over there? Give me a status when you can.",
"Copy, you're okay. I'll let you finish up.",
"Ten four. I'll stay on the air if you need me.",
"Someone's trying to flag you down. Looks like they need directions.",
"There's a caller nearby with some found property. Can you take a look?",
"Copy. I'll close that out as a public assist.",
"Got it. I'll log the property for the front desk.",
"I've got you on a traffic stop in",
"Copy, traffic stop in",
"Another car's headed your way. Code two,",
"Copy. I'm sending a second unit, code three,",
"You're clear. No calls holding for you right now.",
"One in custody. Copy that.",
"Your cover units are clear. I'll put them back in service.",
"Go ahead. I read you loud and clear.",
"Copy. You're still on that traffic stop.",
"You're tied up. I'll hold the next call.",
"Checking the notes now. Stand by.",
"Nothing else from the caller yet. I'll let you know if that changes."};
inline std::string key(int i){return "rp_d"+std::to_string(i);}
inline std::string area(const std::string& name){
 std::string k="rp_d_";
 for(unsigned char c:name) k+=std::isalnum(c)?char(std::tolower(c)):'_';
 return k;
}
inline std::string unit(){return radio::callsignSpoken()=="9 Henry 21"?"rp_unit":"rp_unit_any";}
inline void send(int i,bool address=false){
 std::vector<std::string> clips;
 if(address)clips.push_back(unit());
 clips.push_back(key(i));
 radio::sayClips((address?radio::callsignSpoken()+". ":std::string())+dispatch[i],clips,true);
}
inline void respond(int i,const std::string& place){
 radio::sayClips(radio::callsignSpoken()+". "+dispatch[i]+" "+place+".",{unit(),key(i),area(place)},true);
}
inline void talk(const Ped& p,int i){radio::pedSay(p,citizens[i],true);}
inline int reply(int topic,int attitude,bool licensed,bool owner,bool current,bool insured){
 if(topic==0)return !licensed?21:attitude==2?10:attitude==1?9:8;
 if(topic==1)return !current?13:owner?11:12;
 if(topic==2)return insured?14:15;
 return attitude==2?18:attitude==1?16:17;
}
}
namespace ambient { void assistAction(); void tryAssist(); }
namespace contacts { void consoleAction(int); }
namespace radio { void replayDispatch(); }
