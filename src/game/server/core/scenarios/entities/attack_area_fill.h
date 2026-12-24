#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_ATTACK_AREA_FILL_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_ATTACK_AREA_FILL_H

#include <game/server/core/entities/group/base_entity.h>
#include <game/server/gamecontext.h>

#include <optional>

class CAttackAreaFill final : public CBaseEntity
{
	using Sampler = std::function<std::optional<vec2>(int SnappingClient, int ProjectileIndex)>;

	Sampler m_Sampler;

public:
	CAttackAreaFill(CGameWorld* pGameWorld, const std::shared_ptr<CEntityGroup>& Group,
		vec2 Pos, int NumProjectiles, Sampler Sampler)
		: CBaseEntity(pGameWorld, Group, CGameWorld::ENTTYPE_VISUAL, Pos, -1), m_Sampler(std::move(Sampler))
	{
		RegisterEvent(EventSnap, NumProjectiles, [](CBaseEntity* pEntity, int SnappingClient, const std::vector<int>& vIDs)
		{
			auto* pFill = static_cast<CAttackAreaFill*>(pEntity);
			for(size_t i = 0; i < vIDs.size(); ++i)
			{
				// Sample and clip each particle against its actual target zone. This
				// supports multiple distant zones scheduled for the same impact tick.
				const auto Pos = pFill->m_Sampler(SnappingClient, static_cast<int>(i));
				if(!Pos || pFill->NetworkClipped(SnappingClient, *Pos))
					continue;
				pFill->GS()->SnapProjectile(SnappingClient, vIDs[i], *Pos, {}, pFill->Server()->Tick(), WEAPON_HAMMER, -1);
			}
		});
	}
};

#endif
