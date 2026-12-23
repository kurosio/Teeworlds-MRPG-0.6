#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_VISUALS_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_VISUALS_H

#include <base/vmath.h>

#include <algorithm>
#include <cmath>

// Shared low-cost geometry for scenario markers. Keep the segment budget bounded:
// every laser segment is a separate snapshot entity and therefore consumes a Snap ID.
namespace ScenarioVisuals
{
	inline int CircleSegmentCount(float Radius, int MinSegments = 10, int MaxSegments = 16)
	{
		if(!(Radius > 0.f) || !std::isfinite(Radius))
			return 0;

		MinSegments = std::max(3, MinSegments);
		MaxSegments = std::max(MinSegments, MaxSegments);
		constexpr float TARGET_ARC_LENGTH = 90.f;
		const float Desired = std::ceil(2.f * pi * Radius / TARGET_ARC_LENGTH);
		const int Segments = Desired >= static_cast<float>(MaxSegments)
			? MaxSegments
			: static_cast<int>(Desired);
		return std::clamp(Segments, MinSegments, MaxSegments);
	}

	template<typename TAddLine>
	void DrawCircleOutline(vec2 Center, float Radius, TAddLine&& AddLine,
		int MinSegments = 10, int MaxSegments = 16)
	{
		const int Segments = CircleSegmentCount(Radius, MinSegments, MaxSegments);
		if(Segments < 3)
			return;

		vec2 Previous = Center + vec2(Radius, 0.f);
		for(int i = 1; i <= Segments; ++i)
		{
			const float Angle = 2.f * pi * static_cast<float>(i) / static_cast<float>(Segments);
			const vec2 Next = Center + vec2(std::cos(Angle), std::sin(Angle)) * Radius;
			AddLine(Previous, Next);
			Previous = Next;
		}
	}
}

#endif
