#pragma once

#include <algorithm>
#include <cmath>
#include <string>

namespace MobScaling
{
struct Player
{
	double Dps, Ehp, Readiness;
};

struct Fight
{
	double Hp, Damage, Threat, Gold, Ttk, Ttd;
};

Fight Calculate(Player Stats, const std::string &Context, const std::string &Profile,
	int Scale = 100, int Party = 1, int Tier = 1, int Depth = 0);

template<class Read, class Interpolate>
Fight Model(Player Stats, const std::string &Context, const std::string &Profile,
	int Scale, int Party, int Tier, int Depth, Read Number, Interpolate Curve)
{
	const auto Cell = [&](const std::string &Key) { return Number("ctx." + Key + "." + Context, 1); };
	const double Ready = std::clamp(Stats.Readiness, Number("gear.readiness_min", 50) / 100,
		Number("gear.readiness_max", 200) / 100);
	const double Reference = std::pow(Ready, Cell("gear_e") / 100 - 1);
	const double Difficulty = Context == "dungeon" ? Curve("dungeon.tier_mult", Tier, 100) / 100 *
		(1 + Depth * Number("dungeon.depth_mult", 15) / 100) : 1;
	const double Factor = Reference * Difficulty * Scale / (100 * Cell("adds"));
	const std::string Prefix = "mobs.profiles." + Profile;
	const double Hp = Stats.Dps * Cell("ttk") * Factor * Number(Prefix + ".0", 100) / 100 *
		std::pow(std::max(Party, 1), Cell("party_q") / 100);
	const double Damage = Stats.Ehp / Cell("ttd") * Factor * Number(Prefix + ".1", 100) / 100;
	const double Threat = std::sqrt(Hp * Damage);
	const double Reward = Context == "dungeon" ? Curve("dungeon.tier_reward", Tier, 100) / 100 : 1;
	// One reference unit is a 10 HP, 10 DPS opponent. Keep raw threat for gold-band checks.
	const double Gold = Number("rewards.gold_k", 50) / 100 * std::pow(Threat / 10., Number("rewards.reward_exponent", 85) / 100)
		* Cell("reward_mult") / 100 * Reward;
	return {Hp, Damage, Threat, Gold, Hp * Cell("adds") / Stats.Dps, Stats.Ehp / (Damage * Cell("adds"))};
}
}
