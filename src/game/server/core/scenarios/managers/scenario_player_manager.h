#ifndef GAME_SERVER_CORE_TOOLS_SCENARIO_PLAYER_MANAGER_H
#define GAME_SERVER_CORE_TOOLS_SCENARIO_PLAYER_MANAGER_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>

#include <unordered_map>
#include <unordered_set>

class CGS;

struct PairIntHash
{
	std::size_t operator()(const std::pair<int, int>& p) const noexcept
	{
		auto hash1 = std::hash<int> {}(p.first);
		auto hash2 = std::hash<int> {}(p.second);
		return hash1 ^ (hash2 + 0x9e3779b9 + (hash1 << 6) + (hash1 >> 2));
	}
};

class CScenarioPlayerManager
{
	using ScenarioKey = std::pair<int, int>;
	using ScenarioMap = std::unordered_map<ScenarioKey, std::unique_ptr<ScenarioBase>, PairIntHash>;
	using ClientScenarioMap = std::unordered_map<int, std::unordered_set<int>>;

	CGS* m_pGS {};
	int m_NextScenarioID = 1;
	ScenarioMap m_vScenarios {};
	ClientScenarioMap m_ClientScenarios {};

public:
	explicit CScenarioPlayerManager(CGS* pGS) : m_pGS(pGS) { };
	~CScenarioPlayerManager() = default;

	/**
	 * @brief Creates and starts a single-participant scenario for the client.
	 * @return The new scenario id, or -1 when the client is invalid or the blueprint is empty.
	 */
	template<typename T, typename... Args>
	int RegisterScenario(int ClientID, Args&&... args) requires std::derived_from<T, PlayerScenarioBase>
	{
		if(ClientID < 0 || ClientID >= MAX_PLAYERS)
			return -1;

		// OnStart can register another scenario for this player.
		const int scenarioID = m_NextScenarioID++;
		auto pScenario = std::make_unique<T>(std::forward<Args>(args)...);
		pScenario->BindToClient(m_pGS, ClientID, scenarioID);
		pScenario->Start();

		if(!pScenario->IsRunning())
			return -1;

		const ScenarioKey key = { ClientID, scenarioID };
		auto [it, inserted] = m_vScenarios.emplace(key, std::move(pScenario));
		if(!inserted)
			return -1;

		m_ClientScenarios[ClientID].insert(scenarioID);
		return scenarioID;
	}

	bool HandleCutsceneCommand(int ClientID, bool Skip, bool Support = true);
	void UpdateClientScenarios(int ClientID);
	void Stop(int ClientID, int ScenarioID) { RemoveScenarioInternal(ClientID, ScenarioID); }
	void StopAll(int ClientID);

	template<typename T = ScenarioBase>
	T* GetScenario(int ClientID, int ScenarioID) requires std::derived_from<T, ScenarioBase>
	{
		auto it = m_vScenarios.find({ ClientID, ScenarioID });
		if(it != m_vScenarios.end() && it->second)
			return dynamic_cast<T*>(it->second.get());
		return nullptr;
	}

	bool IsActive(int ClientID, int ScenarioID) const noexcept;
	bool HasActiveScenarios(int ClientID) const noexcept;

	/**
	 * @brief Scenario the client is running right now (a tutorial, a quest scene).
	 *
	 * Used by the shared game code that has to know the scenario of one player: the respawn
	 * point and the interaction flags of a tutorial work exactly like the ones of a dungeon,
	 * only the participant set differs.
	 */
	ScenarioBase* GetActiveScenarioByPlayer(int ClientID) const;
	void RemoveClient(int ClientID) { StopAll(ClientID); }

private:
	bool RemoveScenarioInternal(int ClientID, int ScenarioID);
};

#endif // GAME_SERVER_CORE_TOOLS_SCENARIO_PLAYER_MANAGER_H