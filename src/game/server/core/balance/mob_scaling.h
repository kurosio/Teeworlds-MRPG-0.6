#pragma once

#include <algorithm>
#include <cmath>
#include <string>

class CPlayer;

namespace MobScaling
{
struct Player
{
	double Dps, Ehp, Readiness;
};

struct Roster
{
	double TotalDps{}, TotalEhp{}, TotalReadiness{};
	int Count{};

	void Add(CPlayer *pPlayer);
	Player Average() const { return {TotalDps / Count, TotalEhp / Count, TotalReadiness / Count}; }
};

inline constexpr double FightPace = 1.5;
inline constexpr double BossSurvivalSeconds = 30.;
inline constexpr double DamageRefillPerSecond = .03;
inline constexpr double BossFightSeconds = 60.;
inline constexpr double ReferenceDpsPerPower = 1.5;
inline constexpr int NeutralMobPower = 100;

inline int CriticalBonus(int Damage, int Bonus, bool Boss)
{
	return Boss ? 0 : std::min(Bonus, Damage / 4);
}

class DamageBudget
{
	double m_Available{};
	int m_LastHitTick{-1};

public:
	int Consume(int Damage, int MaxHealth, int Tick, int TickSpeed, bool Boss)
	{
		const double Burst = std::max(1., MaxHealth * (Boss ? .04 : .03));
		const double Refill = MaxHealth * DamageRefillPerSecond;
		m_Available = m_LastHitTick < 0 ? Burst : std::min(Burst,
			m_Available + std::max(0, Tick - m_LastHitTick) * Refill / TickSpeed);
		m_LastHitTick = Tick;
		const int Allowed = std::clamp(Damage, 0, static_cast<int>(m_Available + 1e-9));
		m_Available -= Allowed;
		return Allowed;
	}
};

inline Player PowerReference(double Health, double Damage)
{
	return {Health / 12., Damage * 35., 1.};
}

struct Fight
{
	double Hp, Damage, Threat, Gold;
};

Fight Calculate(Player Stats, const std::string &Context, const std::string &Profile,
	int Scale = 100, int Party = 1, int Tier = 1, int Depth = 0, bool Boss = false, int MobPower = NeutralMobPower);

template<class Read, class Interpolate>
Fight Model(Player Stats, const std::string &Context, const std::string &Profile,
	int Scale, int Party, int Tier, int Depth, Read Number, Interpolate Curve, bool Boss = false, int MobPower = NeutralMobPower)
{
	Boss = Boss || Profile == "boss";
	const bool Map = Context == "map";
	const bool Dungeon = Context == "dungeon";
	const bool Quest = Context == "quest";
	const auto Cell = [&](const std::string &Key, double Default) { return Number("ctx." + Key + "." + Context, Default); };
	const double Ready = std::clamp(Stats.Readiness, Number("gear.readiness_min", 50) / 100,
		Number("gear.readiness_max", 200) / 100);
	const double Reference = Map ? 1. : std::pow(Ready, Cell("gear_e", Quest ? 25 : 35) / 100 - 1);
	const double DepthFactor = Dungeon ? 1 + std::log1p(Depth * Number("dungeon.depth_mult", 15) / 100) : 1.;
	const double TierFactor = Dungeon ? Curve("dungeon.tier_mult", Tier, Tier == 3 ? 180 : Tier == 2 ? 135 : 100) / 100 : 1.;
	const double Power = std::max(MobPower, 1);
	const double Bias = Map ? 0. : (Power - NeutralMobPower) / (Power + NeutralMobPower);
	const double Adds = Boss ? 1. : Cell("adds", Dungeon ? 3 : Context == "scenario" ? 2 : 1);
	const double Factor = Reference * TierFactor * DepthFactor * Scale / (100 * Adds);
	const std::string Prefix = "mobs.profiles." + Profile;
	const double Ttk = Cell("ttk", Map ? 12 : Dungeon ? 8 : Quest ? 6 : 10);
	const double Ttd = Cell("ttd", Map ? 35 : Dungeon ? 25 : Quest ? 40 : 30);
	const double HealthFactor = Number(Prefix + ".0", Profile == "boss" ? 400 : Profile == "elite" ? 200 : Profile == "quest" ? 150 : 100) / 100;
	const double DamageFactor = Number(Prefix + ".1", Profile == "elite" ? 130 : Profile == "quest" ? 85 : 100) / 100;
	const double Size = std::max(Party, 1);
	const double HealthSeconds = Ttk * Factor * HealthFactor * std::pow(Size, Cell("party_q", Map || Quest ? 0 : 85) / 100);
	const double Hp = Map ? Power : Stats.Dps * (Boss ? std::max(BossFightSeconds * Size, HealthSeconds) * (1.2 + .2 * Bias) :
		HealthSeconds * FightPace * (1. + .25 * Bias));
	const double Damage = Boss ? Stats.Ehp / BossSurvivalSeconds * (Map ? 1. : .90 + .10 * Bias) :
		Stats.Ehp / (Ttd * FightPace) * Factor * DamageFactor * (1. + .15 * Bias) / std::sqrt(DepthFactor);
	const double Threat = std::sqrt(Hp * Damage);
	const double Reward = Dungeon ? Curve("dungeon.tier_reward", Tier, 100) / 100 : 1;
	// One reference unit is a 10 HP, 10 DPS opponent. Keep raw threat for gold-band checks.
	const double Gold = Number("rewards.gold_k", 50) / 100 * std::pow(Threat / 10., Number("rewards.reward_exponent", 85) / 100)
		* Cell("reward_mult", Dungeon ? 150 : Context == "scenario" ? 120 : 100) / 100 * Reward;
	return {Hp, Damage, Threat, Gold};
}
}
