// Police computer: the people and vehicles you ran this session, newest first.
#include "police.h"

namespace records
{
namespace
{
struct Entry
{
  // What makes two checks the same record: the person or the car itself (its plate or handle), not the name on
  // it (two cars of one owner, or two people of one name, would replace each other).
  std::string key;
  std::string title, value, detail;
  bool flagged = false;
  double at = 0;
};
std::vector<Entry> g_entries;
constexpr size_t kMax = 30;

void add(Entry e)
{
  e.at = core::now();
  for (auto it = g_entries.begin(); it != g_entries.end(); ++it)
    if (it->key == e.key)
    {
      g_entries.erase(it);
      break;
    }
  g_entries.insert(g_entries.begin(), e);
  if (g_entries.size() > kMax)
    g_entries.pop_back();
}

std::string handleKey(const char* kind, const Entity& e)
{
  return core::fmt("%s:%llx:%llx", kind, (unsigned long long)e.a, (unsigned long long)e.b);
}

std::string ago(double at)
{
  const int s = int(core::now() - at);
  return s < 60 ? core::fmt("%ds ago", s) : core::fmt("%dm ago", s / 60);
}
}

void addPerson(const Ped& p)
{
  const persona::Record r = persona::of(p);
  Entry e;
  e.key = handleKey("ped", p);
  e.title = "Person: " + r.first + " " + r.last;
  // Any license that isn't valid (suspended, expired or none at all) is worth a second look.
  e.flagged = !r.warrant.empty() || r.license != "Valid";
  e.value = !r.warrant.empty() ? "WANTED" : r.license != "Valid" ? "License " + r.license : "Clear";
  e.detail = core::fmt("Born %02d/%02d/%d (age %d). License: %s. Prior arrests: %d. ", r.month, r.day, r.year, r.age,
                       r.license.c_str(), r.priorArrests) +
             (r.warrant.empty() ? std::string("No warrants.") : "Warrant: " + r.warrant + ".");
  add(e);
}

void addVehicle(const Vehicle& v, const Ped& driver)
{
  addVehicleRecord(persona::vehicle(v, driver), v);
}

void addVehicleRecord(const persona::VehicleRecord& r, const Vehicle& v, const std::string& plate)
{
  Entry e;
  // The plate when we have it, else the car itself; the owner's name only as a last resort.
  e.key = !plate.empty() ? "plate:" + plate : v.valid() ? handleKey("veh", v) : "owner:" + r.owner;
  e.title = plate.empty() ? "Vehicle of " + r.owner : "Plate " + plate + " (" + r.owner + ")";
  e.flagged = r.stolen || r.registration != "Valid" || r.insurance != "Insured";
  e.value = r.stolen ? "STOLEN" : r.registration != "Valid" ? r.registration : r.insurance != "Insured" ? "Uninsured" : "Clear";
  e.detail = (plate.empty() ? std::string() : "Plate: " + plate + ". ") + "Owner: " + r.owner + ". Registration: " + r.registration + ". " + r.insurance + "." +
             (r.stolen ? " REPORTED STOLEN." : "");
  add(e);
}

void open()
{
  ui::push({"Police computer", [](ui::Items& items) {
              if (g_entries.empty())
              {
                items.push_back(ui::info("No checks yet", [] {
                  return std::string();
                }, "Ask people for ID or run a vehicle's registration: the results are kept here."));
                return;
              }
              for (const Entry& e : g_entries)
              {
                const std::string value = e.value;
                const double at = e.at;
                items.push_back(ui::colored(ui::info(
                                                e.title,
                                                [value, at] {
                                                  return value + "  " + ago(at);
                                                },
                                                e.detail),
                                            e.flagged ? ui::kAmber : 0u));
              }
            }});
}
}
