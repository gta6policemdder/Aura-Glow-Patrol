// Voice: hold the push-to-talk button (K on the keyboard, the right stick click R3 on a pad; lpdfr.ini voice_key / voice_pad) and
// speak. Radio commands go to dispatch ("requesting backup", "show me ten six", "shots fired"...), and while
// someone is in front of you (or the driver you stopped) you talk to them: "license and registration", "step
// out of the vehicle", "hands up", "you're under arrest", and any question on their questions page, said as
// written ("How much have you had to drink tonight?").
//
// Recognition is Windows' own speech recogniser (SAPI, offline), listening only while the button is held, for a
// fixed list of phrases built each time you press it (so it knows the questions for the person you face). The
// recogniser runs on its own thread; what it heard is carried out on the script thread.
// lpdfr.ini: voice = 0 turns it off; voice_min_confidence (0-1, default 0.3).
#include "police.h"
#include "radio.h"
#include "input.h"
#include "hud.h"
#include "realism.h"

#include <sapi.h>

#include <atomic>
#include <mutex>

namespace contacts {void checkOK();void bolo(bool);}
namespace voice
{
namespace
{
// SAPI GUIDs written out (no import library), from sapi53.h.
const GUID kClsidInprocReco = {0x41b89b6b, 0x9399, 0x11d2, {0x96, 0x23, 0x00, 0xc0, 0x4f, 0x8e, 0xe6, 0x28}};
const GUID kIidRecognizer = {0xc2b5f241, 0xdaa0, 0x4507, {0x9e, 0x16, 0x5a, 0x1e, 0xaa, 0x2b, 0x7a, 0x5c}};
const GUID kClsidAudioIn = {0xcf3d2e50, 0x53f2, 0x11d2, {0x96, 0x0c, 0x00, 0xc0, 0x4f, 0x8e, 0xe6, 0x28}};
const GUID kClsidTokenCategory = {0xa910187f, 0x0c7a, 0x45ac, {0x92, 0xcc, 0x59, 0xed, 0xaf, 0xb7, 0x7b, 0x53}};
const GUID kIidTokenCategory = {0x2d3d3845, 0x39af, 0x4850, {0xbb, 0xf9, 0x40, 0xb4, 0x97, 0x80, 0x01, 0x1d}};
const GUID kClsidToken = {0xef411752, 0x3736, 0x4cb4, {0x9c, 0x8c, 0x8e, 0xf4, 0xcc, 0xb5, 0x8e, 0xfe}};
const GUID kIidToken = {0x14056589, 0xe16c, 0x11d2, {0xbb, 0x90, 0x00, 0xc0, 0x4f, 0x8e, 0xe6, 0xc0}};
const IID kIidUnknown = {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

// ---- Commands ----
// Every phrase can also start with an opener ("dispatch", "control"... on the radio; "sir", "hey", "okay"...
// to a person) and end with a closer ("please", "over", "right now"...): see kRadioOpeners and the others.
enum Cmd
{
  // radio
  kBackup3,
  kBackup2,
  kSwat,
  kAir,
  kEms,
  kTransport,
  kTow,
  kShots,
  kBusy,
  kAvailable,
  kCode4,
  kCancel,
  kRespond,
  kDecline,
  kOnScene,
  kPursuitUnits,
  kStopTraffic,
  kOpenRoad,
  kTrafficStop,
  kRunPlate,
  kRunName,
  kAck,
  kRadar,
  kRadarLock,
  kBoloScan, kSafe, kReadBack, kAssignment, kMicCheck,
  kRadioCount,
  // the person in front of you (100+)
  kPersonBase = 100,
  // questions (1000 + index)
  kQuestionBase = 1000
};

const std::vector<const char*> kRadioOpeners = {
    "dispatch", "control", "central", "radio", "hey dispatch", "okay dispatch", "dispatch this is", "dispatch be advised",
    "be advised", "all units", "any units", "requesting"};
const std::vector<const char*> kRadioClosers = {
    "please", "over", "to my location", "at my location", "to my twenty", "now", "right now", "asap", "immediately",
    "thank you", "thanks", "over and out", "copy", "code three", "please and thank you"};
const std::vector<const char*> kPersonOpeners = {
    "sir", "ma'am", "miss", "hey", "hey you", "okay", "alright", "all right", "listen", "look", "police", "excuse me",
    "hello", "hi", "good evening", "good afternoon", "good morning", "buddy", "pal", "partner", "my friend", "now",
    "so", "well", "yeah", "hey there", "okay sir", "okay ma'am", "alright sir", "alright ma'am"};
const std::vector<const char*> kPersonClosers = {
    "please", "now", "right now", "sir", "ma'am", "for me", "for me please", "please sir", "please ma'am", "buddy",
    "pal", "thank you", "thanks", "okay", "alright", "real quick", "immediately", "slowly", "nice and slow",
    "if you would", "when you're ready", "go ahead"};

struct RadioCmd
{
  Cmd id;
  std::vector<const char*> phrases;
};
const std::vector<RadioCmd>& radioCmds()
{
  static const std::vector<RadioCmd> k = {
      {kBackup3,
       {"backup", "request backup", "requesting backup", "send backup", "send me backup", "I need backup",
        "I need some backup", "need backup", "get me backup", "can I get backup", "can I get some backup",
        "can I get a unit", "send a unit", "send me a unit", "send another unit", "send me another unit",
        "I need another unit", "I need units", "I need more units", "send more units", "requesting additional units",
        "additional units", "requesting assistance", "I need assistance", "send help", "I need help",
        "backup code three", "code three backup", "requesting backup code three", "send backup code three",
        "units code three", "send units code three", "requesting code three backup", "emergency backup",
        "requesting emergency backup", "send cover", "I need cover", "requesting cover", "officer requesting backup",
        "can you send backup", "could you send backup", "can someone come help", "need a unit here"}},
      {kBackup2,
       {"backup code two", "code two backup", "requesting backup code two", "send backup code two",
        "send a unit code two", "requesting a unit code two", "code two", "non emergency backup", "send a unit no rush",
        "no lights and sirens", "send a unit without lights", "requesting a cover unit code two",
        "I need a unit code two", "routine backup"}},
      {kSwat,
       {"swat", "request swat", "requesting swat", "send swat", "send in swat", "I need swat", "get me swat",
        "send the swat team", "requesting the swat team", "requesting tactical", "send tactical",
        "requesting a tactical unit", "I need tactical", "send the tactical team", "send the heavy team",
        "requesting special response", "send s w a t", "request s w a t"}},
      {kAir,
       {"air support", "request air support", "requesting air support", "send air support", "I need air support",
        "send the helicopter", "send a helicopter", "requesting a helicopter", "I need a helicopter", "send the chopper",
        "requesting the chopper", "get the chopper up", "get a bird up", "get the bird up", "send the bird",
        "requesting an air unit", "send an air unit", "send air one", "requesting air one", "air one",
        "I need eyes in the sky", "send the eye in the sky", "requesting aerial support"}},
      {kEms,
       {"ems", "request ems", "requesting ems", "send ems", "I need ems", "E M S", "request E M S",
        "requesting E M S", "send E M S", "I need E M S", "ambulance", "I need an ambulance", "send an ambulance",
        "requesting an ambulance", "get an ambulance", "get me an ambulance", "call an ambulance", "roll an ambulance",
        "requesting medical", "send medical", "I need medical", "requesting medical assistance", "send a medic",
        "I need a medic", "medic", "requesting paramedics", "send paramedics", "send the paramedics",
        "we have a person down", "person down", "we have injuries", "we have an injured person", "someone's hurt",
        "send fire and rescue", "requesting a bus", "send a bus", "I need a bus"}},
      {kTransport,
       {"request transport", "requesting transport", "send transport", "send a transport", "send a transport unit",
        "requesting a transport unit", "requesting prisoner transport", "I need a transport", "I need transport",
        "requesting a wagon", "send the wagon", "send a paddy wagon", "I need a prisoner transport",
        "one in custody", "suspect in custody", "I have one in custody", "I have a suspect in custody",
        "ten fifteen", "ten fifteen requesting transport", "prisoner in custody", "requesting pickup for a prisoner"}},
      {kTow,
       {"request a tow", "requesting a tow", "requesting a tow truck", "send a tow truck", "send a tow",
        "I need a tow truck", "I need a tow", "get me a tow truck", "call a tow truck", "send a wrecker",
        "requesting a wrecker", "I need a wrecker", "tow truck", "send a hook", "this vehicle needs to be towed",
        "requesting impound", "this car needs a tow"}},
      {kShots,
       {"shots fired", "shots fired shots fired", "shots fired officer needs assistance", "ten ninety nine",
        "ten double nine", "officer needs assistance", "officer needs help", "officer down", "officer in trouble",
        "I'm taking fire", "I'm under fire", "taking fire", "under fire", "they're shooting at me",
        "he's shooting at me", "she's shooting at me", "shots have been fired", "I've fired my weapon",
        "officer involved shooting", "shooting in progress", "gun gun gun", "he's got a gun", "she's got a gun",
        "suspect is armed", "suspect has a weapon", "send everyone", "all units respond", "ten thirty three",
        "emergency traffic", "I need help now", "help me"}},
      {kBusy,
       {"ten six", "show me ten six", "I'm ten six", "show me busy", "I'm busy", "show me out of service",
        "out of service", "I'm out of service", "hold my calls", "hold calls", "no calls", "show me unavailable",
        "I'm unavailable", "show me on a break", "I'm on break", "ten seven", "show me ten seven",
        "show me on a report", "I'm writing a report"}},
      {kAvailable,
       {"ten eight", "show me ten eight", "I'm ten eight", "show me available", "I'm available", "back in service",
        "show me back in service", "I'm back in service", "show me in service", "in service", "available for calls",
        "I'm available for calls", "ready for calls", "I'm ready for calls", "send me calls", "clear for calls",
        "show me clear", "I'm clear"}},
      {kCode4,
       {"code four", "show me code four", "I'm code four", "we're code four", "all units code four",
        "scene is code four", "situation is code four", "release the units", "release units", "release my units",
        "units can clear", "you can clear", "you guys can clear", "units are clear", "units can go back in service",
        "units return to patrol", "all units clear", "clear the scene", "situation under control",
        "everything's under control", "the scene is secure", "scene secure", "no further assistance needed",
        "no more units needed", "I'm good", "we're good here", "I've got it from here", "thanks for the help"}},
      {kCancel,
       {"cancel backup", "cancel my backup", "cancel the backup", "cancel units", "cancel the units", "disregard",
        "disregard backup", "disregard my last", "cancel that", "never mind", "belay that", "cancel cancel",
        "units disregard", "no longer needed", "stand down", "all units stand down"}},
      {kBoloScan, {"request bolo","check for bolos","request vehicle bulletin"}},
      {kSafe, {"status okay","status ok","i am safe","all good"}},
      {kReadBack, {"say again","repeat the call","repeat last transmission","repeat dispatch","read that back","repeat the details","ten nine","repeat the address"}},
      {kAssignment, {"assignment status","what is my assignment","where am I going","what is the location","confirm location","give me an update","what is my status","check my status","what is my call"}},
      {kMicCheck, {"radio check","mic check","do you copy","how do you read me","can you hear me"}},
      {kRespond,
       {"accept","accept dispatch","accept this call","accept that call","take the call","accept call","take that job","put me on that call","copy that en route","copy that responding","mark me responding","assign that to me","I can take that","I am responding","I am en route","show me responding", "show me en route", "en route", "I'm en route", "responding", "I'm responding",
        "I'll take it", "I'll take the call", "I'll take that call", "I'll respond", "I'll handle it",
        "I'll handle that", "ten four en route", "ten four responding", "copy en route", "copy responding",
        "show me on the way", "on my way", "I'm on my way", "heading there now", "show me attached",
        "attach me to that call", "accept the call", "accepting the call", "I've got it", "I got it",
        "show me ten seventy six", "ten seventy six"}},
      {kDecline,
       {"decline call","reassign the call","pass this call","I cannot respond","I am unable to respond","I am not available","decline", "decline the call", "decline that call", "unable to respond", "I'm unable to respond",
        "I can't take it", "I can't take that call", "give it to another unit", "send another unit to that",
        "negative", "negative I'm busy", "pass on that call", "I'll pass"}},
      {kOnScene,
       {"on scene", "show me on scene", "I'm on scene", "arrived on scene", "I've arrived", "ten ninety seven",
        "show me ten ninety seven", "ten twenty three", "show me ten twenty three", "I'm here", "arriving on scene",
        "I'm at the location", "on location", "show me on location"}},
      {kPursuitUnits,
       {"in pursuit", "I'm in pursuit", "we're in pursuit", "pursuit", "requesting units for the pursuit",
        "send pursuit units", "I need pursuit units", "suspect is fleeing", "suspect fleeing", "vehicle is fleeing",
        "the vehicle is not stopping", "he's not stopping", "she's not stopping", "failure to yield",
        "suspect failed to yield", "suspect is running", "suspect on foot", "foot pursuit", "I'm in foot pursuit",
        "vehicle pursuit", "I'm in a vehicle pursuit", "he's running", "she's running", "they're running",
        "suspect took off", "join the pursuit", "units join the pursuit", "ten eighty", "show me ten eighty",
        "I need units to box him in", "send units to intercept"}},
      {kStopTraffic,
       {"stop traffic", "hold traffic", "hold all traffic", "stop all traffic", "shut down the road",
        "shut the road down", "close the road", "block the road", "block traffic", "traffic break",
        "give me a traffic break", "start a traffic break", "lock down the road", "close the street",
        "shut down traffic", "freeze traffic"}},
      {kOpenRoad,
       {"open the road", "reopen the road", "open traffic", "resume traffic", "release traffic", "let traffic go",
        "let traffic through", "let them through", "open the street", "road is open", "traffic can go",
        "end the traffic break", "clear the traffic break"}},
      {kTrafficStop,
       {"traffic stop", "making a traffic stop", "I'm making a traffic stop", "show me on a traffic stop",
        "ten thirty eight", "show me ten thirty eight", "pulling this vehicle over", "pulling them over",
        "I'm pulling this car over", "initiating a traffic stop", "conducting a traffic stop", "lighting them up",
        "I'm lighting this one up"}},
      {kRunPlate,
       {"run a plate", "run this plate", "run plates", "can you run a plate", "ten twenty eight on this vehicle",
        "check this plate", "is this vehicle stolen", "run the vehicle", "check the vehicle", "registration check"}},
      {kRunName,
       {"run a name", "run this name", "run them", "run this person", "run him", "run her",
        "check for warrants", "check them for warrants", "ten twenty nine", "is he wanted", "is she wanted",
        "are they wanted", "warrant check", "run a warrant check", "run their ID", "check their ID",
        "ten twenty seven", "license check", "run the license"}},
      {kAck,
       {"ten four", "copy", "copy that", "copy dispatch", "roger", "roger that", "affirmative", "understood",
        "acknowledged", "received", "loud and clear", "ten four dispatch", "okay dispatch"}},
      {kRadar,
       {"radar on", "radar off", "turn on the radar", "turn off the radar", "turn the radar on", "turn the radar off",
        "switch on the radar", "switch the radar off", "radar", "toggle radar", "start the radar", "stop the radar"}},
      {kRadarLock,
       {"lock it", "lock him", "lock her", "lock the radar", "lock radar", "lock that car", "lock the target",
        "radar lock", "unlock the radar", "release the lock", "clear the lock", "lock that speed"}},
  };
  return k;
}

struct PersonCmd
{
  std::vector<const char*> phrases;
  std::vector<std::string> labels; // labels on the person page, the first one the page has now is run
};
const std::vector<PersonCmd>& personCmds()
{
  static const std::vector<PersonCmd> k = {
      {{"license and registration", "license registration and insurance", "license and insurance",
        "can I see your ID", "can I see some ID", "can I see your license", "can I see your driver's license",
        "let me see your license", "let me see your ID", "let me see some ID", "ID please", "ID", "I D",
        "I D please", "can I see your I D", "identification", "identification please", "show me your ID",
        "show me some ID", "do you have ID", "do you have any ID", "do you have identification",
        "can I get your ID", "can I get your license", "hand me your license", "hand me your ID", "papers please",
        "I need to see your ID", "I need your license", "driver's license", "what's your name", "what is your name",
        "who are you", "can I get your name", "give me your name", "what's your date of birth"},
       {"Ask for identification"}},
      {{"step out of the vehicle", "step out of the car", "step outside the vehicle", "get out of the car",
        "get out of the vehicle", "out of the car", "out of the vehicle", "exit the vehicle", "exit the car",
        "step out", "get out", "come out of the car", "I need you to step out of the car",
        "I need you to step out of the vehicle", "can you step out of the car", "can you step out of the vehicle",
        "would you step out of the car", "go ahead and step out", "step out and face me", "get out now",
        "out of the car now", "open the door and step out"},
       {"Order out of the vehicle"}},
      {{"turn off the engine", "turn off the car", "turn the engine off", "turn the car off", "shut off the engine",
        "shut the engine off", "shut it off", "turn it off", "kill the engine", "cut the engine",
        "switch off the engine", "engine off", "turn off your vehicle", "turn your car off", "turn off the ignition",
        "keys on the dash", "put the keys on the dashboard", "toss the keys out the window"},
       {"Turn off the engine"}},
      {{"run the plate", "run the plates", "run the registration", "run the tags", "run their plate",
        "check the plate", "check the registration", "check the tags", "dispatch run a plate", "ten twenty eight",
        "is this car stolen"},
       {"Run the registration"}},
      {{"search the vehicle", "search the car", "I'm going to search the car", "I'm going to search your vehicle",
        "I'm searching the vehicle", "let's search the car", "I need to search the car", "I'm going to look in the car",
        "pop the trunk", "open the trunk", "I'm checking the car", "vehicle search", "let me look in your car"},
       {"Search the vehicle"}},
      {{"hands up", "put your hands up", "get your hands up", "hands in the air", "put your hands in the air",
        "raise your hands", "show me your hands", "let me see your hands", "let me see them hands", "hands",
        "hands where I can see them", "keep your hands where I can see them", "don't move hands up", "freeze hands up",
        "get on the ground", "get down", "get down on the ground", "on the ground", "down on the ground",
        "lie down", "drop the weapon", "drop it", "drop the gun",
        "drop the knife", "put the weapon down", "put it down", "put the gun down", "drop your weapon",
        "police don't move", "don't move", "do not move", "hands on your head", "put your hands on your head",
        "hands on the wheel", "keep your hands on the wheel", "hands on the steering wheel", "show your hands"},
       {"Hands up"}},
      {{"pat down", "pat you down", "I'm going to pat you down", "I'm gonna pat you down", "let me pat you down",
        "turn around", "turn around for me", "turn around and face away from me", "face the car",
        "put your hands on the car", "hands on the car", "hands on the hood", "put your hands on the hood",
        "spread your legs", "I'm going to search you", "I'm gonna search you", "I'm searching you",
        "I'm going to check you for weapons", "let me check you for weapons", "frisk", "I'm going to frisk you",
        "empty your pockets", "turn out your pockets"},
       {"Pat down"}},
      {{"you're under arrest", "you are under arrest", "you're being arrested", "you are being arrested",
        "I'm arresting you", "I'm placing you under arrest", "you're going to jail", "you're going to jail today",
        "put your hands behind your back", "hands behind your back", "hands behind your head",
        "turn around put your hands behind your back", "place your hands behind your back", "cuff him", "cuff her",
        "cuff them", "you're done", "arrest", "you're coming with me", "you're being detained",
        "you are being detained", "I'm detaining you", "you're not free to go"},
       {"Rear cuffs","Arrest"}},
      {{"get on your knees","on your knees","kneel down"},{"Get on your knees","Hands up"}},
      {{"front cuffs","cuff in front"},{"Front cuffs"}},
      {{"rear cuffs","cuff behind the back"},{"Rear cuffs"}},
      {{"double lock","double lock cuffs","double lock the cuffs"},{"Double lock cuffs"}},
      {{"check restraints","check the cuffs"},{"Check restraints"}},
      {{"seize evidence","bag the evidence"},{"Seize evidence"}},
      {{"breathalyzer", "breath test", "blow into this", "blow in here", "I need you to blow into this",
        "I'm going to give you a breathalyzer", "take a breathalyzer", "take a breath test", "blow for me",
        "breathalyze", "let's do a breathalyzer", "I'm going to test your breath", "portable breath test",
        "sobriety test", "field sobriety test"},
       {"Breathalyzer"}},
      {{"I'll let you off with a warning", "I'm letting you off with a warning", "this is just a warning",
        "this is a warning", "just a warning", "I'm giving you a warning", "I'll give you a warning",
        "consider this a warning", "verbal warning", "I'm giving you a verbal warning", "I'll let it slide",
        "I'll let it go this time", "don't let it happen again", "slow down next time", "be more careful"},
       {"Let go with a warning"}},
      {{"you're free to go", "you are free to go", "you can go", "you may go", "you can leave", "you're good to go",
        "you're all set", "you're good", "have a nice day", "have a good day", "have a good one", "have a good night",
        "drive safe", "drive safely", "be safe", "take care", "get out of here", "go on", "off you go",
        "that's all", "we're done here", "thank you for your time", "thanks for your cooperation", "carry on"},
       {"Release"}},
      {{"stop", "stop police", "police stop", "stop right there", "stop right now", "freeze", "freeze police",
        "police freeze", "hold it", "hold it right there", "halt", "wait", "wait right there", "stay right there",
        "don't go anywhere", "hey stop", "come here", "come over here", "can I talk to you", "can I speak with you",
        "I need to talk to you", "pull over", "pull over now", "pull the car over", "pull it over", "stop the car",
        "stop the vehicle", "pull to the side"},
       {"Stop", "Pull over"}},
      {{"follow me", "come with me", "walk with me", "this way", "come this way", "let's go", "let's walk",
        "come along", "follow behind me", "stay with me", "you're coming with me now"},
       {"Follow me"}},
      {{"stay here", "wait here", "stay put", "don't move from here", "stay where you are", "remain here",
        "sit tight", "wait right here", "stand here", "stand right there", "have a seat", "sit down",
        "sit on the curb", "take a seat on the curb"},
       {"Stay here"}},
      {{"I've got you", "I got you", "I'm holding you", "I'm taking you", "grab him", "grab her", "escort",
        "I'll escort you"},
       {"Escort by arm","Drag"}},
      {{"get in the car", "get in the back", "get in the back of the car", "get in the vehicle",
        "get in the cruiser", "get in the patrol car", "in the car", "in you go", "watch your head",
        "mind your head", "into the car", "step into the car", "put him in the car", "put her in the car"},
       {"Place in your vehicle", "Put in the nearest vehicle"}},
      {{"get out of the patrol car", "out of the cruiser", "step out of the cruiser", "take him out",
        "take her out"},
       {"Take out of your vehicle"}},
      {{"I'm writing you a ticket", "I'm giving you a ticket", "I'm going to write you a ticket",
        "I'm going to give you a ticket", "I'm writing you a citation", "I'm going to write you a citation",
        "I'm issuing you a citation", "here's your ticket", "here's your citation", "you're getting a ticket",
        "ticket", "citation", "I'm citing you", "sign here", "you're being cited"},
       {"Issue a citation"}},
      {{"I'm taking the cuffs off", "take the cuffs off", "uncuff", "I'm uncuffing you", "let me take those off",
        "cuffs off", "remove the cuffs"},
       {"Uncuff"}},
      {{"tow the vehicle", "tow the car", "this car is getting towed", "your car is being towed",
        "the vehicle is being impounded", "impound the car", "we're towing the car", "call a tow for this car"},
       {"Tow the vehicle"}},
      {{"I have a few questions", "I have some questions", "can I ask you some questions",
        "can I ask you a few questions", "let me ask you some questions", "I need to ask you some questions",
        "answer some questions for me", "mind if I ask you something", "quick question"},
       {"Ask questions"}},
      {{"what are you being charged with", "what are the charges", "show me the charges", "view charges"},
       {"View charges"}},
      {{"book him", "book her", "book them", "book the suspect", "you're being booked", "let's get you booked"},
       {"Book suspect"}},
  };
  return k;
}

// Other ways to ask each question (by its text on the questions page).
const std::vector<std::pair<const char*, std::vector<const char*>>>& questionAlts()
{
  static const std::vector<std::pair<const char*, std::vector<const char*>>> k = {
      {"Any weapons in the vehicle?",
       {"any weapons in the car", "are there any weapons in the car", "are there any weapons in the vehicle",
        "do you have any weapons in the car", "any guns in the car", "any guns in the vehicle",
        "is there a gun in the car", "anything dangerous in the car", "any firearms in the vehicle"}},
      {"Anything in the car I should know about?",
       {"anything in the vehicle I should know about", "is there anything in the car", "anything illegal in the car",
        "anything in the car", "any drugs in the car", "are there any drugs in the car",
        "anything I need to know about", "is there anything illegal in the vehicle", "any contraband in the car",
        "anything in here I should know about"}},
      {"Anything on you I should know about? Needles, knives?",
       {"anything on you I should know about", "anything on you", "do you have anything on you",
        "anything sharp on you", "any needles or knives", "any needles", "any knives",
        "anything that's going to stick me", "anything that's going to poke me", "do you have any weapons on you",
        "any weapons on you", "are you carrying anything", "are you carrying", "do you have any drugs on you",
        "anything in your pockets"}},
      {"Anything you want to tell me?",
       {"anything you want to tell me", "is there anything you want to tell me", "anything to say",
        "do you want to tell me anything", "anything you'd like to say", "want to tell me something",
        "is there something you want to say", "do you have anything to say", "do you want to explain"}},
      {"Are you hurt? Do you need a doctor?",
       {"are you hurt", "are you okay", "are you alright", "are you injured", "do you need a doctor",
        "do you need medical", "do you need an ambulance", "do you need medical attention", "are you hurt anywhere",
        "is anybody hurt", "are you bleeding"}},
      {"Did you hit another car back there?",
       {"did you hit another car", "did you hit a car", "did you hit something", "did you hit someone",
        "were you in an accident", "were you in a crash", "did you crash", "did you just hit that car",
        "was that you who hit that car", "did you leave the scene of an accident"}},
      {"Did you know there's a warrant out for you?",
       {"did you know there's a warrant out for you", "did you know you have a warrant",
        "you know you have a warrant", "you have a warrant", "there's a warrant for your arrest",
        "you've got a warrant", "did you know you're wanted"}},
      {"Did you take anything from the store?",
       {"did you take anything", "did you steal anything", "did you steal something", "what did you take",
        "did you take something from the store", "did you shoplift", "did you pay for that",
        "do you have a receipt for that", "what's in the bag", "what's in your bag"}},
      {"Do you have any ID on you?",
       {"do you have ID on you", "got any ID", "you have ID", "you got ID on you", "do you have a license on you",
        "do you have your license", "do you have your wallet", "where's your ID"}},
      {"Do you have any warrants?",
       {"do you have warrants", "any warrants", "are you wanted", "any outstanding warrants",
        "do you have any outstanding warrants", "are there any warrants for you", "you got any warrants"}},
      {"Do you know why I stopped you?",
       {"do you know why I pulled you over", "know why I pulled you over", "know why I stopped you",
        "any idea why I pulled you over", "any idea why I stopped you", "do you know why I'm stopping you",
        "do you know why you're being stopped", "you know why I'm here", "do you know why I'm talking to you",
        "any idea why I'm here"}},
      {"Do you live around here?",
       {"do you live here", "do you live nearby", "you live around here", "where do you live",
        "are you from around here", "are you local", "where are you from", "what's your address"}},
      {"Do you understand your rights?",
       {"do you understand your rights", "do you understand these rights", "do you understand",
        "you have the right to remain silent",
        "you have the right to remain silent anything you say can and will be used against you",
        "do you understand these rights as I have read them to you", "I'm reading you your rights",
        "you have the right to an attorney"}},
      {"Have you been drinking or using anything?",
       {"have you been drinking", "have you been using anything", "are you on anything", "are you high",
        "have you taken anything", "have you been using drugs", "are you under the influence",
        "have you used any drugs today", "are you drunk", "have you smoked anything", "you been smoking"}},
      {"Have you had anything to drink?",
       {"had anything to drink", "have you had any drinks", "have you had a drink", "anything to drink tonight",
        "anything to drink today", "you been drinking", "how many drinks have you had", "when was your last drink",
        "I smell alcohol", "I can smell alcohol", "I smell alcohol on your breath"}},
      {"How fast do you think you were going?",
       {"how fast were you going", "do you know how fast you were going", "do you know your speed",
        "you know how fast you were going", "what's the speed limit here", "do you know the speed limit",
        "you were speeding", "you were going pretty fast", "do you know you were speeding", "were you speeding"}},
      {"How much have you had to drink tonight?",
       {"how much have you had to drink", "how much did you drink", "how many have you had",
        "how much have you been drinking", "how many beers have you had", "how much alcohol have you had"}},
      {"Is there anyone you want us to call?",
       {"is there anyone we can call", "anyone you want us to call", "do you want us to call someone",
        "who can we call for you", "do you want to call anyone", "do you need to call someone",
        "anyone we should contact", "do you want to make a phone call"}},
      {"Is this your vehicle?",
       {"is this your car", "is the car yours", "is this car yours", "do you own this car", "do you own this vehicle",
        "is this car registered to you", "is it your car", "this your car"}},
      {"Mind if I search the vehicle?",
       {"mind if I search the car", "mind if I search your car", "mind if I look in your car",
        "can I search the car", "can I search your car", "can I search your vehicle", "do you consent to a search",
        "do I have your consent to search the car", "mind if I take a look", "can I take a look in the car",
        "is it okay if I search the car", "do you mind if I search your vehicle"}},
      {"Mind if I search you?",
       {"can I search you", "do you mind if I search you", "mind if I pat you down", "can I pat you down",
        "do you consent to a search of your person", "is it okay if I search you", "mind if I check your pockets",
        "can I check your pockets"}},
      {"What are you doing here?",
       {"what are you doing", "what are you doing out here", "what brings you here", "why are you here",
        "what are you doing around here", "what's going on", "what's your business here"}},
      {"What are you up to today?",
       {"what are you up to", "what are you doing today", "what's your plan today", "busy day",
        "how's your day going", "how are you doing today", "how are you today", "what have you been up to"}},
      {"What happened here?",
       {"what happened", "what's going on here", "what's happening", "tell me what happened", "what went on here",
        "can you tell me what happened", "explain what happened", "what's the problem here", "what's the problem"}},
      {"Where are you coming from?",
       {"where have you been", "where were you", "where did you come from", "where you coming from",
        "where are you coming from tonight", "where have you been tonight"}},
      {"Where are you headed?",
       {"where are you going", "where you headed", "where are you heading", "where are you off to",
        "where are you driving to", "where you going in such a hurry", "where to"}},
      {"Where's the gun?",
       {"where is the gun", "where did you put the gun", "where's the weapon", "where is the weapon",
        "what did you do with the gun", "where'd you hide the gun", "where's the knife"}},
      {"Who started this?",
       {"who started it", "who started the fight", "who threw the first punch", "who hit first",
        "whose fault is this", "what started this", "who's responsible"}},
      {"Whose car is this?",
       {"whose vehicle is this", "who owns this car", "who owns this vehicle", "who does this car belong to",
        "who's the owner", "who is the registered owner", "whose car are you driving"}},
      {"Why did you attack that officer?",
       {"why did you attack the officer", "why did you hit the officer", "why did you assault that officer",
        "why did you go after that officer"}},
      {"Why did you fight me?",
       {"why did you hit me", "why did you swing at me", "why did you resist", "why were you resisting",
        "why did you attack me", "why did you assault me"}},
      {"Why did you run?",
       {"why'd you run", "why did you run from me", "why did you flee", "why were you running",
        "why did you take off", "why didn't you stop", "why didn't you pull over", "what were you running from"}},
      {"Why were you driving like that?",
       {"why were you driving so fast", "why were you swerving", "why were you driving so crazy",
        "what was that driving", "why were you weaving", "why did you run that red light", "why did you run the light",
        "why didn't you signal", "you ran a red light", "you were all over the road", "why were you speeding"}},
  };
  return k;
}

// ---- Recogniser thread ----
// group 0: radio, 1: to the person, 2: questions (each a rule of its own, with its openers and closers)
struct Phrase
{
  std::wstring text;
  int id;
  int group;
};
struct Heard
{
  int id;
  float confidence;
  int level; // SAPI's own: -1 low, 0 normal, 1 high
  std::string text;
};

std::mutex g_mx;
std::vector<Phrase> g_grammar;
bool g_grammarNew = false;
std::vector<Heard> g_heard;
std::atomic<bool> g_listen{false}, g_quit{false};
std::atomic<int> g_state{0}; // 0 starting, 1 ready, -1 not available
HANDLE g_thread = nullptr;
std::atomic<bool> g_running{false};
std::string g_failure;
// Microphones (Windows' speech audio inputs), found by the recogniser thread; the one to use is set before it
// starts (empty: Windows' default). A new choice restarts the thread.
struct Mic
{
  std::wstring id;
  std::string name;
};
std::vector<Mic> g_mics;
std::wstring g_micId;
std::string g_micName = "Windows default";
std::atomic<bool> g_restart{false};
std::atomic<bool> g_freeSpeech{true}; // free speech too (dictation), matched to the nearest command

std::wstring widen(const std::string& s)
{
  if (s.empty())
    return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
  return w;
}

std::string narrow(const wchar_t* w)
{
  if (!w)
    return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(size_t(std::max(0, n - 1)), '\0');
  if (n > 1)
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
  return s;
}

template <typename T> void release(T*& p)
{
  if (p)
    p->Release();
  p = nullptr;
}

void fail(const char* why, HRESULT hr)
{
  std::lock_guard<std::mutex> lock(g_mx);
  g_failure = core::fmt("%s (0x%08lX)", why, (unsigned long)hr);
  g_state = -1;
}

constexpr ULONGLONG kInterest = (1ULL << SPEI_RECOGNITION) | (1ULL << SPEI_FALSE_RECOGNITION) |
                                (1ULL << SPEI_SR_AUDIO_LEVEL) | (1ULL << SPEI_RESERVED1) | (1ULL << SPEI_RESERVED2);
std::atomic<int> g_level{0}; // the microphone's level (0..100) while listening

void recogniser()
{
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ISpRecognizer* reco = nullptr;
  ISpObjectTokenCategory* cat = nullptr;
  ISpObjectToken* token = nullptr;
  IUnknown* audio = nullptr;
  ISpRecoContext* ctx = nullptr;
  ISpRecoGrammar* grammar = nullptr;
  HRESULT hr = CoCreateInstance(kClsidInprocReco, nullptr, CLSCTX_ALL, kIidRecognizer, reinterpret_cast<void**>(&reco));
  if (FAILED(hr))
    return fail("no speech recogniser", hr), CoUninitialize();
  // The default recogniser (Windows' desktop speech recognition) and the default microphone.
  wchar_t* id = nullptr;
  if (SUCCEEDED(CoCreateInstance(kClsidTokenCategory, nullptr, CLSCTX_ALL, kIidTokenCategory,
                                 reinterpret_cast<void**>(&cat))) &&
      SUCCEEDED(cat->SetId(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Recognizers", FALSE)) &&
      SUCCEEDED(cat->GetDefaultTokenId(&id)) &&
      SUCCEEDED(CoCreateInstance(kClsidToken, nullptr, CLSCTX_ALL, kIidToken, reinterpret_cast<void**>(&token))) &&
      SUCCEEDED(token->SetId(nullptr, id, FALSE)))
    reco->SetRecognizer(token);
  if (id)
    CoTaskMemFree(id);
  // The microphones Windows offers speech recognition, and the one you picked (if it's still there).
  std::wstring want;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    want = g_micId;
  }
  std::vector<Mic> mics;
  ISpObjectTokenCategory* audioCat = nullptr;
  ISpObjectToken* micToken = nullptr;
  std::string micName = "Windows default";
  if (SUCCEEDED(CoCreateInstance(kClsidTokenCategory, nullptr, CLSCTX_ALL, kIidTokenCategory,
                                 reinterpret_cast<void**>(&audioCat))) &&
      SUCCEEDED(audioCat->SetId(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\AudioInput", FALSE)))
  {
    IEnumSpObjectTokens* list = nullptr;
    if (SUCCEEDED(audioCat->EnumTokens(nullptr, nullptr, &list)) && list)
    {
      ISpObjectToken* t = nullptr;
      ULONG n = 0;
      while (list->Next(1, &t, &n) == S_OK && n == 1 && t)
      {
        wchar_t* tid = nullptr;
        wchar_t* desc = nullptr;
        t->GetId(&tid);
        t->GetStringValue(nullptr, &desc);
        Mic m{tid ? tid : L"", desc ? narrow(desc) : "Microphone"};
        if (!want.empty() && m.id == want && !micToken)
        {
          micToken = t;
          micToken->AddRef();
          micName = m.name;
        }
        mics.push_back(m);
        if (tid)
          CoTaskMemFree(tid);
        if (desc)
          CoTaskMemFree(desc);
        t->Release();
        t = nullptr;
      }
      list->Release();
    }
  }
  {
    std::lock_guard<std::mutex> lock(g_mx);
    g_mics = mics;
    g_micName = micName;
  }
  if (micToken)
    hr = reco->SetInput(micToken, TRUE);
  else
  {
    hr = CoCreateInstance(kClsidAudioIn, nullptr, CLSCTX_ALL, kIidUnknown, reinterpret_cast<void**>(&audio));
    if (SUCCEEDED(hr))
      hr = reco->SetInput(audio, TRUE);
  }
  if (FAILED(hr))
  {
    fail("no microphone", hr);
    release(audio), release(micToken), release(audioCat), release(token), release(cat), release(reco);
    CoUninitialize();
    return;
  }
  reco->SetRecoState(SPRST_INACTIVE);
  if (FAILED(hr = reco->CreateRecoContext(&ctx)) || FAILED(hr = ctx->SetNotifyWin32Event()) ||
      FAILED(hr = ctx->SetInterest(kInterest, kInterest)) || FAILED(hr = ctx->CreateGrammar(1, &grammar)))
  {
    fail("the recogniser wouldn't start", hr);
    release(grammar), release(ctx), release(audio), release(micToken), release(audioCat), release(token), release(cat),
        release(reco);
    CoUninitialize();
    return;
  }
  // Free speech: Windows' dictation alongside the command list. What it writes down is matched to the nearest
  // command on the script thread, so a wording that isn't on the list still works.
  ISpRecoGrammar* dictation = nullptr;
  if (g_freeSpeech && SUCCEEDED(ctx->CreateGrammar(2, &dictation)) && FAILED(dictation->LoadDictation(nullptr, SPLO_STATIC)))
    release(dictation);
  // (kInterest is defined above the function.)
  SPSTATEHANDLE rules[3] = {};
  const wchar_t* const kRuleNames[3] = {L"radio", L"person", L"questions"};
  for (int g = 0; g < 3; ++g)
    grammar->GetRule(kRuleNames[g], DWORD(g + 1), SPRAF_TopLevel | SPRAF_Active | SPRAF_Dynamic, TRUE, &rules[g]);
  std::vector<std::wstring> openers[3], closers[3];
  for (const char* o : kRadioOpeners)
    openers[0].push_back(widen(o));
  for (const char* c : kRadioClosers)
    closers[0].push_back(widen(c));
  for (int g = 1; g < 3; ++g)
  {
    for (const char* o : kPersonOpeners)
      openers[g].push_back(widen(o));
    for (const char* c : kPersonClosers)
      closers[g].push_back(widen(c));
  }
  g_state = 1;
  const HANDLE ev = ctx->GetNotifyEventHandle();
  bool listening = false;
  while (!g_quit)
  {
    std::vector<Phrase> fresh;
    bool rebuild = false;
    {
      std::lock_guard<std::mutex> lock(g_mx);
      if (g_grammarNew)
      {
        fresh.swap(g_grammar);
        g_grammarNew = false;
        rebuild = true;
      }
    }
    if (rebuild)
    {
      grammar->SetRuleState(nullptr, nullptr, SPRS_INACTIVE);
      for (int g = 0; g < 3; ++g)
      {
        grammar->ClearRule(rules[g]);
        // start -> [opener] -> phrase (carries the command) -> [closer] -> end
        SPSTATEHANDLE afterOpener = nullptr, afterPhrase = nullptr;
        grammar->CreateNewState(rules[g], &afterOpener);
        grammar->CreateNewState(rules[g], &afterPhrase);
        grammar->AddWordTransition(rules[g], afterOpener, nullptr, nullptr, SPWT_LEXICAL, 1.0f, nullptr);
        for (const std::wstring& o : openers[g])
          grammar->AddWordTransition(rules[g], afterOpener, o.c_str(), L" ", SPWT_LEXICAL, 0.5f, nullptr);
        int added = 0;
        for (const Phrase& p : fresh)
          if (p.group == g)
          {
            SPPROPERTYINFO prop = {};
            prop.pszName = L"id";
            prop.ulId = 1;
            prop.vValue.vt = VT_I4;
            prop.vValue.lVal = p.id;
            if (SUCCEEDED(grammar->AddWordTransition(afterOpener, afterPhrase, p.text.c_str(), L" ", SPWT_LEXICAL,
                                                     1.0f, &prop)))
              ++added;
          }
        if (!added)
        {
          // An empty rule won't commit: a word nobody says, heard as nothing.
          SPPROPERTYINFO prop = {};
          prop.pszName = L"id";
          prop.ulId = 1;
          prop.vValue.vt = VT_I4;
          prop.vValue.lVal = -1;
          grammar->AddWordTransition(afterOpener, afterPhrase, L"xylophone zeppelin quasar", L" ", SPWT_LEXICAL,
                                     0.01f, &prop);
        }
        grammar->AddWordTransition(afterPhrase, nullptr, nullptr, nullptr, SPWT_LEXICAL, 1.0f, nullptr);
        for (const std::wstring& c : closers[g])
          grammar->AddWordTransition(afterPhrase, nullptr, c.c_str(), L" ", SPWT_LEXICAL, 0.5f, nullptr);
      }
      const HRESULT committed = grammar->Commit(0);
      if (FAILED(committed))
      {
        std::lock_guard<std::mutex> lock(g_mx);
        g_failure = core::fmt("the phrase list wouldn't load (0x%08lX)", (unsigned long)committed);
      }
      listening = false; // re-armed below
    }
    const bool want = g_listen;
    if (want != listening)
    {
      listening = want;
      grammar->SetRuleState(nullptr, nullptr, want ? SPRS_ACTIVE : SPRS_INACTIVE);
      if (dictation)
        dictation->SetDictationState(want ? SPRS_ACTIVE : SPRS_INACTIVE);
      reco->SetRecoState(want ? SPRST_ACTIVE : SPRST_INACTIVE);
    }
    WaitForSingleObject(ev, 40);
    SPEVENT e;
    ULONG got = 0;
    while (SUCCEEDED(ctx->GetEvents(1, &e, &got)) && got == 1)
    {
      if (e.eEventId == SPEI_RECOGNITION && e.elParamType == SPET_LPARAM_IS_OBJECT && e.lParam)
      {
        ISpRecoResult* r = reinterpret_cast<ISpRecoResult*>(e.lParam);
        SPPHRASE* ph = nullptr;
        if (SUCCEEDED(r->GetPhrase(&ph)) && ph)
        {
          Heard h;
          h.id = ph->ullGrammarID == 2 ? -2 : ph->pProperties ? int(ph->pProperties->vValue.lVal) : -1;
          h.confidence = ph->Rule.SREngineConfidence;
          h.level = ph->Rule.Confidence;
          wchar_t* text = nullptr;
          if (SUCCEEDED(r->GetText(SP_GETWHOLEPHRASE, SP_GETWHOLEPHRASE, TRUE, &text, nullptr)) && text)
          {
            h.text = narrow(text);
            CoTaskMemFree(text);
          }
          CoTaskMemFree(ph);
          std::lock_guard<std::mutex> lock(g_mx);
          g_heard.push_back(h);
        }
      }
      else if (e.eEventId == SPEI_SR_AUDIO_LEVEL)
        g_level = int(e.wParam);
      else if (e.eEventId == SPEI_FALSE_RECOGNITION)
      {
        std::lock_guard<std::mutex> lock(g_mx);
        g_heard.push_back({-3, 0.f, -1, ""});
      }
      // Free what the event holds (SpClearEvent).
      if (e.elParamType == SPET_LPARAM_IS_OBJECT || e.elParamType == SPET_LPARAM_IS_TOKEN)
      {
        if (e.lParam)
          reinterpret_cast<IUnknown*>(e.lParam)->Release();
      }
      else if ((e.elParamType == SPET_LPARAM_IS_POINTER || e.elParamType == SPET_LPARAM_IS_STRING) && e.lParam)
        CoTaskMemFree(reinterpret_cast<void*>(e.lParam));
    }
  }
  reco->SetRecoState(SPRST_INACTIVE);
  release(dictation), release(grammar), release(ctx), release(audio), release(micToken), release(audioCat), release(token),
      release(cat), release(reco);
  if (SUCCEEDED(co))
    CoUninitialize();
}

// ---- Script thread ----
bool g_loaded = false, g_enabled = true;
int g_key = 'K';
WORD g_padButton = 0x0080; // right stick click (R3)
float g_minConfidence = 0.3f;
bool g_held = false;
double g_stopAt = 0;
bool g_reportedState = false;
Ped g_talkingTo;
std::vector<std::string> g_questions;
// The phrase list as built (for matching free speech), who it was built for, and when to look again.
struct Known
{
  std::vector<std::string> words;
  int id;
  std::string text;
};
std::vector<Known> g_known;
Ped g_builtFor;
bool g_built = false;
double g_nextBuild = 0;

using PadFn = BOOL (*)(VhPad*);
PadFn padFn()
{
  static PadFn fn = reinterpret_cast<PadFn>(GetProcAddress(GetModuleHandleW(L"ViceHook.dll"), "getPadState"));
  return fn;
}

WORD padBit(const std::string& name)
{
  static const std::pair<const char*, WORD> k[] = {
      {"NONE", 0},       {"DPAD_UP", 0x0001}, {"DPAD_DOWN", 0x0002}, {"DPAD_LEFT", 0x0004}, {"DPAD_RIGHT", 0x0008},
      {"MENU", 0x0010},  {"VIEW", 0x0020},    {"LS", 0x0040},        {"RS", 0x0080},        {"LB", 0x0100},
      {"RB", 0x0200},    {"A", 0x1000},       {"B", 0x2000},         {"X", 0x4000},         {"Y", 0x8000}};
  std::string n = name;
  for (char& c : n)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  for (const auto& b : k)
    if (n == b.first)
      return b.second;
  return 0x0080;
}

void loadSettings()
{
  core::Ini ini;
  ini.load(core::iniPath());
  g_enabled = ini.geti("voice", 1) != 0;
  const std::string key = ini.get("voice_key", "K");
  g_key = key.size() == 1 ? std::toupper(static_cast<unsigned char>(key[0])) : 'K';
  g_padButton = padBit(ini.get("voice_pad", "RS"));
  g_minConfidence = float(std::atof(ini.get("voice_min_confidence", "0.3").c_str()));
  g_freeSpeech = ini.geti("voice_free_speech", 1) != 0;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    g_micId = widen(ini.get("voice_mic", ""));
  }
  g_loaded = true;
}

bool pttHeld()
{
  bool held = g_key && game::gameFocused() && game::keyDown(g_key);
  // The pad button, unless it's VODKA turning a key you hold into pad buttons (that kept push to talk on while you
  // ran or crouched on the keyboard).
  if (!held && g_padButton && padFn() && !input::keyboardEcho())
  {
    VhPad pad = {};
    if (padFn()(&pad) && (pad.buttons & g_padButton))
      held = true;
  }
  held = held && !ui::isOpen();
  // Held for 20 s straight: taken for stuck, ignored until it's let go.
  static double s_since = 0;
  static bool s_stuck = false;
  const double now = core::now();
  if (!held)
  {
    s_since = 0;
    s_stuck = false;
    return false;
  }
  if (s_since == 0)
    s_since = now;
  if (!s_stuck && now - s_since > 20.0)
  {
    s_stuck = true;
    core::log("voice: push to talk held for 20 s: taken for stuck, ignored until released");
  }
  return !s_stuck;
}

// The phrases for this press: radio always, and the person you face with their questions.
// A phrase as the recogniser takes it: lower case, no punctuation (a question's "?", the comma in "License and
// registration, please.").
std::string spoken(const std::string& text)
{
  std::string out;
  for (char c : text)
  {
    if (c == '?' || c == '.' || c == '!' || c == ',')
      c = ' ';
    if (c == ' ' && (out.empty() || out.back() == ' '))
      continue;
    out += char(std::tolower(static_cast<unsigned char>(c)));
  }
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out;
}

// Words that don't tell commands apart (fillers, openers, closers).
bool filler(const std::string& w)
{
  static const char* const k[] = {"the", "a", "an", "to", "me", "please", "uh", "um", "okay", "ok", "hey", "sir",
                                  "maam", "dispatch", "control", "over", "now", "right", "can", "could", "you",
                                  "i", "need", "get", "go", "and", "so", "just", "some", "yo", "buddy", "man", "for",
                                  "would", "will", "be", "is", "are", "of", "my", "your"};
  for (const char* f : k)
    if (w == f)
      return true;
  return false;
}

std::vector<std::string> keyWords(const std::string& text)
{
  std::vector<std::string> out;
  std::string w;
  auto flush = [&] {
    if (!w.empty() && !filler(w) && std::find(out.begin(), out.end(), w) == out.end())
      out.push_back(w);
    w.clear();
  };
  for (char c : spoken(text))
  {
    if (c == ' ')
      flush();
    else if (c != '\'' && c != '-')
      w += c;
  }
  flush();
  return out;
}

// Free speech matched to the phrase list: the phrase sharing the most of its key words with what was said.
// -1 when nothing comes close.
// Said to the radio: it starts with a radio word ("dispatch", "control", a ten-code...) or asks for what only
// dispatch gives (backup, units, SWAT, EMS, a tow, transport, air support). With people around, that still goes
// to dispatch, not to them.
bool radioIntent(const std::string& said)
{
  const std::string t = " " + spoken(said) + " ";
  for (const char* k : {" dispatch ", " control ", " central ", " radio ", " ten ", " all units ", " show me "})
    if (t.find(k) != std::string::npos && t.find(k) < 4)
      return true;
  for (const char* k : {" backup ", " back up ", " units ", " unit ", " swat ", " ems ", " ambulance ", " medic ",
                        " tow ", " wrecker ", " transport ", " air support ", " helicopter ", " chopper ", " code three ",
                        " code four ", " code 3 ", " code 4 ", " shots fired ", " officer down ", " ten four ", " radar "})
    if (t.find(k) != std::string::npos)
      return true;
  return false;
}

int nearest(const std::string& said, std::string* phrase, float* score)
{
  const std::vector<std::string> a = keyWords(said);
  if (a.empty())
    return -1;
  const bool radioOnly = radioIntent(said);
  // Negation must precede approximate matching ("cannot respond" vs "respond").
  const auto words=" "+spoken(said)+" ";
  for(const char* neg:{" not responding "," cannot respond "," can't respond "," can't take "," cannot take "," don't accept "," do not accept "," unable to respond "," not available "})
    if(words.find(neg)!=std::string::npos){
      *phrase="unable to respond";*score=1.f;return kDecline;
    }
  for(const auto& k:g_known)
    if(k.id<kRadioCount && k.words==a){*phrase=k.text;*score=1.f;return k.id;}
  int best = -1;
  float bestScore = 0.f;
  for (const Known& k : g_known)
  {
    if (k.words.empty() || (radioOnly && k.id >= kRadioCount))
      continue;
    int common = 0;
    for (const std::string& w : k.words)
      common += std::find(a.begin(), a.end(), w) != a.end() ? 1 : 0;
    const float s = float(common) / float(std::max(a.size(), k.words.size()));
    if (s > bestScore)
      bestScore = s, best = k.id, *phrase = k.text;
  }
  *score = bestScore;
  return bestScore >= 0.6f ? best : -1;
}

void buildGrammar(bool log = true)
{
  std::vector<Phrase> list;
  std::vector<std::string> seen; // a phrase goes to the first command that has it
  std::vector<Known> known;
  auto add = [&](const std::string& text, int id, int group) {
    const std::string k = spoken(text);
    if (k.empty() || std::find(seen.begin(), seen.end(), k) != seen.end())
      return;
    seen.push_back(k);
    list.push_back({widen(k), id, group});
    known.push_back({keyWords(k), id, k});
  };
  g_talkingTo = contacts::voiceTarget();
  g_questions.clear();
  if (game::exists(g_talkingTo))
  {
    // To the person first: "run the plate" said to a driver runs theirs.
    for (size_t i = 0; i < personCmds().size(); ++i)
      for (const char* p : personCmds()[i].phrases)
        add(p, int(kPersonBase + i), 1);
    g_questions = contacts::voiceQuestions(g_talkingTo);
    for (size_t i = 0; i < g_questions.size(); ++i)
    {
      add(g_questions[i], int(kQuestionBase + i), 2);
      for (const auto& qa : questionAlts())
        if (g_questions[i] == qa.first)
          for (const char* alt : qa.second)
            add(alt, int(kQuestionBase + i), 2);
    }
  }
  for (const RadioCmd& c : radioCmds())
    for (const char* p : c.phrases)
      add(p, int(c.id), 0);
  if (log)
    core::log("voice: listening for %d phrases%s", int(list.size()),
              game::exists(g_talkingTo) ? core::fmt(" (talking to %s)", persona::name(g_talkingTo).c_str()).c_str() : "");
  g_known.swap(known);
  g_builtFor = g_talkingTo;
  g_built = true;
  std::lock_guard<std::mutex> lock(g_mx);
  g_grammar.swap(list);
  g_grammarNew = true;
}

void runRadio(int id)
{
  using backup::Type;
  switch (Cmd(id))
  {
  case kMicCheck:
    radio::say(radio::callsignSpoken()+", radio check, loud and clear.",true);
    break;
  case kBoloScan: contacts::bolo(true);break;
  case kSafe: contacts::checkOK();break;
  case kReadBack: radio::replayDispatch();break;
  case kAssignment: {
    std::string name,where;float distance=0;bool urgent=false;
    const int state=callouts::status(&name,&distance,&where,&urgent);
    if(!state){radio::replayDispatch();break;}
    auto summary=core::fmt("%s | %s | %.0f m | Code %d",name.c_str(),where.c_str(),distance,urgent?3:2);
    ui::toast("Assignment status",{summary},7.0);
    radio::sayClips(summary,{rp::unit(),state==1?"rp_offer":state==2?"rp_way":"rp_here",rp::area(where),urgent?"rp_priority":"rp_routine"},true);
    break;
  }
  case kBackup3: backup::request(Type::Patrol3); break;
  case kBackup2: backup::request(Type::Patrol2); break;
  case kSwat: backup::request(Type::Swat); break;
  case kAir: backup::request(Type::Air); break;
  case kEms: backup::request(Type::Ems); break;
  case kTransport:
    if (contacts::custodyCount() == 0)
      core::notify("Dispatch: you have no one in custody to transport.");
    else
      transport::request();
    break;
  case kTow: tow::requestLooking(); break;
  case kShots: scene::shotsFired(); break;
  case kBusy: callouts::setBusy(true); break;
  case kAvailable: callouts::setBusy(false); break;
  case kCode4:
    if (backup::count() > 0)
      backup::dismiss();
    else
      radio::say(core::fmt("Copy %s, code four.", radio::callsignSpoken().c_str()), true);
    break;
  case kCancel:
    if (backup::count() > 0)
      backup::dismiss();
    else
      radio::say(core::fmt("Copy %s, disregard.", radio::callsignSpoken().c_str()));
    break;
  case kDecline:
    if (callouts::pending())
      callouts::decline();
    else
      core::notify("Dispatch: no call waiting for you.");
    break;
  case kOnScene:
    radio::say(core::fmt("Copy %s, show you on scene.", radio::callsignSpoken().c_str()));
    break;
  case kAck:
    radio::say("Ten four.", true);
    break;
  case kRadar:
    radar::toggle();
    break;
  case kRadarLock:
    radar::lock();
    break;
  case kTrafficStop:
  {
    const Ped target = contacts::interactionTarget();
    if (game::exists(target) && game::inVehicle(target) && !contacts::known(target) && !pursuit::involves(target))
    {
      radio::say(core::fmt("Copy %s, show you on a traffic stop.", radio::callsignSpoken().c_str()));
      contacts::stop(target);
    }
    else
      core::notify("No car in front of you to pull over.");
    break;
  }
  case kRunPlate:
  {
    const Ped who = contacts::voiceTarget();
    if (!game::exists(who) || !contacts::voiceAction(who, {"Run the registration"}))
      core::notify("Dispatch: no plate to run. Stop a car or stand by one first.");
    break;
  }
  case kRunName:
  {
    const Ped who = contacts::voiceTarget();
    if (!game::exists(who) || !contacts::voiceAction(who, {"Ask for identification"}))
      core::notify("Dispatch: no one to run. Face the person first.");
    break;
  }
  case kRespond:
    if (callouts::pending())
      callouts::accept();
    else
      core::notify("Dispatch: no call waiting for you.");
    break;
  case kPursuitUnits: pursuit::requestUnits(); break;
  case kStopTraffic: scene::stopTraffic(true, 50.f); break;
  case kOpenRoad: scene::stopTraffic(false); break;
  default: break;
  }
}

// Something said that isn't a command (small talk, roleplay): a fitting answer from the person you're talking to,
// by what you said and their mood, or from dispatch. FALSE when it was too short to be anything.
bool rpReply(const std::string& said)
{
  const std::string t = " " + spoken(said) + " ";
  const bool toRadio = radioIntent(said);
  int words = 0;
  for (size_t i = 1; i < t.size(); ++i)
    words += t[i] == ' ' && t[i - 1] != ' ' ? 1 : 0;
  if (words < 2)
    return false;
  auto has = [&](std::initializer_list<const char*> ks) {
    for (const char* k : ks)
      if (t.find(std::string(" ") + k + " ") != std::string::npos)
        return true;
    return false;
  };
  auto pick = [](std::initializer_list<const char*> l) { return std::string(*(l.begin() + core::randInt(0, int(l.size()) - 1))); };
  hud::heard(said, true);
  if (toRadio || !(game::exists(g_talkingTo) && !game::dead(g_talkingTo)))
    hud::radio(radio::callsign(), said); // your transmission, on the radio card
  if (!toRadio && game::exists(g_talkingTo) && !game::dead(g_talkingTo))
  {
    const int mood = persona::of(g_talkingTo).attitude; // 0 calm, 1 nervous, 2 hostile
    std::string line;
    if (has({"hello", "hi", "hey", "morning", "afternoon", "evening", "howdy"}))
      line = mood == 2 ? pick({"What do you want?", "Yeah, hi. What is it?", "Here we go..."})
           : mood == 1 ? pick({"H-hi, officer.", "Hello... is something wrong?", "Uh, hi. Evening."})
                       : pick({"Hello, officer.", "Hi there.", "Good evening, officer. What can I do for you?"});
    else if (has({"how", "doing", "day", "going"}) && has({"are", "is", "you", "your"}))
      line = mood == 2 ? pick({"It was fine until you showed up.", "Better if you let me go.", "Why do you care?"})
           : mood == 1 ? pick({"I'm... fine. Fine. Why?", "Okay, I guess. Am I in trouble?", "Been better, honestly."})
                       : pick({"Not bad, thanks. You?", "Pretty good, officer.", "Can't complain. Long day."});
    else if (has({"thank", "thanks", "appreciate", "cooperation"}))
      line = mood == 2 ? pick({"Whatever.", "Yeah, sure.", "Are we done?"})
                       : pick({"No problem.", "Sure thing, officer.", "You're welcome."});
    else if (has({"sorry", "apologize", "apologies"}))
      line = mood == 2 ? pick({"Sure you are.", "Save it."}) : pick({"It's okay.", "No worries.", "That's alright."});
    else if (has({"calm", "relax", "easy", "breathe"}))
      line = mood == 2 ? pick({"I am calm!", "Don't tell me to relax!", "I'm relaxed, man."})
           : mood == 1 ? pick({"Okay, okay. I'm calm.", "Sorry, I'm just nervous.", "Alright... I'm trying."})
                       : pick({"I'm calm, officer.", "No problem here.", "Sure, I'm good."});
    else if (has({"understand", "got", "clear", "hear"}))
      line = mood == 2 ? pick({"Yeah, I heard you.", "Loud and clear.", "I'm not deaf."})
                       : pick({"Yes, I understand.", "Yes, officer.", "Got it."});
    else if (has({"bye", "goodbye", "care", "safe", "luck"}))
      line = mood == 2 ? pick({"Yeah, yeah.", "Finally."}) : pick({"You too, officer.", "Thanks, you too.", "Take care."});
    else if (t.find('?') != std::string::npos || has({"what", "why", "where", "who", "when", "how", "do", "did", "are", "is"}))
      line = mood == 2 ? pick({"I don't have to answer that.", "Am I being detained?", "Talk to my lawyer.", "Why does it matter?"})
           : mood == 1 ? pick({"I... I don't know.", "Um, I'm not sure what you mean.", "Is that important?", "I'd rather not say."})
                       : pick({"I'm not sure, officer.", "Hmm, I don't really know.", "Can you say that another way?", "I don't think so."});
    else
      line = mood == 2 ? pick({"Uh huh.", "Whatever you say.", "Can I go now?", "Is this going to take long?"})
           : mood == 1 ? pick({"O-okay.", "Alright, officer.", "Sure, sure.", "Okay... yeah."})
                       : pick({"Okay.", "Sure, officer.", "Alright.", "Understood."});
    radio::pedSay(g_talkingTo, line, true);
    hud::dialogue(persona::name(g_talkingTo), mood, line, said);
    core::log("voice: roleplay to %s, answered \"%s\"", persona::name(g_talkingTo).c_str(), line.c_str());
    return true;
  }
  // Nobody in front of you: it went out on the radio.
  radio::chirp();
  const std::string cs = radio::callsignSpoken();
  std::string line;
  if (has({"thank", "thanks", "appreciate"}))
    line = pick({"Copy, anytime.", "Anytime.", "Copy that."});
  else if (has({"status", "check", "okay", "ok", "good", "fine"}))
    line = core::fmt("%s, copy. Show you code four.", cs.c_str());
  else
    line = pick({"Copy.", "Ten four.", "Copy that, standing by.", "Dispatch copies."});
  if (line.find(cs) == std::string::npos && core::chance(0.5f))
    line = cs + ", " + line;
  radio::say(line, true);
  core::log("voice: roleplay on the radio, dispatch \"%s\"", line.c_str());
  return true;
}

void carryOut(Heard h)
{
  if (h.id == -3)
  {
    core::log("voice: heard something, but no command");
    hud::heard("", false);
    return;
  }
  if (h.id == -2)
  {
    // Free speech: matched to the nearest command on the list.
    std::string phrase;
    float score = 0.f;
    const int id = nearest(h.text, &phrase, &score);
    core::log("voice: free speech \"%s\" -> %s (match %.2f)", h.text.c_str(), id >= 0 ? phrase.c_str() : "nothing", score);
    if (id < 0)
    {
      // Not a command: roleplay. The person in front of you (or dispatch) answers in kind.
      if (!rpReply(h.text))
        hud::heard("", false);
      return;
    }
    h.id = id;
    h.level = 0;
  }
  else
    core::log("voice: heard \"%s\" (command %d, confidence %.2f, level %d)", h.text.c_str(), h.id, h.confidence,
              h.level);
  if (h.id < 0 || (h.level < 0 && h.confidence < g_minConfidence))
  {
    hud::heard("", false);
    return;
  }
  hud::heard(h.text, true);
  if (h.id < kRadioCount)
    hud::radio(radio::callsign(), h.text); // your transmission, on the radio card
  if (h.id < kRadioCount)
  {
    radio::chirp();
    runRadio(h.id);
    return;
  }
  if (!game::exists(g_talkingTo))
    return;
  if (h.id >= kQuestionBase)
  {
    const size_t i = size_t(h.id - kQuestionBase);
    if (i < g_questions.size() && !contacts::voiceAsk(g_talkingTo, g_questions[i]))
      core::notify("You can't ask them that now.");
    return;
  }
  const size_t i = size_t(h.id - kPersonBase);
  if (i < personCmds().size() && !contacts::voiceAction(g_talkingTo, personCmds()[i].labels))
    core::notify("That can't be done with them right now.");
}
} // namespace

void tick(double now)
{
  if (!g_loaded)
    loadSettings();
  if (!g_enabled)
    return;
  // A new microphone: the old recogniser thread finishes, then a new one starts with it.
  if (g_restart && !g_running)
  {
    if (g_thread)
      CloseHandle(g_thread);
    g_thread = nullptr;
    g_quit = false;
    g_restart = false;
    g_state = 0;
    g_reportedState = false;
    g_built = false;
  }
  if (!g_thread && !g_quit)
  {
    // The thread holds a reference to this module and lets go of it as its very last step, so a reload never
    // unmaps code it's running (as the radio's sound threads).
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&voice::tick), &self))
    {
      g_running = true;
      g_thread = CreateThread(
          nullptr, 0,
          [](LPVOID m) -> DWORD {
            recogniser();
            g_running = false;
            FreeLibraryAndExitThread(static_cast<HMODULE>(m), 0);
            return 0;
          },
          self, 0, nullptr);
      if (!g_thread)
      {
        g_running = false;
        FreeLibrary(self);
        g_quit = true;
      }
    }
  }
  if (!g_reportedState && g_state != 0)
  {
    g_reportedState = true;
    if (g_state == 1)
    {
      std::lock_guard<std::mutex> lock(g_mx);
      core::log("voice: ready, microphone: %s, free speech %s (hold %c or the pad's push-to-talk button and speak)",
                g_micName.c_str(), g_freeSpeech ? "on" : "off", g_key);
    }
    else
    {
      std::lock_guard<std::mutex> lock(g_mx);
      core::log("voice: off: %s", g_failure.c_str());
    }
  }
  if (g_state != 1)
    return;

  const bool held = duty::on() && pttHeld();
  // The phrase list is kept ready while you're on duty (rebuilt when the person in front of you changes), so
  // listening starts the moment you press: building it on the press lost your first words.
  // (Not while the last words are still being heard after you let go: swapping the list then lost the end of the
  // sentence, or matched a question to the wrong person.)
  if (duty::on() && !held && !g_held && !g_listen && now >= g_nextBuild)
  {
    g_nextBuild = now + 0.5;
    const Ped t = contacts::voiceTarget();
    if (!g_built || !(t == g_builtFor))
      buildGrammar(false);
  }
  if (held && !g_held)
  {
    if (!g_built || !(contacts::voiceTarget() == g_builtFor))
      buildGrammar(true);
    g_listen = true;
    radio::chirp();
  }
  if (!held && g_held)
    g_stopAt = now + 0.8; // the end of what you said
  g_held = held;
  if (held)
    hud::listening(game::exists(g_talkingTo) ? persona::name(g_talkingTo) : std::string(), g_level.load());
  else
    g_level = 0;
  if (!held && g_listen && now >= g_stopAt)
    g_listen = false;

  std::vector<Heard> heard;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    heard.swap(g_heard);
  }
  for (const Heard& h : heard)
    carryOut(h);
}

void shutdown(bool wait)
{
  g_quit = true;
  g_listen = false;
  // Before a reload (outside the loader lock): let the recogniser close the microphone and finish.
  for (int waited = 0; wait && g_running && waited < 2000; waited += 10)
    Sleep(10);
  if (g_thread)
  {
    CloseHandle(g_thread);
    g_thread = nullptr;
  }
}

void reload()
{
  g_loaded = false;
}

std::vector<std::string> micNames()
{
  std::vector<std::string> out = {"Windows default"};
  std::lock_guard<std::mutex> lock(g_mx);
  for (const Mic& m : g_mics)
    out.push_back(m.name);
  return out;
}

int micIndex()
{
  std::lock_guard<std::mutex> lock(g_mx);
  for (size_t i = 0; i < g_mics.size(); ++i)
    if (!g_micId.empty() && g_mics[i].id == g_micId)
      return int(i) + 1;
  return 0;
}

void setMic(int index)
{
  std::string id;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    if (index > 0 && size_t(index) <= g_mics.size())
      g_micId = g_mics[size_t(index) - 1].id;
    else
      g_micId.clear();
    id = narrow(g_micId.c_str());
  }
  core::Ini ini;
  ini.load(core::iniPath());
  ini.set("voice_mic", id);
  ini.save(core::iniPath());
  if (g_thread)
  {
    g_restart = true;
    g_quit = true;
    g_listen = false;
  }
}

bool freeSpeech()
{
  return g_freeSpeech;
}

std::string pushKey(){return std::string(1,char(g_key));}
bool transmitting()
{
  return g_held || g_listen;
}

void setFreeSpeech(bool on)
{
  g_freeSpeech = on;
  core::Ini ini;
  ini.load(core::iniPath());
  ini.seti("voice_free_speech", on ? 1 : 0);
  ini.save(core::iniPath());
  if (g_thread)
  {
    g_restart = true;
    g_quit = true;
    g_listen = false;
  }
}
} // namespace voice
