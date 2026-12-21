// Court: what happens after booking. Everyone you book (or a transport takes to jail) goes before a judge a few
// minutes later, and you hear how it went: charges dropped, a plea deal, a fine, probation, jail or prison, by
// how serious the charges are and the person's record. The cases of this game are on the police computer.
#include "police.h"

#include <algorithm>
#include <cctype>

namespace court
{
namespace
{
struct Case
{
  std::string name;
  std::vector<std::string> charges;
  int priors = 0;
  double filedAt = 0, hearingAt = 0;
  bool decided = false;
  std::string outcome; // "Sentenced to 18 months in state prison"
  std::string detail;  // the plea, which charges stuck
  bool convicted = false;
};
std::vector<Case> g_cases;
int g_convictions = 0;

std::string lower(std::string s)
{
  for (char& c : s)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// How serious a charge is (points; 1 a minor offence, 10 the worst).
int weight(const std::string& charge)
{
  const std::string c = lower(charge);
  struct Rule
  {
    const char* word;
    int points;
  };
  static const Rule rules[] = {
      {"attempted murder", 9}, {"murder", 10}, {"homicide", 10}, {"kidnap", 9},       {"armed robbery", 7},
      {"robbery", 6},     {"carjack", 6},    {"shots", 6},            {"shooting", 6},     {"assault on a police", 5},
      {"burglary", 4},    {"break-in", 4},   {"felony evading", 4},   {"stolen vehicle", 4}, {"grand theft", 4},
      {"trafficking", 5}, {"drug deal", 4},  {"weapon", 3},           {"brandish", 3},     {"assault", 3},
      {"battery", 3},     {"domestic", 3},   {"dui", 3},              {"warrant", 3},      {"hit and run", 4},
      {"contraband", 2},  {"possession", 2}, {"resisting", 2},        {"vandalism", 2},    {"trespass", 1},
      {"shoplift", 1},    {"disorderly", 1}, {"license", 1},          {"drunk", 1},        {"panhandl", 1},
  };
  for (const Rule& r : rules)
    if (c.find(r.word) != std::string::npos)
      return r.points;
  return 2;
}

std::string months(int m)
{
  if (m >= 24 && m % 12 == 0)
    return core::fmt("%d years", m / 12);
  return core::fmt("%d month%s", m, m == 1 ? "" : "s");
}

void decide(Case& c)
{
  c.decided = true;
  int total = 0, worst = 0;
  for (const std::string& ch : c.charges)
  {
    const int w = weight(ch);
    total += w;
    worst = std::max(worst, w);
  }
  // Most cases end in a plea; a thin case (one minor charge) may be dropped; a record makes it worse.
  const int score = worst + (total - worst) / 2 + std::min(c.priors, 4);
  const int dropChance = c.charges.size() == 1 && worst <= 2 ? 25 : worst <= 3 ? 8 : 3;
  if (core::randInt(0, 99) < dropChance)
  {
    c.outcome = "Charges dropped";
    c.detail = core::chance(0.5f) ? "The prosecutor declined to file: not enough evidence."
                                  : "Dismissed at the first hearing.";
    return;
  }
  c.convicted = true;
  ++g_convictions;
  const bool plea = core::chance(0.7f);
  if (score <= 2)
    c.outcome = core::fmt("Fined $%d", core::randInt(2, 10) * 100);
  else if (score <= 4)
    c.outcome = core::chance(0.5f) ? core::fmt("%d months probation and a $%d fine", core::randInt(6, 18),
                                               core::randInt(3, 15) * 100)
                                   : core::fmt("%d days in county jail", core::randInt(10, 90));
  else if (score <= 7)
    c.outcome = core::fmt("%s in county jail", months(core::randInt(3, 12)).c_str());
  else if (score <= 10)
    c.outcome = core::fmt("%s in state prison", months(core::randInt(18, 60)).c_str());
  else
    c.outcome = core::fmt("%d years in state prison", core::randInt(6, 25));
  if (c.priors >= 3 && score >= 5)
    c.outcome += " (habitual offender)";
  c.detail = plea ? "Pleaded guilty" + std::string(c.charges.size() > 1 ? " to the main charge, the rest dropped." : ".")
                  : "Found guilty at trial.";
}
} // namespace

void file(const std::string& name, const std::vector<std::string>& charges, int priors)
{
  // Nothing to answer for: released at the station, no case.
  if (charges.empty() || (charges.size() == 1 && charges[0].rfind("No charges", 0) == 0))
    return;
  Case c;
  c.name = name;
  c.charges = charges;
  c.priors = priors;
  c.filedAt = core::now();
  c.hearingAt = c.filedAt + core::randFloat(150.f, 360.f);
  g_cases.push_back(c);
  if (g_cases.size() > 30)
  {
    // The oldest case already heard goes (a pending one would vanish without a verdict).
    auto old = std::find_if(g_cases.begin(), g_cases.end(), [](const Case& k) { return k.decided; });
    g_cases.erase(old != g_cases.end() ? old : g_cases.begin());
  }
  core::log("court: case filed against %s, %d charge(s), %d prior(s)", name.c_str(), int(charges.size()), priors);
}

void tick(double now)
{
  static double next = 0;
  if (now < next)
    return;
  next = now + 2.0;
  // Not in the middle of a chase or with the menu open: the verdict waits until you can read it.
  if (pursuit::active() || ui::isOpen())
    return;
  for (Case& c : g_cases)
    if (!c.decided && now >= c.hearingAt)
    {
      decide(c);
      core::log("court: %s: %s. %s", c.name.c_str(), c.outcome.c_str(), c.detail.c_str());
      ui::toast("Court: " + c.name, {c.outcome + ".", c.detail}, 9.0);
      break; // one at a time
    }
}

int convictions()
{
  return g_convictions;
}

void open()
{
  ui::push({"Court cases", [](ui::Items& items) {
              if (g_cases.empty())
              {
                items.push_back(ui::info("No cases yet", [] { return std::string(); },
                                         "Book someone at the station (or have a transport take them) and their case "
                                         "comes up a few minutes later."));
                return;
              }
              for (auto it = g_cases.rbegin(); it != g_cases.rend(); ++it)
              {
                const Case& c = *it;
                std::string list;
                for (const std::string& ch : c.charges)
                  list += (list.empty() ? "" : "; ") + ch;
                const double at = c.hearingAt;
                const bool decided = c.decided;
                const std::string outcome = c.outcome;
                items.push_back(ui::colored(
                    ui::info(c.name,
                             [decided, outcome, at] {
                               if (decided)
                                 return outcome;
                               const int s = std::max(0, int(at - core::now()));
                               return core::fmt("hearing in %d:%02d", s / 60, s % 60);
                             },
                             (decided ? c.detail + " " : std::string("Awaiting the hearing. ")) + "Charges: " + list +
                                 (c.priors ? core::fmt(". %d prior arrest%s.", c.priors, c.priors == 1 ? "" : "s")
                                           : std::string("."))),
                    !decided ? 0u : c.convicted ? ui::kGreen : ui::kAmber));
              }
            }});
}
} // namespace court
