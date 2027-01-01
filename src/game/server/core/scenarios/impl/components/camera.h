#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CAMERA_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CAMERA_H

#include "base.h"

class ScenarioCameraComponent : public PlayerAwareComponent
{
	enum class EEase { Linear, In, Out, InOut };
	struct Key
	{
		vec2 m_Pos;
		double m_Time;
		EEase m_Ease;
		int m_Tick {};
	};

	std::vector<Key> m_Keys;
	std::string m_FollowTag;
	std::optional<vec2> m_Anchor;
	bool m_Legacy;
	bool m_Smooth;
	double m_RestoreSeconds;
	int m_MaxTravelTicks {};
	int m_RestoreTicks {};
	int m_HoldTicks {};
	int64_t m_StartTick {};
	std::optional<int64_t> m_ArrivalTick;
	size_t m_Index {};

	static EEase ParseEase(const std::string& Ease);
	static float Interpolate(EEase Ease, float t);
	void FocusFirst(vec2 Target, int Now);
	vec2 RouteOffset(int Now);
	void OnStartImpl() override;
	void OnActiveImpl() override;
	void OnEndImpl() override;

protected:
	ScenarioCameraComponent(const nlohmann::json& j, bool Fixed);

public:
	static constexpr std::string_view Name = "camera";
	explicit ScenarioCameraComponent(const nlohmann::json& j) : ScenarioCameraComponent(j, false) {}
};

class ScenarioFollowCameraComponent final : public ScenarioCameraComponent
{
public:
	static constexpr std::string_view Name = "follow_camera";
	explicit ScenarioFollowCameraComponent(const nlohmann::json& j) : ScenarioCameraComponent(j, true) {}
};

#endif
