#include "eidolon_catalog.h"

#include <engine/server/db/db_async.h>
#include <engine/shared/world_detail.h>
#include <game/server/gamecontext.h>
#include <game/server/core/components/bots/bot_db.h>
#include <game/server/core/components/worlds/world_db.h>

namespace
{
	std::vector<CEidolonSite> s_Sites;

	int RequiredLevel(IServer* pServer, int World, int Level)
	{
		auto* pDetail = pServer->GetWorldDetail(World);
		if(!pDetail || pDetail->GetType() != WorldType::Default || Level < 1)
			return 0;
		return std::max(Level, pDetail->GetRequiredLevel());
	}
}

const std::vector<CEidolonSite>& EidolonCatalog::Sites()
{
	return s_Sites;
}

void EidolonCatalog::Load(IServer* pServer)
{
	// Only read definitions at startup. No map or spawned entity is needed to browse jobs.
	s_Sites.clear();
	auto Nodes = Db::Query(Db::KindOfTable("tw_nodes_collecting"),
		"SELECT ID,WorldID,Level,Name,Type,Properties FROM tw_nodes_collecting WHERE Type IN ('plant','ore','fish') AND Health>0 AND SwitchID BETWEEN 1 AND 255 AND Name<>''").Result();
	while(Nodes.Next())
	{
		const int World = Nodes.GetInt("WorldID");
		const int Level = RequiredLevel(pServer, World, Nodes.GetInt("Level"));
		if(!Level)
			continue;
		const auto Type = Nodes.GetString("Type");
		const auto Task = Type == "fish" ? EEidolonTask::Fishing :
			Type == "ore" ? EEidolonTask::Mining : EEidolonTask::Harvesting;
		CEidolonSite Site {Task, World, Nodes.GetInt("ID"), Level, Nodes.GetString("Name"), {}, Nodes.GetInt("Level")};
		GatheringNode Node;
		if(!WorldDb::ReadDrops(Nodes.GetString("Properties"), Node))
			continue;
		for(const auto& Entry : Node.m_vItems)
			Site.m_Drops.push_back(Entry.Element);
		s_Sites.push_back(std::move(Site));
	}

	auto Mobs = Db::Query(Db::KindOfTable("tw_bots_mobs"),
		"SELECT * FROM tw_bots_mobs WHERE Boss=0 AND Number>0").Result();
	while(Mobs.Next())
	{
		const int World = Mobs.GetInt("WorldID");
		const int Level = RequiredLevel(pServer, World, Mobs.GetInt("Level"));
		const auto Bot = DataBotInfo::ms_aDataBot.find(Mobs.GetInt("BotID"));
		if(!Level || Bot == DataBotInfo::ms_aDataBot.end())
			continue;
		CEidolonSite Site {EEidolonTask::Farming, World, Mobs.GetInt("ID"), Level, Bot->second.m_aNameBot, {}, Mobs.GetInt("Level")};
		MobBotInfo Mob {};
		BotDb::ReadDrops(Mobs, Mob);
		for(int i = 0; i < MAX_DROPPED_FROM_MOBS; ++i)
		{
			const int ID = Mob.m_aDropItem[i];
			if(ID > 0 && Mob.m_aValueItem[i] > 0 && Mob.m_aRandomItem[i] > 0 && CItemDescription::Data().contains(ID) &&
				std::ranges::find(Site.m_Drops, ID) == Site.m_Drops.end())
				Site.m_Drops.push_back(ID);
		}
		if(!Site.m_Drops.empty())
			s_Sites.push_back(std::move(Site));
	}
	std::ranges::sort(s_Sites, [](const auto& A, const auto& B) {
		return std::tie(A.m_Level, A.m_World, A.m_Source) < std::tie(B.m_Level, B.m_World, B.m_Source);
	});
}
