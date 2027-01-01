#include "world_db.h"
#include <game/server/gamecontext.h>

namespace WorldDb
{
	namespace
	{
		constexpr Db::EKind KIND_NODES = Db::KindOfTable("tw_nodes_collecting");
		constexpr Db::EKind KIND_SWAP = Db::KindOfTable("tw_world_swap");
	}

	bool ReadDrops(const std::string& Properties, GatheringNode& Node)
	{
		const DBSet Items(Properties);
		for(const auto& Entry : Items.getItems())
		{
			int ItemID = 0, Amount = 0, End = 0;
			double Chance = 0;
			const bool HasAmount = sscanf(Entry.c_str(), "[%d/%d/%lf]%n", &ItemID, &Amount, &Chance, &End) == 3 && End == (int)Entry.size();
			if(!HasAmount)
			{
				End = 0;
				if(sscanf(Entry.c_str(), "[%d/%lf]%n", &ItemID, &Chance, &End) != 2 || End != (int)Entry.size())
					return false;
			}

			if(!CItemDescription::Data().contains(ItemID) || !std::isfinite(Chance) || Chance <= 0 || Chance > 100 ||
				(HasAmount && (Amount < 1 || Amount > 1000000)) || Node.m_vItems.hasElement(ItemID))
				return false;

			Node.m_vItems.addElement(ItemID, Chance);
			if(HasAmount)
				Node.m_vItemAmounts[ItemID] = Amount;
		}
		return !Node.m_vItems.isEmpty();
	}

	Db::CRequest ListCollectingNodes(int WorldID)
	{
		return Db::Query(KIND_NODES, "SELECT * FROM tw_nodes_collecting WHERE WorldID = ?", Db::Bind(WorldID));
	}

	Db::CResultSet ListSwappers(int WorldID)
	{
		return Db::Query(KIND_SWAP, "SELECT * FROM tw_world_swap WHERE WorldID = ?", Db::Bind(WorldID)).Result();
	}
}
