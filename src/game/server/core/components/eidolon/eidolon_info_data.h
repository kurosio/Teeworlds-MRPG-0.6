/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_COMPONENTS_EIDOLONS_EIDOLON_INFO_DATA_H
#define GAME_SERVER_CORE_COMPONENTS_EIDOLONS_EIDOLON_INFO_DATA_H

#include <string>
#include <vector>

struct CEidolonInfoData
{
	int m_BotID {};
	std::vector<std::string> m_Story;

	const class DataBotInfo* Bot() const;
	bool Load(const std::string& Data);
};

#endif
