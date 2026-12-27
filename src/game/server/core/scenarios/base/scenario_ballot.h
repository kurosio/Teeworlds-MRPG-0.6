#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BALLOT_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BALLOT_H

#include <array>
#include <map>

class ScenarioBallot
{
	struct Vote
	{
		int m_Option;
		unsigned m_Revision;
	};
	std::map<int, Vote> m_Votes;

public:
	void Clear() { m_Votes.clear(); }

	void Cast(int ClientID, int Option, unsigned Revision)
	{
		m_Votes.insert_or_assign(ClientID, Vote{Option, Revision});
	}

	template<typename TEligible>
	std::array<int, 4> Count(TEligible Eligible) const
	{
		std::array<int, 4> Counts {};
		for(const auto& [ClientID, Vote] : m_Votes)
			if(Eligible(ClientID, Vote.m_Revision))
				++Counts[Vote.m_Option];
		return Counts;
	}
};

#endif
