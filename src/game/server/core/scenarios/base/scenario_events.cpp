#include "scenario_events.h"

#include "scenario_base.h"

#include <game/server/core/components/crafting/craft_data.h>
#include <game/server/gamecontext.h>

namespace
{
struct SEventSpec
{
	std::string_view m_Name;
	IEventListener::Type m_Type;
	std::string_view m_IDFilter {};
};

constexpr SEventSpec EVENTS[] = {
	{"CharacterDeath", IEventListener::CharacterDeath},
	{"CharacterDamage", IEventListener::CharacterDamage},
	{"CharacterSpawn", IEventListener::CharacterSpawn},
	{"PlayerGotItem", IEventListener::PlayerGotItem, "item_id"},
	{"PlayerLostItem", IEventListener::PlayerLostItem, "item_id"},
	{"PlayerCraftItem", IEventListener::PlayerCraftItem, "item_id"},
	{"PlayerEquipItem", IEventListener::PlayerEquipItem, "item_id"},
	{"PlayerUnequipItem", IEventListener::PlayerUnequipItem, "item_id"},
	{"PlayerEnchantItem", IEventListener::PlayerEnchantItem, "item_id"},
	{"PlayerQuestChangeState", IEventListener::PlayerQuestChangeState, "quest_id"},
	{"PlayerProfessionLevelUp", IEventListener::PlayerProfessionLevelUp},
	{"BossSpawn", IEventListener::BossSpawn},
	{"BossDeath", IEventListener::BossDeath},
};

class EventExprContext final : public IScenarioExprContext
{
	ScenarioBase& m_Scenario;
	int m_Value;

public:
	EventExprContext(ScenarioBase& Scenario, int Value) : m_Scenario(Scenario), m_Value(Value) {}
	int Name(std::string_view Name) const override { return Name == "event_value" ? m_Value : m_Scenario.Name(Name); }
	int Variable(std::string_view Name) const override { return m_Scenario.Variable(Name); }
	int Random(int Min, int Max) override { return m_Scenario.Random(Min, Max); }
	int Tag(std::string_view Tag, bool Health) const override { return m_Scenario.Tag(Tag, Health); }
};
}

ScenarioEvents::ScenarioEvents(ScenarioBase& Scenario, const nlohmann::json& Triggers) : m_Scenario(Scenario)
{
	std::vector<Type> vEvents;
	for(const auto& Json : Triggers)
	{
		try
		{
			Trigger Entry;
			const auto Name = Json.at("event").get<std::string>();
			const auto Event = std::ranges::find(EVENTS, Name, &SEventSpec::m_Name);
			if(Event == std::end(EVENTS))
				throw std::invalid_argument("unknown event");
			Entry.m_Event = Event->m_Type;
			Entry.m_Once = Json.value("once", false);

			if(const auto Filter = Json.find("filter"); Filter != Json.end())
			{
				Entry.m_Participant = Filter->value("participant", false);
				Entry.m_Tag = Filter->value("tag", "");
				for(std::string_view Key : {"item_id", "quest_id"})
				{
					const auto ID = Filter->find(Key);
					if(ID == Filter->end())
						continue;
					if(Event->m_IDFilter != Key)
						throw std::invalid_argument(std::string(Key) + " is not supported by this event");
					if(!ID->is_number_integer() || ID->get<int64_t>() < 1 || ID->get<int64_t>() > std::numeric_limits<int>::max())
						throw std::invalid_argument(std::string(Key) + " must be a positive integer ID");
					Entry.m_EventID = ID->get<int>();
				}
				if(Filter->contains("bot_id"))
				{
					if(!Filter->at("bot_id").is_number_integer())
						throw std::invalid_argument("bot_id must be an integer");
					Entry.m_BotID = Filter->at("bot_id").get<int>();
				}
			}

			if(const auto When = Json.find("when"); When != Json.end())
			{
				std::string Error;
				Entry.m_When = CScenarioExpr::Parse(When->get_ref<const std::string&>(), &Error, true);
				if(!Entry.m_When)
					throw std::invalid_argument("when: " + Error);
			}

			if(Json.contains("goto") == Json.contains("do"))
				throw std::invalid_argument("choose exactly one of goto or do");
			if(Json.contains("goto"))
			{
				Entry.m_Target = Json.at("goto").get<std::string>();
				if(!m_Scenario.m_mSteps.contains(Entry.m_Target))
					throw std::invalid_argument("unknown goto step");
			}
			else
			{
				const auto& Action = Json.at("do");
				Entry.m_Variable = Action.at("variable").get<std::string>();
				if(Entry.m_Variable.empty() || Entry.m_Variable.size() > 48 ||
					Entry.m_Variable.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != std::string::npos ||
					(Entry.m_Variable.front() >= '0' && Entry.m_Variable.front() <= '9'))
					throw std::invalid_argument("invalid variable name");
				Entry.m_Operation = Action.value("operation", "set");
				if(Entry.m_Operation != "set" && Entry.m_Operation != "add" && Entry.m_Operation != "sub" &&
					Entry.m_Operation != "min" && Entry.m_Operation != "max")
					throw std::invalid_argument("invalid variable operation");
				Entry.m_Value = ParseScenarioNumberField(Action, "value", 0, true);
			}
			if(std::ranges::find(vEvents, Entry.m_Event) == vEvents.end())
				vEvents.push_back(Entry.m_Event);
			m_vTriggers.push_back(std::move(Entry));
		}
		catch(const std::exception& Error)
		{
			m_Scenario.m_InvalidBlueprint = true;
			dbg_msg("scenario", "scenario %d has invalid trigger: %s", m_Scenario.GetScenarioID(), Error.what());
		}
	}
	m_Listener.Init(this, vEvents);
}

void ScenarioEvents::Dispatch(Type Event, CPlayer* pSubject, int Value, std::optional<int> EventID)
{
	if(!m_Scenario.IsRunning() || !pSubject || !m_Scenario.GS() ||
		pSubject->GetCurrentWorldID() != m_Scenario.GS()->GetWorldID())
		return;

	EventExprContext Context(m_Scenario, Value);
	for(auto& Entry : m_vTriggers)
	{
		if(Entry.m_Event != Event || Entry.m_Fired || (Entry.m_EventID && Entry.m_EventID != EventID) ||
			(Entry.m_Participant && (pSubject->IsBot() || !m_Scenario.IsParticipant(pSubject->GetCID()))) ||
			(!Entry.m_Tag.empty() && !m_Scenario.IsTagged(Entry.m_Tag, *pSubject)))
			continue;
		if(Entry.m_BotID)
		{
			const auto* pBot = dynamic_cast<const CPlayerBot*>(pSubject);
			if(!pBot || pBot->GetBotID() != *Entry.m_BotID)
				continue;
		}
		if(Entry.m_When && !Entry.m_When->Eval(Context))
			continue;

		if(!Entry.m_Target.empty())
		{
			if(m_Scenario.m_QueuedStep)
				continue;
			m_Scenario.m_QueuedStep = Entry.m_Target;
		}
		else
			m_Scenario.UpdateVariable(Entry.m_Variable, Entry.m_Operation, EvalScenarioNumberField(Entry.m_Value, Context));
		Entry.m_Fired = Entry.m_Once;
	}
}

void ScenarioEvents::OnCharacterDeath(CPlayer* pVictim, CPlayer*, int)
{
	Dispatch(CharacterDeath, pVictim, 1);
}

void ScenarioEvents::OnCharacterDamage(CPlayer*, CPlayer* pTo, int Damage)
{
	Dispatch(CharacterDamage, pTo, Damage);
}

void ScenarioEvents::OnCharacterSpawn(CPlayer* pPlayer)
{
	Dispatch(CharacterSpawn, pPlayer, 1);
}

void ScenarioEvents::OnPlayerGotItem(CPlayer* pPlayer, CPlayerItem* pItem, int Got)
{
	if(pItem)
		Dispatch(PlayerGotItem, pPlayer, Got, pItem->GetID());
}

void ScenarioEvents::OnPlayerLostItem(CPlayer* pPlayer, CPlayerItem* pItem, int Lost)
{
	if(pItem)
		Dispatch(PlayerLostItem, pPlayer, Lost, pItem->GetID());
}

void ScenarioEvents::OnPlayerCraftItem(CPlayer* pPlayer, CCraftItem* pCraft, int Amount, int)
{
	if(pCraft)
		Dispatch(PlayerCraftItem, pPlayer, Amount, pCraft->GetItem()->GetID());
}

void ScenarioEvents::OnPlayerEquipItem(CPlayer* pPlayer, CPlayerItem* pItem)
{
	if(pItem)
		Dispatch(PlayerEquipItem, pPlayer, 1, pItem->GetID());
}

void ScenarioEvents::OnPlayerUnequipItem(CPlayer* pPlayer, CPlayerItem* pItem)
{
	if(pItem)
		Dispatch(PlayerUnequipItem, pPlayer, 1, pItem->GetID());
}

void ScenarioEvents::OnPlayerEnchantItem(CPlayer* pPlayer, CPlayerItem* pItem)
{
	if(pItem)
		Dispatch(PlayerEnchantItem, pPlayer, pItem->GetEnchant(), pItem->GetID());
}

void ScenarioEvents::OnPlayerQuestChangeState(CPlayer* pPlayer, CPlayerQuest* pQuest, QuestState NewState)
{
	if(pQuest)
		Dispatch(PlayerQuestChangeState, pPlayer, static_cast<int>(NewState), pQuest->GetID());
}

void ScenarioEvents::OnPlayerProfessionLevelUp(CPlayer* pPlayer, CProfession*, int, int NewLevel)
{
	Dispatch(PlayerProfessionLevelUp, pPlayer, NewLevel);
}

void ScenarioEvents::OnBossSpawn(CPlayerBot* pBoss)
{
	Dispatch(BossSpawn, pBoss, 1);
}

void ScenarioEvents::OnBossDeath(CPlayerBot* pBoss, const std::vector<std::pair<int, int>>&, int)
{
	Dispatch(BossDeath, pBoss, 1);
}
