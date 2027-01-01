#ifndef GAME_SERVER_CORE_ENTITIES_ITEMS_GATHERING_NODE_H
#define GAME_SERVER_CORE_ENTITIES_ITEMS_GATHERING_NODE_H

#include <game/server/entity.h>

class CPlayer;
class CPlayerItem;
class CItemDescription;
class CProfession;
class IHouse;
struct GatheringNode;

constexpr int PickupPhysSize = 14;

class CEntityGatheringNode : public CEntity
{
	int m_CurrentHealth{};
	int m_SpawnTick{};
	int m_Type{};
	GatheringNode* m_pNode {};
	IHouse* m_pHouse {};

public:
	enum
	{
		GATHERING_NODE_NONE = -1,
		GATHERING_NODE_PLANT,
		GATHERING_NODE_ORE
	};

	CEntityGatheringNode(CGameWorld *pGameWorld, GatheringNode* pNode, vec2 Pos, int Type, IHouse* pHouse = nullptr);

	void SpawnPositions();
	void SetSpawn(int Sec);
	void Reset() override;
	void Tick() override;
	void Snap(int SnappingClient) override;
	bool TakeDamage(CPlayer* pPlayer);
	const GatheringNode* AvailableNode() const { return !m_pHouse && m_SpawnTick == -1 && m_CurrentHealth > 0 ? m_pNode : nullptr; }
	bool Harvest(int Damage, int& ItemID, int& Amount);

private:
	int GetPickupType() const;
	void Die(CPlayer* pPlayer, CProfession* pProfession);
};

#endif
