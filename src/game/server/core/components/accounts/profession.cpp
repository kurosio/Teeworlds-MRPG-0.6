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
		g_EventListenerManager.Notify<IEventListener::PlayerProfessionLevelUp>(pPlayer, this, OldLevel, m_Level);
	g_EventListenerManager.Notify<IEventListener::PlayerProfessionLeveling>(pPlayer, this, m_Level);
	pPlayer->ProgressBar(pProfessionName, m_Level, m_Experience, ExperienceNeed, Experience);
}

bool CProfession::Upgrade(AttributeIdentifier ID, int Units, int PricePerUnit)
{
	if(!m_Attributes.contains(ID))
		return false;

	const auto TotalPrice = Units * PricePerUnit;
	if(m_UpgradePoint < TotalPrice)
		return false;

	m_Attributes[ID] += Units;
	m_UpgradePoint -= TotalPrice;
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

	// reset by all attributes
	int RefundedPointsTotal = 0;
	for(auto& [ID, CurrentValue] : m_Attributes)
	{
		int InitialValue = (m_ProfessionType == PROFESSION_TYPE_OTHER ? 1 : 0);
		if(CurrentValue > InitialValue)
		{
			int PointsToRefund = CurrentValue - InitialValue;
			auto* pAttInfo = GS()->GetAttributeInfo(ID);

			PointsToRefund *= pAttInfo->GetUpgradePrice();
			m_UpgradePoint += PointsToRefund;
			RefundedPointsTotal += PointsToRefund;
			CurrentValue = InitialValue;

			// update player by raw attribute
			auto TotalAttribute = pPlayer->GetTotalRawAttributeValue(ID);
			pPlayer->UpdateTotalAttributeValue(ID, TotalAttribute);
		}
		else if(CurrentValue < InitialValue)
			CurrentValue = InitialValue;
	}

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
