#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_ATTACK_AREA_FILL_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_ATTACK_AREA_FILL_H

#include <game/server/core/entities/group/base_entity.h>
#include <game/server/gamecontext.h>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

class CAttackAreaFill final : public CBaseEntity
{
	using Sampler = std::function<vec2()>;

	Sampler m_Sampler;

public:
	CAttackAreaFill(CGameWorld* pGameWorld, const std::shared_ptr<CEntityGroup>& Group,
		vec2 Pos, int NumProjectiles, Sampler SamplePoint)
		: CBaseEntity(pGameWorld, Group, CGameWorld::ENTTYPE_VISUAL, Pos, -1), m_Sampler(std::move(SamplePoint))
	{
		RegisterEvent(EventSnap, std::clamp(NumProjectiles, 1, 10), [](CBaseEntity* pEntity, int SnappingClient, std::vector<int> vIDs)
		{
			auto* pFill = static_cast<CAttackAreaFill*>(pEntity);
			for(const int ID : vIDs)
			{
				const vec2 Pos = pFill->m_Sampler();
				pFill->GS()->SnapProjectile(SnappingClient, ID, Pos, {}, pFill->Server()->Tick(), WEAPON_HAMMER, -1);
			}
		});
	}
};

#endif
