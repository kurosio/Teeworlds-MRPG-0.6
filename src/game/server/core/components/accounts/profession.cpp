#include <game/server/core/components/accounts/profession_bonuses.h>
#include <game/server/core/balance/tuning_store.h>
#include "profession.h"

#include "account_db.h"
#include <engine/server.h>

#include <game/server/entity_manager.h>
#include <game/server/gamecontext.h>
#include <game/server/core/components/achievements/achievement_data.h>

CGS* CProfession::GS() const
{
	return (CGS*)Instance::GameServerPlayer(m_ClientID);
}

CPlayer* CProfession::GetPlayer() const
{
	return GS()->GetPlayer(m_ClientID);
}

CProfession::CProfession(ProfessionIdentifier ProfID, int ProfessionType)
{
	m_Level = 1;
	m_Experience = 0;
	m_UpgradePoint = 0;
	m_ProfessionID = ProfID;
	m_ProfessionType = ProfessionType;
}

void CProfession::Init(int ClientID, const std::optional<std::string>& jsonData)
{
	m_ClientID = ClientID;

	// Missing records keep the constructor defaults. The account load stage
	// persists all such defaults in one batched statement after initialization.
	if(!jsonData.has_value())
		return;

	// loading from data
	mystd::json::parse(jsonData.value(), [this](nlohmann::json& json)
	{
		m_Level = json.value("level", 1);
		m_Experience = json.value("exp", 0);
		m_UpgradePoint = json.value("up", 0);

		// A key that is not a number is not an attribute: skip it instead of
		// throwing away the whole profession.
		const nlohmann::json Attributes = json.value("attributes", nlohmann::json::object());
		for(auto& [ID, Value] : Attributes.items())
		{
			int AttributeID = 0;
			if(std::from_chars(ID.data(), ID.data() + ID.size(), AttributeID).ec != std::errc())
				continue;
			m_Attributes[(AttributeIdentifier)AttributeID] = Value;
		}

		// The slots are read from the document itself: no dump, no second parse.
		m_EquippedSlots.load(json.value("equipped", nlohmann::json::object()));
	});
}

void CProfession::Save()
{
	// save to database
	const auto* pPlayer = GetPlayer();
	const auto Data = GetPreparedJsonString();
	const auto AccountID = pPlayer->Account()->GetID();
	AccountDb::SaveProfession(AccountID, (int)m_ProfessionID, Data);
}

void CProfession::AddExperience(uint64_t Experience)
{
	auto* pPlayer = GetPlayer();
	auto ExperienceNeed = TuningStore::Experience(m_Level);
	const char* pProfessionName = GetProfessionName(m_ProfessionID);
	g_EventListenerManager.Notify<IEventListener::PlayerProfessionExperience>(pPlayer, this, Experience);

	// append experience
	m_Experience += Experience;
	const int OldLevel = m_Level;

	// check level up
	while(m_Experience >= ExperienceNeed)
	{
		// implement level up
		m_Experience -= ExperienceNeed;
		m_Level++;
		m_UpgradePoint++;
		ExperienceNeed = TuningStore::Experience(m_Level);

		// post leveling visual effects and messages
		if(m_Experience < ExperienceNeed)
		{
			if(pPlayer->GetCharacter() && pPlayer->GetCharacter()->IsAlive())
			{
				GS()->CreateSound(pPlayer->GetCharacter()->m_Core.m_Pos, 4);
				GS()->CreateBirthdayEffect(pPlayer->GetCharacter()->m_Core.m_Pos, m_ClientID);
				GS()->EntityManager()->Text(pPlayer->GetCharacter()->m_Core.m_Pos + vec2(0, -40), 40, pProfessionName);
			}

			GS()->Chat(m_ClientID, "'{}' Level UP. Now Level {}!", pProfessionName, m_Level);
			GS()->Core()->SaveAccount(pPlayer, SAVE_PROFESSION);
			Save();
		}
	}

	// randomly save the account stats
	if(rand() % 2 == 0)
	{
		Save();
	}

	// notify listener & progress bar
	if(m_Level > OldLevel)
	{
		const auto ID = ProfessionBonuses::Specialty(m_ProfessionID);
		if(ID != AttributeIdentifier::Unknown && ProfessionBonuses::Points(OldLevel) != ProfessionBonuses::Points(m_Level))
		{
			pPlayer->Attributes().Invalidate();
			pPlayer->Attributes().Refresh(ID);
		}
		g_EventListenerManager.Notify<IEventListener::PlayerProfessionLevelUp>(pPlayer, this, OldLevel, m_Level);
	}
	g_EventListenerManager.Notify<IEventListener::PlayerProfessionLeveling>(pPlayer, this, m_Level);
	pPlayer->ProgressBar(pProfessionName, m_Level, m_Experience, ExperienceNeed, Experience);
}

bool CProfession::Upgrade(AttributeIdentifier ID, int Units, int PricePerUnit)
{
	auto It = m_Attributes.find(ID);
	if(It == m_Attributes.end() || Units <= 0 || PricePerUnit <= 0 || Units > m_UpgradePoint / PricePerUnit)
		return false;
	if(It->second > std::numeric_limits<int>::max() - Units)
		return false;

	It->second += Units;
	m_UpgradePoint -= Units * PricePerUnit;
	Save();
	return true;
}

void CProfession::ResetUpgrades()
{
	auto* pPlayer = GetPlayer();
	if(m_Attributes.empty())
	{
		GS()->Chat(m_ClientID, "This profession has no attributes to reset.");
		return;
	}

	const int InitialValue = m_ProfessionType == PROFESSION_TYPE_OTHER ? 1 : 0;
	int RefundedPointsTotal = 0;
	for(const auto& [ID, CurrentValue] : m_Attributes)
	{
		if(CurrentValue <= InitialValue)
			continue;
		const int Price = GS()->GetAttributeInfo(ID)->GetUpgradePrice();
		const int64_t Refund = int64_t(CurrentValue - InitialValue) * Price;
		if(Price < 0 || Refund > std::numeric_limits<int>::max() - RefundedPointsTotal)
			return;
		RefundedPointsTotal += static_cast<int>(Refund);
	}
	if(m_UpgradePoint > std::numeric_limits<int>::max() - RefundedPointsTotal)
		return;

	for(auto& [ID, CurrentValue] : m_Attributes)
		CurrentValue = InitialValue;
	m_UpgradePoint += RefundedPointsTotal;
	pPlayer->Attributes().Invalidate();
	for(const auto& [ID, Value] : m_Attributes)
		pPlayer->Attributes().Refresh(ID);

	// information
	if(RefundedPointsTotal > 0)
	{
		GS()->Chat(m_ClientID, "Upgrades have been reset. You received {} points back.", RefundedPointsTotal);
		GS()->Chat(m_ClientID, "You now have {} total upgrade points.", m_UpgradePoint);
		Save();
		return;
	}

	GS()->Chat(m_ClientID, "No upgrade points were refunded. Attributes may already be at their base values.");
}


std::string CProfession::GetPreparedJsonString() const
{
	nlohmann::json json;
	json["level"] = m_Level;
	json["exp"] = m_Experience;
	json["up"] = m_UpgradePoint;
	for(auto [ID, Value] : m_Attributes)
	{
		json["attributes"][std::to_string((int)ID)] = Value;
	}

	json["equipped"] = m_EquippedSlots.dumpJson();
	return json.dump();
}
