#ifndef GAME_SERVER_CORE_ECONOMY_ECONOMY_H
#define GAME_SERVER_CORE_ECONOMY_ECONOMY_H

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <teeother/tools/nlohmann_json.h>

class Economy
{
public:
	static Economy& Get();
	static void Init();

	bool HasModel() const { return m_HasModel; }
	int GetVersion() const { return m_HasModel ? m_Version : 0; }

	int GetTierBase(int Tier) const;
	double GetAttrWeight(std::string_view Attr) const;
	double GetCurvePoint(std::string_view Curve, int Level) const;
	double GetTargetShare(std::string_view Group, std::string_view Key) const;

	double GetSellFactor() const;
	int GetCurrencyItemID() const;
	int GetTolerancePct() const;

private:
	struct SCurve
	{
		std::vector<int> m_vLevels;
		std::vector<double> m_vValues;
	};

	bool LoadModel();
	void ApplyModel(const nlohmann::json& Json);
	void Reset();

	int m_Version = 0;
	int m_CurrencyItemID = 0;
	int m_TolerancePct = 0;
	double m_SellFactor = 0.0;
	bool m_HasModel = false;
	std::string m_Name;

	std::map<int, int> m_TierBase;
	std::map<std::string, double, std::less<>> m_AttrWeight;
	std::map<std::string, SCurve, std::less<>> m_Curves;
	std::map<std::string, std::map<std::string, double, std::less<>>, std::less<>> m_Shares;
};

#endif // GAME_SERVER_CORE_ECONOMY_ECONOMY_H
