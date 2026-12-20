#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_WORLD_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_SCENARIO_WORLD_H

#include <scenarios/base/scenario_base_world.h>
#include <game/server/core/tools/event_listener.h>

/**
 * @brief World scenario: the blueprint of a world event plus the death rule of its group.
 *
 * The steps, the doors and the objectives come from the base class and the components; this
 * class only subscribes to character deaths, which is where a world scenario spends lives.
 */
class CWorldScenario : public WorldScenarioBase, public IEventListener
{
	ScopedEventListener m_EventListener {};

public:
	explicit CWorldScenario(const nlohmann::json& Blueprint) { SetBlueprint(Blueprint); }

	std::string_view CompletionComponent() const override { return "world_complete"; }

protected:
	void OnScenarioStart() override;
	void OnScenarioEnd() override;
	void OnCharacterDeath(CPlayer* pVictim, CPlayer* pKiller, int Weapon) override;
};

#endif
