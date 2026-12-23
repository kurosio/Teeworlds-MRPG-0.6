#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_ATTACK_AREA_FILL_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_ATTACK_AREA_FILL_H

#include <game/server/core/entities/group/base_entity.h>
#include <game/server/gamecontext.h>

class CAttackAreaFill final : public CBaseEntity
{
	using Sampler = std::function<vec2()>;

	Sampler m_Sampler;

public:
	CAttackAreaFill(CGameWorld* pGameWorld, const std::shared_ptr<CEntityGroup>& Group,
		vec2 Pos, int NumProjectiles, Sampler Sampler)
		: CBaseEntity(pGameWorld, Group, CGameWorld::ENTTYPE_VISUAL, Pos, -1), m_Sampler(std::move(Sampler))
	{
		RegisterEvent(EventSnap, NumProjectiles, [](CBaseEntity* pEntity, int SnappingClient, const std::vector<int>& vIDs)
		{
			auto* pFill = static_cast<CAttackAreaFill*>(pEntity);
			if(pFill->NetworkClipped(SnappingClient))
				return;
			for(const int ID : vIDs)
				pFill->GS()->SnapProjectile(SnappingClient, ID, pFill->m_Sampler(), {}, pFill->Server()->Tick(), WEAPON_HAMMER, -1);
		});
	}
};

#endif
