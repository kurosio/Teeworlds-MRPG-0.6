#include "eidolon_inventory.h"

#include <engine/server/db/db_async.h>
#include <game/server/gamecontext.h>

namespace EidolonInventory
{
	// Carry fractions across stacks so even many small stacks lose exactly floor(total / 5).
	Items TakeShare(Items& Bag)
	{
		Items Share;
		int Carry = 0;
		for(auto& [ID, Count] : Bag)
		{
			const int64_t Total = int64_t(Count) + Carry;
			Carry = Total % 5;
			if(Total >= 5)
			{
				Share[ID] = Total / 5;
				Count -= Share[ID];
			}
		}
		return Share;
	}

	namespace
	{
		struct InventoryOperation
		{
			Items m_Items;
			int m_Recipient {};
			bool m_Penalty {};
		};

		struct Inventory
		{
			Items m_Items;
			std::deque<InventoryOperation> m_Queue;
			int m_LastUse {};
			bool m_Failed {};
		};

		std::map<Key, Inventory> s_Bags;
		constexpr auto Kind = Db::KindOfTable("tw_eidolon_inventory");
		static_assert(Kind == Db::EKind::Remote && Kind == Db::KindOfTable("tw_accounts_mailbox"));

		struct Receipt
		{
			Items m_Items;
			bool m_Mailed {};
		};

		bool DebitLoot(Db::CTransaction& Tx, Key Bag, const Items& Payout, Items& Remaining, bool IsPenalty)
		{
			if(!IsPenalty)
			{
				const auto Debit = Tx.Execute("DELETE FROM tw_eidolon_inventory "
					"WHERE UserID=? AND EidolonID=? AND ItemID>0 AND Quantity>0", Db::Bind(Bag.m_Account, Bag.m_Eidolon));
				return Debit.Ok() && Debit.AffectedRows() == Payout.size();
			}

			for(const auto& Entry : Payout)
			{
				const int ID = Entry.first;
				const int Left = Remaining.at(ID);
				const auto Debit = Left > 0 ?
					Tx.Execute("UPDATE tw_eidolon_inventory SET Quantity=? WHERE UserID=? AND EidolonID=? AND ItemID=?",
						Db::Bind(Left, Bag.m_Account, Bag.m_Eidolon, ID)) :
					Tx.Execute("DELETE FROM tw_eidolon_inventory WHERE UserID=? AND EidolonID=? AND ItemID=?",
						Db::Bind(Bag.m_Account, Bag.m_Eidolon, ID));
				if(!Debit.Changed())
					return false;
				if(Left == 0)
					Remaining.erase(ID);
			}
			return true;
		}

		bool SendLoot(Db::CTransaction& Tx, Key Bag, const InventoryOperation& Op, Receipt& Result)
		{
			auto& Remaining = Result.m_Items;
			const auto Payout = Op.m_Penalty ? TakeShare(Remaining) : std::exchange(Remaining, Items{});
			if(Payout.empty())
				return true;
			if(!DebitLoot(Tx, Bag, Payout, Remaining, Op.m_Penalty))
				return false;

			CItemsContainer Attachments;
			for(const auto& [ID, Count] : Payout)
				Attachments.emplace_back(ID, Count);
			const nlohmann::json Mail = {{"items", Attachments}};
			const char* pDescription = Op.m_Penalty ? "Spoils from a defeated worker" : "Your collected resources";
			Result.m_Mailed = Tx.Execute("INSERT INTO tw_accounts_mailbox (Name,Description,AttachedItems,UserID,Sender) "
				"VALUES ('Eidolon loot',?,?,?,'Eidolon')", Db::Bind(pDescription, Mail.dump(), Op.m_Recipient)).Changed();
			return Result.m_Mailed;
		}

		bool Apply(Db::CTransaction& Tx, Key Bag, const InventoryOperation& Op, Receipt& Result)
		{
			for(const auto& [ID, Amount] : Op.m_Items)
			{
				if(!Tx.Execute("INSERT INTO tw_eidolon_inventory (UserID,EidolonID,ItemID,Quantity) VALUES (?,?,?,?) "
					"ON DUPLICATE KEY UPDATE Quantity=Quantity+VALUES(Quantity)",
					Db::Bind(Bag.m_Account, Bag.m_Eidolon, ID, Amount)).Ok())
					return false;
			}

			std::string Select = "SELECT ItemID,Quantity FROM tw_eidolon_inventory "
				"WHERE UserID=? AND EidolonID=? AND ItemID>0 AND Quantity>0";
			if(Op.m_Recipient)
				Select += " FOR UPDATE";
			auto Rows = Tx.Execute(Select, Db::Bind(Bag.m_Account, Bag.m_Eidolon));
			if(!Rows.Ok())
				return false;
			while(Rows.Next())
				Result.m_Items.emplace(Rows.GetInt("ItemID"), Rows.GetInt("Quantity"));

			return !Op.m_Recipient || SendLoot(Tx, Bag, Op, Result);
		}

		// Different pool connections may finish out of order. Queue a kill behind
		// the last harvest and commit the debit and letter in the same transaction.
		void Run(Key Bag)
		{
			const auto Op = s_Bags.at(Bag).m_Queue.front();
			auto Snapshot = std::make_shared<Receipt>();
			Db::Transaction(Kind, [Bag, Op, Snapshot](Db::CTransaction& Tx) {
				return Apply(Tx, Bag, Op, *Snapshot);
			}).Then([Bag, Snapshot, Recipient = Op.m_Recipient](Db::CResultSet&& Result) {
				auto& State = s_Bags.at(Bag);
				State.m_Queue.pop_front();
				State.m_LastUse = Instance::Server()->Tick();
				State.m_Failed = !Result.Ok();
				if(Result.Ok())
					State.m_Items = std::move(Snapshot->m_Items);
				else
					dbg_msg("eidolon", "Inventory transaction failed (database error %d).", Result.Error().m_Code);
				if(!State.m_Queue.empty())
					Run(Bag);
				auto* pGS = static_cast<CGS*>(Instance::GameServer());
				if(!pGS)
					return;
				if(Snapshot->m_Mailed && Result.Ok())
					pGS->ChatAccount(Recipient, "Eidolon loot has been sent to your mailbox.");
				if(auto* pOwner = pGS->GetPlayerByUserID(Bag.m_Account))
					pOwner->m_VotesData.UpdateVotesIf(MENU_EIDOLON);
			});
		}

		void Enqueue(Key Bag, InventoryOperation Op)
		{
			auto& State = s_Bags[Bag];
			State.m_LastUse = Instance::Server()->Tick();
			State.m_Queue.push_back(std::move(Op));
			if(State.m_Queue.size() == 1)
				Run(Bag);
		}
	}

	bool KeepOpen(Key Bag)
	{
		auto It = s_Bags.find(Bag);
		if(It == s_Bags.end() || It->second.m_Failed)
			return false;
		It->second.m_LastUse = Instance::Server()->Tick();
		return true;
	}

	bool Ready(Key Bag)
	{
		const auto It = s_Bags.find(Bag);
		return It != s_Bags.end() && !It->second.m_Failed && It->second.m_Queue.empty();
	}

	void Store(Key Bag, Items Loot)
	{
		std::erase_if(Loot, [](const auto& Entry) { return Entry.first <= 0 || Entry.second <= 0; });
		if(!Loot.empty())
			Enqueue(Bag, {std::move(Loot)});
	}

	void Reload(Key Bag)
	{
		const auto It = s_Bags.find(Bag);
		if(It == s_Bags.end() || (It->second.m_Failed && It->second.m_Queue.empty()))
			Enqueue(Bag, {});
	}

	void Deliver(Key Bag, int Killer)
	{
		Enqueue(Bag, {{}, Killer ? Killer : Bag.m_Account, Killer != 0});
	}

	void Tick()
	{
		auto* pServer = Instance::Server();
		if(pServer->Tick() % pServer->TickSpeed() == 0)
			std::erase_if(s_Bags, [pServer](const auto& Entry) {
				return Entry.second.m_Queue.empty() && pServer->Tick() - Entry.second.m_LastUse > 60 * pServer->TickSpeed();
			});
	}

	void Show(CPlayer* pPlayer, int Eidolon, bool AllowClaim)
	{
		const Key Bag {pPlayer->Account()->GetID(), Eidolon};
		VoteWrapper V(pPlayer->GetCID(), VWF_SEPARATE_OPEN, "Eidolon inventory");
		if(!s_Bags.contains(Bag))
			Enqueue(Bag, {});
		auto& State = s_Bags.at(Bag);
		if(State.m_Failed && State.m_Queue.empty())
		{
			V.AddOption("EIDOLON_RELOAD_BAG", Eidolon, "Inventory unavailable. Retry loading");
			return;
		}
		State.m_LastUse = Instance::Server()->Tick();
		if(!State.m_Queue.empty())
			V.Add("Updating inventory...");
		else if(State.m_Items.empty())
			V.Add("No resources yet.");
		for(const auto& [ID, Count] : State.m_Items)
		{
			const auto It = CItemDescription::Data().find(ID);
			if(It != CItemDescription::Data().end())
				V.Add("{} x{}", It->second.GetName(), Count);
		}
		if(AllowClaim && !State.m_Items.empty() && State.m_Queue.empty())
			V.AddOption("EIDOLON_CLAIM", Eidolon, "Send gathered items to my mailbox");
	}
}
