#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class IConsole;
namespace TuningStore
{
bool Reload(std::string &Error);
void Register(IConsole *pConsole);
double Number(std::string_view Name, double Fallback);
int Int(std::string_view Name);
inline int Int(std::string_view Name, int Fallback)
{
	return static_cast<int>(Number(Name, Fallback));
}
bool MobTargetRewards();
double Curve(std::string_view Name, int Level, double Fallback);
uint64_t Experience(unsigned Level);
}
