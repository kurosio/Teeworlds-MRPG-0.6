#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_DOORS_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_DOORS_H

#include <base/vmath.h>

#include <scenarios/entities/scenario_door.h>

#include <map>
#include <memory>
#include <string>
#include <string_view>

/**
 * @file scenario_doors.h
 * @brief The doors of one scenario, addressed by the `key` of the blueprint component.
 *
 * Doors belong to the scenario rather than to a step: a step creates a door under a key and a
 * later step removes it by the same key (see the tutorial blueprint). A door also belongs to the
 * participants of its scenario — it stops them and stays invisible for everybody else — so the
 * set follows the mask of the scenario while it runs.
 */
class ScenarioDoors
{
public:
	ScenarioDoors() = default;
	ScenarioDoors(const ScenarioDoors&) = delete;
	ScenarioDoors& operator=(const ScenarioDoors&) = delete;

	/**
	 * @brief Creates a door, or replaces the door already stored under the key.
	 * @return false when the key is empty (an anonymous door could never be removed).
	 */
	bool Create(CGameWorld* pGameWorld, const std::string& Key, vec2 Position, int64_t ClientMask);
	//! Removes the door stored under the key. Returns false when there is none.
	bool Remove(std::string_view Key);
	bool Has(std::string_view Key) const;
	//! Removes every door; the scenario calls it when it stops.
	void Clear();

	//! Keeps the doors in sync with the participants (no-op for an unchanged mask).
	void SetClientMask(int64_t ClientMask);

	//! True when the scenario has no door right now (the common case for most steps).
	bool IsEmpty() const { return m_DoorsByKey.empty(); }

private:
	//! Blueprint `key` to door; `std::less<>` keeps the lookup on a string_view.
	std::map<std::string, std::unique_ptr<CEntityScenarioDoor>, std::less<>> m_DoorsByKey;
	int64_t m_ClientMask = 0;
};

#endif
