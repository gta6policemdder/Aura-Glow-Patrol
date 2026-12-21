#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "main.h"

#define MOD_NAME "LPDFR"
#define MOD_VERSION "0.9.0"
#define MOD_DIR L"lpdfr"

extern HMODULE g_module;

namespace core
{
std::string fmt(const char* f, ...);
void log(const char* f, ...);
// Writes buffered log lines out: at most every 250 ms (called each frame), or now with force (shutdown).
void flushLog(bool force = false);
void notify(const char* f, ...);
// Where notifications go (LPDFR's own cards): set once; none, the game's notification feed.
void setNotifySink(void (*sink)(const std::string&));

double now();
int randInt(int lo, int hi);
float randFloat(float lo, float hi);
bool chance(float p);

uint32_t joaat(const char* s);
uint64_t mix64(uint64_t x);

std::wstring dataDir();
// Everything LPDFR keeps between sessions: settings, key bindings and career stats.
std::wstring iniPath();
std::string toUtf8(const std::wstring& w);

struct Ini
{
  std::vector<std::pair<std::string, std::string>> kv;
  bool load(const std::wstring& path);
  bool save(const std::wstring& path) const;
  std::string get(const std::string& k, const std::string& def = "") const;
  int geti(const std::string& k, int def) const;
  float getf(const std::string& k, float def) const;
  void set(const std::string& k, const std::string& v);
  void seti(const std::string& k, int v);
  void setf(const std::string& k, float v);
};
}
