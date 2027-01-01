#pragma once

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <base/vmath.h>

class CGS;
class CPlayerBot;
class CEntityGatheringNode;
struct CEidolonSite;

namespace EidolonWork
{
	constexpr float WalkingRadiusSquared = 1200.f * 1200.f;

	constexpr bool BlocksPoint(float DistanceSquared)
	{
		return DistanceSquared <= 800.f * 800.f;
	}

	constexpr int GatherDamage(int OwnerDamage)
	{
		return std::max(1, OwnerDamage / 10);
	}

	struct WorkTarget
	{
		vec2 m_Pos;
		int m_MobCID = -1;
		std::optional<vec2> m_Bank;

		bool Matches(const WorkTarget& Other) const
		{
			return m_MobCID == Other.m_MobCID && (m_MobCID >= 0 || (m_Pos == Other.m_Pos && m_Bank == Other.m_Bank));
		}
	};

	struct WorkPoint
	{
		vec2 m_Destination;
		WorkTarget m_Target;
		CEntityGatheringNode* m_pNode {};
	};

	bool Occupied(CGS* pGS, vec2 Pos, int OwnerCID = -1);
	bool ValidMob(CPlayerBot* pMob, int Source);
	bool CanReach(CGS* pGS, vec2 Pos, vec2 Target);
	std::optional<vec2> FindLanding(CGS* pGS, vec2 Target, int OwnerCID = -1);
	std::optional<WorkPoint> FindPoint(CGS* pGS, const CEidolonSite& Site, vec2 From, bool Teleport,
		const std::optional<WorkTarget>& Preferred = std::nullopt, int OwnerCID = -1);

	struct ApproachProgress
	{
		std::optional<WorkTarget> m_Target;
		float m_Distance {};
		int m_Health {};
		int m_LastProgress {};

		bool Stalled(const WorkTarget& Target, float Distance, int Health, int Now, int TickSpeed)
		{
			constexpr float ProgressDistance = 32.f;
			constexpr int TimeoutSeconds = 6;
			if(!m_Target || !m_Target->Matches(Target) || m_Distance - Distance >= ProgressDistance || Health < m_Health)
			{
				m_Target = Target;
				m_Distance = Distance;
				m_Health = Health;
				m_LastProgress = Now;
			}
			return Now - m_LastProgress >= TimeoutSeconds * TickSpeed;
		}
	};

	struct SearchTimer
	{
		int m_Next {};
		bool m_Waiting {};

		bool Due(int Now) const { return Now >= m_Next; }

		void Miss(int Now, int Speed)
		{
			// Once the wait has elapsed, retry the world scan once a second.
			m_Next = Now + Speed * (m_Waiting ? 1 : 10 + std::rand() % 11);
			m_Waiting = true;
		}

		void Found(int Now, int Speed)
		{
			m_Next = Now + Speed / 2;
			m_Waiting = false;
		}
	};
}
