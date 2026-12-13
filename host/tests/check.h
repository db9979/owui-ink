// Minimaler Test-Helfer ohne externe Abhängigkeiten.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>

inline int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK(%s) fehlgeschlagen\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (!(_a == _b)) { std::fprintf(stderr, "%s:%d: %s == %s fehlgeschlagen\n  links:  %s\n  rechts: %s\n", __FILE__, __LINE__, #a, #b, ToStr(_a).c_str(), ToStr(_b).c_str()); ++g_failures; } } while (0)
inline std::string ToStr(const std::string& s) { return "\"" + s + "\""; }
inline std::string ToStr(const char* s) { return ToStr(std::string(s)); }
template <class T> std::string ToStr(const T& v) { return std::to_string(static_cast<long long>(v)); }
#define TEST_MAIN_END() do { if (g_failures) { std::fprintf(stderr, "%d Fehler\n", g_failures); return 1; } std::puts("OK"); return 0; } while (0)
