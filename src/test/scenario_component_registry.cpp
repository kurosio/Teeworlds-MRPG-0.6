#include <gtest/gtest.h>

#include <teeother/stdafx_shared.h>
#include <game/gamecore.h>

#include <game/server/core/scenarios/base/component_registry.h>

namespace
{
class RegistryTestComponent final : public IStepComponent
{
public:
	explicit RegistryTestComponent(const nlohmann::json& j)
	{
		if(!j.is_object() || (j.contains("value") && !j["value"].is_number_integer()))
			throw std::invalid_argument("value must be an integer");
	}

	static constexpr std::string_view Name = "registry_test_component";
};
}

TEST(ScenarioComponentRegistry, CreatesARegisteredComponent)
{
	auto& Registry = ComponentRegistry::GetInstance();
	Registry.Register<RegistryTestComponent>();

	const auto Result = Registry.Create(RegistryTestComponent::Name, nlohmann::json {
		{"value", 42}}, nullptr);

	EXPECT_EQ(Result.m_Status, ComponentCreateStatus::Created);
	EXPECT_NE(Result.m_Component, nullptr);
}

TEST(ScenarioComponentRegistry, RejectsInvalidFieldsAndUnknownTypes)
{
	auto& Registry = ComponentRegistry::GetInstance();
	Registry.Register<RegistryTestComponent>();

	const auto InvalidFields = Registry.Create(RegistryTestComponent::Name, nlohmann::json {
		{"value", "not a number"}}, nullptr);
	EXPECT_EQ(InvalidFields.m_Status, ComponentCreateStatus::InvalidBlueprint);
	EXPECT_EQ(InvalidFields.m_Component, nullptr);

	const auto Unknown = Registry.Create("component_that_does_not_exist", nlohmann::json::object(), nullptr);
	EXPECT_EQ(Unknown.m_Status, ComponentCreateStatus::InvalidBlueprint);
	EXPECT_EQ(Unknown.m_Component, nullptr);
}

[executed on device: Home-PC (bda2fd5e-9e7c-4e47-9334-86719a030fec)]