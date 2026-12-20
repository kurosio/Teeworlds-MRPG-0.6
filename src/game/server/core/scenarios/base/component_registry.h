#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_REGISTRY_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_REGISTRY_H

#include "component.h"
#include "scenario_base.h"

#include <base/system.h>

#include <map>
#include <memory>
#include <string_view>
#include <vector>

/**
 * @file component_registry.h
 * @brief The one place that knows which JSON `type` creates which component class.
 *
 * A component registers itself through ComponentRegistrar at static initialisation time, so
 * adding a component needs no edit here:
 * @code
 * // components/default.cpp
 * template struct ComponentRegistrar<ScenarioUseChatComponent>;
 * @endcode
 * After the server starts the registry is only read, which is why no locking is involved.
 *
 * The registry is also the one gate for component availability: it stores the `SceneKinds` and
 * `SceneForms` masks of every class and refuses a component that does not belong to the scenario
 * being built — a `dungeon_complete` in a universal scenario, a `group_set_lives` in a scene of
 * one player.
 *
 * The JSON name of a component says where it lives, so the name of a targeted type carries the
 * prefix of its scope (`group_`, `dungeon_`, `world_`) and a universal one carries none. The names
 * the blueprints used before that rule are kept as aliases here, in one table, so an old file
 * loads as it was written instead of losing its components.
 */

//! Every registered type must be a step component constructible from its blueprint JSON.
template<typename T>
concept IsComponent = std::is_base_of_v<IStepComponent, T> && std::is_constructible_v<T, const nlohmann::json&>;

class ComponentRegistry
{
	using FactoryFunc = std::function<std::unique_ptr<IStepComponent>(const nlohmann::json&)>;

	//! One registered JSON type: how to build it, and where it may be used.
	struct SFactory
	{
		FactoryFunc m_Factory;
		int m_SceneKinds {};
		int m_SceneForms {};
	};

	/**
	 * @brief An old JSON name of a component and the type that replaced it.
	 *
	 * `m_Preset` holds the fields the old name implied; a field the blueprint sets itself wins.
	 */
	struct SAlias
	{
		std::string_view m_Old;
		std::string_view m_New;
		nlohmann::json m_Preset {};
	};

	/**
	 * @brief The names that were renamed when the names started to say where a component lives.
	 *
	 * The three presets moved here as well: a door, the group lives and the quest gate exist once,
	 * and the names the dungeons, the world events and the tutorials were written with now point to
	 * that one type.
	 */
	static const std::vector<SAlias>& Aliases()
	{
		static const std::vector<SAlias> s_Aliases = {
			{"universal_door_control", "door_control"},
			{"dungeon_door_control", "door_control"},
			{"dungeon_activate_point", "activate_point"},
			{"universal_condition_item", "item_condition"},
			{"universal_pick_item_task", "pick_item_task"},
			{"universal_shootmarkers", "shootmarkers"},
			{"world_complete", "scenario_complete"},
			{"set_group_flags", "group_set_flags"},
			{"set_group_lives", "group_set_lives"},
			{"world_group_lives", "group_set_lives"},
			{"set_group_spawn", "group_set_spawn"},
			{"quest_condition", "dynamic_condition",
				{{"condition_type", "quest_state"}, {"step", -1}, {"show_progress", false}}},
		};

		return s_Aliases;
	}

	// heterogeneous lookup: the JSON name is a string_view, no temporary string per lookup
	std::map<std::string, SFactory, std::less<>> m_Factories;

	ComponentRegistry() = default;

public:
	static ComponentRegistry& GetInstance()
	{
		static ComponentRegistry Instance;
		return Instance;
	}

	ComponentRegistry(const ComponentRegistry&) = delete;
	ComponentRegistry& operator=(const ComponentRegistry&) = delete;

	/**
	 * @brief Registers a component class under its JSON name (T::Name).
	 *
	 * Two classes with the same JSON type would silently shadow each other, so a duplicate
	 * registration is reported and keeps the first class.
	 */
	template<IsComponent T>
	void Register()
	{
		const std::string_view Name = T::Name;
		if(Name.empty())
		{
			dbg_msg("scenario", "component class with an empty JSON name is not registered");
			return;
		}

		// the key is built once: the map owns it, the log message reuses it on a duplicate
		const std::string Key(Name);
		const auto [It, Inserted] = m_Factories.try_emplace(Key, SFactory {
			[](const nlohmann::json& j) -> std::unique_ptr<IStepComponent>
			{
				return std::make_unique<T>(j);
			},
			T::SceneKinds,
			T::SceneForms });

		if(!Inserted)
			dbg_msg("scenario", "component type '%s' is already registered, the duplicate is ignored", Key.c_str());
	}

	/**
	 * @brief Creates the component for one entry of a step's `components` array.
	 *
	 * A universal component is created everywhere, a targeted one only in its own kind, and a
	 * group one only in a group scenario: the blueprint keeps the entry, the step runs without it
	 * and the log says why (a `dungeon_complete` does not end a tutorial, a `group_set_lives` does
	 * not set the lives of a single player).
	 *
	 * @return nullptr for an unknown type or for a type of another kind or form (all logged): the
	 *         step simply runs without that component. A blueprint must never be able to take the
	 *         server down.
	 */
	std::unique_ptr<IStepComponent> Create(std::string_view Name, const nlohmann::json& ComponentJson, ScenarioBase* pScenario) const
	{
		// an old name says the same as its current one; the preset adds what the old name implied
		nlohmann::json AliasJson;
		const nlohmann::json* pJson = &ComponentJson;

		for(const auto& Alias : Aliases())
		{
			if(Alias.m_Old != Name)
				continue;

			dbg_msg("scenario", "component type '%s' is the old name of '%s'", std::string(Alias.m_Old).c_str(), std::string(Alias.m_New).c_str());
			Name = Alias.m_New;

			if(Alias.m_Preset.is_object())
			{
				AliasJson = ComponentJson;
				for(const auto& [Key, Value] : Alias.m_Preset.items())
				{
					if(!AliasJson.contains(Key))
						AliasJson[Key] = Value;
				}
				pJson = &AliasJson;
			}

			break;
		}

		const auto It = m_Factories.find(Name);
		if(It == m_Factories.end())
		{
			dbg_msg("scenario", "unknown component type '%s' is ignored", std::string(Name).c_str());
			return nullptr;
		}

		if(pScenario)
		{
			const int SceneKind = pScenario->GetSceneKind();
			if((It->second.m_SceneKinds & SceneKind) == 0)
			{
				dbg_msg("scenario", "component type '%s' belongs to a %s scenario and is skipped in a %s one",
					std::string(Name).c_str(), SceneKindName(It->second.m_SceneKinds), SceneKindName(SceneKind));
				return nullptr;
			}

			const int SceneForm = pScenario->IsGroupScenario() ? SCENARIOFORM_GROUP : SCENARIOFORM_SINGLE;
			if((It->second.m_SceneForms & SceneForm) == 0)
			{
				dbg_msg("scenario", "component type '%s' belongs to a %s scenario and is skipped in a %s one",
					std::string(Name).c_str(), ScenarioFormName(It->second.m_SceneForms), ScenarioFormName(SceneForm));
				return nullptr;
			}
		}

		// A blueprint may name a known component and give it the wrong field type (a string where
		// a number belongs, a list where an object belongs). The constructor of the component
		// reads the JSON and may throw: that is bad data, not a bug in the server, so the entry is
		// reported and dropped like any other invalid component.
		std::unique_ptr<IStepComponent> pComponent;
		try
		{
			pComponent = It->second.m_Factory(*pJson);
		}
		catch(const std::exception& e)
		{
			dbg_msg("scenario", "component type '%s' has invalid fields and is skipped: %s", std::string(Name).c_str(), e.what());
			return nullptr;
		}

		if(pComponent)
			pComponent->AttachTo(pScenario);

		return pComponent;
	}

	//! Number of registered types, used by the editor checks and by the log at start up.
	size_t GetRegisteredCount() const { return m_Factories.size(); }
};

/**
 * @struct ComponentRegistrar
 * @brief Registers T::Name once, during static initialisation of the translation unit.
 *
 * Usage is one line per component, collected in `components/default.cpp`: one list for every
 * JSON `type`, next to the headers the components live in.
 */
template<IsComponent T>
struct ComponentRegistrar
{
	static inline const bool ms_registered = []
	{
		ComponentRegistry::GetInstance().Register<T>();
		return true;
	}();
};

#endif
