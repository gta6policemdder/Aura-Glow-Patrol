// What people say out loud during a contact. Three moods per moment: calm, nervous, hostile.
#include "police.h"
#include "radio.h"

namespace radio
{
namespace
{
struct Set
{
  Line line;
  std::vector<const char*> calm, nervous, hostile;
};

const std::vector<Set>& sets()
{
  static const std::vector<Set> k = {
      {Line::PulledOver,
       {"Evening, officer. Is there a problem?", "Hi, officer. What seems to be the trouble?",
        "Sorry, was I going too fast?", "Hey there. Everything alright?", "Officer. What can I do for you?",
        "Oh, hello. Did I miss a sign?", "Good evening. I'll keep my hands on the wheel."},
       {"Oh man... hi, officer. Did I do something wrong?", "Is everything okay, officer?",
        "I wasn't speeding, I swear.", "Oh no, oh no. Hi. Hello.", "Is this about the light back there?",
        "I-I'm sorry, whatever it was.", "Am I in trouble?"},
       {"What now? I was doing the speed limit.", "Seriously? You've got nothing better to do?",
        "Am I being detained, or what?", "Make this quick.", "I'm recording this, just so you know.",
        "Let me guess, broken tail light?", "This better be good."}},
      {Line::Stopped,
       {"Sure, officer. What's going on?", "Okay. How can I help you?", "No problem, what do you need?",
        "Hi. Is something wrong?", "Of course. What's up?", "Sure thing, officer."},
       {"Uh... yeah? What's this about?", "I didn't do anything, I promise.", "Is this about something?",
        "Me? Why me?", "Okay... okay. What's going on?", "Did somebody call you about me?"},
       {"Why are you stopping me?", "I know my rights.", "Make it quick, I've got places to be.",
        "What, walking's a crime now?", "Not this again.", "You got a reason, or just bored?"}},
      {Line::HandsUp,
       {"Okay, okay, my hands are up.", "Alright, I'm not doing anything.", "Easy, easy. Hands up.",
        "Whoa, okay. Relax."},
       {"Don't shoot! Please!", "My hands are up, my hands are up!", "Please don't hurt me!",
        "I'm not armed! I'm not armed!"},
       {"Fine! Happy now?", "This is harassment, man.", "You're gonna regret this.", "Put the gun down, cowboy."}},
      {Line::Arrested,
       {"Wait, what? This has to be a mistake.", "Okay... can I call my lawyer?", "Am I really under arrest?",
        "Okay. I won't resist."},
       {"No, no, no, please, I can't go to jail!", "I'm sorry, I'm sorry, I'll cooperate.",
        "My mom is going to kill me.", "Please, I have a kid at home!", "This can't be happening."},
       {"You're making a big mistake.", "Get your hands off me!", "I want a lawyer, now.",
        "I'll have your badge for this.", "Watch the wrists, man!", "I'll be out before your shift ends."}},
      {Line::Cited,
       {"Alright. Thank you, officer.", "Okay, I understand. Have a good one.", "Fair enough. Thanks.",
        "Okay. I'll slow down."},
       {"Okay... thanks. I'll be more careful.", "Right. Okay. Sorry about that.", "How much is this going to cost?",
        "Okay. Can I go now?"},
       {"Whatever. I'll see you in court.", "Great. Thanks for nothing.", "I'm fighting this.",
        "Unbelievable.", "Hope you hit your quota."}},
      {Line::Warned,
       {"Thank you, officer, I appreciate it.", "Thanks, I'll be more careful.", "That's very kind. Thank you.",
        "Won't happen again."},
       {"Oh, thank you. Thank you so much.", "Really? Thanks, officer.", "Phew. Thank you.",
        "You won't see me again, promise."},
       {"Yeah, yeah. Can I go now?", "Wow. Generous.", "Was that so hard?", "Cool. Bye."}},
      {Line::Released,
       {"Have a good day, officer.", "Take care, officer.", "Stay safe out there.", "Thanks. Have a good one."},
       {"Okay... thanks.", "So I can go? Okay. Thanks.", "Really? Okay. Bye.", "Thank you. Seriously."},
       {"Finally.", "About time.", "Waste of my evening.", "Later."}},
      {Line::Fleeing,
       {"Not today!", "Sorry, gotta go!", "Nope!"},
       {"I'm not going back!", "Oh no, no, no!", "I can't, I can't!", "Leave me alone!"},
       {"You'll never catch me!", "Later, pig!", "Catch me if you can!", "Too slow!", "See ya!"}},
      {Line::Fighting,
       {"Back off!", "Don't make me do this!"},
       {"Stay away from me!", "Don't touch me!", "Get off me!"},
       {"Come on then!", "You want some?", "Get away from me!", "Let's go!", "Try it!"}},
      {Line::Surrender,
       {"Okay! Okay! I give up!", "Alright, I'm done. I'm done."},
       {"Don't shoot! I give up!", "Please, I'm done, I'm done!", "Okay! I surrender!"},
       {"Alright! Alright! I'm done.", "Fine, you got me.", "Ugh. Fine."}},
      {Line::PatDown,
       {"Go ahead, I've got nothing.", "Sure, no problem.", "Pockets are empty, mostly."},
       {"Uh... okay. Careful.", "There's nothing on me, really.", "Is this necessary?"},
       {"I don't consent to this.", "Watch your hands.", "Hurry up.", "Find anything? Didn't think so."}},
      {Line::OrderedOut,
       {"Okay, getting out.", "Sure, officer.", "No problem.", "Alright, coming out."},
       {"Why do I have to get out?", "Okay, okay, I'm getting out.", "Am I in trouble?"},
       {"This is ridiculous.", "Fine, I'm getting out.", "Unbelievable.", "Happy now?"}},
      {Line::EngineOff,
       {"Sure.", "Engine's off.", "Done."},
       {"Okay, it's off.", "Turning it off now.", "It's off, it's off."},
       {"There. Happy?", "Whatever you say.", "Fine."}},
      {Line::Breathalyzer,
       {"Sure, I haven't been drinking.", "Okay, go ahead.", "Fine by me."},
       {"Do I have to? Okay...", "I only had one, I swear.", "Is this going to hurt?"},
       {"I refuse. Actually, fine.", "This is a waste of time.", "Whatever, let's get it over with."}},
      {Line::Booked,
       {"Can I make my phone call now?", "How long does this take?"},
       {"How long will I be in here?", "Is there a bail hearing tonight?"},
       {"I'll be out by tomorrow.", "My lawyer's going to love this."}},
      {Line::TransportOfficer,
       {"Alright, come with me. Watch your head.", "Let's go, partner. Into the car.", "Easy now. This way.",
        "Come on, nice and slow.", "Step this way. Mind the door."},
       {"Alright, come with me. Watch your head.", "Easy. Nobody's going to hurt you."},
       {"Let's go. Don't make this harder than it has to be.", "Walk. Now."}},
      {Line::TransportArrive,
       {"Transport unit. Who've you got for me?", "Evening. I'll take them off your hands.",
        "Transport's here. Let's get them loaded.", "Transport. Where's my passenger?"},
       {"Transport unit. Who've you got for me?"},
       {"Transport's here."}},
      {Line::BackupOfficer,
       {"I'm here. What do you need?", "Backup on scene.", "Right behind you, officer.", "What've we got?",
        "I've got your back."},
       {"I'm here. What do you need?"},
       {"Backup on scene."}},
  };
  return k;
}
}

std::string line(Line l, int attitude)
{
  for (const Set& s : sets())
    if (s.line == l)
    {
      const std::vector<const char*>& pool = attitude >= 2 ? s.hostile : attitude == 1 ? s.nervous : s.calm;
      const std::vector<const char*>& use = pool.empty() ? s.calm : pool;
      if (use.empty())
        return std::string();
      // Never the same line twice in a row for a moment.
      static std::vector<std::pair<int, size_t>> s_last;
      const int key = int(l) * 4 + attitude;
      size_t last = size_t(-1);
      for (const auto& e : s_last)
        if (e.first == key)
          last = e.second;
      size_t i = size_t(core::randInt(0, int(use.size()) - 1));
      if (use.size() > 1 && i == last)
        i = (i + 1 + size_t(core::randInt(0, int(use.size()) - 2))) % use.size();
      bool found = false;
      for (auto& e : s_last)
        if (e.first == key)
          e.second = i, found = true;
      if (!found)
        s_last.push_back({key, i});
      return use[i];
    }
  return std::string();
}

void react(const Ped& p, Line l)
{
  if (!game::exists(p) || game::dead(p))
    return;
  const int mood = game::isCop(p) ? 0 : persona::of(p).attitude;
  // The game's speech native is not called any more: it refused every line, and the requests it was
  // handed were the most likely cause of two game crashes a few seconds later (see the README).
  pedSay(p, line(l, mood), true);
}
}
