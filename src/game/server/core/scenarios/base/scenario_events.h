#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_EVENTS_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_EVENTS_H

#include "component.h"

#include <game/server/core/tools/event_listener.h>

class ScenarioEvents final : public IEventListener
{
	struct Trigger
	{
		Type m_Event {};
		bool m_Participant {};
		std::optional<int> m_EventID, m_BotID;
		std::string m_Tag;
		std::optional<CScenarioExpr> m_When;
		bool m_Once {}, m_Fired {};
		std::string m_Variable, m_Operation;
		ScenarioNumberField m_Value {};
		StepId m_Target;
	};

	ScenarioBase& m_Scenario;
	std::vector<Trigger> m_vTriggers;
	ScopedEventListener m_Listener;

	void Dispatch(Type Event, CPlayer* pSubject, int Value, std::optional<int> EventID = std::nullopt);
	void OnCharacterDeath(CPlayer* pVictim, CPlayer* pKiller, int Weapon) override;
	void OnCharacterDamage(CPlayer* pFrom, CPlayer* pTo, int Damage) override;
	void OnCharacterSpawn(CPlayer* pPlayer) override;
	void OnPlayerGotItem(CPlayer* pPlayer, CPlayerItem* pItem, int Got) override;
	void OnPlayerLostItem(CPlayer* pPlayer, CPlayerItem* pItem, int Lost) override;
	void OnPlayerCraftItem(CPlayer* pPlayer, CCraftItem* pCraft, int Amount, int Extra) override;
	void OnPlayerEquipItem(CPlayer* pPlayer, CPlayerItem* pItem) override;
	void OnPlayerUnequipItem(CPlayer* pPlayer, CPlayerItem* pItem) override;
	void OnPlayerEnchantItem(CPlayer* pPlayer, CPlayerItem* pItem) override;
	void OnPlayerQuestChangeState(CPlayer* pPlayer, CPlayerQuest* pQuest, QuestState NewState) override;
	void OnPlayerProfessionLevelUp(CPlayer* pPlayer, CProfession* pProfession, int OldLevel, int NewLevel) override;
	void OnBossSpawn(CPlayerBot* pBoss) override;
	void OnBossDeath(CPlayerBot* pBoss, const std::vector<std::pair<int, int>>& vSortedDamage, int TotalDamage) override;

public:
	explicit ScenarioEvents(ScenarioBase& Scenario, const nlohmann::json& Triggers);
	void Start() { m_Listener.Register(); }
};

#endif
