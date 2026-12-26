#include "economy.h"

#include <base/system.h>
#include <engine/server/db/db_async.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <utility>

namespace
{
	constexpr Db::EKind KIND = Db::KindOfTable("tw_economy_model");
	constexpr int MAX_TIER = 1000000;
	constexpr int MAX_LEVEL = 1000000;
	constexpr double MAX_CURVE_VALUE = 1e12;
	constexpr double SHARE_TOLERANCE = 0.01;
	constexpr double SHARE_EPSILON = 1e-9;

	struct CValidationError
	{
		std::string m_Reason;
	};

	[[noreturn]] void Fail(std::string Reason)
	{
		throw CValidationError{std::move(Reason)};
	}

	void OnlyKeys(const nlohmann::json& Obj, std::initializer_list<const char*> Keys, const std::string& Path)
	{
		if(!Obj.is_object())
			Fail(Path + " must be an object");
		for(const auto& Item : Obj.items())
		{
			const bool Known = std::any_of(Keys.begin(), Keys.end(), [&Item](const char* pKey) { return Item.key() == pKey; });
			if(!Known)
				Fail(Path + "." + Item.key() + " is unknown; new fields require a schema version bump");
		}
	}

	const nlohmann::json& Required(const nlohmann::json& Parent, const char* pKey, std::string_view Path)
	{
		const auto It = Parent.find(pKey);
		if(It == Parent.end())
			Fail(std::string(Path) + " is required");
		return *It;
	}

	const nlohmann::json& Object(const nlohmann::json& Parent, const char* pKey, std::string_view Path)
	{
		const nlohmann::json& Value = Required(Parent, pKey, Path);
		if(!Value.is_object())
			Fail(std::string(Path) + " must be an object");
		return Value;
	}

	double NumberValue(const nlohmann::json& Value, const std::string& Path, double Min, double Max)
	{
		if(!Value.is_number())
			Fail(Path + " must be a number");
		const double Number = Value.get<double>();
		if(!std::isfinite(Number) || Number < Min || Number > Max)
			Fail(Path + " is outside the allowed range");
		return Number;
	}

	double Number(const nlohmann::json& Parent, const char* pKey, double Min, double Max, const std::string& Path)
	{
		return NumberValue(Required(Parent, pKey, Path), Path, Min, Max);
	}

	int IntegerValue(const nlohmann::json& Value, const std::string& Path, int Min, int Max)
	{
		if(!Value.is_number_integer())
			Fail(Path + " must be an integer");
		const int64_t Number = Value.get<int64_t>();
		if(Number < Min || Number > Max)
			Fail(Path + " is outside the allowed range");
		return static_cast<int>(Number);
	}

	int Integer(const nlohmann::json& Parent, const char* pKey, int Min, int Max, const std::string& Path)
	{
		return IntegerValue(Required(Parent, pKey, Path), Path, Min, Max);
	}

	std::string String(const nlohmann::json& Parent, const char* pKey, const std::string& Path)
	{
		const nlohmann::json& Value = Required(Parent, pKey, Path);
		if(!Value.is_string())
			Fail(Path + " must be a string");
		return Value.get<std::string>();
	}

	int TierKey(const std::string& Key, const std::string& Path)
	{
		if(Key.empty() || Key.size() > 16)
			Fail(Path + " has an invalid tier");
		int Value = 0;
		for(const char C : Key)
		{
			if(C < '0' || C > '9')
				Fail(Path + " must contain a non-negative tier");
			const int Digit = C - '0';
			if(Value > (MAX_TIER - Digit) / 10)
				Fail(Path + " is outside the allowed range");
			Value = Value * 10 + Digit;
		}
		return Value;
	}

	void ValidateNumberMap(const nlohmann::json& Obj, double Min, double Max, const std::string& Path)
	{
		if(Obj.empty())
			Fail(Path + " must not be empty");
		for(const auto& Item : Obj.items())
		{
			if(Item.key().empty())
				Fail(Path + " contains an empty name");
			NumberValue(Item.value(), Path + "." + Item.key(), Min, Max);
		}
	}

	void ValidateShareGroup(const nlohmann::json& Obj, const std::string& Path)
	{
		if(Obj.empty())
			Fail(Path + " must not be empty");
		double Sum = 0.0;
		for(const auto& Item : Obj.items())
		{
			if(Item.key().empty())
				Fail(Path + " contains an empty source");
			Sum += NumberValue(Item.value(), Path + "." + Item.key(), 0.0, 1.0);
		}
		if(!std::isfinite(Sum) || std::fabs(Sum - 1.0) > SHARE_TOLERANCE + SHARE_EPSILON)
			Fail(Path + " must sum to 1.0 (+-0.01)");
	}

	void ValidateCurve(const nlohmann::json& Curve, const std::string& Path)
	{
		OnlyKeys(Curve, {"level", "value"}, Path);
		const nlohmann::json& Levels = Required(Curve, "level", Path + ".level");
		const nlohmann::json& Values = Required(Curve, "value", Path + ".value");
		if(!Levels.is_array() || !Values.is_array() || Levels.size() != Values.size() || Levels.size() < 2)
			Fail(Path + " needs equal level/value arrays with at least two points");

		int PreviousLevel = 0;
		for(size_t i = 0; i < Levels.size(); ++i)
		{
			const std::string Index = std::to_string(i);
			const int Level = IntegerValue(Levels[i], Path + ".level[" + Index + "]", 1, MAX_LEVEL);
			if(i > 0 && Level <= PreviousLevel)
				Fail(Path + ".level must strictly increase");
			PreviousLevel = Level;
			NumberValue(Values[i], Path + ".value[" + Index + "]", 0.0, MAX_CURVE_VALUE);
		}
	}

	void ValidateModel(const nlohmann::json& Json)
	{
		if(!Json.is_object())
			Fail("model must be an object");
		OnlyKeys(Json, {"meta", "currency", "value", "curves", "shares", "tolerance_pct"}, "model");

		const nlohmann::json& Meta = Object(Json, "meta", "meta");
		OnlyKeys(Meta, {"version", "name", "note"}, "meta");
		Integer(Meta, "version", 1, 1000000, "meta.version");
		String(Meta, "name", "meta.name");
		String(Meta, "note", "meta.note");

		const nlohmann::json& Currency = Object(Json, "currency", "currency");
		OnlyKeys(Currency, {"gold_item_id"}, "currency");
		Integer(Currency, "gold_item_id", 1, 1000000, "currency.gold_item_id");

		const nlohmann::json& Value = Object(Json, "value", "value");
		OnlyKeys(Value, {"tier_map", "tier_base", "attr_weight", "sell_factor"}, "value");

		const nlohmann::json& TierMap = Object(Value, "tier_map", "value.tier_map");
		if(TierMap.empty())
			Fail("value.tier_map must not be empty");
		for(const auto& Item : TierMap.items())
		{
			if(Item.key().empty())
				Fail("value.tier_map contains an empty group");
			const std::string Path = "value.tier_map." + Item.key();
			if(Item.value().is_string())
				TierKey(Item.value().get<std::string>(), Path);
			else
				IntegerValue(Item.value(), Path, 0, MAX_TIER);
		}

		const nlohmann::json& TierBase = Object(Value, "tier_base", "value.tier_base");
		if(TierBase.empty())
			Fail("value.tier_base must not be empty");
		for(const auto& Item : TierBase.items())
		{
			const std::string Path = "value.tier_base." + Item.key();
			TierKey(Item.key(), Path);
			IntegerValue(Item.value(), Path, 0, 1000000000);
		}
		if(TierBase.find("0") == TierBase.end())
			Fail("value.tier_base.0 is required");

		ValidateNumberMap(Object(Value, "attr_weight", "value.attr_weight"), 0.0, 1000.0, "value.attr_weight");
		Number(Value, "sell_factor", 0.0, 1.0, "value.sell_factor");

		const nlohmann::json& Curves = Object(Json, "curves", "curves");
		OnlyKeys(Curves, {"income_per_hour", "gold_hold"}, "curves");
		ValidateCurve(Object(Curves, "income_per_hour", "curves.income_per_hour"), "curves.income_per_hour");
		ValidateCurve(Object(Curves, "gold_hold", "curves.gold_hold"), "curves.gold_hold");

		const nlohmann::json& Shares = Object(Json, "shares", "shares");
		OnlyKeys(Shares, {"faucets", "sinks"}, "shares");
		ValidateShareGroup(Object(Shares, "faucets", "shares.faucets"), "shares.faucets");
		ValidateShareGroup(Object(Shares, "sinks", "shares.sinks"), "shares.sinks");

		Integer(Json, "tolerance_pct", 0, 100, "tolerance_pct");
	}

	std::string LogText(std::string Text)
	{
		for(char& C : Text)
		{
			if(C == '\n' || C == '\r' || C == '\t')
				C = ' ';
		}
		if(Text.size() > 200)
			Text.resize(200);
		return Text;
	}
}

Economy& Economy::Get()
{
	static Economy s_Instance;
	return s_Instance;
}

void Economy::Init()
{
	static std::once_flag s_Once;
	std::call_once(s_Once, [] { Get().LoadModel(); });
}

bool Economy::LoadModel()
{
	Reset();
	std::string Error = "no active model";
	try
	{
		// This blocking read is confined to server startup; gameplay never calls it.
		Db::CResultSet Result = Db::Query(KIND,
			"SELECT Doc FROM tw_economy_model WHERE Active = ? ORDER BY UpdatedAt DESC, ID DESC LIMIT 1",
			Db::Bind(1)).Result();
		if(!Result.Ok())
			Error = "database: " + Result.Error().ToString();
		else if(!Result.HasRows())
			Error = "no active model";
		else
		{
			const nlohmann::json Json = nlohmann::json::parse(Result.GetString("Doc"));
			ValidateModel(Json);
			ApplyModel(Json);
		}
	}
	catch(const CValidationError& E)
	{
		Error = E.m_Reason;
	}
	catch(const std::exception& E)
	{
		Error = E.what();
	}
	catch(...)
	{
		Error = "unknown error";
	}

	if(!m_HasModel)
		Reset();
	if(m_HasModel)
	{
		const std::string Name = LogText(m_Name);
		dbg_msg("economy", "model v%d loaded (%s)", m_Version, Name.c_str());
	}
	else
	{
		const std::string Reason = LogText(Error);
		dbg_msg("economy", "model unavailable, defaults in use (%s)", Reason.c_str());
	}
	return m_HasModel;
}

void Economy::Reset()
{
	m_Version = 0;
	m_CurrencyItemID = 0;
	m_TolerancePct = 0;
	m_SellFactor = 0.0;
	m_HasModel = false;
	m_Name.clear();
	m_TierBase.clear();
	m_AttrWeight.clear();
	m_Curves.clear();
	m_Shares.clear();
}

void Economy::ApplyModel(const nlohmann::json& Json)
{
	const nlohmann::json& Meta = Json.at("meta");
	m_Version = Meta.at("version").get<int>();
	m_Name = Meta.at("name").get<std::string>();
	m_CurrencyItemID = Json.at("currency").at("gold_item_id").get<int>();

	const nlohmann::json& Value = Json.at("value");
	for(const auto& Item : Value.at("tier_base").items())
		m_TierBase[TierKey(Item.key(), "value.tier_base")] = Item.value().get<int>();
	for(const auto& Item : Value.at("attr_weight").items())
		m_AttrWeight[Item.key()] = Item.value().get<double>();
	m_SellFactor = Value.at("sell_factor").get<double>();

	for(const char* pCurve : {"income_per_hour", "gold_hold"})
	{
		const nlohmann::json& Curve = Json.at("curves").at(pCurve);
		SCurve S;
		S.m_vLevels.reserve(Curve.at("level").size());
		S.m_vValues.reserve(Curve.at("value").size());
		for(size_t i = 0; i < Curve.at("level").size(); ++i)
		{
			S.m_vLevels.push_back(Curve.at("level").at(i).get<int>());
			S.m_vValues.push_back(Curve.at("value").at(i).get<double>());
		}
		m_Curves[pCurve] = std::move(S);
	}

	for(const char* pGroup : {"faucets", "sinks"})
	{
		std::map<std::string, double, std::less<>> Group;
		for(const auto& Item : Json.at("shares").at(pGroup).items())
			Group[Item.key()] = Item.value().get<double>();
		m_Shares[pGroup] = std::move(Group);
	}

	m_TolerancePct = Json.at("tolerance_pct").get<int>();
	m_HasModel = true;
}

int Economy::GetTierBase(int Tier) const
{
	if(!m_HasModel)
		return 0;
	const auto It = m_TierBase.find(Tier);
	return It != m_TierBase.end() ? It->second : 0;
}

double Economy::GetAttrWeight(std::string_view Attr) const
{
	if(!m_HasModel)
		return 0.0;
	const auto It = m_AttrWeight.find(Attr);
	return It != m_AttrWeight.end() ? It->second : 0.0;
}

double Economy::GetCurvePoint(std::string_view Curve, int Level) const
{
	if(!m_HasModel)
		return 0.0;
	const auto It = m_Curves.find(Curve);
	if(It == m_Curves.end() || It->second.m_vLevels.empty())
		return 0.0;

	const SCurve& rCurve = It->second;
	if(Level <= rCurve.m_vLevels.front())
		return rCurve.m_vValues.front();
	if(Level >= rCurve.m_vLevels.back())
		return rCurve.m_vValues.back();

	const auto Up = std::upper_bound(rCurve.m_vLevels.begin(), rCurve.m_vLevels.end(), Level);
	const size_t Hi = static_cast<size_t>(std::distance(rCurve.m_vLevels.begin(), Up));
	const int L0 = rCurve.m_vLevels[Hi - 1];
	const int L1 = rCurve.m_vLevels[Hi];
	const double V0 = rCurve.m_vValues[Hi - 1];
	const double V1 = rCurve.m_vValues[Hi];
	const double T = static_cast<double>(Level - L0) / static_cast<double>(L1 - L0);
	return V0 + T * (V1 - V0);
}

double Economy::GetTargetShare(std::string_view Group, std::string_view Key) const
{
	if(!m_HasModel)
		return 0.0;
	const auto ItGroup = m_Shares.find(Group);
	if(ItGroup == m_Shares.end())
		return 0.0;
	const auto ItKey = ItGroup->second.find(Key);
	return ItKey != ItGroup->second.end() ? ItKey->second : 0.0;
}

double Economy::GetSellFactor() const
{
	return m_HasModel ? m_SellFactor : 0.0;
}

int Economy::GetCurrencyItemID() const
{
	return m_HasModel ? m_CurrencyItemID : 0;
}

int Economy::GetTolerancePct() const
{
	return m_HasModel ? m_TolerancePct : 0;
}
