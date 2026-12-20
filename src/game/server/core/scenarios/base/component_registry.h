#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_REGISTRY_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_REGISTRY_H

#include "scenario_base.h"

#include <base/system.h>

template<typename T>
concept IsComponent = std::is_base_of_v<IStepComponent, T>&& std::is_constructible_v<T, const nlohmann::json&>;

class ComponentRegistry
{
	ComponentRegistry() = default;
	~ComponentRegistry() = default;
	ComponentRegistry(const ComponentRegistry&) = delete;
	ComponentRegistry& operator=(const ComponentRegistry&) = delete;

public:
	using FactoryFunc = std::function<std::unique_ptr<IStepComponent>(const nlohmann::json&)>;
	static ComponentRegistry& GetInstance()
	{
		static ComponentRegistry Instance;
		return Instance;
	}

	template<IsComponent T>
	void Register(std::string_view name)
	{
		m_Factories[std::string(name)] = [](const nlohmann::json& j) -> std::unique_ptr<IStepComponent>
		{
			return std::make_unique<T>(j);
		};
	}

	/**
	 * @brief Creates a step component for the given scenario.
	 *
	 * Returns nullptr for an unknown type and for a component that does not accept the
	 * scenario kind (the component keeps the JSON name of a shared objective, so a
	 * blueprint may be opened by a scenario it was not designed for). Both cases are
	 * logged instead of crashing later on a null scenario.
	 */
	std::unique_ptr<IStepComponent> Create(std::string_view name, const nlohmann::json& j, ScenarioBase* pScenario) const
	{
		auto it = m_Factories.find(std::string(name));
		if(it == m_Factories.end())
		{
			dbg_msg("scenario", "unknown component type '%s' is ignored", std::string(name).c_str());
			return nullptr;
		}

		auto pComponent = it->second(j);
		if(!pComponent)
			return nullptr;

		pComponent->Init(pScenario);
		if(!pComponent->IsScenarioAccepted())
		{
			dbg_msg("scenario", "component '%s' does not support this scenario kind and is ignored", std::string(name).c_str());
			return nullptr;
		}

		return pComponent;
	}

private:
	std::map<std::string, FactoryFunc> m_Factories;
};

template<IsComponent T>
struct ComponentRegistrar
{
public:
    // executed at initialization
    static inline const bool registered = [] {
        ComponentRegistry::GetInstance().Register<T>(T::Name);
        return true;
    }();
};

#endif
