#pragma once
// ElevenLabs voices for the dispatcher and for people (optional): set elevenlabs_key in lpdfr.ini. Lines are
// turned into speech by ElevenLabs' text-to-speech API, kept on disk (lpdfr\voices) so a line said again
// costs nothing, and the Windows voices take over whenever ElevenLabs can't answer.

#include "core.h"

#include <string>
#include <vector>

namespace eleven
{
// Reads elevenlabs_key, elevenlabs_model, elevenlabs_dispatcher_voice, elevenlabs_male_voices,
// elevenlabs_female_voices and elevenlabs (0 turns it off with a key set) from lpdfr.ini.
void load(const core::Ini& ini);
bool enabled();
// Worker threads only (they wait on the network). 22,050 Hz mono samples, -1..1; empty when it failed.
std::vector<float> speak(const std::string& text, const std::string& voiceId);
// A voice from your ElevenLabs account for a person (the same one for the same seed), or for the dispatcher.
// Worker threads only: the first call reads your account's voices.
std::string voiceFor(uint64_t seed, bool male);
std::string dispatcherVoice();
}
