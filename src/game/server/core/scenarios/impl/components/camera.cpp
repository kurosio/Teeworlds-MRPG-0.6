#include "camera.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <cmath>

namespace
{
	// A normal client receives one snapshot every two server ticks.
	constexpr int MinVisibleTicks = 2;

	bool ValidPosition(vec2 Position)
	{
		return std::abs(double(Position.x)) <= std::numeric_limits<int>::max() &&
			std::abs(double(Position.y)) <= std::numeric_limits<int>::max();
	}
}

ScenarioCameraComponent::EEase ScenarioCameraComponent::ParseEase(const std::string& Ease)
{
	if(Ease == "linear") return EEase::Linear;
	if(Ease == "ease_in") return EEase::In;
	if(Ease == "ease_out") return EEase::Out;
	if(Ease == "ease_in_out") return EEase::InOut;
	throw std::invalid_argument("invalid camera ease");
}

float ScenarioCameraComponent::Interpolate(EEase Ease, float t)
{
	switch(Ease)
	{
	case EEase::In: return t * t;
	case EEase::Out: return t * (2.f - t);
	case EEase::InOut: return t * t * (3.f - 2.f * t);
	default: return t;
	}
}

ScenarioCameraComponent::ScenarioCameraComponent(const nlohmann::json& j, bool Fixed)
	: m_FollowTag(j.value("follow_tag", "")), m_Legacy(Fixed || j.value("mode", "track") == "legacy"),
	  m_Smooth(j.value("smooth", true)),
	  m_RestoreSeconds(ParseScenarioSeconds(j, "restore_seconds", m_Legacy && !m_Smooth ? 0.0 : 0.5))
{
	InitCommonFields(j);
	if(!Fixed && !m_Legacy && j.value("mode", "track") != "track")
		throw std::invalid_argument("invalid camera mode");
	if(Fixed || (m_Legacy && !j.contains("keys")))
	{
		const auto Position = j.value("position", vec2 {});
		if(!ValidPosition(Position))
			throw std::invalid_argument("invalid camera position");
		m_Keys.push_back({Position, 0, EEase::InOut});
		return;
	}

	const auto& Keys = j.at("keys");
	if(!Keys.is_array() || Keys.empty() || Keys.size() > 128)
		throw std::invalid_argument("camera needs 1..128 keys");
	m_Keys.reserve(Keys.size());
	for(const auto& Json : Keys)
	{
		const auto& Pos = Json.at("pos");
		const vec2 Position(Pos.at("x").get<float>(), Pos.at("y").get<float>());
		const double Time = ParseScenarioSeconds(Json, "t");
		if(!Json.contains("t") || !ValidPosition(Position) || (!m_Keys.empty() && Time <= m_Keys.back().m_Time))
			throw std::invalid_argument("invalid camera position or key time");
		m_Keys.push_back({Position, Time, ParseEase(Json.value("ease", m_Legacy ? "ease_in_out" : "linear"))});
	}
}

void ScenarioCameraComponent::OnStartImpl()
{
	m_Index = 0;
	m_Anchor.reset();
	m_ArrivalTick.reset();
	m_StartTick = Server()->Tick();
	m_HoldTicks = std::exchange(m_ExecutionTimeTick, 0);
	const int Speed = Server()->TickSpeed();
	m_MaxTravelTicks = Speed + Speed / 2;
	m_RestoreTicks = std::min(ScenarioSecondsToTicks(m_RestoreSeconds, Speed), m_MaxTravelTicks);
	for(auto& Keyframe : m_Keys)
		Keyframe.m_Tick = ScenarioSecondsToTicks(Keyframe.m_Time, Speed);
	OnActiveImpl();
}

void ScenarioCameraComponent::FocusFirst(vec2 Target, int Now)
{
	if(!ValidPosition(Target))
	{
		Finish();
		return;
	}

	bool Arrived = true;
	const int Speed = Server()->TickSpeed();
	ForEachScenarioPlayer([&](CPlayer* pPlayer)
	{
		Arrived &= pPlayer->LockedView().Focus(Target, m_Legacy && m_Smooth, Now, Speed, m_RestoreTicks, this, pPlayer->m_ViewPos);
	});
	if(Arrived)
	{
		m_StartTick = Now;
		m_ArrivalTick = Now;
	}
}

vec2 ScenarioCameraComponent::RouteOffset(int Now)
{
	const auto& Current = m_Keys[m_Index];
	const int64_t Elapsed = Now - m_StartTick - Current.m_Tick;
	const int64_t SinceArrival = Now - *m_ArrivalTick;
	if(m_Index + 1 == m_Keys.size())
	{
		if(Elapsed >= 0 && SinceArrival >= std::max(MinVisibleTicks, m_HoldTicks))
			Finish();
		return Current.m_Pos;
	}
	if(Elapsed <= 0 || SinceArrival < MinVisibleTicks)
		return Current.m_Pos;

	const auto& Next = m_Keys[m_Index + 1];
	const int Travel = std::min(Next.m_Tick - Current.m_Tick, m_MaxTravelTicks);
	if(Elapsed >= Travel)
	{
		++m_Index;
		m_ArrivalTick = Now;
		return Next.m_Pos;
	}
	if(m_Legacy && !m_Smooth)
		return Current.m_Pos;
	return lerp(Current.m_Pos, Next.m_Pos, Interpolate(Next.m_Ease, float(Elapsed) / Travel));
}

void ScenarioCameraComponent::OnActiveImpl()
{
	const int Now = Server()->Tick();
	if(!m_FollowTag.empty())
	{
		if(const auto Position = Scenario()->ActorPosition(m_FollowTag))
			m_Anchor = Position;
		if(!m_Anchor)
		{
			if(Now - m_StartTick >= std::max(m_HoldTicks, m_Keys.back().m_Tick))
				Finish();
			return;
		}
	}

	const vec2 Anchor = m_Anchor.value_or(vec2 {});
	if(!m_ArrivalTick)
	{
		FocusFirst(Anchor + m_Keys.front().m_Pos, Now);
		return;
	}

	const vec2 Position = Anchor + RouteOffset(Now);
	if(!ValidPosition(Position))
	{
		Finish();
		return;
	}
	ForEachScenarioPlayer([&](CPlayer* pPlayer)
	{
		pPlayer->LockedView().Track(Position, m_RestoreTicks, this);
		pPlayer->m_ViewPos = Position;
		if(m_Finished)
			pPlayer->LockedView().Reset(this);
	});
}

void ScenarioCameraComponent::OnEndImpl()
{
	ForEachScenarioPlayer([this](CPlayer* pPlayer) { pPlayer->LockedView().Reset(this); });
}
