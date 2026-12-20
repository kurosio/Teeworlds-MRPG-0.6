#include "scenario_universal.h"

#include <game/server/gamecontext.h>

#include <game/server/core/scenarios/base/component_registry.h>

namespace
{
	class UniversalDoorControlComponent final : public Component<CUniversalScenario, UniversalDoorControlComponent>
	{
		enum class DoorAction { Create, Remove };
		std::string m_Key {};
		vec2 m_Pos {};
		DoorAction m_Action {};

	public:
		explicit UniversalDoorControlComponent(const nlohmann::json& j)
		{
			InitBaseJsonField(j);
			m_Key = j.value("key", "");
			m_Pos = j.value("position", vec2 {});
			m_Action = j.value("action", "create") == "remove" ? DoorAction::Remove : DoorAction::Create;
		}

		DECLARE_COMPONENT_NAME("universal_door_control")

	private:
		void OnStartImpl() override
		{
			if(m_Key.empty())
			{
				Finish();
				return;
			}

			if(m_Action == DoorAction::Create)
				Scenario()->CreatePersonalDoor(m_Key, m_Pos);
			else
				Scenario()->RemovePersonalDoor(m_Key);
			Finish();
		}
	};

	class UniversalConditionItemComponent final : public Component<CUniversalScenario, UniversalConditionItemComponent>
	{
		int m_ItemID {};
		int m_Required {};
		bool m_Remove {};
		bool m_ShowProgress {};

	public:
		explicit UniversalConditionItemComponent(const nlohmann::json& j)
		{
			InitBaseJsonField(j);
			m_ItemID = j.value("item_id", -1);
			m_Required = j.value("required", 0);
			m_Remove = j.value("remove", false);
			m_ShowProgress = j.value("show_progress", false);
		}

		DECLARE_COMPONENT_NAME("universal_condition_item")

	private:
		void OnActiveImpl() override
		{
			auto* pPlayer = Scenario()->GetPlayer();
			if(!pPlayer || m_ItemID < 0)
				return;

			auto* pItem = pPlayer->GetItem(m_ItemID);
			if(!pItem)
				return;

			if(m_ShowProgress && Server()->Tick() % Server()->TickSpeed() == 0)
				GS()->Broadcast(Scenario()->GetClientID(), BroadcastPriority::GameBasicStats, Server()->TickSpeed(),
					"Objective: to get {} ({} of {}).", pItem->Info()->GetName(), pItem->GetValue(), m_Required);

			if(pItem->GetValue() >= m_Required)
			{
				if(m_Remove)
					pItem->Remove(m_Required);
				Finish();
			}
		}
	};

}

template struct ComponentRegistrar<UniversalDoorControlComponent>;
template struct ComponentRegistrar<UniversalConditionItemComponent>;

CUniversalScenario::CUniversalScenario(const nlohmann::json& jsonData)
	: PlayerScenarioBase()
{
	m_JsonData = jsonData;
}

CUniversalScenario::~CUniversalScenario()
{
	m_vpPersonalDoors.clear();
}

bool CUniversalScenario::OnStopConditions()
{
	return PlayerScenarioBase::OnStopConditions() || !GS()->GetPlayerChar(m_ClientID);
}

void CUniversalScenario::OnSetupScenario()
{
	if(!m_JsonData.is_object() || !m_JsonData.contains("steps") || !m_JsonData["steps"].is_array())
		return;

	// start step by first
	const auto& steps = m_JsonData["steps"];
	if(!steps.empty())
		m_StartStepId = steps[0].value("id", "");

	// setup all steps
	for(const auto& step : steps)
		ProcessStep(step);
}

void CUniversalScenario::ProcessStep(const nlohmann::json& stepJson)
{
	if(!stepJson.is_object())
		return;

	StepId id = stepJson.value("id", "");
	if(id.empty() || !stepJson.contains("components") || !stepJson["components"].is_array())
		return;

	auto& newStep = AddStep(id,
		stepJson.value("msg_info", ""),
		stepJson.value("delay", -1));
	SetupStep(newStep, stepJson);
}

void CUniversalScenario::CreatePersonalDoor(const std::string& key, const vec2& pos)
{
	m_vpPersonalDoors[key].m_Pos = pos;
	m_vpPersonalDoors[key].m_EntPtr = std::make_unique<CEntityPersonalDoor>(&GS()->m_World, GetClientID(), pos, vec2(0, -1));
}

void CUniversalScenario::RemovePersonalDoor(const std::string& key)
{
	if(m_vpPersonalDoors.contains(key))
		m_vpPersonalDoors.erase(key);
}

