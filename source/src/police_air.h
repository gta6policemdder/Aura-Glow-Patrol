#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace police_air {
// Only the game thread checks the radio and vehicle. The speech worker gets
// one of three routes and touches only the local audio buffer.
enum class Route { Handheld, Station, Quiet };
void start(const std::wstring& folder);
void tick(bool seated, bool onDuty);
void stop();
Route route();
bool readyForTune();
bool selected();
extern bool handheldOnly;
void title(const std::string& label);
bool broadcast(const std::vector<int16_t>& samples);
}
