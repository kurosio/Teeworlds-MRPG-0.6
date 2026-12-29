#pragma once
#include "mob_scaling.h"
#include <limits>
#include <vector>
#include <teeother/tools/nlohmann_json.h>

namespace MobScaling
{
using Json = nlohmann::json;

// Reference builds are synthetic. They never use live account data.
template<class Read, class Interpolate>
Json Simulate(Read Number, Interpolate Curve, const Json &Request)
{
	const std::string Profile = Request.value("profile", "trash");
	const int Scale = Request.value("scale", 100);
	const int Party = Request.value("party", 1);
	const int Tier = Request.value("tier", 1);
	const int Depth = Request.value("depth", 0);
	const bool Boss = Request.value("boss", false) || Profile == "boss";
	const int MobPower = Request.value("mob_power", 0);
	const int MobLevel = Request.value("mob_level", 0);
	if((Request.contains("mob_level") && (MobLevel < 1 || MobLevel > 10000)) ||
		(Request.contains("mob_power") && MobPower < 1) || Scale < 1 || Scale > 1000 || Party < 1 || Party > 64 || Tier < 1 || Tier > 3 || Depth < 0 || Depth > 100 ||
		Number("mobs.profiles." + Profile + ".0", 0) <= 0)
		throw std::invalid_argument("Invalid profile, scale, party, tier or depth");
	const int AdaptivePower = MobPower ? static_cast<int>(std::clamp<double>(MobPower,
		Number("mobs.min_power", 1), Number("mobs.max_power", 10000))) : NeutralMobPower;
	Json Rows = Json::array();
	std::vector<int> Levels{1, 5, 10, 20, 30, 45, 60, 80, 100};
	if(Request.contains("level"))
	{
		const int Level = Request.at("level").get<int>();
		if(Level < 1 || Level > 10000)
			throw std::invalid_argument("Invalid level");
		Levels = {Level};
	}
	for(int Level : Levels)
	{
		const double Power = Curve("targets.player_power_curve", Level, 1);
		const double MobLevelPower = MobLevel ? Curve("targets.player_power_curve", MobLevel, 1) : Power;
		const int FixedPower = MobPower ? MobPower : static_cast<int>(std::round(std::clamp(
			MobLevelPower * ReferenceDpsPerPower * 12., 1., double(std::numeric_limits<int>::max()))));
		for(double Gear : {0.75, 1., 1.3})
			for(const std::string Context : {"map", "scenario", "dungeon", "quest"})
			{
				if(Request.contains("context") && Request.at("context") != Context)
					continue;
				for(double Build : {0.7, 0.9, 1., 1.3})
				{
					// Level 60, readiness 1, neutral build: 900 DPS and 26000 EHP.
					const Player Stats{Power * Gear * Build * ReferenceDpsPerPower, Power * Gear * (26000. / 600.) / Build, Gear};
					const bool Map = Context == "map";
					const int Size = Map ? 1 : Party;
					const Player Reference = !Map ? Stats : MobPower ? PowerReference(FixedPower, std::max(1, FixedPower / 40)) :
						Player{MobLevelPower * ReferenceDpsPerPower, MobLevelPower * (26000. / 600.), 1.};
					const Fight F = Model(Reference, Context, Profile, Scale, Size, Tier, Depth, Number, Curve, Boss,
						Map ? FixedPower : AdaptivePower);
					const double Adds = Boss ? 1. : Number("ctx.adds." + Context, 1);
					const double KillTime = F.Hp * Adds / (Stats.Dps * Size);
					const double Damage = F.Damage;
					const double DeathTime = Stats.Ehp / (Damage * Adds);
					const double Hour = F.Gold * Adds * 3600 / KillTime;
					const double Target = Curve("targets.gold_per_hour_curve", Level, 1);
					const double Ttk = Boss && !Map ? BossFightSeconds * 1.2 : Number("ctx.ttk." + Context, 1) * (Map ? 1. : FightPace);
					const double Ttd = Boss && !Map ? BossSurvivalSeconds / .90 : Number("ctx.ttd." + Context, 1) * FightPace;
					const double Limit = Number("targets.tolerance", 35) / 100;
					Rows.push_back({{"level", Level}, {"gear", Gear}, {"context", Context}, {"build", Build},
						{"hp", F.Hp}, {"dps", Damage}, {"threat", F.Threat}, {"gold", F.Gold},
						{"gold_per_hour", Hour}, {"target", Target}, {"deviation", Hour / Target - 1},
						{"ttk", KillTime}, {"ttd", DeathTime}, {"manual_override", Scale != 100 || (!Map && AdaptivePower != NeutralMobPower)},
						{"outside", std::abs(KillTime / Ttk - 1) > Limit || std::abs(DeathTime / Ttd - 1) > Limit}});
				}
			}
	}
	if(Rows.empty())
		throw std::invalid_argument("Invalid level or context");
	return Rows;
}
}
