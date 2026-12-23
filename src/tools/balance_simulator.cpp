#include <base/balance_math.h>
#include <teeother/tools/nlohmann_json.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using json = nlohmann::json;

namespace
{
constexpr const char* INPUT_SCHEMA = "mrpg.balance.snapshot.v1";
constexpr const char* REPORT_SCHEMA = "mrpg.balance.report.v1";
constexpr size_t MAX_INPUT_BYTES = 16 * 1024 * 1024;
constexpr size_t MAX_ROWS_PER_RESOURCE = 100000;

int Int(const json& Object, const char* Key, int Default = 0)
{
	if(!Object.is_object())
		return Default;
	const auto It = Object.find(Key);
	if(It == Object.end() || It->is_null() || !It->is_number())
		return Default;
	const auto Value = It->get<double>();
	if(!std::isfinite(Value) || Value < static_cast<double>(std::numeric_limits<int>::min()) || Value > static_cast<double>(std::numeric_limits<int>::max()))
		return Default;
	return static_cast<int>(Value);
}

double Number(const json& Object, const char* Key, double Default = 0.0)
{
	if(!Object.is_object())
		return Default;
	const auto It = Object.find(Key);
	if(It == Object.end() || It->is_null() || !It->is_number())
		return Default;
	const double Value = It->get<double>();
	return std::isfinite(Value) ? Value : Default;
}

std::string String(const json& Object, const char* Key, std::string Default = {})
{
	if(!Object.is_object())
		return Default;
	const auto It = Object.find(Key);
	return It != Object.end() && It->is_string() ? It->get<std::string>() : Default;
}

bool Bool(const json& Object, const char* Key, bool Default = false)
{
	if(!Object.is_object())
		return Default;
	const auto It = Object.find(Key);
	if(It == Object.end() || It->is_null())
		return Default;
	if(It->is_boolean())
		return It->get<bool>();
	if(It->is_number())
		return It->get<double>() != 0.0;
	return Default;
}

const json& Array(const json& Object, const char* Key)
{
	static const json Empty = json::array();
	if(!Object.is_object())
		return Empty;
	const auto It = Object.find(Key);
	return It != Object.end() && It->is_array() ? *It : Empty;
}

json Error(std::string Code, std::string Message, std::string Path = {})
{
	json Result = {{"code", std::move(Code)}, {"message", std::move(Message)}};
	if(!Path.empty())
		Result["path"] = std::move(Path);
	return Result;
}

void CheckArraySize(const json& Snapshot, const char* Key, json& Errors)
{
	const auto& Values = Array(Snapshot, Key);
	if(Values.size() > MAX_ROWS_PER_RESOURCE)
		Errors.push_back(Error("resource_limit", std::string(Key) + " exceeds the simulator row limit.", Key));
}

template<typename T>
T ApplyBonus(T Value, float Percent)
{
	return Value + mrpg::balance::apply_bonus_percent(Value, Percent);
}

double ExpectedBonusAdjustedAmount(int Amount, float Percent)
{
	return static_cast<double>(ApplyBonus(Amount, Percent));
}

bool HasItemSource(const std::map<int, std::vector<std::string>>& Sources, int ItemID)
{
	const auto It = Sources.find(ItemID);
	return It != Sources.end() && !It->second.empty();
}

json MakeCohort(const json& Source)
{
	json C = Source.is_object() ? Source : json::object();
	C["id"] = String(C, "id", "cohort");
	C["level"] = std::max(1, Int(C, "level", 1));
	C["assumed"] = Bool(C, "assumed", true);
	if(!C.contains("bonuses") || !C["bonuses"].is_object())
		C["bonuses"] = json::object();
	if(!C.contains("profession_levels") || !C["profession_levels"].is_object())
		C["profession_levels"] = json::object();
	if(!C.contains("attributes") || !C["attributes"].is_object())
		C["attributes"] = json::object();
	return C;
}

float CohortBonus(const json& C, const char* Key)
{
	return static_cast<float>(Number(C.value("bonuses", json::object()), Key, 0.0));
}

json BuildMobAttributes(const json& Snapshot, const json& Mob)
{
	const int Power = std::max(0, Int(Mob, "power"));
	const bool Boss = Bool(Mob, "boss");
	const int EquipmentFallback = 0;
	const json Equipment = Mob.value("equipment_attributes", json::object());
	json Result = json::object();
	const double BossDivider = Number(Snapshot.value("config", json::object()), "boss_downscale_divider", 30.0);
	for(const auto& Def : Array(Snapshot, "attribute_definitions"))
	{
		const std::string Name = String(Def, "name");
		const std::string Group = String(Def, "group");
		if(Name.empty())
			continue;
		const int ID = Int(Def, "id", -1);
		const std::string IDKey = std::to_string(ID);
		const int EquipValue = Int(Equipment, Name.c_str(), Int(Equipment, IDKey.c_str(), EquipmentFallback));
		float GroupPercent = 100.0f;
		if(Group == "DamageType")
			GroupPercent = 2.5f;
		else if(Group == "Dps")
			GroupPercent = 10.0f;
		else if(Group == "Healer")
			GroupPercent = 20.0f;
		Result[Name] = mrpg::balance::calculate_bot_attribute(EquipValue, Power, GroupPercent, Boss, Name == "HP", static_cast<float>(BossDivider));
	}
	return Result;
}

json BuildSources(const json& Snapshot)
{
	std::map<int, std::vector<std::string>> Sources;
	for(const auto& Mob : Array(Snapshot, "mobs"))
	{
		const std::string Label = "mob:" + std::to_string(Int(Mob, "id"));
		for(const auto& Drop : Array(Mob, "drops"))
		{
			const int ItemID = Int(Drop, "item_id");
			if(ItemID > 0 && Number(Drop, "chance_pct") > 0.0)
				Sources[ItemID].push_back(Label);
		}
	}
	for(const auto& Node : Array(Snapshot, "nodes"))
	{
		const std::string Label = "node:" + std::to_string(Int(Node, "id"));
		for(const auto& Entry : Array(Node, "items"))
		{
			const int ItemID = Int(Entry, "item_id");
			if(ItemID > 0 && Number(Entry, "weight") > 0.0)
				Sources[ItemID].push_back(Label);
		}
	}
	for(const auto& Reward : Array(Snapshot, "quest_bot_rewards"))
	{
		const int ItemID = Int(Reward, "item_id");
		const int Amount = Int(Reward, "amount");
		const int QuestID = Int(Reward, "quest_id", 0);
		const int Step = Int(Reward, "step", 0);
		if(ItemID > 0 && Amount > 0)
			Sources[ItemID].push_back("quest_bot_reward:" + std::to_string(QuestID) + ":" + std::to_string(Step));
	}
	for(const auto& Quest : Array(Snapshot, "quests"))
	{
		const std::string Label = "quest:" + std::to_string(Int(Quest, "id"));
		for(const auto& Entry : Array(Quest, "rewards"))
		{
			const int ItemID = Int(Entry, "item_id");
			if(ItemID > 0 && Int(Entry, "amount") > 0)
				Sources[ItemID].push_back(Label);
		}
		const int RewardItemID = Int(Quest, "reward_item_id");
		if(RewardItemID > 0 && Int(Quest, "reward_item_amount") > 0)
			Sources[RewardItemID].push_back(Label);
	}
	for(const auto& Item : Array(Snapshot, "items"))
	{
		const int BoxItemID = Int(Item, "id");
		const json Data = Item.value("data", json::object());
		for(const auto& Entry : Array(Data, "random_box"))
		{
			const int ItemID = Int(Entry, "item_id");
			if(BoxItemID > 0 && ItemID > 0 && Number(Entry, "chance", 100.0) > 0.0)
				Sources[ItemID].push_back("random_box:" + std::to_string(BoxItemID));
		}
		for(const auto& Entry : Array(Data, "box"))
		{
			const int ItemID = Int(Entry, "item_id");
			if(BoxItemID > 0 && ItemID > 0 && Int(Entry, "value", 1) > 0)
				Sources[ItemID].push_back("box:" + std::to_string(BoxItemID));
		}
		const json UseScenario = Data.value("use_scenario", json::object());
		for(const auto& Entry : Array(UseScenario, "rewards"))
		{
			const int ItemID = Int(Entry, "item_id");
			if(BoxItemID > 0 && ItemID > 0 && Int(Entry, "value", 0) > 0 && Number(Entry, "chance", 100.0) > 0.0)
				Sources[ItemID].push_back("item_scenario:" + std::to_string(BoxItemID));
		}
	}
	for(const auto& Recipe : Array(Snapshot, "recipes"))
	{
		const int ItemID = Int(Recipe, "item_id");
		if(ItemID > 0 && Int(Recipe, "item_amount") > 0)
			Sources[ItemID].push_back("recipe:" + std::to_string(Int(Recipe, "id")));
	}
	for(const auto& Shop : Array(Snapshot, "shops"))
	{
		const std::string Label = "shop:" + std::to_string(Int(Shop, "id"));
		const bool SellsToPlayer = Bool(Shop, "sells_to_player");
		for(const auto& Entry : Array(Shop, "trades"))
		{
			const int ItemID = Int(Entry, "item_id");
			if(SellsToPlayer && ItemID > 0 && Int(Entry, "amount", 1) > 0)
				Sources[ItemID].push_back(Label);
		}
		// Backward-compatible normalized source records.
		for(const auto& Entry : Array(Shop, "outputs"))
		{
			const int ItemID = Int(Entry, "item_id");
			if(ItemID > 0 && Int(Entry, "amount", 1) > 0)
				Sources[ItemID].push_back(Label);
		}
	}
	return Sources.empty() ? json::object() : [&]()
	{
		json Out = json::object();
		for(const auto& [ItemID, Labels] : Sources)
			Out[std::to_string(ItemID)] = Labels;
		return Out;
	}();
}

json AnalyzeRecipeGraph(const json& Snapshot, const std::map<int, std::vector<std::string>>& Sources)
{
	json Issues = json::array();
	std::map<int, std::vector<int>> Edges;
	std::map<int, std::vector<int>> Outputs;
	for(const auto& Recipe : Array(Snapshot, "recipes"))
	{
		const int RecipeID = Int(Recipe, "id");
		const int OutputID = Int(Recipe, "item_id");
		const int OutputAmount = Int(Recipe, "item_amount");
		if(OutputID <= 0 || OutputAmount <= 0)
		{
			Issues.push_back(Error("invalid_recipe_output", "Recipe output item and amount must be positive.", "recipes/" + std::to_string(RecipeID)));
			continue;
		}
		Outputs[OutputID].push_back(RecipeID);
		for(const auto& Ingredient : Array(Recipe, "required_items"))
		{
			const int IngredientID = Int(Ingredient, "item_id");
			const int Amount = Int(Ingredient, "amount");
			if(IngredientID <= 0 || Amount <= 0)
			{
				Issues.push_back(Error("invalid_recipe_ingredient", "Recipe ingredient item and amount must be positive.", "recipes/" + std::to_string(RecipeID)));
				continue;
			}
			Edges[OutputID].push_back(IngredientID);
		}
	}

	std::map<int, int> State;
	std::vector<int> Stack;
	std::set<std::string> Cycles;
	bool DepthLimitHit = false;
	std::function<void(int)> Visit = [&](int ItemID)
	{
		if(State[ItemID] == 2)
			return;
		if(State[ItemID] == 1)
		{
			std::string Cycle;
			const auto It = std::find(Stack.begin(), Stack.end(), ItemID);
			for(auto Cursor = It; Cursor != Stack.end(); ++Cursor)
				Cycle += (Cycle.empty() ? "" : " -> ") + std::to_string(*Cursor);
			Cycle += " -> " + std::to_string(ItemID);
			Cycles.insert(Cycle);
			return;
		}
		if(Stack.size() >= 2048)
		{
			DepthLimitHit = true;
			return;
		}
		State[ItemID] = 1;
		Stack.push_back(ItemID);
		for(const int IngredientID : Edges[ItemID])
			Visit(IngredientID);
		Stack.pop_back();
		State[ItemID] = 2;
	};
	for(const auto& [OutputID, _] : Edges)
		Visit(OutputID);

	for(const auto& Cycle : Cycles)
		Issues.push_back(Error("recipe_cycle", "Craft dependency cycle: " + Cycle, "recipes"));
	if(DepthLimitHit)
		Issues.push_back(Error("recipe_graph_depth_limit", "Recipe dependency depth exceeds the 2,048-level safety limit; deeper paths were not traversed.", "recipes"));

	for(const auto& [OutputID, Ingredients] : Edges)
	{
		for(const int IngredientID : Ingredients)
		{
			const bool HasDirectSource = HasItemSource(Sources, IngredientID);
			const bool IsCrafted = Outputs.contains(IngredientID);
			if(!HasDirectSource && !IsCrafted)
				Issues.push_back(Error("unreachable_recipe_ingredient", "Ingredient " + std::to_string(IngredientID) + " has no modeled source or producing recipe.", "recipes/" + std::to_string(OutputID)));
		}
	}
	return Issues;
}

json AnalyzeTradeEconomy(const json& Snapshot)
{
	json Report = {
		{"offers", json::array()},
		{"same_currency_spreads", json::array()},
		{"status", "same_currency_offer_spread_only"},
		{"limitations", json::array({
			"Only explicit normalized warehouse trade rows are analyzed; item acquisition prices are not converted across currencies.",
			"World access, travel time, stock depletion, demand, player inventory constraints and storage/product gates can affect real profitability."
		})}
	};
	std::map<std::pair<int, int>, std::vector<json>> Comparable;
	for(const auto& Shop : Array(Snapshot, "shops"))
	{
		const int ShopID = Int(Shop, "id");
		const int CurrencyID = Int(Shop, "currency_item_id");
		const bool SellsToPlayer = Bool(Shop, "sells_to_player");
		const bool BuysFromPlayer = Bool(Shop, "buys_from_player");
		const bool StorageEnabled = Bool(Shop, "storage_enabled");
		for(const auto& Trade : Array(Shop, "trades"))
		{
			const int ItemID = Int(Trade, "item_id");
			const int Amount = Int(Trade, "amount");
			const int Price = Int(Trade, "price");
			if(ItemID <= 0 || CurrencyID <= 0 || Amount <= 0 || Price <= 0)
				continue;
			const double UnitPrice = static_cast<double>(Price) / Amount;
			const bool ProductsKnown = Trade.contains("products_cost") && Trade["products_cost"].is_number() && Int(Trade, "products_cost") >= 0;
			const bool HasStorageGate = StorageEnabled;
			json Offer = {
				{"warehouse_id", ShopID},
				{"warehouse_name", String(Shop, "name")},
				{"item_id", ItemID},
				{"amount_per_trade", Amount},
				{"price_per_trade", Price},
				{"currency_item_id", CurrencyID},
				{"unit_price", UnitPrice},
				{"sells_to_player", SellsToPlayer},
				{"buys_from_player", BuysFromPlayer},
				{"storage_gate", HasStorageGate},
				{"products_cost", ProductsKnown ? json(Int(Trade, "products_cost")) : json(nullptr)},
				{"products_gate_fully_modeled", !HasStorageGate || ProductsKnown}
			};
			Report["offers"].push_back(Offer);
			Comparable[{ItemID, CurrencyID}].push_back(std::move(Offer));
		}
	}

	for(const auto& [Key, Offers] : Comparable)
	{
		const int ItemID = Key.first;
		const int CurrencyID = Key.second;
		std::vector<json> PlayerBuys;
		std::vector<json> PlayerSells;
		for(const auto& Offer : Offers)
		{
			if(!Bool(Offer, "products_gate_fully_modeled"))
				continue;
			if(Bool(Offer, "sells_to_player"))
				PlayerBuys.push_back(Offer);
			if(Bool(Offer, "buys_from_player"))
				PlayerSells.push_back(Offer);
		}
		if(PlayerBuys.empty() || PlayerSells.empty())
			continue;

		const auto CheapestBuy = std::min_element(PlayerBuys.begin(), PlayerBuys.end(), [](const json& A, const json& B)
		{
			return Number(A, "unit_price") < Number(B, "unit_price");
		});
		const auto BestSell = std::max_element(PlayerSells.begin(), PlayerSells.end(), [](const json& A, const json& B)
		{
			return Number(A, "unit_price") < Number(B, "unit_price");
		});
		const double BuyUnitPrice = Number(*CheapestBuy, "unit_price");
		const double SellUnitPrice = Number(*BestSell, "unit_price");
		const double Spread = SellUnitPrice - BuyUnitPrice;
		Report["same_currency_spreads"].push_back({
			{"item_id", ItemID},
			{"currency_item_id", CurrencyID},
			{"cheapest_player_buy_offer", *CheapestBuy},
			{"best_player_sell_offer", *BestSell},
			{"gross_spread_per_item", Spread},
			{"positive_spread", Spread > 0.0},
			{"arbitrage_candidate", Spread > 0.0},
			{"status", Spread > 0.0 ? "candidate_requires_runtime_review" : "no_positive_spread"}
		});
	}
	return Report;
}

json Simulate(const json& Snapshot)
{
	json Report = {
		{"schema", REPORT_SCHEMA},
		{"engine", {{"name", "mrpg_balance_simulator"}, {"version", "0.2.0"}}},
		{"snapshot", Snapshot.value("meta", json::object())},
		{"provenance", {
			{"shared_formulas", json::array({
				"src/base/balance_math.h::experience_to_next_level",
				"src/base/balance_math.h::calculate_exp_gain",
				"src/base/balance_math.h::calculate_loot_gain",
				"src/base/balance_math.h::apply_bonus_percent",
				"src/base/balance_math.h::calculate_mob_gold",
				"src/base/balance_math.h::calculate_mob_drop_chance",
				"src/base/balance_math.h::calculate_quest_reward",
				"src/base/balance_math.h::calculate_bot_attribute",
				"src/base/balance_math.h::calculate_scenario_mob_power_from_budgets"
			})},
			{"data_source", "Normalized Editor Studio snapshot; records are not modified."}
		}},
		{"errors", json::array()},
		{"warnings", json::array()},
		{"cohorts", json::array()},
		{"mobs", json::array()},
		{"boxes", json::array()},
		{"trade_analysis", json::object()},
		{"nodes", json::array()},
		{"quests", json::array()},
		{"recipe_issues", json::array()},
		{"source_coverage", json::object()},
		{"scenario_power", json::array()}
	};

	json& Errors = Report["errors"];
	json& Warnings = Report["warnings"];
	CheckArraySize(Snapshot, "cohorts", Errors);
	CheckArraySize(Snapshot, "mobs", Errors);
	CheckArraySize(Snapshot, "nodes", Errors);
	CheckArraySize(Snapshot, "quests", Errors);
	CheckArraySize(Snapshot, "recipes", Errors);
	CheckArraySize(Snapshot, "items", Errors);
	if(!Errors.empty())
		return Report;

	if(String(Snapshot, "schema") != INPUT_SCHEMA)
		Errors.push_back(Error("unsupported_schema", "Expected snapshot schema " + std::string(INPUT_SCHEMA) + ".", "schema"));

	std::vector<json> Cohorts;
	for(const auto& Raw : Array(Snapshot, "cohorts"))
	{
		if(!Raw.is_object())
		{
			Errors.push_back(Error("invalid_cohort", "Cohort entries must be objects.", "cohorts"));
			continue;
		}
		Cohorts.push_back(MakeCohort(Raw));
	}
	if(Cohorts.empty())
	{
		Cohorts.push_back(MakeCohort({
			{"id", "default_assumed"},
			{"level", 1},
			{"assumed", true},
			{"bonuses", json::object()},
			{"profession_levels", json::object()},
			{"attributes", json::object()}
		}));
		Warnings.push_back(Error("assumed_cohort", "No player cohorts were supplied; a level-1 placeholder cohort was used. Progression recommendations require representative player builds."));
	}

	for(const auto& C : Cohorts)
	{
		const int Level = Int(C, "level", 1);
		const uint64_t RequiredXP = mrpg::balance::experience_to_next_level(static_cast<unsigned>(Level));
		json Entry = {
			{"id", String(C, "id")},
			{"level", Level},
			{"experience_to_next_level", RequiredXP},
			{"status", Bool(C, "assumed") ? "assumed" : "modeled"},
			{"attributes", C.value("attributes", json::object())},
			{"profession_levels", C.value("profession_levels", json::object())}
		};
		Report["cohorts"].push_back(std::move(Entry));
	}

	for(const auto& Mob : Array(Snapshot, "mobs"))
	{
		const int MobID = Int(Mob, "id");
		const int MobLevel = Int(Mob, "level");
		const int MobPower = Int(Mob, "power");
		if(MobID <= 0 || MobLevel < 1 || MobPower < 0)
		{
			Errors.push_back(Error("invalid_mob", "Mob id must be positive, level must be at least one, and power cannot be negative.", "mobs/" + std::to_string(MobID)));
			continue;
		}
		json MobReport = {
			{"id", MobID},
			{"name", String(Mob, "name")},
			{"level", MobLevel},
			{"power", MobPower},
			{"boss", Bool(Mob, "boss")},
			{"attributes", BuildMobAttributes(Snapshot, Mob)},
			{"cohorts", json::array()}
		};

		for(const auto& C : Cohorts)
		{
			const int PlayerLevel = Int(C, "level", 1);
			const uint64_t ExpBase = mrpg::balance::calculate_exp_gain(PlayerLevel, MobLevel);
			const uint64_t ExpAfterBonus = ApplyBonus(ExpBase, CohortBonus(C, "experience_pct"));
			const int GoldBase = mrpg::balance::calculate_mob_gold(MobPower, MobLevel);
			const int GoldAfterBonus = ApplyBonus(GoldBase, CohortBonus(C, "gold_pct"));
			const uint64_t MaterialBase = mrpg::balance::calculate_loot_gain(MobLevel, 10);
			const uint64_t MaterialAfterBonus = ApplyBonus(MaterialBase, CohortBonus(C, "mob_drop_pct"));
			const double KillSeconds = Number(Mob, "kill_seconds", -1.0);
			const double RespawnSeconds = Number(Mob, "respawn_seconds", -1.0);
			const int SpawnCount = std::max(1, Int(Mob, "spawn_count", 1));
			double KillsPerHour = -1.0;
			if(KillSeconds > 0.0)
			{
				double KillsPerSecond = 1.0 / KillSeconds;
				if(RespawnSeconds >= 0.0)
					KillsPerSecond = std::min(KillsPerSecond, static_cast<double>(SpawnCount) / (KillSeconds + RespawnSeconds));
				KillsPerHour = KillsPerSecond * 3600.0;
			}
			const double RequiredXP = static_cast<double>(mrpg::balance::experience_to_next_level(PlayerLevel));
			json CohortReport = {
				{"cohort_id", String(C, "id")},
				{"xp_base_per_kill", ExpBase},
				{"xp_after_bonus_per_kill", ExpAfterBonus},
				{"gold_base_per_kill", GoldBase},
				{"gold_after_bonus_per_kill", GoldAfterBonus},
				{"material_base_per_kill", MaterialBase},
				{"material_after_bonus_per_kill", MaterialAfterBonus},
				{"kills_to_next_level", ExpAfterBonus > 0 ? json(std::ceil(RequiredXP / static_cast<double>(ExpAfterBonus))) : json(nullptr)},
				{"kill_seconds", KillSeconds > 0.0 ? json(KillSeconds) : json(nullptr)},
				{"kill_seconds_evidence", String(Mob, "kill_seconds_evidence", "unknown")},
				{"spawn_count", SpawnCount},
				{"respawn_seconds", RespawnSeconds >= 0.0 ? json(RespawnSeconds) : json(nullptr)},
				{"effective_kills_per_hour", KillsPerHour >= 0.0 ? json(KillsPerHour) : json(nullptr)},
				{"xp_per_hour", KillsPerHour >= 0.0 ? json(ExpAfterBonus * KillsPerHour) : json(nullptr)},
				{"gold_per_hour", KillsPerHour >= 0.0 ? json(GoldAfterBonus * KillsPerHour) : json(nullptr)},
				{"time_to_next_level_seconds", KillsPerHour > 0.0 && ExpAfterBonus > 0 ? json(RequiredXP / (static_cast<double>(ExpAfterBonus) * KillsPerHour / 3600.0)) : json(nullptr)},
				{"status", KillSeconds > 0.0 && !Bool(C, "assumed") ? "modeled" : "partial"}
			};
			if(KillSeconds <= 0.0)
				CohortReport["limitations"] = json::array({"No measured/configured kill_seconds; throughput, XP/hour, gold/hour and time-to-level are intentionally unavailable."});
			else
				CohortReport["limitations"] = json::array({"Kill rate omits travel, search time, competition, downtime, player deaths and spawn contention; spawn_count/respawn capacity is a simplified modeled cap."});

			const float LuckyChance = CohortBonus(C, "lucky_drop_item_chance_pct");
			const float GuildDropChanceBonus = static_cast<float>(CohortBonus(C, "guild_mob_drop_chance_level")) * static_cast<float>(Int(Snapshot.value("config", json::object()), "guild_progression_percent_per_level", 5));
			CohortReport["expected_drops"] = json::array();
			for(const auto& Drop : Array(Mob, "drops"))
			{
				const int ItemID = Int(Drop, "item_id");
				const int Amount = std::max(0, Int(Drop, "amount"));
				const float BaseChance = static_cast<float>(Number(Drop, "chance_pct"));
				if(ItemID <= 0 || Amount <= 0 || BaseChance < 0.0f)
				{
					Warnings.push_back(Error("invalid_mob_drop", "Mob drop contains a missing item id, non-positive amount, or negative chance.", "mobs/" + std::to_string(MobID) + "/drops"));
					continue;
				}
				const float FinalChance = mrpg::balance::calculate_mob_drop_chance(BaseChance, LuckyChance, GuildDropChanceBonus);
				const int AmountAfterBonus = ApplyBonus(Amount, static_cast<float>(CohortBonus(C, "mob_drop_pct")));
				CohortReport["expected_drops"].push_back({
					{"item_id", ItemID},
					{"chance_pct", FinalChance},
					{"amount_on_drop", AmountAfterBonus},
					{"expected_amount_per_kill", static_cast<double>(FinalChance) * AmountAfterBonus / 100.0}
				});
			}
			MobReport["cohorts"].push_back(std::move(CohortReport));
		}
		Report["mobs"].push_back(std::move(MobReport));
	}

	for(const auto& Item : Array(Snapshot, "items"))
	{
		const int BoxItemID = Int(Item, "id");
		const json Data = Item.value("data", json::object());
		const auto& RandomEntries = Array(Data, "random_box");
		const auto& FixedEntries = Array(Data, "box");
		if(RandomEntries.empty() && FixedEntries.empty())
			continue;

		json BoxReport = {
			{"item_id", BoxItemID},
			{"name", String(Item, "name")},
			{"random_box", !RandomEntries.empty()},
			{"outputs", json::array()}
		};
		if(!RandomEntries.empty())
		{
			double TotalWeight = 0.0;
			for(const auto& Entry : RandomEntries)
				TotalWeight += std::max(0.0, Number(Entry, "chance", 100.0));
			if(TotalWeight <= 0.0)
			{
				Errors.push_back(Error("empty_random_box", "Random box has no positive weighted entries.", "items/" + std::to_string(BoxItemID) + "/data/random_box"));
				continue;
			}
			for(const auto& Entry : RandomEntries)
			{
				const int OutputID = Int(Entry, "item_id");
				const int Amount = std::max(1, Int(Entry, "value", 1));
				const double Weight = std::max(0.0, Number(Entry, "chance", 100.0));
				BoxReport["outputs"].push_back({
					{"item_id", OutputID},
					{"amount_per_hit", Amount},
					{"selection_probability", Weight / TotalWeight},
					{"expected_amount_per_open", Amount * Weight / TotalWeight}
				});
			}
			BoxReport["rolls_per_item_use"] = std::max(1, Int(Snapshot.value("config", json::object()), "random_box_rolls_per_use", 1));
			BoxReport["rolls_per_item_use_source"] = "assumed_single_use_unless_config_overrides; runtime passes CPlayerItem::Use(Value)";
			BoxReport["status"] = "modeled_weighted_independent_rolls";
		}
		else
		{
			for(const auto& Entry : FixedEntries)
			{
				BoxReport["outputs"].push_back({
					{"item_id", Int(Entry, "item_id")},
					{"amount_per_hit", Int(Entry, "value", 1)},
					{"selection_probability", 1.0},
					{"expected_amount_per_open", Int(Entry, "value", 1)}
				});
			}
			BoxReport["status"] = "verified_deterministic_box_contents";
		}
		Report["boxes"].push_back(std::move(BoxReport));
	}

	for(const auto& Node : Array(Snapshot, "nodes"))
	{
		const int NodeID = Int(Node, "id");
		const int Level = Int(Node, "level");
		const int Health = Int(Node, "health");
		const std::string Type = String(Node, "type");
		if(NodeID <= 0 || Level < 1 || Health < 1 || (Type != "ore" && Type != "plant" && Type != "fish"))
		{
			Errors.push_back(Error("invalid_node", "Node requires a positive id, level, health and type ore/plant/fish.", "nodes/" + std::to_string(NodeID)));
			continue;
		}
		double TotalWeight = 0.0;
		for(const auto& Item : Array(Node, "items"))
			TotalWeight += std::max(0.0, Number(Item, "weight"));
		if(TotalWeight <= 0.0)
		{
			Errors.push_back(Error("empty_node_loot", "Node must contain at least one positive-weight item.", "nodes/" + std::to_string(NodeID) + "/items"));
			continue;
		}

		json NodeReport = {
			{"id", NodeID},
			{"name", String(Node, "name")},
			{"type", Type},
			{"level", Level},
			{"health", Health},
			{"items", json::array()},
			{"cohorts", json::array()}
		};
		for(const auto& C : Cohorts)
		{
			const std::string ProfessionKey = Type == "ore" ? "miner" : (Type == "plant" ? "farmer" : "fisherman");
			const std::string AttributeKey = Type == "ore" ? "Efficiency" : (Type == "plant" ? "Extraction" : "Patience");
			const int ProfessionLevel = Int(C.value("profession_levels", json::object()), ProfessionKey.c_str(), 1);
			const int AttributeValue = std::max(1, Int(C.value("attributes", json::object()), AttributeKey.c_str(), 1));
			const bool CanUse = ProfessionLevel >= Level;
			const int Actions = CanUse ? static_cast<int>(std::ceil(static_cast<double>(Health) / AttributeValue)) : 0;
			const int ProfessionXP = Type == "fish" ? Level * 2 : Level;
			const std::string BonusKey = Type == "ore" ? "mining_drop_pct" : (Type == "plant" ? "farming_drop_pct" : "fishing_drop_pct");
			const float DropBonus = CohortBonus(C, BonusKey.c_str());
			json CohortReport = {
				{"cohort_id", String(C, "id")},
				{"profession", ProfessionKey},
				{"profession_level", ProfessionLevel},
				{"required_level", Level},
				{"can_gather", CanUse},
				{"actions_to_harvest", CanUse ? json(Actions) : json(nullptr)},
				{"profession_xp_per_harvest", CanUse ? ProfessionXP : 0},
				{"expected_cycle_seconds", nullptr},
				{"status", CanUse ? "modeled" : "blocked"}
			};
			if(!CanUse)
				CohortReport["limitations"] = json::array({"Profession level is below the node requirement."});
			else if(Type == "fish")
			{
				if(Bool(C, "fishing_auto_mode"))
				{
					// Runtime starts with a random 5..18 second bite timer (mean
					// 11.5s), then takes about 1s to auto-hook and one second
					// per subsequent pull. Manual mode depends on player input.
					CohortReport["expected_cycle_seconds"] = 12.5 + Actions;
					CohortReport["time_model"] = "modeled_auto_fishing: mean bite wait 11.5s + 1s auto-hook + one second per pull; excludes retries, movement and interruptions";
					CohortReport["status"] = Bool(C, "assumed") ? "assumed" : "modeled";
				}
				else
				{
					CohortReport["limitations"] = json::array({"Manual fishing requires player-timed input. Set fishing_auto_mode only for an explicitly automatic cohort; otherwise cycle time remains unknown."});
					CohortReport["status"] = Bool(C, "assumed") ? "assumed" : "partial";
				}
			}
			else
			{
				const double Respawn = Number(Node, "respawn_seconds", -1.0);
				const double ActionSeconds = Number(Node, "action_seconds_per_hit", -1.0);
				CohortReport["respawn_seconds"] = Respawn >= 0.0 ? json(Respawn) : json(nullptr);
				CohortReport["action_time_seconds"] = ActionSeconds > 0.0 ? json(Actions * ActionSeconds) : json(nullptr);
				if(ActionSeconds > 0.0 && Respawn >= 0.0)
				{
					const double CycleSeconds = Actions * ActionSeconds + Respawn;
					CohortReport["expected_cycle_seconds"] = CycleSeconds;
					CohortReport["harvests_per_hour"] = CycleSeconds > 0.0 ? json(3600.0 / CycleSeconds) : json(nullptr);
					CohortReport["status"] = Bool(C, "assumed") ? "assumed" : "modeled";
				}
				else
				{
					CohortReport["limitations"] = json::array({"Mining/farming throughput requires both action_seconds_per_hit and respawn_seconds. House farm respawn can override the 20-second world-node default."});
					CohortReport["status"] = Bool(C, "assumed") ? "assumed" : "partial";
				}
			}
			NodeReport["cohorts"].push_back(std::move(CohortReport));
		}

		for(const auto& Item : Array(Node, "items"))
		{
			const int ItemID = Int(Item, "item_id");
			const double Weight = std::max(0.0, Number(Item, "weight"));
			const bool HasAmount = Item.contains("amount") && Item["amount"].is_number();
			const int Amount = HasAmount ? std::max(1, Int(Item, "amount", 1)) : 0;
			json ItemReport = {
				{"item_id", ItemID},
				{"selection_probability", Weight / TotalWeight},
				{"base_amount", HasAmount ? json(Amount) : json{{"min", 1}, {"max", 2}, {"mean", 1.5}}},
				{"cohorts", json::array()},
				{"amount_evidence", HasAmount ? "live_record" : "verified_runtime_random_1_to_2"}
			};
			for(const auto& C : Cohorts)
			{
				const std::string BonusKey = Type == "ore" ? "mining_drop_pct" : (Type == "plant" ? "farming_drop_pct" : "fishing_drop_pct");
				const float Percent = CohortBonus(C, BonusKey.c_str());
				std::vector<int> BaseRolls;
				if(HasAmount)
					BaseRolls = {Amount, Amount + 1};
				else
					BaseRolls = {1, 2}; // GetItemAmount defaults to 1; runtime adds rand() % 2.

				double ExpectedAmount = 0.0;
				for(const int BaseRoll : BaseRolls)
					ExpectedAmount += ExpectedBonusAdjustedAmount(BaseRoll, Percent);
				ExpectedAmount /= static_cast<double>(BaseRolls.size());

				if(Type == "ore")
					ExpectedAmount += std::max(0.0, Number(C.value("bonuses", json::object()), "miner_potion_extra_expected", 0.0));
				// Runtime: when equipped, double line doubles the completed fish
				// catch with a 10% roll. Its expected multiplier is therefore 1.1.
				if(Type == "fish" && Bool(C, "double_line_equipped"))
					ExpectedAmount *= 1.10;

				ItemReport["cohorts"].push_back({
					{"cohort_id", String(C, "id")},
					{"expected_amount_per_harvest", ExpectedAmount},
					{"expected_amount_per_node_selection", ExpectedAmount * Weight / TotalWeight},
					{"double_line_applied", Type == "fish" && Bool(C, "double_line_equipped")},
					{"miner_potion_expected_extra", Type == "ore" ? std::max(0.0, Number(C.value("bonuses", json::object()), "miner_potion_extra_expected", 0.0)) : 0.0}
				});
			}
			NodeReport["items"].push_back(std::move(ItemReport));
		}
		Report["nodes"].push_back(std::move(NodeReport));
	}

	for(const auto& Quest : Array(Snapshot, "quests"))
	{
		const int QuestID = Int(Quest, "id");
		if(QuestID <= 0)
		{
			Errors.push_back(Error("invalid_quest", "Quest id must be positive.", "quests"));
			continue;
		}
		const bool Repeatable = Bool(Quest, "repeatable") || String(Quest, "flags").find("Type repeatable") != std::string::npos;
		const int BaseXP = std::max(0, Int(Quest, "experience"));
		const int BaseGold = std::max(0, Int(Quest, "gold"));
		json QuestReport = {
			{"id", QuestID},
			{"name", String(Quest, "name")},
			{"repeatable", Repeatable},
			{"base_experience", BaseXP},
			{"base_gold", BaseGold},
			{"cohorts", json::array()}
		};
		for(const auto& C : Cohorts)
		{
			const auto& Config = Snapshot.value("config", json::object());
			const int RewardMaxLevel = std::max(1, Int(Config, "repeatable_reward_max_level", 30));
			const int RewardLevel = Repeatable ? std::min(Int(C, "level", 1), RewardMaxLevel) : Int(C, "level", 1);
			const int ExtraLevels = RewardLevel - 1;
			const int GuildXPBonus = static_cast<int>(CohortBonus(C, "guild_quest_experience_level")) * Int(Config, "guild_progression_percent_per_level", 5);
			const int GuildGoldBonus = static_cast<int>(CohortBonus(C, "guild_quest_gold_level")) * Int(Config, "guild_progression_percent_per_level", 5);
			QuestReport["cohorts"].push_back({
				{"cohort_id", String(C, "id")},
				{"reward_level", RewardLevel},
				{"experience", mrpg::balance::calculate_quest_reward(BaseXP, ExtraLevels, Int(Config, "quest_experience_percent_per_level", 40), GuildXPBonus)},
				{"gold", mrpg::balance::calculate_quest_reward(BaseGold, ExtraLevels, Int(Config, "quest_gold_percent_per_level", 40), GuildGoldBonus)},
				{"status", Bool(C, "assumed") ? "assumed" : "modeled"}
			});
		}
		Report["quests"].push_back(std::move(QuestReport));
	}

	const auto& Config = Snapshot.value("config", json::object());
	for(const auto& Scenario : Array(Snapshot, "scenario_power_cases"))
	{
		const int BasePower = Int(Scenario, "base_power");
		const int Count = static_cast<int>(Array(Scenario, "players").size());
		float TotalBudget = 0.0f;
		float MaxBudget = 0.0f;
		for(const auto& Player : Array(Scenario, "players"))
		{
			float Budget = 0.0f;
			if(Player.contains("attribute_budget"))
				Budget = static_cast<float>(Number(Player, "attribute_budget"));
			else if(Player.contains("attributes") && Player["attributes"].is_object())
			{
				// Match Balance::CalculateScenarioMobPower: only Tank/Dps/Healer
				// attributes contribute, and utility attributes are excluded.
				static const std::set<std::string> Excluded = {
					"Crit", "Vampirism", "Lucky", "LuckyDropItem",
					"AttackSPD", "AmmoRegen"
				};
				for(const auto& Definition : Array(Snapshot, "attribute_definitions"))
				{
					const std::string Name = String(Definition, "name");
					const std::string Group = String(Definition, "group");
					if(Name.empty() || Excluded.contains(Name))
						continue;
					if(Group != "Tank" && Group != "Dps" && Group != "Healer")
						continue;
					const std::string IDKey = std::to_string(Int(Definition, "id", -1));
					const auto It = Player["attributes"].find(Name);
					const auto ItID = Player["attributes"].find(IDKey);
					if(It != Player["attributes"].end() && It->is_number())
						Budget += static_cast<float>(It->get<double>());
					else if(ItID != Player["attributes"].end() && ItID->is_number())
						Budget += static_cast<float>(ItID->get<double>());
				}
			}
			TotalBudget += Budget;
			MaxBudget = std::max(MaxBudget, Budget);
		}
		const int Power = mrpg::balance::calculate_scenario_mob_power_from_budgets(
			BasePower, Count, TotalBudget, MaxBudget, Bool(Scenario, "group_scenario"),
			Int(Config, "scenario_min_power", 1), Int(Config, "scenario_max_power", 10000),
			static_cast<float>(Number(Config, "scenario_solo_stat_base_weight", 0.35)),
			static_cast<float>(Number(Config, "scenario_group_stat_base_weight", 0.25)),
			static_cast<float>(Number(Config, "scenario_diminishing_knee", 1500.0)));
		Report["scenario_power"].push_back({
			{"id", String(Scenario, "id")},
			{"base_power", BasePower},
			{"calculated_power", Power},
			{"party_size", Count},
			{"status", "verified_formula_modeled_input"}
		});
	}

	std::map<int, std::vector<std::string>> Sources;
	const json SourceIndex = BuildSources(Snapshot);
	for(const auto& [ItemIDText, Labels] : SourceIndex.items())
	{
		int ItemID = 0;
		try { ItemID = std::stoi(ItemIDText); } catch(...) { continue; }
		if(Labels.is_array())
			for(const auto& Label : Labels)
				if(Label.is_string())
					Sources[ItemID].push_back(Label.get<std::string>());
	}
	json Coverage = json::array();
	for(const auto& Item : Array(Snapshot, "items"))
	{
		const int ItemID = Int(Item, "id");
		if(ItemID <= 0)
			continue;
		Coverage.push_back({
			{"item_id", ItemID},
			{"has_source", HasItemSource(Sources, ItemID)},
			{"sources", Sources.contains(ItemID) ? json(Sources[ItemID]) : json::array()}
		});
		if(!HasItemSource(Sources, ItemID))
			Warnings.push_back(Error("orphan_item", "Item has no modeled mob/node/quest/recipe/shop source. It may have an intentionally external source; review before changing it.", "items/" + std::to_string(ItemID)));
	}
	Report["source_coverage"] = {
		{"items", std::move(Coverage)},
		{"items_with_sources", static_cast<int>(std::count_if(Sources.begin(), Sources.end(), [](const auto& Entry) { return !Entry.second.empty(); }))},
		{"status", "partial_source_graph"}
	};

	Report["recipe_issues"] = AnalyzeRecipeGraph(Snapshot, Sources);
	for(const auto& Issue : Report["recipe_issues"])
	{
		const std::string Code = String(Issue, "code");
		if(Code == "unreachable_recipe_ingredient")
			Warnings.push_back(Issue);
		else
			Errors.push_back(Issue);
	}
	Report["trade_analysis"] = AnalyzeTradeEconomy(Snapshot);
	for(const auto& Shop : Array(Snapshot, "shops"))
	{
		if(Bool(Shop, "storage_enabled"))
		{
			for(const auto& Trade : Array(Shop, "trades"))
			{
				if(!Trade.contains("products_cost") || !Trade["products_cost"].is_number())
				{
					Warnings.push_back(Error("storage_products_gate_unknown", "Warehouse trade uses a storage/product gate whose effective Products cost is not available in the snapshot; this offer is excluded from arbitrage ranking.", "shops/" + std::to_string(Int(Shop, "id"))));
					break;
				}
			}
		}
	}
	if(Array(Snapshot, "quests").size() > 0)
	{
		std::map<int, int> Next;
		for(const auto& Quest : Array(Snapshot, "quests"))
			Next[Int(Quest, "id")] = Int(Quest, "next_quest_id");
		for(const auto& [ID, Target] : Next)
			if(Target > 0 && !Next.contains(Target))
				Warnings.push_back(Error("missing_next_quest", "Quest links to a next quest absent from this snapshot.", "quests/" + std::to_string(ID)));
		std::set<std::string> SeenCycles;
		for(const auto& [Start, _] : Next)
		{
			std::vector<int> Path;
			std::set<int> Local;
			int Current = Start;
			while(Current > 0 && Next.contains(Current))
			{
				if(!Local.insert(Current).second)
				{
					std::string Cycle;
					for(const int ID : Path)
						Cycle += (Cycle.empty() ? "" : " -> ") + std::to_string(ID);
					Cycle += " -> " + std::to_string(Current);
					SeenCycles.insert(Cycle);
					break;
				}
				Path.push_back(Current);
				Current = Next[Current];
			}
		}
		for(const auto& Cycle : SeenCycles)
			Warnings.push_back(Error("quest_chain_cycle", "Quest chain contains a cycle: " + Cycle, "quests"));
	}

	Report["summary"] = {
		{"cohort_count", Cohorts.size()},
		{"mob_count", Array(Snapshot, "mobs").size()},
		{"node_count", Array(Snapshot, "nodes").size()},
		{"quest_count", Array(Snapshot, "quests").size()},
		{"recipe_count", Array(Snapshot, "recipes").size()},
		{"error_count", Errors.size()},
		{"warning_count", Warnings.size()},
		{"deterministic", true},
		{"full_combat_simulation", false},
		{"full_trade_arbitrage_simulation", false},
		{"trade_analysis_scope", "same_currency_normalized_warehouse_offer_spreads"},
		{"player_telemetry_available", Bool(Snapshot.value("meta", json::object()), "player_telemetry_available", false)}
	};
	Report["verdict"] = Errors.empty() ? (Warnings.empty() ? "ok" : "warn") : "error";
	return Report;
}

json ApplyVariant(const json& Snapshot, const json& Variant, json& Errors)
{
	json Candidate = Snapshot;
	for(const auto& Patch : Array(Variant, "patches"))
	{
		const std::string Target = String(Patch, "target");
		const int ID = Int(Patch, "id");
		const std::string Key = Target == "mobs" ? "mobs"
			: Target == "nodes" ? "nodes"
			: Target == "quests" ? "quests"
			: Target == "recipes" ? "recipes"
			: Target == "items" ? "items"
			: "";
		if(Key.empty() || ID <= 0 || !Patch.contains("set") || !Patch["set"].is_object())
		{
			Errors.push_back(Error("invalid_variant_patch", "Patch requires target (mobs/nodes/quests/recipes/items), positive id and a set object.", "variants"));
			continue;
		}
		bool Found = false;
		if(!Candidate.contains(Key) || !Candidate[Key].is_array())
			Candidate[Key] = json::array();
		for(auto& Row : Candidate[Key])
		{
			if(Int(Row, "id") != ID)
				continue;
			Found = true;
			for(const auto& [Field, Value] : Patch["set"].items())
				Row[Field] = Value;
			break;
		}
		if(!Found)
			Errors.push_back(Error("variant_target_missing", "Variant target " + Key + " id " + std::to_string(ID) + " was not found.", "variants"));
	}
	return Candidate;
}

json ScoreObjective(const json& CandidateReport, const json& Objective)
{
	if(!Bool(Objective, "owner_approved"))
		return {{"available", false}, {"reason", "Objective targets/tolerances are not marked owner_approved; variants may be compared but none can be ranked as optimal."}};
	const auto& Metrics = Array(Objective, "metrics");
	if(Metrics.empty())
		return {{"available", false}, {"reason", "No explicit objective metrics were provided; the simulator cannot claim an optimal balance point."}};
	double WeightedScore = 0.0;
	double TotalWeight = 0.0;
	json Details = json::array();
	for(const auto& Metric : Metrics)
	{
		const std::string Path = String(Metric, "path");
		if(Path.empty())
			continue;
		json::json_pointer Pointer(Path);
		if(!CandidateReport.contains(Pointer))
		{
			Details.push_back({{"path", Path}, {"available", false}, {"reason", "Metric path is not present in the report."}});
			continue;
		}
		const auto& ValueJson = CandidateReport.at(Pointer);
		if(!ValueJson.is_number())
		{
			Details.push_back({{"path", Path}, {"available", false}, {"reason", "Metric value is not numeric."}});
			continue;
		}
		const double Value = ValueJson.get<double>();
		const double Target = Number(Metric, "target");
		const double Tolerance = std::max(1e-9, Number(Metric, "tolerance", std::max(1.0, std::abs(Target) * 0.1)));
		const double Weight = std::max(0.0, Number(Metric, "weight", 1.0));
		const std::string Direction = String(Metric, "direction", "target");
		double Score = 0.0;
		if(Direction == "maximize")
			Score = Value >= Target ? 1.0 : std::clamp(1.0 - (Target - Value) / Tolerance, 0.0, 1.0);
		else if(Direction == "minimize")
			Score = Value <= Target ? 1.0 : std::clamp(1.0 - (Value - Target) / Tolerance, 0.0, 1.0);
		else
			Score = std::clamp(1.0 - std::abs(Value - Target) / Tolerance, 0.0, 1.0);
		WeightedScore += Score * Weight;
		TotalWeight += Weight;
		Details.push_back({
			{"path", Path}, {"value", Value}, {"target", Target},
			{"tolerance", Tolerance}, {"direction", Direction},
			{"weight", Weight}, {"score", Score}, {"available", true}
		});
	}
	return {
		{"available", TotalWeight > 0.0},
		{"weighted_score", TotalWeight > 0.0 ? WeightedScore / TotalWeight : 0.0},
		{"metrics", std::move(Details)},
		{"objective_is_owner_defined", Bool(Objective, "owner_approved", false)}
	};
}

json Run(const json& Snapshot)
{
	json Base = Simulate(Snapshot);
	if(!Base.value("errors", json::array()).empty())
		return Base;
	if(Snapshot.contains("objective"))
		Base["baseline_objective_score"] = ScoreObjective(Base, Snapshot.value("objective", json::object()));
	Base["variants"] = json::array();
	for(const auto& Variant : Array(Snapshot, "variants"))
	{
		json VariantErrors = json::array();
		json Candidate = ApplyVariant(Snapshot, Variant, VariantErrors);
		if(Candidate.contains("meta") && Candidate["meta"].is_object())
		{
			Candidate["meta"]["variant_name"] = String(Variant, "name", "unnamed");
			Candidate["meta"]["variant_of_snapshot"] = String(Snapshot.value("meta", json::object()), "snapshot_id");
			Candidate["meta"].erase("content_hash");
			Candidate["meta"].erase("snapshot_id");
		}
		if(!VariantErrors.empty())
		{
			Base["variants"].push_back({
				{"name", String(Variant, "name", "unnamed")},
				{"errors", std::move(VariantErrors)},
				{"status", "error"}
			});
			continue;
		}
		Candidate.erase("variants");
		const json CandidateReport = Simulate(Candidate);
		const json ObjectiveScore = ScoreObjective(CandidateReport, Snapshot.value("objective", json::object()));

		json Robustness = {
			{"available", false},
			{"reason", "Supply sensitivity_cases and an owner-approved objective to measure worst-case stability."}
		};
		const auto& SensitivityCases = Array(Snapshot, "sensitivity_cases");
		if(!SensitivityCases.empty() && ObjectiveScore.value("available", false))
		{
			std::vector<double> Scores;
			json CaseReports = json::array();
			for(const auto& SensitivityCase : SensitivityCases)
			{
				json CaseErrors = json::array();
				json CaseSnapshot = ApplyVariant(Candidate, SensitivityCase, CaseErrors);
				if(!CaseErrors.empty())
				{
					CaseReports.push_back({
						{"name", String(SensitivityCase, "name", "unnamed")},
						{"available", false},
						{"errors", std::move(CaseErrors)}
					});
					continue;
				}

				if(CaseSnapshot.contains("meta") && CaseSnapshot["meta"].is_object())
				{
					CaseSnapshot["meta"]["sensitivity_case"] = String(SensitivityCase, "name", "unnamed");
					CaseSnapshot["meta"].erase("content_hash");
					CaseSnapshot["meta"].erase("snapshot_id");
				}
				const json CaseReport = Simulate(CaseSnapshot);
				const json CaseScore = ScoreObjective(CaseReport, Snapshot.value("objective", json::object()));
				if(CaseReport.value("verdict", "error") == "error" || !CaseScore.value("available", false))
				{
					CaseReports.push_back({
						{"name", String(SensitivityCase, "name", "unnamed")},
						{"available", false},
						{"verdict", CaseReport.value("verdict", "error")},
						{"errors", CaseReport.value("errors", json::array())}
					});
					continue;
				}

				const double Score = Number(CaseScore, "weighted_score");
				Scores.push_back(Score);
				CaseReports.push_back({
					{"name", String(SensitivityCase, "name", "unnamed")},
					{"available", true},
					{"weighted_score", Score},
					{"verdict", CaseReport.value("verdict", "unknown")}
				});
			}

			if(Scores.size() == SensitivityCases.size() && !Scores.empty())
			{
				const double Mean = std::accumulate(Scores.begin(), Scores.end(), 0.0) / static_cast<double>(Scores.size());
				const double Worst = *std::min_element(Scores.begin(), Scores.end());
				const double Best = *std::max_element(Scores.begin(), Scores.end());
				double Variance = 0.0;
				for(const double Score : Scores)
					Variance += (Score - Mean) * (Score - Mean);
				Variance /= static_cast<double>(Scores.size());
				Robustness = {
					{"available", true},
					{"case_count", Scores.size()},
					{"mean_score", Mean},
					{"worst_case_score", Worst},
					{"best_case_score", Best},
					{"score_stddev", std::sqrt(Variance)},
					{"stability_score", Worst},
					{"ranking_rule", "worst_case_owner_objective_score"},
					{"cases", std::move(CaseReports)}
				};
			}
			else
			{
				Robustness = {
					{"available", false},
					{"reason", "At least one sensitivity case failed validation or did not produce the approved objective metrics; robust ranking is withheld."},
					{"successful_cases", Scores.size()},
					{"total_cases", SensitivityCases.size()},
					{"cases", std::move(CaseReports)}
				};
			}
		}

		Base["variants"].push_back({
			{"name", String(Variant, "name", "unnamed")},
			{"report", CandidateReport},
			{"objective_score", ObjectiveScore},
			{"robustness", Robustness},
			{"status", CandidateReport.value("verdict", "unknown")}
		});
	}
	if(!Array(Snapshot, "variants").empty() && !Snapshot.contains("objective"))
		Base["warnings"].push_back(Error("no_objective_function", "Variants are calculated and compared, but no objective function was supplied; no variant can be called optimal."));
	return Base;
}

} // namespace

int main()
{
	std::string Input;
	Input.reserve(64 * 1024);
	char Buffer[8192];
	while(std::cin.good())
	{
		std::cin.read(Buffer, sizeof(Buffer));
		const auto Count = std::cin.gcount();
		if(Count > 0)
		{
			if(Input.size() + static_cast<size_t>(Count) > MAX_INPUT_BYTES)
			{
				std::cerr << "Input exceeds 16 MiB limit.\n";
				return 2;
			}
			Input.append(Buffer, static_cast<size_t>(Count));
		}
	}
	try
	{
		const json Snapshot = json::parse(Input);
		if(!Snapshot.is_object())
		{
			std::cout << json({{"schema", REPORT_SCHEMA}, {"verdict", "error"}, {"errors", json::array({Error("invalid_input", "Snapshot root must be a JSON object.")})}}).dump() << '\n';
			return 2;
		}
		const json Report = Run(Snapshot);
		std::cout << Report.dump(-1, ' ', false, json::error_handler_t::replace) << '\n';
		return Report.value("verdict", std::string("error")) == "error" ? 1 : 0;
	}
	catch(const std::exception& Exception)
	{
		std::cout << json({
			{"schema", REPORT_SCHEMA},
			{"verdict", "error"},
			{"errors", json::array({Error("parse_or_runtime_error", Exception.what())})}
		}).dump() << '\n';
		return 2;
	}
}
