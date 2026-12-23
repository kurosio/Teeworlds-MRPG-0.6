#ifndef GAME_SERVER_SCENARIOS_ENTITIES_ITEM_PICKUP_OBJECTIVE_H
#define GAME_SERVER_SCENARIOS_ENTITIES_ITEM_PICKUP_OBJECTIVE_H

#include <base/vmath.h>

#include <vector>

class CEntityDropItem;
class CItem;
class CPlayer;
class CGS;

/**
 * @brief "Collect the items" objective: one personal dropped item per participant.
 *
 * A dropped item belongs to the client it was created for, so a group cannot complete the
 * objective by one member picking everything up: every participant that still needs the
 * item gets his own copy at the task position. Participants that already own a
 * non-stackable item are skipped.
 *
 * The objective keeps the drop alive (the task must not end by the item lifetime) and
 * tracks collected drops; a drop that disappeared from the world counts as collected.
 */
class CItemPickupObjective
{
public:
	CItemPickupObjective() = default;
	CItemPickupObjective(const CItemPickupObjective&) = delete;
	CItemPickupObjective& operator=(const CItemPickupObjective&) = delete;
	~CItemPickupObjective() = default;

	/**
	 * @brief Creates the personal drops, replacing the previous set.
	 * @param pGS game server the drops belong to.
	 * @return false when there is nothing to collect (invalid item, no participants, or
	 *         every participant already owns the item).
	 */
	bool Setup(CGS* pGS, vec2 Pos, const CItem& Item, const std::vector<CPlayer*>& vpPlayers);
	//! Keeps the drops alive and drops the already collected ones.
	void RefreshLifetime(int Ticks);
	//! Destroys the drops that are still on the ground (step finished or aborted).
	void Reset();

	bool IsCompleted();
	int GetRemaining() const { return static_cast<int>(m_vDrops.size()); }
	int GetCollectedCount() const { return m_Collected; }

private:
	struct Drop
	{
		int m_ClientID {};
		CEntityDropItem* m_pEntity {};
	};

	CGS* m_pGS {};
	std::vector<Drop> m_vDrops {};
	int m_Collected {};
	void PruneCollected();
};

#endif
