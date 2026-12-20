#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_REGISTRY_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_REGISTRY_H

#include "component.h"
#include "scenario_base.h"

#include <base/system.h>

#include <map>
#include <memory>
#include <string_view>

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
 */

//! Every registered type must be a step component constructible from its blueprint JSON.
template<typename T>
concept IsComponent = std::is_base_of_v<IStepComponent, T> && std::is_constructible_v<T, const nlohmann::json&>;

class ComponentRegistry
{
	using FactoryFunc = std::function<std::unique_ptr<IStepComponent>(const nlohmann::json&)>;

	// heterogeneous lookup: the JSON name is a string_view, no temporary string per lookup
	std::map<std::string, FactoryFunc, std::less<>> m_Factories;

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

		const auto [It, Inserted] = m_Factories.try_emplace(std::string(Name), [](const nlohmann::json& j) -> std::unique_ptr<IStepComponent>
		{
			return std::make_unique<T>(j);
		});

		if(!Inserted)
			dbg_msg("scenario", "component type '%s' is already registered, the duplicate is ignored", std::string(Name).c_str());
	}

	/**
	 * @brief Creates the component for one entry of a step's `components` array.
	 *
	 * @return nullptr for an unknown type and for a component that does not accept the
	 *         scenario kind: both are logged, the step simply runs without that component.
	 *         A blueprint must never be able to take the server down.
	 */
	std::unique_ptr<IStepComponent> Create(std::string_view Name, const nlohmann::json& ComponentJson, ScenarioBase* pScenario) const
	{
		const auto It = m_Factories.find(Name);
		if(It == m_Factories.end())
		{
			dbg_msg("scenario", "unknown component type '%s' is ignored", std::string(Name).c_str());
			return nullptr;
		}

		std::unique_ptr<IStepComponent> pComponent = It->second(ComponentJson);
		if(!pComponent)
			return nullptr;

		pComponent->AttachTo(pScenario);
		if(!pComponent->SupportsScenario())
		{
			dbg_msg("scenario", "component '%s' does not support this scenario kind and is ignored", std::string(Name).c_str());
			return nullptr;
		}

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
