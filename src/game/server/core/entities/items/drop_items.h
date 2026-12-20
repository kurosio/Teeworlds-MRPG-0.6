/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_ENTITIES_ITEMS_DROP_ITEMS_H
#define GAME_SERVER_CORE_ENTITIES_ITEMS_DROP_ITEMS_H
#include <game/server/entity.h>

#include <game/server/core/components/inventory/item_data.h>

class CEntityDropItem : public CEntity
{
	CItem m_DropItem {};
	int m_LifeSpan {};
	bool m_IsCurrency {};
	//! A personal drop belongs to one player and is not part of the shared world.
	bool m_Personal {};
	CFlashingTick m_Flash {};

public:
	CEntityDropItem(class CGameWorld *pGameWorld, vec2 Pos, vec2 Vel, float AngleForce, CItem DropItem, int OwnerID);

	~CEntityDropItem() override;

	/**
	 * @brief Marks the drop as personal: an objective item of one player's scenario.
	 *
	 * Such a drop is the task of its owner only, so nobody else sees it or bumps into it —
	 * otherwise every player of the world would see the objective of somebody else. A drop
	 * whose owner left (no client any more) becomes a normal world drop again.
	 */
	void SetPersonal(bool Personal = true) { m_Personal = Personal; }

	bool CanTake(int ClientID) const { return m_ClientID < 0 || m_ClientID == ClientID; }
	bool IsVisibleForClient(int ClientID) const
	{
		if(m_Personal && m_ClientID >= 0 && ClientID >= 0 && ClientID != m_ClientID)
			return false;

		return !m_Flash.IsFlashing() && (ClientID == -1 || IsValidSnappingState(ClientID));
	}

	void Tick() override;
	void Snap(int SnappingClient) override;

	void SetLifetime(int Lifetime)
	{
		m_LifeSpan = Lifetime;
	};
	bool TakeItem(int ClientID);
};

#endif
