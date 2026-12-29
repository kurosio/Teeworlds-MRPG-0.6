// Test oracle for comparing Editor Studio previews with the game model.
#include <game/server/core/balance/simulation.h>
#include <game/server/core/tools/effect_manager.h>
#include <iostream>

int main(int argc, char **argv)
{
	using namespace MobScaling;
	if(argc == 2 && std::string(argv[1]) == "--check-damage-budget")
	{
		CEffectManager Effects;
		Effects.Add(EFFECT_NAME_FIRE, 2, 100.f, true);
		Effects.PostTick();
		if(!Effects.IsFromMob(EFFECT_NAME_FIRE) || Effects.IsFromMob(EFFECT_NAME_POISON))
			return 1;
		Effects.Add(EFFECT_NAME_FIRE, 3);
		Effects.Add(EFFECT_NAME_POISON, 1, 100.f, true);
		Effects.PostTick();
		if(!Effects.IsActive(EFFECT_NAME_FIRE) || Effects.IsFromMob(EFFECT_NAME_FIRE) || Effects.IsFromMob(EFFECT_NAME_POISON))
			return 1;
		if(CriticalBonus(100, 1000000, false) != 25 || CriticalBonus(100, 5, false) != 5 || CriticalBonus(100, 1000000, true))
			return 1;
		for(const int Health : {10, 11, 99, 5000, 100000000})
		{
			for(const bool Boss : {false, true})
			{
				DamageBudget Budget;
				int64_t Damage = 0;
				const int MaxBurst = std::max(1, static_cast<int>(Health * (Boss ? .04 : .03)));
				for(int Tick = 0; Tick < 1750; ++Tick)
				{
					const int Hit = Budget.Consume(100000000, Health, Tick, 50, Boss);
					if(Hit < 0 || Hit > MaxBurst || Budget.Consume(100000000, Health, Tick, 50, Boss) != 0)
						return 1;
					Damage += Hit;
					if(Damage > MaxBurst + static_cast<int64_t>(Health * .03 * Tick / 50 + 1e-6) + 1)
						return 1;
					if(Tick < 1500 && Damage >= Health)
						return 1;
				}
				if(Damage < Health)
					return 1;
			}
		}
		return 0;
	}
	try
	{
		Json Input;
		std::cin >> Input;
		const auto &Settings = Input.at("settings");
		const auto Read = [&](const std::string &Name, double Default) {
			auto End = Name.find('.', Name.find('.') + 1);
			const auto *Value = &Settings.at(Name.substr(0, End));
			while(End != std::string::npos)
			{
				const size_t Start = End + 1;
				End = Name.find('.', Start);
				const auto Cell = Name.substr(Start, End - Start);
				if(Value->is_array())
					Value = &Value->at(std::stoul(Cell));
				else if(Value->contains(Cell))
					Value = &Value->at(Cell);
				else
					return Default;
			}
			return Value->get<double>();
		};
		const auto Curve = [&](const std::string &Name, int Level, double) {
			const auto &Points = Settings.at(Name);
			const auto *Prev = &Points.at(0);
			for(const auto &Point : Points)
			{
				if(Level <= Point[0].get<int>())
				{
					if(Prev == &Point)
						return Point[1].get<double>();
					return std::lerp(Prev->at(1).get<double>(), Point[1].get<double>(),
						(Level - Prev->at(0).get<double>()) / (Point[0].get<double>() - Prev->at(0).get<double>()));
				}
				Prev = &Point;
			}
			return Prev->at(1).get<double>();
		};
		std::cout << Simulate(Read, Curve, Input.at("request")).dump();
	}
	catch(const std::exception &Error)
	{
		std::cerr << Error.what() << '\n';
		return 1;
	}
}
