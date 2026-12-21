// What you can ask someone, and what they answer. The questions follow the situation (a traffic stop, a
// stop on foot, someone in custody, the call that brought you there) and the answers follow the person:
// their record, their car, what they did, their mood, and whether they have something to hide (then they
// lie, badly when nervous, flatly when hostile). The facts of a person's story stay the same; how they say
// it changes each time (deliver), and a nervous liar asked twice may tell a different story.
#include "police.h"

namespace questions
{
namespace
{
uint64_t g_seed = 0;
std::vector<std::string> g_opts; // the options of the last one(): kept with the question as its other stories

// One of the options, the same one every time for this person and question.
const char* one(std::initializer_list<const char*> options, uint64_t salt)
{
  const uint64_t s = core::mix64(g_seed ^ salt);
  const size_t n = options.size();
  g_opts.assign(options.begin(), options.end());
  return *(options.begin() + long(s % n));
}

std::string uh(const std::string& s, bool nervous)
{
  return nervous ? "Uh... " + s : s;
}

// How many times you asked this person this question.
struct Asked
{
  Entity ped;
  std::string text;
  int count;
};
std::vector<Asked> g_asked;

int bumpAsked(const Ped& p, const std::string& text)
{
  for (Asked& a : g_asked)
    if (a.ped == p && a.text == text)
      return ++a.count;
  if (g_asked.size() > 400)
    g_asked.erase(g_asked.begin(), g_asked.begin() + 100);
  g_asked.push_back({p, text, 1});
  return 1;
}

template <size_t N> const char* any(const char* const (&a)[N])
{
  return a[size_t(core::randInt(0, int(N) - 1))];
}

bool endsSentence(char c)
{
  return c == '.' || c == '!' || c == '?';
}

// "Home." -> "home." after an opener ("Like I said, home."); "I", "I'm" and names keep their capital.
std::string lowerFirst(const std::string& s)
{
  if (s.size() < 2 || !std::isupper(static_cast<unsigned char>(s[0])) || s[0] == 'I' ||
      !std::islower(static_cast<unsigned char>(s[1])))
    return s;
  std::string out = s;
  out[0] = char(std::tolower(static_cast<unsigned char>(out[0])));
  return out;
}

// "Here you go." + ", officer" -> "Here you go, officer." (only on a plain statement).
std::string withCloser(const std::string& s, const char* closer)
{
  if (s.empty() || s.back() != '.' || s.find("...") != std::string::npos)
    return s;
  return s.substr(0, s.size() - 1) + closer + ".";
}

// The first sentence only.
std::string firstSentence(const std::string& s)
{
  for (size_t i = 0; i + 1 < s.size(); ++i)
    if (endsSentence(s[i]) && s[i + 1] == ' ' && (i < 2 || s[i - 1] != '.'))
      return s.substr(0, i + 1);
  return s;
}

std::string stammer(const std::string& s)
{
  const size_t sp = s.find(' ');
  if (sp == std::string::npos || sp > 8 || !std::isalpha(static_cast<unsigned char>(s[0])))
    return s;
  return s.substr(0, 1) + "-" + s;
}

std::string slur(const std::string& s)
{
  std::string out;
  for (size_t i = 0; i < s.size(); ++i)
  {
    const char c = s[i];
    out += c;
    if ((c == 's' || c == 'S') && i + 1 < s.size() && s[i + 1] != 'h' && core::chance(0.4f))
      out += 'h';
  }
  if (core::chance(0.45f))
  {
    const size_t dot = out.find(". ");
    if (dot != std::string::npos)
      out.insert(dot + 1, " *hic*");
    else
      out += " *hic*";
  }
  return out;
}
}

std::vector<Question> forPed(const Ped& p, bool stopped, bool custody, const Vehicle& car)
{
  std::vector<Question> q;
  if (!game::exists(p))
    return q;
  g_seed = core::mix64(p.a ^ core::mix64(p.b));
  const persona::Record r = persona::of(p);
  const persona::Conduct c = persona::conduct(p);
  const bool hasCar = game::exists(car);
  const persona::VehicleRecord v = hasCar ? persona::vehicle(car, p) : persona::VehicleRecord{};
  const std::string call = callouts::reasonFor(p);
  const bool calm = r.attitude == 0, nervous = r.attitude == 1, hostile = r.attitude == 2;
  const bool drunk = r.bac >= 0.08f, buzzed = r.bac > 0.f;
  const bool hiding = r.contraband || !r.warrant.empty() || v.stolen || v.contraband;
  const bool wallet = std::find(r.pockets.begin(), r.pockets.end(), std::string("Wallet")) != r.pockets.end();

  auto add = [&](const char* text, std::string answer) {
    q.push_back({text, answer, g_opts});
    g_opts.clear();
  };

  // ---- About the call that brought you here ----
  const size_t callFrom = q.size();
  if (call == "assault" || call == "domestic")
    add("What happened here?",
        hostile ? one({"Nothing happened. Mind your business.", "They had it coming.", "Ask them, not me.",
                       "Nothing you need to worry about."},
                      1)
        : nervous ? one({"It was just an argument, it got out of hand.", "They started it, I swear!",
                         "I don't even know how it started. It all happened so fast.", "It's a misunderstanding."},
                        1)
                  : one({"Look, we had a disagreement. It's over now.", "I was defending myself.",
                         "We both said some things. Nobody's hurt.", "Someone called you over nothing, honestly."},
                        1));
  else if (call == "fight")
    add("Who started this?", one({"Not me! Ask them!", "They jumped me first.", "It's nothing, we're friends.",
                                  "He swung first, everybody saw it.", "Does it matter? It's done."},
                                 2));
  else if (call == "suspicious" || call == "trespass")
    add("What are you doing here?",
        hostile ? one({"Last I checked it's a free country.", "Standing. Is that illegal now?", "None of your business."}, 3)
                : uh(one({"Just waiting for a friend.", "I was taking a shortcut.", "Looking for my dog.",
                          "My car broke down up the street.", "I work around here. Night shift."},
                         3),
                     nervous));
  else if (call == "shoplifter")
    add("Did you take anything from the store?",
        r.contraband || nervous ? uh(one({"No! I paid for everything.", "I don't know what you're talking about.",
                                          "I forgot I had it in my hand, okay?", "The receipt's... somewhere."},
                                         4),
                                     true)
        : hostile ? one({"Prove it.", "Search me then. Oh wait, you need a reason."}, 4)
                  : one({"No, I didn't even go in.", "No. I just looked around and left."}, 4));
  else if (call == "drunk")
    add("How much have you had to drink tonight?",
        drunk ? one({"Just a few... beers. Maybe six.", "I'm fine! I'm totally fine.", "Not enough, man!",
                     "Two. Two drinks. Big ones.", "I lost count, if I'm honest."},
                    5)
              : one({"Barely anything, honest.", "One glass of wine with dinner.", "Nothing. I'm just tired."}, 5));
  else if (call == "stolen")
    add("Whose car is this?", v.stolen ? uh(one({"My cousin's. He lets me drive it.", "A friend lent it to me.",
                                                 "I bought it last week, I don't have the papers yet.",
                                                 "It's my uncle's. Call him. Actually, his phone's off."},
                                                6),
                                            true)
                                       : one({"It's mine.", "Mine. Paid off last year."}, 6));
  else if (call == "hitrun")
    add("Did you hit another car back there?",
        hostile ? one({"I didn't hit anything.", "Show me the damage then."}, 7)
                : uh(one({"I didn't feel anything!", "No, that wasn't me.", "I thought it was a pothole.",
                          "There was a bump, but I didn't see a car."},
                         7),
                     nervous));
  else if (call == "reckless" || call == "racing")
    add("Why were you driving like that?",
        hostile ? one({"Like what?", "I drive fine.", "Everybody drives like that here."}, 8)
                : one({"I'm late for work.", "Sorry, I didn't realize how fast I was going.", "Someone was chasing me!",
                       "My wife's in labor. Well, she might be.", "I just got this car, I was testing it."},
                      8));
  else if (call == "shots" || call == "armed")
    add("Where's the gun?", r.armed ? (hostile ? one({"What gun?", "I don't know what you're talking about."}, 9)
                                               : uh("I... I don't have a gun.", true))
                                    : one({"I don't have a gun! Search me!", "There's no gun, I swear!",
                                           "I heard the shots too, I ran!"},
                                          9));
  else if (call == "warrant")
    add("Did you know there's a warrant out for you?",
        hostile ? one({"So what?", "That's old news.", "Not my problem."}, 10)
        : nervous ? one({"Oh no... I thought that got dropped.", "My lawyer said he'd handle that!"}, 10)
                  : one({"A warrant? For what?", "That has to be someone else."}, 10));
  else if (call == "officer")
    add("Why did you attack that officer?",
        hostile ? one({"He put his hands on me first.", "He had it coming."}, 11)
                : one({"I panicked, okay?", "I didn't know he was a cop!"}, 11));

  // More about the call: a second question for each kind, a general one for the rest.
  if (call == "assault" || call == "domestic" || call == "fight")
    add("Did you hit anyone?", hostile ? one({"So what if I did?", "Prove it.", "They deserved worse."}, 30)
                               : nervous ? uh(one({"Only to get them off me!", "I... maybe. Once.", "No! Well, sort of."}, 30), true)
                                         : one({"No, I never touched anybody.", "I pushed him away, that's all."}, 30));
  else if (call == "suspicious" || call == "trespass")
    add("Do you live around here?", hostile ? one({"Why, you want to come over?", "Close enough."}, 31)
                                            : uh(one({"Couple blocks over.", "My girlfriend does.", "Not really, no."}, 31), nervous));
  else if (call == "shoplifter")
    add("Can I see a receipt?", r.contraband || nervous ? uh(one({"I threw it away.", "It's... somewhere.", "They didn't give me one."}, 32), true)
                                                        : one({"Sure, here.", "I didn't buy anything, so no."}, 32));
  else if (call == "drunk" || call == "dui")
    add("Where were you drinking?", drunk ? one({"The Malibu. No, the other one.", "At my buddy's place.", "Here and there."}, 33)
                                          : one({"I wasn't drinking.", "Just dinner, one glass."}, 33));
  else if (call == "stolen")
    add("Where did you get this car?", v.stolen ? uh(one({"A guy sold it to me cheap.", "It was just... sitting there with the keys.", "I'm borrowing it."}, 34), true)
                                                : one({"The dealer on Ocean Drive.", "Bought it used, last year."}, 34));
  else if (call == "hitrun")
    add("Why didn't you stop?", hostile ? one({"Stop for what?", "I had somewhere to be."}, 35)
                                        : uh(one({"I panicked.", "I didn't know I hit anything!", "I was going to call it in."}, 35), nervous));
  else if (call == "reckless" || call == "racing")
    add("Were you racing someone?", hostile ? one({"Racing? In this?", "Maybe. You'll never catch him now."}, 36)
                                            : one({"No, no racing.", "It was a friendly thing, nobody got hurt.", "He started it at the light."}, 36));
  else if (call == "shots" || call == "armed")
    add("Did you fire a weapon tonight?", r.armed ? (hostile ? one({"Lawyer.", "You see me with a gun?"}, 37) : uh("No... no, I didn't fire anything.", true))
                                                  : one({"No! I was ducking like everyone else.", "I don't even own a gun."}, 37));
  else if (call == "warrant")
    add("When were you last in court?", hostile ? one({"None of your business.", "Ask the judge."}, 38)
                                                : uh(one({"Last year? I lose track.", "I had a date coming up, I think.", "I don't remember."}, 38), nervous));
  else if (call == "officer")
    add("Do you know you just assaulted a police officer?", hostile ? one({"He started it.", "Good."}, 39)
                                                                    : one({"I didn't know he was police, I swear!", "I'm sorry, I lost it."}, 39));
  else if (!call.empty())
    add("What happened here?", hostile ? one({"Nothing. Go away.", "You tell me, you're the cop."}, 40)
                               : uh(one({"I don't know, it all happened so fast.", "Nothing, really. Someone overreacted.",
                                         "I was just standing here."}, 40), nervous));
  for (size_t i = callFrom; i < q.size(); ++i)
    q[i].topic = 0;
  // For anyone in a call: what they carry, who else is in it, whether they'll work with you. The answers can
  // change the call: a confession, an accomplice, a run for it, a fight, or a suspect who calms down.
  if (!call.empty() && !custody)
  {
    add("Do you have anything on you I should know about?",
        r.armed ? (hostile ? one({"Pat me down and find out.", "Nothing that concerns you."}, 41)
                           : uh(one({"No... nothing.", "Why, what do you think I have?"}, 41), true))
        : r.contraband ? uh(one({"Just my wallet and keys.", "No, nothing like that.", "Define 'anything'."}, 41), true)
                       : one({"Just my phone and wallet.", "No, nothing. Check if you want.", "Keys, gum. That's it."}, 41));
    q.back().topic = 1;
    add("Is anyone else involved in this?",
        hostile ? one({"I don't snitch.", "Figure it out yourself."}, 42)
                : uh(one({"No, just me.", "I don't think so.", "Nobody else, I swear."}, 42), nervous && hiding));
    q.back().topic = 2;
    add("Are you going to cooperate with me?",
        hostile ? one({"Depends what you want.", "We'll see.", "Why should I?"}, 43)
        : nervous ? one({"Y-yes. What do I need to do?", "I... I guess. Yeah."}, 43)
                  : one({"Of course, officer.", "Yes. I've got nothing to hide."}, 43));
    q.back().topic = 3;
  }

  // ---- In custody ----
  if (custody)
  {
    add("Do you understand your rights?",
        hostile ? one({"I want a lawyer. I'm not saying anything else.", "I know my rights better than you do.",
                       "Lawyer. That's all you get."},
                      20)
        : calm ? one({"Yes, I understand.", "Yes. Can I still make a phone call?", "I understand."}, 20)
               : one({"Yeah... yeah, I get it.", "I think so. This is really happening, huh?"}, 20));
    if (c.fled || c.fledVehicle)
      add("Why did you run?",
          hiding ? uh(one({"I panicked.", "I didn't want to go back to jail.", "I don't know, my legs just went.",
                           "I've got a kid at home, I can't get locked up."},
                          21),
                      nervous)
                 : one({"I don't know, I just freaked out.", "I thought you were someone else.",
                        "I didn't hear you say stop, honest."},
                       21));
    if (c.fought)
      add("Why did you fight me?",
          hostile ? one({"You grabbed me!", "You came at me first.", "I'd do it again."}, 22)
                  : one({"I'm sorry, I wasn't thinking.", "I panicked. I'm sorry.", "I didn't mean to hurt anyone."}, 22));
    add("Anything you want to tell me?",
        hostile ? one({"Nope.", "Yeah. You've got the wrong guy.", "Not without my lawyer."}, 23)
        : !r.warrant.empty() ? uh("I know about the warrant. I was going to turn myself in.", nervous)
        : r.contraband ? (nervous ? one({"The stuff in my pocket isn't mine. I'm holding it for a friend.",
                                         "Those aren't my pants. I borrowed them."},
                                        23)
                                  : "No.")
                       : one({"I didn't do anything wrong.", "This is a huge mistake.", "Just that I'm sorry."}, 23));
    add("Are you hurt? Do you need a doctor?",
        c.fought ? one({"My wrist hurts from the cuffs.", "My head... you hit me pretty hard.", "My shoulder's messed up."}, 24)
                 : one({"No, I'm fine.", "The cuffs are tight, that's all.", "No. Just let me sit down."}, 24));
    add("Is there anyone you want us to call?",
        one({"My mom. Please call my mom.", "My lawyer.", "No one.", "My girlfriend, she'll be worried.",
             "My boss, I'm gonna miss my shift.", "My sister. She'll know what to do."},
            25));
    return q;
  }

  // ---- Traffic stop ----
  if (hasCar)
  {
    add("Do you know why I stopped you?",
        hostile ? one({"You tell me. I wasn't doing anything.", "Because you people have nothing better to do?",
                       "Let me guess. Quota?", "No, and I'm sure you'll tell me."},
                      30)
        : nervous ? one({"N-no... did I do something wrong?", "Was it the light? I swear it was yellow.",
                         "Is it the car? It's not my car. I mean, it is, but...", "I have no idea, sorry."},
                        30)
                  : one({"Was I going a little fast? Sorry about that.", "Is my tail light out again?",
                         "I'm guessing I missed a stop sign?", "No idea. Everything okay?"},
                        30));
    add("License and registration, please.",
        r.license == "None" ? uh(one({"I... left my license at home.", "I don't have it on me.",
                                      "I'm between licenses right now."},
                                     31),
                                 true)
        : r.license == "Suspended" ? uh(one({"Here. It, uh, might have an issue.", "Here. There was a thing with the DMV."}, 31),
                                        nervous)
        : r.license == "Expired" ? one({"Here you go. I've been meaning to renew it.", "Here. It's expired, I know, I know."}, 31)
        : v.registration != "Valid" ? one({"Here's my license. The registration's... somewhere in the glovebox.",
                                           "License, sure. Registration's at home, I think."},
                                          31)
                                    : one({"Here you go, officer.", "Sure, one second. Here.", "Here. Registration's in there too."}, 31));
    add("Is this your vehicle?",
        v.ownerIsDriver ? one({"Yes, it's mine.", "Yep. All mine.", "Mine. Well, mine and the bank's."}, 32)
        : v.stolen ? uh(one({"It's my cousin's.", "A friend lent it to me.", "I'm borrowing it.",
                             "It's a rental. Sort of."},
                            32),
                        true)
                   : one({"It's my mom's car.", "It's my friend's. He knows I have it.", "My boyfriend's.",
                          "My roommate's. Mine's in the shop."},
                         32));
    add("Where are you coming from?",
        drunk ? one({"A friend's place. We had a couple drinks.", "Just the bar down the road.", "A party. A small one."}, 33)
              : one({"Work.", "The gym.", "My sister's house.", "The store.", "The beach.", "A job interview.",
                     "Church, actually."},
                    33));
    add("Where are you headed?",
        hostile ? one({"That's none of your business.", "Away from here, hopefully.", "Somewhere without cops."}, 34)
                : uh(one({"Home.", "Picking up my kid.", "To a friend's place in Vice City.", "Just driving around.",
                          "Work. Night shift.", "The airport. My flight's in two hours."},
                         34),
                     nervous));
    add("How fast do you think you were going?",
        hostile ? one({"The speed limit.", "Not as fast as you'd like to think."}, 35)
                : one({"Maybe a little over?", "I wasn't really looking.", "The speed limit, I think.",
                       "Forty? Forty-five?", "Honestly, no idea."},
                      35));
    add("Have you had anything to drink?",
        drunk ? (nervous || hostile ? one({"No. Well... maybe two beers. Hours ago.", "Define drink."}, 36)
                                    : one({"Just a couple of beers with dinner.", "A glass or two. I'm okay to drive."}, 36))
        : buzzed ? one({"One drink, a while back.", "One beer, with food."}, 36)
        : hostile ? one({"No. Am I being detained?", "No. Next question."}, 36)
                  : one({"No, nothing at all.", "No, I don't drink.", "Not a drop."}, 36));
    add("Anything in the car I should know about?",
        v.contraband || r.contraband ? (hostile ? one({"No. And you're not looking.", "Nothing that's your business."}, 37)
                                                : uh(one({"No... nothing. Why?", "Just... my stuff. Normal stuff."}, 37), true))
                                     : one({"No, nothing.", "Gym bag and some groceries.", "Just a lot of fast food wrappers."}, 37));
    add("Any weapons in the vehicle?",
        r.armed ? (nervous ? one({"There's... there's a gun in the glovebox. It's legal, I think.",
                                  "I have something under the seat. For protection."},
                                 38)
                           : "No.")
                : one({"No weapons.", "No, nothing like that.", "Just an umbrella."}, 38));
    add("Mind if I search the vehicle?",
        hostile ? one({"I don't consent to any searches.", "Get a warrant.", "Yeah, I mind."}, 39)
        : hiding ? uh(one({"I'd rather you didn't. I'm in a hurry.", "Is that really necessary?",
                           "It's kind of a mess in there..."},
                          39),
                      nervous)
                 : one({"Go ahead, I've got nothing to hide.", "Sure, knock yourself out.", "Fine by me."}, 39));
  }
  else
  {
    // ---- On foot ----
    add("What are you up to today?",
        hostile ? one({"Minding my own business. You should try it.", "Nothing that concerns you.", "Talking to a cop, apparently."}, 40)
                : uh(one({"Just walking home.", "Heading to the store.", "Waiting for the bus.", "Getting some air.",
                          "Walking the long way to work.", "Meeting someone for lunch."},
                         40),
                     nervous));
    add("Do you live around here?",
        one({"Yeah, a few blocks that way.", "No, I'm visiting a friend.", "I just moved here.", "Not far.",
             "Born and raised.", "Across town."},
            41));
    add("Do you have any ID on you?",
        wallet ? (hostile ? one({"Why do you need it?", "Am I required to show it?"}, 42)
                          : one({"Yeah, it's in my wallet.", "Sure, one second."}, 42))
               : one({"No, I left it at home.", "Not on me, sorry.", "My wallet got stolen last week."}, 42));
    add("Anything on you I should know about? Needles, knives?",
        r.armed ? (nervous ? one({"I... I have a knife. For protection.", "There's something in my jacket. It's legal."}, 43) : "No.")
        : r.contraband ? uh(one({"No. Nothing.", "Just my phone and keys."}, 43), true)
                       : one({"No, nothing.", "Keys, phone, that's it.", "Nope."}, 43));
    add("Have you been drinking or using anything?",
        drunk ? one({"Maybe a little. I'm not driving!", "It's a free country, I had a few."}, 44)
        : buzzed ? one({"One beer.", "A drink at lunch."}, 44)
                 : one({"No.", "No, nothing.", "Do I look like I have?"}, 44));
    add("Mind if I search you?",
        hostile ? one({"Yeah, I mind.", "Not without a reason.", "Don't touch me."}, 45)
        : hiding ? uh(one({"Do you have to?", "Is this necessary?"}, 45), true)
                 : one({"Go ahead.", "Sure, I've got nothing.", "Fine."}, 45));
  }
  if (stopped || !call.empty())
    add("Do you have any warrants?",
        !r.warrant.empty() ? uh(one({"I don't think so.", "Not that I know of.", "No. Why, does it say I do?"}, 46),
                                nervous || hostile)
                           : one({"No, never been in trouble.", "No.", "Never even had a parking ticket."}, 46));
  return q;
}

std::string deliver(const Ped& p, const Question& q, bool* changed)
{
  *changed = false;
  if (!game::exists(p))
    return q.answer;
  const persona::Record r = persona::of(p);
  const bool hiding = r.contraband || !r.warrant.empty() || r.armed;
  const int asked = bumpAsked(p, q.text);
  std::string a = q.answer;

  if (asked > 1)
  {
    std::vector<std::string> other;
    for (const std::string& s : q.alts)
      if (a.find(s) == std::string::npos)
        other.push_back(s);
    if (hiding && r.attitude == 1 && !other.empty() && core::chance(0.5f))
    {
      static const char* const kSwitch[] = {"I mean... ", "Wait, no. ", "Did I say that? I meant... ",
                                            "Sorry, I'm all mixed up. ", "No, hold on. "};
      a = std::string(any(kSwitch)) + lowerFirst(other[size_t(core::randInt(0, int(other.size()) - 1))]);
      *changed = true;
      return r.bac >= 0.08f ? slur(a) : a;
    }
    if (r.attitude == 2 && core::chance(0.6f))
    {
      static const char* const kAgain[] = {"I already told you. ", "Are you deaf? ", "Again? ", "Same answer. ",
                                           "How many times? "};
      if (core::chance(0.3f))
        return core::chance(0.5f) ? "I already answered that." : "Ask me again and I want a lawyer.";
      a = std::string(any(kAgain)) + a;
    }
    else if (core::chance(0.55f))
    {
      static const char* const kRepeat[] = {"Like I said, ", "As I said, ", "Again, ", "Like I told you, "};
      a = std::string(any(kRepeat)) + lowerFirst(a);
    }
  }

  // Their way of talking (not every time, so it stays natural).
  switch (r.trait)
  {
  case persona::kPolite:
    if (core::chance(0.5f))
    {
      static const char* const kOpen[] = {"Officer, ", "Sir, ", "Well, officer, "};
      static const char* const kClose[] = {", officer", ", sir", ", officer. Thank you"};
      a = core::chance(0.5f) ? std::string(any(kOpen)) + lowerFirst(a) : withCloser(a, any(kClose));
    }
    break;
  case persona::kTalkative:
    if (core::chance(0.5f))
    {
      static const char* const kMore[] = {" Long day, you know?", " Sorry, I talk a lot when I'm nervous.",
                                          " Honestly, I've had the worst week.", " Do you guys pick your own cars?",
                                          " My brother-in-law was a cop, actually.", " Anyway. Nice night, huh?",
                                          " I was literally just talking about this."};
      a += any(kMore);
    }
    break;
  case persona::kCurt:
    a = firstSentence(a);
    break;
  case persona::kSarcastic:
    if (r.attitude != 1 && core::chance(0.45f))
    {
      static const char* const kOpen[] = {"Oh, sure. ", "Great question. ", "Wow. "};
      static const char* const kClose[] = {" Anything else?", " Happy?", " Riveting stuff."};
      a = core::chance(0.5f) ? std::string(any(kOpen)) + lowerFirst(a) : a + any(kClose);
    }
    break;
  case persona::kJittery:
    if (core::chance(0.6f))
      a = stammer(a);
    break;
  default:
    break;
  }
  if (r.bac >= 0.08f)
    a = slur(a);
  return a;
}
}
