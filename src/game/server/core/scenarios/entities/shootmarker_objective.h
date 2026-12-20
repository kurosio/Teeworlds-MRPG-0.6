#ifndef GAME_SERVER_SCENARIOS_ENTITIES_SHOOTMARKER_OBJECTIVE_H
#define GAME_SERVER_SCENARIOS_ENTITIES_SHOOTMARKER_OBJECTIVE_H

#include <base/vmath.h>

#include <cstdint>
#include <memory>
#include <vector>

class CEntityGroup;
class CGS;

/**
 * @brief "Destroy the targets" objective: a set of pickups with health.
 *
 * Owns the marker entities of one scenario step and knows nothing about the step
 * machinery: the component feeds it a marker list, keeps the visibility mask in sync and
 * asks for completion. Markers are assigned to the whole scenario (mask), so both a
 * single player and every member of a dungeon group can shoot them.
 *
 * The class only keeps weak references to the entity groups: the world owns the groups,
 * and a group owns its markers. Callbacks share progress without owning the scenario.
 */
class CShootmarkerObjective
{
public:
	struct Marker
	{
		vec2 m_Pos {};
		int m_Health { 1 };
	};

	// One counter for the whole step. Each entity keeps its own remaining health.
	struct Progress
	{
		int m_Targets {};
		int m_Destroyed {};
		int64_t m_RequiredHits {};
		int64_t m_Hits {};

		void AddTarget(int Health);
		bool Hit(int ClientID, int64_t Mask, int& Health);
	};

	CShootmarkerObjective() = default;
	CShootmarkerObjective(const CShootmarkerObjective&) = delete;
	CShootmarkerObjective& operator=(const CShootmarkerObjective&) = delete;
	~CShootmarkerObjective() = default;

	/**
	 * @brief Spawns the markers, replacing the previous set.
	 * @param pGS game server the markers belong to.
	 * @param OwnerID binds the markers to one client (player scenario) or -1 for a group,
	 *        so that a marker survives the leave of a single participant.
	 * @param Mask clients that can see and destroy the markers.
	 */
	void Setup(CGS* pGS, const std::vector<Marker>& vMarkers, int OwnerID, int64_t Mask);
	//! Applies a new visibility mask; a no-op when the mask did not change.
	bool SetMask(int64_t Mask);
	//! Destroys the markers that are still alive (step finished or aborted).
	void Reset();

	const Progress& GetProgress() const { return *m_pProgress; }
	bool IsCompleted() const { return m_pProgress->m_Destroyed == m_pProgress->m_Targets; }

private:
	std::shared_ptr<Progress> m_pProgress { std::make_shared<Progress>() };
	std::vector<std::weak_ptr<CEntityGroup>> m_vGroups {};
	int64_t m_Mask {};
};

#endif
