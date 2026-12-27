// Offline adapter for Editor Studio. Reads one bounded batch from stdin.
#include <game/server/core/balance/simulation.h>
#include <iostream>

int main()
{
	using namespace MobScaling;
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
