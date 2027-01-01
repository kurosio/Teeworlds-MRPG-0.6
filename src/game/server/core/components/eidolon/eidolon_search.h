#pragma once

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <base/vmath.h>

class CGS;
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

	struct WorkPoint
	{
		vec2 m_Destination;
		CEntityGatheringNode* m_pNode {};
		int m_Target = -1;
	};

	bool Occupied(CGS* pGS, vec2 Pos);
	bool CanReach(CGS* pGS, vec2 Pos, vec2 Target);
	std::optional<WorkPoint> FindPoint(CGS* pGS, const CEidolonSite& Site, vec2 From, bool Teleport);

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
