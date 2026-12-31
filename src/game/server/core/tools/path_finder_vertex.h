#ifndef GAME_SERVER_CORE_TOOLS_PATH_FINDER_VERTEX_H
#define GAME_SERVER_CORE_TOOLS_PATH_FINDER_VERTEX_H

#include <algorithm>
#include <queue>
#include <vector>

class PathFinderVertex
{
	std::vector<std::vector<int>> m_Edges;

	bool Valid(int ID) const
	{
		return ID >= 0 && static_cast<std::size_t>(ID) < m_Edges.size();
	}

public:
	void init(int Count) { m_Edges.assign(std::max(0, Count), {}); }
	void clear() { m_Edges.clear(); }

	void addEdge(int From, int To)
	{
		if(!Valid(From) || !Valid(To) || From == To)
			return;
		m_Edges[From].push_back(To);
		m_Edges[To].push_back(From);
	}

	std::vector<int> findPath(int From, int To) const
	{
		if(!Valid(From) || !Valid(To))
			return {};

		std::vector<int> Parent(m_Edges.size(), -1);
		std::queue<int> Queue;
		Parent[From] = From;
		Queue.push(From);
		while(!Queue.empty() && Parent[To] == -1)
		{
			const int Current = Queue.front();
			Queue.pop();
			for(int Next : m_Edges[Current])
			{
				if(Parent[Next] != -1)
					continue;
				Parent[Next] = Current;
				Queue.push(Next);
			}
		}

		if(Parent[To] == -1)
			return {};
		std::vector<int> Path;
		for(int ID = To; ID != From; ID = Parent[ID])
			Path.push_back(ID);
		Path.push_back(From);
		std::reverse(Path.begin(), Path.end());
		return Path;
	}
};

#endif
