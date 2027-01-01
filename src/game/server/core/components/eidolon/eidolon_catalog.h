#pragma once

#include <string>
#include <vector>

enum class EEidolonTask { Harvesting, Mining, Farming };

struct CEidolonSite
{
	EEidolonTask m_Task;
	int m_World;
	int m_Source; // Collecting node or mob definition, never a live entity ID.
	int m_Level;
	std::string m_Name;
	std::vector<int> m_Drops;
};

class IServer;

namespace EidolonCatalog
{
	void Load(IServer* pServer);
	const std::vector<CEidolonSite>& Sites();
}
