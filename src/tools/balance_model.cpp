#include <teeother/tools/nlohmann_json.h>

#include <game/server/core/balance/balance_math.h>
#include <game/server/multipliers.h>

#include <cmath>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>

#ifndef MRPG_BALANCE_SOURCE_REVISION
#define MRPG_BALANCE_SOURCE_REVISION "unknown"
#endif

namespace
{
	using json = nlohmann::json;

	double NumberOr(const json& Object, const char* Key, double Fallback = 0.0)
	{
		const auto It = Object.find(Key);
		if(It == Object.end() || It->is_null())
			return Fallback;
		if(!It->is_number())
			throw std::runtime_error(std::string("Expected numeric field: ") + Key);
		const double Value = It->get<double>();
		if(!std::isfinite(Value))
			throw std::runtime_error(std::string("Non-finite numeric field: ") + Key);
		return Value;
	}

	int IntOr(const json& Object, const char* Key, int Fallback = 0)
	{
		const double Value = NumberOr(Object, Key, static_cast<double>(Fallback));
		if(Value < static_cast<double>(std::numeric_limits<int>::min()) ||
			Value > static_cast<double>(std::numeric_limits<int>::max()))
			throw std::runtime_error(std::string("Integer field out of range: ") + Key);
		return static_cast<int>(Value);
	}

	std::string IdOr(const json& Object, const char* Key, std::string Fallback)
	{
		const auto It = Object.find(Key);
		if(It == Object.end() || It->is_null())
			return Fallback;
		if(It->is_string())
			return It->get<std::string>();
		if(It->is_number_integer())
			return std::to_string(It->get<int64_t>());
		throw std::runtime_error(std::string("Expected string or integer identifier: ") + Key);
	}

	void ApplyBonus(int Percent, int& Value)
	{
		CMultiplierManager::ApplyPercent(static_cast<float>(Percent), &Value);
	}

	void ApplyBonus(double Percent, int& Value)
	{
		if(Percent < -100000.0 || Percent > 100000.0)
			throw std::runtime_error("Bonus percentage is outside the supported range.");
		CMultiplierManager::ApplyPercent(static_cast<float>(Percent), &Value);
	}

	json SimulateMobRewards(const json& Input)
	{
		const int MobLevel = IntOr(Input, "mob_level", 1);
		const int MobPower = IntOr(Input, "mob_power", 1);
		const int PlayerLevel = IntOr(Input, "player_level", 1);
		if(MobLevel < 1 || PlayerLevel < 1 || MobPower < 1)
			throw std::runtime_error("Mob/player levels and mob power must be positive.");

		const double ExperienceBonus = NumberOr(Input, "experience_bonus_pct");
		const double GoldBonus = NumberOr(Input, "gold_bonus_pct");
		const double MobDropBonus = NumberOr(Input, "mob_drop_bonus_pct");
		const double LuckyDropItem = NumberOr(Input, "lucky_drop_item_pct");
		const double GuildDropChance = NumberOr(Input, "guild_drop_chance_bonus_pct");

		const int BaseExperience = static_cast<int>(calculate_exp_gain(PlayerLevel, MobLevel));
		int Experience = BaseExperience;
		ApplyBonus(ExperienceBonus, Experience);
		const int ExperiencePickup = maximum(BaseExperience / 3, 1);

		const int BaseGold = BalanceMath::CalculateMobGoldGain(MobPower, MobLevel);
		int Gold = BaseGold;
		ApplyBonus(GoldBonus, Gold);

		const int BaseMaterial = static_cast<int>(calculate_loot_gain(MobLevel, 10));
		int Material = BaseMaterial;
		ApplyBonus(MobDropBonus, Material);

		json Drops = json::array();
		const auto DropIt = Input.find("drops");
		if(DropIt != Input.end())
		{
			if(!DropIt->is_array())
				throw std::runtime_error("mob.drops must be an array.");
			for(const auto& Drop : *DropIt)
			{
				if(!Drop.is_object())
					throw std::runtime_error("Each mob drop must be an object.");
				const int ItemID = IntOr(Drop, "item_id", 0);
				const int BaseQuantity = IntOr(Drop, "base_quantity", 0);
				const double BaseChance = NumberOr(Drop, "base_chance", 0.0);
				if(ItemID <= 0 || BaseQuantity <= 0 || BaseChance < 0.0 || BaseChance > 100000.0)
					throw std::runtime_error("Mob drop requires item_id > 0, base_quantity > 0, and base_chance in [0,100].");
				int Quantity = BaseQuantity;
				ApplyBonus(MobDropBonus, Quantity);
				const float FinalChance = BalanceMath::CalculateMobDropChance(
					static_cast<float>(BaseChance),
					static_cast<float>(LuckyDropItem),
					static_cast<float>(GuildDropChance));
				Drops.push_back({
					{"item_id", ItemID},
					{"base_chance_pct", BaseChance},
					{"final_chance_pct", FinalChance},
					{"base_quantity", BaseQuantity},
					{"quantity_after_mob_bonus", Quantity},
					{"expected_quantity_per_kill", static_cast<double>(Quantity) * static_cast<double>(FinalChance) / 100.0}
				});
			}
		}

		return {
			{"id", IdOr(Input, "id", "unnamed")},
			{"mob_level", MobLevel},
			{"mob_power", MobPower},
			{"player_level", PlayerLevel},
			{"rewards", {
				{"experience", {{"base", BaseExperience}, {"after_bonus", Experience}}},
				{"experience_pickup_before_bonus", ExperiencePickup},
				{"gold", {{"base", BaseGold}, {"after_bonus", Gold}}},
				{"material", {{"base", BaseMaterial}, {"after_bonus", Material}}},
				{"drops", Drops}
			}}
		};
	}

	json SimulateScenarioPower(const json& Input)
	{
		const int BasePower = IntOr(Input, "base_power", 1);
		if(BasePower < 1)
			throw std::runtime_error("scenario base_power must be positive.");
		const bool IsGroup = Input.value("is_group", false);
		const auto It = Input.find("player_stat_budgets");
		if(It == Input.end() || !It->is_array())
			throw std::runtime_error("scenario_mob_power.player_stat_budgets must be an array.");

		std::vector<int64_t> Budgets;
		Budgets.reserve(It->size());
		for(const auto& Value : *It)
		{
			if(!Value.is_number_integer() && !Value.is_number_unsigned())
				throw std::runtime_error("Each player_stat_budgets entry must be an integer.");
			Budgets.push_back(Value.get<int64_t>());
		}

		const int ScaledPower = BalanceMath::CalculateScenarioMobPower(Budgets, BasePower, IsGroup);
		return {
			{"id", IdOr(Input, "id", "unnamed")},
			{"base_power", BasePower},
			{"scaled_power", ScaledPower},
			{"is_group", IsGroup},
			{"player_count", Budgets.size()},
			{"player_stat_budgets", Budgets},
			{"confidence", "verified_formula_with_supplied_stat_budgets"}
		};
	}

	json SimulateScenarioMobRewards(const json& Input)
	{
		const int BasePower = IntOr(Input, "base_power", 1);
		if(BasePower < 1)
			throw std::runtime_error("scenario mob base_power must be positive.");

		const bool IsGroup = Input.value("is_group", false);
		const auto BudgetIt = Input.find("player_stat_budgets");
		if(BudgetIt == Input.end() || !BudgetIt->is_array())
			throw std::runtime_error("scenario mob player_stat_budgets must be an array.");

		std::vector<int64_t> Budgets;
		Budgets.reserve(BudgetIt->size());
		for(const auto& Value : *BudgetIt)
		{
			if(!Value.is_number_integer() && !Value.is_number_unsigned())
				throw std::runtime_error("Each scenario player stat budget must be an integer.");
			const int64_t Budget = Value.get<int64_t>();
			if(Budget < 0)
				throw std::runtime_error("Scenario player stat budgets cannot be negative.");
			Budgets.push_back(Budget);
		}

		const int ScaledPower = BalanceMath::CalculateScenarioMobPower(Budgets, BasePower, IsGroup);
		json RewardInput = Input;
		RewardInput["mob_power"] = ScaledPower;
		auto Result = SimulateMobRewards(RewardInput);
		Result["base_power"] = BasePower;
		Result["scaled_power"] = ScaledPower;
		Result["is_group"] = IsGroup;
		Result["player_count"] = Budgets.size();
		const int SpawnCount = std::clamp(IntOr(Input, "spawn_count", 1), 1, 100000);
		Result["spawn_count"] = SpawnCount;
		Result["respawn_enabled"] = Input.value("respawn_enabled", false);
		Result["source_owner"] = IdOr(Input, "source_owner", "unknown");
		Result["power_scaling_assumption"] = Budgets.empty()
			? "no raw player stat budgets supplied; base power used without player scaling"
			: "raw player stat budgets supplied per participant";
		Result["rewards_per_spawn_wave_per_participant"] = {
			{"experience", static_cast<int64_t>(Result["rewards"]["experience"]["after_bonus"].get<int>()) * SpawnCount},
			{"gold", static_cast<int64_t>(Result["rewards"]["gold"]["after_bonus"].get<int>()) * SpawnCount},
			{"material", static_cast<int64_t>(Result["rewards"]["material"]["after_bonus"].get<int>()) * SpawnCount}
		};
		for(auto& Drop : Result["rewards"]["drops"])
		{
			Drop["expected_quantity_per_spawn_wave"] =
				Drop["expected_quantity_per_kill"].get<double>() * SpawnCount;
		}
		Result["confidence"] = "verified_scenario_power_and_mob_reward_formulas; player_budget_and_profile_values_are_supplied_inputs";
		return Result;
	}

	json SimulateProgression(const json& Input)
	{
		const int StartLevel = IntOr(Input, "current_level", 1);
		const int TargetLevel = IntOr(Input, "target_level", StartLevel);
		const int MobLevel = IntOr(Input, "mob_level", StartLevel);
		uint64_t CurrentExperience = static_cast<uint64_t>(std::max(0, IntOr(Input, "current_exp", 0)));
		const double ExperienceBonus = NumberOr(Input, "experience_bonus_pct");
		const double KillsPerHour = NumberOr(Input, "kills_per_hour", 0.0);

		if(StartLevel < 1 || TargetLevel < StartLevel || TargetLevel - StartLevel > 10000 || MobLevel < 1)
			throw std::runtime_error("Invalid progression range or mob level.");
		if(KillsPerHour < 0.0 || KillsPerHour > 1000000.0)
			throw std::runtime_error("kills_per_hour must be between 0 and 1,000,000.");

		int Level = StartLevel;
		uint64_t TotalKills = 0;
		json Steps = json::array();
		int Guard = 0;
		while(Level < TargetLevel && Guard++ < 10001)
		{
			const uint64_t NeedForLevel = computeExperience(static_cast<unsigned>(Level));
			if(CurrentExperience > NeedForLevel)
				CurrentExperience = NeedForLevel;
			const uint64_t Remaining = NeedForLevel > CurrentExperience ? NeedForLevel - CurrentExperience : 0;

			int ExperiencePerKill = static_cast<int>(calculate_exp_gain(Level, MobLevel));
			ApplyBonus(ExperienceBonus, ExperiencePerKill);
			if(ExperiencePerKill <= 0)
				throw std::runtime_error("Calculated experience per kill is not positive.");

			const uint64_t Kills = Remaining == 0 ? 0 : (Remaining + static_cast<uint64_t>(ExperiencePerKill) - 1) / static_cast<uint64_t>(ExperiencePerKill);
			const uint64_t Earned = Kills * static_cast<uint64_t>(ExperiencePerKill);
			CurrentExperience = Earned >= Remaining ? Earned - Remaining : 0;
			TotalKills += Kills;
			Steps.push_back({
				{"level", Level},
				{"experience_required", NeedForLevel},
				{"experience_already_earned", NeedForLevel - Remaining},
				{"experience_per_kill", ExperiencePerKill},
				{"kills_to_next_level", Kills},
				{"overflow_experience", CurrentExperience}
			});
			++Level;
		}
		if(Level != TargetLevel)
			throw std::runtime_error("Progression simulation exceeded its safety iteration limit.");

		json Result = {
			{"id", IdOr(Input, "id", "unnamed")},
			{"current_level", StartLevel},
			{"target_level", TargetLevel},
			{"mob_level", MobLevel},
			{"total_kills", TotalKills},
			{"levels", Steps},
			{"confidence", "verified_xp_formula; kill_rate_is_user_supplied_assumption"}
		};
		if(KillsPerHour > 0.0)
			Result["estimated_hours"] = static_cast<double>(TotalKills) / KillsPerHour;
		return Result;
	}
}

int main()
{
	try
	{
		const std::string Raw((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
		if(Raw.empty())
			throw std::runtime_error("Expected a JSON document on stdin.");
		const auto Input = nlohmann::json::parse(Raw);
		if(!Input.is_object() || Input.value("schema_version", 1) != 1)
			throw std::runtime_error("Input must be an object with schema_version=1.");

		json Output = {
			{"ok", true},
			{"model_version", 1},
			{"server_source_revision", MRPG_BALANCE_SOURCE_REVISION},
			{"formula_sources", {
				"src/base/math.h::computeExperience",
				"src/base/math.h::calculate_exp_gain",
				"src/base/math.h::calculate_loot_gain",
				"src/game/server/core/balance/balance.cpp::Balance::CalculateScenarioMobPower",
				"src/game/server/entities/ai_core/mob_ai.cpp::CMobAI::OnRewardPlayer",
				"src/game/server/multipliers.h::CMultiplierManager::ApplyPercent"
			}}
		};

		if(const auto It = Input.find("mobs"); It != Input.end())
		{
			if(!It->is_array())
				throw std::runtime_error("mobs must be an array.");
			Output["mob_rewards"] = json::array();
			for(const auto& Mob : *It)
				Output["mob_rewards"].push_back(SimulateMobRewards(Mob));
		}

		if(const auto It = Input.find("scenario_mob_power"); It != Input.end())
		{
			if(!It->is_array())
				throw std::runtime_error("scenario_mob_power must be an array.");
			Output["scenario_mob_power"] = json::array();
			for(const auto& Scenario : *It)
				Output["scenario_mob_power"].push_back(SimulateScenarioPower(Scenario));
		}

		if(const auto It = Input.find("scenario_mobs"); It != Input.end())
		{
			if(!It->is_array())
				throw std::runtime_error("scenario_mobs must be an array.");
			Output["scenario_mob_rewards"] = json::array();
			for(const auto& ScenarioMob : *It)
				Output["scenario_mob_rewards"].push_back(SimulateScenarioMobRewards(ScenarioMob));
		}

		if(const auto It = Input.find("experience_targets"); It != Input.end())
		{
			if(!It->is_array())
				throw std::runtime_error("experience_targets must be an array.");
			Output["experience_targets"] = json::array();
			for(const auto& Target : *It)
				Output["experience_targets"].push_back(SimulateProgression(Target));
		}

		std::cout << Output.dump(2) << '\n';
		return 0;
	}
	catch(const std::exception& Error)
	{
		std::cerr << nlohmann::json({
			{"ok", false},
			{"error", Error.what()}
		}).dump() << '\n';
		return 2;
	}
}
