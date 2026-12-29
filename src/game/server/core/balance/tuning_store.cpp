#include "tuning_store.h"
#include "simulation.h"
#include <base/hash.h>
#include <base/math.h>
#include <sstream>

#include <engine/console.h>
#include <engine/server/db/db_async.h>
#include <engine/shared/config.h>
#include <map>
#include <shared_mutex>
#include <mutex>

namespace TuningStore
{
namespace
{
using Json = nlohmann::json;
struct Spec
{
	bool Economy;
	const char *Name;
	const char *Default;
	std::string_view Type, Units;
	double Min, Max;
};
constexpr Spec Catalog[] = {
#include "catalog.inc"
};

struct Snapshot
{
	std::map<std::string, double, std::less<>> Numbers;
	std::map<std::string, Json, std::less<>> Values;
	std::string Source;
	bool MobTargetRewardsEnabled = false;
};
Snapshot Current;
std::shared_mutex Lock;

void Validate(Snapshot &Next, const Spec &Rule, const Json &Value, const Json &Shape, const std::string &Path)
{
	if(Shape.is_object())
	{
		if(!Value.is_object())
			throw std::runtime_error(Path);
		for(const auto &[Key, Cell] : Shape.items())
		{
			if(!Value.contains(Key))
				throw std::runtime_error(Path + "." + Key);
			Validate(Next, Rule, Value.at(Key), Cell, Path + "." + Key);
		}
		for(const auto &[Key, Cell] : Value.items())
		{
			if(Shape.contains(Key))
				continue;
			if(Path != "mobs.profiles" || Key.empty() || Key.size() > 40 ||
				Key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos)
				throw std::runtime_error(Path + "." + Key);
			Validate(Next, Rule, Cell, Shape.at("trash"), Path + "." + Key);
		}
	}
	else if(Shape.is_array())
	{
		if(!Value.is_array() || Value.size() != Shape.size())
			throw std::runtime_error(Path);
		for(size_t i = 0; i < Shape.size(); i++)
			Validate(Next, Rule, Value[i], Shape[i], Path + "." + std::to_string(i));
	}
	else if(Shape.is_string())
	{
		if(Value != "off" && Value != "targets")
			throw std::runtime_error(Path);
		Next.MobTargetRewardsEnabled = Value == "targets";
	}
	else
	{
		if(!Value.is_number() || (Shape.is_number_integer() && !Value.is_number_integer()) ||
			Value.get<double>() < Rule.Min || Value.get<double>() > Rule.Max)
			throw std::runtime_error(Path);
		Next.Numbers[Path] = Value.get<double>();
	}
}

// Legacy settings are consulted only when the database has not been loaded.
int Legacy(std::string_view Name, int Default)
{
	if(Name == "attributes.increase") return g_Config.m_SvEnchantIncreaseInfluence;
	if(Name == "attributes.price_factor") return g_Config.m_SvEnchantPriceFactor;
	if(Name == "attributes.upgrade") return g_Config.m_SvEnchantUpgradeInfluence;
	if(Name == "economy.arrest_gold") return g_Config.m_SvArrestGoldOnDeath;
	if(Name == "economy.auction_tax") return g_Config.m_SvAuctionSlotTaxRate;
	if(Name == "economy.gold_loss_death") return g_Config.m_SvGoldLossOnDeath;
	if(Name == "economy.teleport_fee") return g_Config.m_SvTeleportFeePerDistance;
	if(Name == "economy.warehouse_percent") return g_Config.m_SvPercentProductsByPrice;
	if(Name == "progression.sp_drop_mob") return g_Config.m_SvSkillPointsDropChanceMob;
	if(Name == "progression.sp_drop_rare") return g_Config.m_SvSkillPointsDropChanceRareMob;
	if(Name == "progression.sp_per_level") return g_Config.m_SvSkillPointsPerLevel;
	if(Name == "quests.exp_per_level") return g_Config.m_SvQuestExperiencePercentPerLevel;
	if(Name == "quests.gold_per_level") return g_Config.m_SvQuestGoldPercentPerLevel;
	if(Name == "quests.repeatable_max_level") return g_Config.m_SvQuestRepeatableRewardMaxLevel;
	return Default;
}

std::string ActiveDigest()
{
	std::shared_lock Guard(Lock);
	if(Current.Source.empty())
		return {};
	char aHash[SHA256_MAXSTRSIZE];
	sha256_str(sha256(Current.Source.data(), Current.Source.size()), aHash, sizeof(aHash));
	return aHash;
}

void Dump(IConsole *pConsole, const std::string &Filter)
{
	if(Filter == "hash")
	{
		const auto Hash = ActiveDigest();
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "tuning", Hash.empty() ? "No database settings loaded" : Hash.c_str());
		return;
	}
	std::shared_lock Guard(Lock);
	for(const auto &Rule : Catalog)
	{
		if(!Filter.empty() && Filter != Rule.Name && Filter != (Rule.Economy ? "economy" : "balance"))
			continue;
		const auto It = Current.Values.find(Rule.Name);
		const auto Default = Rule.Type == "int" || Rule.Type == "percent" ?
			std::to_string(Legacy(Rule.Name, std::atoi(Rule.Default))) : std::string(Rule.Default);
		const auto Line = std::string(Rule.Name) + " = " + (It == Current.Values.end() ? Default : It->second.dump());
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "tuning", Line.c_str());
	}
}
}

bool Reload(std::string &Error)
{
	auto Rows = Db::Query(Db::EKind::Remote,
		"SELECT 1 AS Economy,Name,Value,Type,Units,Min,Max, "
		"SHA2(JSON_ARRAY(ID,Name,Value,Type,Units,Min,Max,EnumValues,Section,Title,Note,Source),256) AS RowHash FROM tw_economy UNION ALL "
		"SELECT 0,Name,Value,Type,Units,Min,Max, "
		"SHA2(JSON_ARRAY(ID,Name,Value,Type,Units,Min,Max,EnumValues,Section,Title,Note,Source),256) FROM tw_balance ORDER BY Economy DESC,Name").Result(5000);
	if(!Rows.Ok())
	{
		Error = Rows.Error().ToString();
		return false;
	}
	Snapshot Next;
	try
	{
		while(Rows.Next())
		{
			const auto Name = Rows.GetString("Name");
			const auto *Rule = std::find_if(std::begin(Catalog), std::end(Catalog), [&](const Spec &S){ return Name == S.Name; });
			if(Rule == std::end(Catalog) || Next.Values.contains(Name) || Rule->Economy != Rows.GetBoolean("Economy") ||
				Rule->Type != Rows.GetString("Type") || Rule->Units != Rows.GetString("Units") ||
				Rule->Min > Rows.GetDouble("Min") || Rule->Max < Rows.GetDouble("Max"))
				throw std::runtime_error(Name);
			const auto Raw = Rows.GetString("Value");
			Next.Source += Rows.GetString("RowHash");
			Spec Bounds = *Rule;
			Bounds.Min = Rows.GetDouble("Min");
			Bounds.Max = Rows.GetDouble("Max");
			const auto Value = Json::parse(Raw, nullptr, false);
			if(Rule->Type == "curve")
			{
				if(!Value.is_array() || Value.empty() || Value.size() > 256)
					throw std::runtime_error(Name);
				int Last = 0;
				for(const auto &Point : Value)
				{
					if(!Point.is_array() || Point.size() != 2 || !Point[0].is_number_integer() ||
						Point[0] <= Last || Point[0] > 1000000 || !Point[1].is_number() ||
						Point[1] < Bounds.Min || Point[1] > Bounds.Max)
						throw std::runtime_error(Name + " after " + std::to_string(Last));
					Last = Point[0].get<int>();
				}
			}
			else
				Validate(Next, Bounds, Value, Json::parse(Rule->Default), Name);
			Next.Values.emplace(Name, Value);
		}
		for(const auto &Rule : Catalog)
			if(!Next.Values.contains(Rule.Name))
				throw std::runtime_error(Rule.Name);
		for(const auto &[Min, Max] : {std::pair{"targets.price_min","targets.price_max"},
			{"targets.gold_band.min","targets.gold_band.max"}, {"mobs.min_power","mobs.max_power"}})
			if(Next.Numbers.at(Min) > Next.Numbers.at(Max))
				throw std::runtime_error(Min);
	}
	catch(const std::exception &Ex)
	{
		Error = Ex.what();
		return false;
	}
	std::unique_lock Guard(Lock);
	Current = std::move(Next);
	return true;
}

double Number(std::string_view Name, double Fallback)
{
	std::shared_lock Guard(Lock);
	const auto It = Current.Numbers.find(Name);
	return It == Current.Numbers.end() ? Fallback : It->second;
}

int Int(std::string_view Name)
{
	std::shared_lock Guard(Lock);
	const auto It = Current.Numbers.find(Name);
	return It == Current.Numbers.end() ? Legacy(Name, 0) : static_cast<int>(It->second);
}

uint64_t Experience(unsigned Level)
{
	if(Level == 0)
		return 0;
	const double Override = Curve("progression.exp_curve", Level, 0);
	return Override > 0 ? static_cast<uint64_t>(Override) : computeExperience(Level);
}

bool MobTargetRewards()
{
	std::shared_lock Guard(Lock);
	return Current.MobTargetRewardsEnabled;
}

double Curve(std::string_view Name, int Level, double Fallback)
{
	std::shared_lock Guard(Lock);
	const auto It = Current.Values.find(Name);
	if(It == Current.Values.end())
		return Fallback;
	const auto &Points = It->second;
	for(size_t i = 0; i < Points.size(); i++)
	{
		const auto &B = Points[i];
		if(Level > B[0].get<int>())
			continue;
		if(i == 0)
			return B[1].get<double>();
		const auto &A = Points[i-1];
		return std::lerp(A[1].get<double>(), B[1].get<double>(),
			(Level - A[0].get<double>()) / (B[0].get<double>() - A[0].get<double>()));
	}
	return Name == "progression.exp_curve" ? Fallback : Points.back()[1].get<double>();
}

static void Fingerprint(IConsole::IResult *, void *pData)
{
	auto *pConsole = static_cast<IConsole *>(pData);
	try
	{
		const auto Hash = ActiveDigest();
		if(Hash.empty())
			throw std::runtime_error("Run tuning_reload first");
		const auto Cells = MobScaling::Simulate(Number, Curve, Json::object());
		const auto Payload = Cells.dump();
		if(Payload.size() > 2097152 || Cells.size() != 432)
			throw std::runtime_error("Invalid fingerprint size");
		auto Saved = Db::Query(Db::EKind::Remote,
			"INSERT INTO tw_balance_fingerprint (Digest,Payload) VALUES (?,?)",
			Db::Bind(Hash, Payload)).Result(5000);
		if(!Saved.Ok())
			throw std::runtime_error(Saved.Error().ToString());
		auto Pruned = Db::Query(Db::EKind::Remote,
			"DELETE FROM tw_balance_fingerprint WHERE ID < (SELECT oldest FROM "
			"(SELECT ID AS oldest FROM tw_balance_fingerprint ORDER BY ID DESC LIMIT 1 OFFSET 2) AS keep_three)").Result(5000);
		if(!Pruned.Ok())
			throw std::runtime_error(Pruned.Error().ToString());
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "balance_fingerprint", Hash.c_str());
	}
	catch(const std::exception &Ex)
	{
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "balance_fingerprint", Ex.what());
	}
}

static void ContentDump(IConsole::IResult *pResult, void *pData)
{
	auto *pConsole = static_cast<IConsole *>(pData);
	const std::string Type = pResult->GetString(0);
	const std::string ItemSql = "SELECT i.ID,i.InitialPrice,COALESCE(a.Price*i.ATValue1,0)+COALESCE(b.Price*i.ATValue2,0) AS ECU "
		"FROM tw_items_list i LEFT JOIN tw_attributes a ON a.ID=i.AT1 LEFT JOIN tw_attributes b ON b.ID=i.AT2";
	const std::string Sql = Type == "item" ? ItemSql + " WHERE i.ID IN (" :
		Type == "mob" ? "SELECT ID,Level,Power,Profile,Scale,Boss,it_drop_count,it_drop_chance,it_drop_0,it_drop_1,it_drop_2,it_drop_3,it_drop_4 FROM tw_bots_mobs WHERE ID IN (" :
		Type == "quest" ? "SELECT ID,Money,Exp,EstimatedMinutes,RecommendedLevel FROM tw_quests_list WHERE ID IN (" :
		Type == "craft" ? "SELECT ID,Price,RequiredItems FROM tw_crafts_list WHERE ID IN (" : "";
	try
	{
		std::istringstream Input(pResult->GetString(1));
		std::string Ids;
		int Id = 0, Count = 0;
		while(Input >> Id)
		{
			if(Id <= 0 || ++Count > 50)
				throw std::invalid_argument("Expected 1-50 positive IDs");
			Ids += (Ids.empty() ? "" : ",") + std::to_string(Id);
		}
		if(!Input.eof() || Sql.empty() || Ids.empty())
			throw std::invalid_argument("content_dump item|mob|quest|craft <ids>");
		auto Rows = Db::Query(Db::EKind::Remote, Sql + Ids + ") ORDER BY ID").Result(5000);
		if(!Rows.Ok())
			throw std::runtime_error(Rows.Error().ToString());
		const auto Print = [&](const Json &Data) {
			pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "content_dump", Data.dump().c_str());
		};
		std::map<int, double> ItemValues;
		if(Type == "craft" || Type == "mob")
		{
			auto Items = Db::Query(Db::EKind::Remote, ItemSql).Result(5000);
			if(!Items.Ok())
				throw std::runtime_error(Items.Error().ToString());
			while(Items.Next())
				ItemValues[Items.GetInt("ID")] = Items.GetDouble(Type == "craft" ? "ECU" : "InitialPrice");
		}
		while(Rows.Next())
		{
			Json Data = {{"id", Rows.GetInt("ID")}};
			if(Type == "item" || Type == "craft")
			{
				double Ecu = 0;
				if(Type == "item")
					Ecu = Rows.GetDouble("ECU");
				else
				{
					std::istringstream Ingredients(Rows.GetString("RequiredItems"));
					int Item, Amount;
					char Open, Slash, Close, Comma;
					while(Ingredients >> Open >> Item >> Slash >> Amount >> Close)
					{
						if(Open != '[' || Slash != '/' || Close != ']' || Amount <= 0)
							throw std::runtime_error("Invalid RequiredItems");
						Ecu += ItemValues[Item] * Amount;
						if(!(Ingredients >> Comma) || Comma != ',')
							break;
					}
				}
				const double Price = Rows.GetDouble(Type == "item" ? "InitialPrice" : "Price");
				Data["ecu"] = Ecu;
				Data["price"] = Price;
				if(Ecu > 0)
				{
					const double Ratio = Price * 100 / Ecu;
					Data["price_percent"] = Ratio;
					Data["outside"] = Ratio < Number("targets.price_min", 70) || Ratio > Number("targets.price_max", 200);
				}
			}
			else if(Type == "mob")
			{
				auto Profile = Rows.GetString("Profile");
				if(Profile.empty())
					Profile = Rows.GetBoolean("Boss") ? "boss" : "trash";
				const auto List = [&](const char *Name) {
					auto Text = Rows.GetString(Name);
					std::replace(Text.begin(), Text.end(), '|', ' ');
					return std::istringstream(Text);
				};
				auto Counts = List("it_drop_count");
				auto Chances = List("it_drop_chance");
				double Expected = 0, Count, Chance;
				for(int i = 0; i < 5 && Counts >> Count && Chances >> Chance; ++i)
					Expected += ItemValues[Rows.GetInt("it_drop_" + std::to_string(i))] * Count * Chance / 100;
				const int MobLevel = std::max(1, Rows.GetInt("Level"));
				const auto Cells = MobScaling::Simulate(Number, Curve, Json{{"profile", Profile},
					{"scale", Rows.GetInt("Scale")}, {"context", "map"},
					{"mob_power", std::clamp(Rows.GetInt("Power"), Int("mobs.min_power", 1), Int("mobs.max_power", 10000))},
					{"boss", Rows.GetBoolean("Boss")}, {"mob_level", std::min(MobLevel, 10000)}});
				for(const auto &Cell : Cells)
				{
					const int Level = Cell["level"].get<int>();
					if(Cell["build"] == 1 && (Level == 10 || Level == 30 || Level == 60 || Level == 100))
					{
						const double Gold = Cell["gold"].get<double>();
						const double Threat = Cell["threat"].get<double>();
						const double Share = 100 * Expected / std::max(1., Expected + Gold);
						const double Xp = calculate_exp_gain(Level, MobLevel) *
							std::sqrt(Threat / Curve("targets.player_power_curve", MobLevel, 1));
						Data["fight"] = Cell;
						Data["xp"] = static_cast<int>(std::clamp(std::max(Xp, MobLevel * Number("rewards.exp_floor", 5) / 100), 1., 1000000.));
						Data["drop_share"] = Share;
						Data["drop_outside"] = Share > Number("targets.drop_share", 35);
						Data["gold_outside"] = Gold / Threat < Number("targets.gold_band.min", .03) ||
							Gold / Threat > Number("targets.gold_band.max", .06);
						Print(Data);
					}
				}
				continue;
			}
			else if(Type == "quest")
			{
				Data["gold"] = Rows.GetInt("Money");
				Data["xp"] = Rows.GetInt("Exp");
				const int Minutes = Rows.GetInt("EstimatedMinutes");
				const int Level = Rows.GetInt("RecommendedLevel");
				if(Minutes > 0 && Level > 0)
				{
					const double Hour = Rows.GetDouble("Money") * 60 / Minutes;
					const double Target = Curve("targets.gold_per_hour_curve", Level, 1);
					Data["gold_per_hour"] = Hour;
					Data["target"] = Target;
					Data["outside"] = std::abs(Hour / Target - 1) > Number("targets.tolerance", 35) / 100;
				}
				else
					Data["missing_estimate"] = true;
			}
			Print(Data);
		}
	}
	catch(const std::exception &Ex)
	{
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "content_dump", Ex.what());
	}
}

void Register(IConsole *pConsole)
{
	pConsole->Register("balance_fingerprint", "", CFGFLAG_SERVER | CFGFLAG_STORE, Fingerprint, pConsole, "Save reference combat grid");
	pConsole->Register("content_dump", "s[type] r[ids]", CFGFLAG_SERVER | CFGFLAG_STORE, ContentDump, pConsole, "Inspect up to 50 records");
	pConsole->Register("tuning_dump", "?s[filter]", CFGFLAG_SERVER | CFGFLAG_STORE, [](IConsole::IResult *pResult, void *pData) {
		Dump(static_cast<IConsole *>(pData), pResult->GetStringOr(0, ""));
	}, pConsole, "Show tuning values or active hash");
	pConsole->Register("tuning_reload", "", CFGFLAG_SERVER | CFGFLAG_STORE, [](IConsole::IResult *, void *pData) {
		std::string Error;
		const bool Ok = Reload(Error);
		const auto Message = Ok ? "Reloaded " + ActiveDigest() : "Reload failed, settings unchanged: " + Error;
		static_cast<IConsole *>(pData)->Print(IConsole::OUTPUT_LEVEL_STANDARD, "tuning", Message.c_str());
	}, pConsole, "Validate and reload tuning");
}
}
