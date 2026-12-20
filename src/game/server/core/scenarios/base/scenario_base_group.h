#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_GROUP_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_GROUP_H

#include "scenario_base.h"

/**
 * @brief Scenario driven for a set of participants (dungeon, world).
 *
 * The participant set is the single source of truth for every question the base class
 * asks (players, client ids, mask); members are added and removed at runtime, so nothing
 * here caches a player list.
 */
class GroupScenarioBase : public ScenarioBase
{
	friend class CScenarioGroupManager;

protected:
	std::set<int> m_vParticipantIDs {};

	int m_GroupLives { 0 };
	int m_GroupScenarioFlags { SCENARIOFLAG_NONE };
	std::optional<vec2> m_GroupSpawnPos {};

	bool OnPauseConditions() override;
	bool OnStopConditions() override;
	void OnScenarioEnd() override;
	virtual void OnPlayerJoin(int ClientID) { }
	virtual void OnPlayerLeave(int ClientID, bool scenarioEnding) { }

public:
	enum ScenarioFlags
	{
		SCENARIOFLAG_NONE = 0,
		SCENARIOFLAG_DISABLE_GROUP_DAMAGE = 1 << 0,
		SCENARIOFLAG_DISABLE_GROUP_COLLISION = 1 << 1,
		SCENARIOFLAG_DISABLE_GROUP_HOOKING = 1 << 2,
		SCENARIOFLAG_DISABLE_GROUP_PVP = 1 << 3,
	};

	explicit GroupScenarioBase(int Flags = FLAG_NONE) : ScenarioBase(Flags) { }

	bool HasPlayer(CPlayer* pPlayer) const;
	std::vector<CPlayer*> GetPlayers() const override;
	void ForEachClientID(const std::function<void(int)>& Func) const override;
	int64_t GetClientsMask() const override;
	bool IsParticipant(int ClientID) const override { return m_vParticipantIDs.contains(ClientID); }
	bool IsGroupScenario() const override { return true; }

	virtual bool AddParticipant(int ClientID);
	virtual bool RemoveParticipant(int ClientID);
	const std::set<int>& GetParticipants() const { return m_vParticipantIDs; }

	void SetGroupSpawnPos(vec2 Position) { m_GroupSpawnPos = Position; }
	std::optional<vec2> GetGroupSpawnPos() const { return m_GroupSpawnPos; }
	void ResetGroupSpawnPos() { m_GroupSpawnPos.reset(); }

	int GetGroupLives() const { return m_GroupLives; }
	void SetGroupLives(int Lives) { m_GroupLives = Lives > 0 ? Lives : 0; }
	void AddGroupLives(int Lives) { m_GroupLives = (m_GroupLives + Lives) > 0 ? (m_GroupLives + Lives) : 0; }
	bool ConsumeGroupLife();

	int GetScenarioFlags() const { return m_GroupScenarioFlags; }
	void SetScenarioFlags(int Flags) { m_GroupScenarioFlags = Flags; }
	bool HasScenarioFlag(ScenarioFlags Flag) const { return (m_GroupScenarioFlags & Flag) != 0; }
};

#endif
