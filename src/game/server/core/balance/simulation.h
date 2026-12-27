#pragma once
#include "mob_scaling.h"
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
	if(Scale < 1 || Scale > 1000 || Party < 1 || Party > 64 || Tier < 1 || Tier > 3 || Depth < 0 || Depth > 100 ||
		Number("mobs.profiles." + Profile + ".0", 0) <= 0)
		throw std::invalid_argument("Invalid profile, scale, party, tier or depth");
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
		for(double Gear : {0.75, 1., 1.3})
			for(const std::string Context : {"map", "scenario", "dungeon", "quest"})
			{
				if(Request.contains("context") && Request.at("context") != Context)
					continue;
				for(double Build : {0.7, 0.9, 1., 1.3})
				{
					// Level 60, readiness 1, neutral build: 900 DPS and 26000 EHP.
					const Player Stats{Power * Gear * Build * 1.5, Power * Gear * (26000. / 600.) / Build, Gear};
					const Fight F = Model(Stats, Context, Profile, Scale, Party, Tier, Depth, Number, Curve);
					const double Hour = F.Gold * Number("ctx.adds." + Context, 1) * 3600 / F.Ttk;
					const double Target = Curve("targets.gold_per_hour_curve", Level, 1);
					const double Ttk = Number("ctx.ttk." + Context, 1);
					const double Ttd = Number("ctx.ttd." + Context, 1);
					const double Limit = Number("targets.tolerance", 35) / 100;
					Rows.push_back({{"level", Level}, {"gear", Gear}, {"context", Context}, {"build", Build},
						{"hp", F.Hp}, {"dps", F.Damage}, {"threat", F.Threat}, {"gold", F.Gold},
						{"gold_per_hour", Hour}, {"target", Target}, {"deviation", Hour / Target - 1},
						{"ttk", F.Ttk}, {"ttd", F.Ttd}, {"manual_override", Scale != 100},
						{"outside", std::abs(F.Ttk / Ttk - 1) > Limit || std::abs(F.Ttd / Ttd - 1) > Limit}});
				}
			}
	}
	if(Rows.empty())
		throw std::invalid_argument("Invalid level or context");
	return Rows;
}
}
