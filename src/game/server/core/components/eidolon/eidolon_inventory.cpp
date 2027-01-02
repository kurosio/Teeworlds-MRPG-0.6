#include "eidolon_inventory.h"

#include <engine/server/db/db_async.h>
#include <game/server/gamecontext.h>
#include <game/server/core/tools/db_async_context.h>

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
			Items m_Deposit;
			int m_Killer {};
			Items m_Claim;
			std::shared_ptr<DbAsync::CContextBase> m_pClaimant;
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

		bool DebitLoot(Db::CTransaction& Tx, Key Bag, const Items& Payout, Items& Remaining)
		{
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

		bool PayKiller(Db::CTransaction& Tx, Key Bag, int Killer, Receipt& Result)
		{
			const auto Payout = TakeShare(Result.m_Items);
			if(Payout.empty())
				return true;
			if(!DebitLoot(Tx, Bag, Payout, Result.m_Items))
				return false;

			CItemsContainer Attachments;
			for(const auto& [ID, Count] : Payout)
				Attachments.emplace_back(ID, Count);
			const nlohmann::json Mail = {{"items", Attachments}};
			Result.m_Mailed = Tx.Execute("INSERT INTO tw_accounts_mailbox (Name,Description,AttachedItems,UserID,Sender) "
				"VALUES ('Eidolon loot','Spoils from a defeated worker',?,?,'Eidolon')", Db::Bind(Mail.dump(), Killer)).Changed();
			return Result.m_Mailed;
		}

		int Claimable(CPlayer* pPlayer, int ID, int Amount)
		{
			if(!pPlayer || !CItemDescription::Data().contains(ID))
				return 0;
			const auto* pItem = pPlayer->GetItem(ID);
			const int Limit = pItem->Info()->IsStackable() ? std::numeric_limits<int>::max() : 1;
			return std::clamp(Limit - std::max(0, pItem->GetValue()), 0, Amount);
		}

		void Receive(Key Bag, CPlayer* pPlayer, Items ItemsToGive)
		{
			if(pPlayer && pPlayer->Account()->GetID() == Bag.m_Account)
			{
				for(auto& [ID, Amount] : ItemsToGive)
				{
					const int Count = Claimable(pPlayer, ID, Amount);
					if(Count && pPlayer->GetItem(ID)->Add(Count))
						Amount -= Count;
				}
			}
			// A disconnect or a newly occupied slot must not discard the withdrawal.
			Store(Bag, std::move(ItemsToGive));
		}

		bool Apply(Db::CTransaction& Tx, Key Bag, const InventoryOperation& Op, Receipt& Result)
		{
			for(const auto& [ID, Amount] : Op.m_Deposit)
			{
				if(!Tx.Execute("INSERT INTO tw_eidolon_inventory (UserID,EidolonID,ItemID,Quantity) VALUES (?,?,?,?) "
					"ON DUPLICATE KEY UPDATE Quantity=Quantity+VALUES(Quantity)",
					Db::Bind(Bag.m_Account, Bag.m_Eidolon, ID, Amount)).Ok())
					return false;
			}

			std::string Select = "SELECT ItemID,Quantity FROM tw_eidolon_inventory "
				"WHERE UserID=? AND EidolonID=? AND ItemID>0 AND Quantity>0";
			if(Op.m_Killer || !Op.m_Claim.empty())
				Select += " FOR UPDATE";
			auto Rows = Tx.Execute(Select, Db::Bind(Bag.m_Account, Bag.m_Eidolon));
			if(!Rows.Ok())
				return false;
			while(Rows.Next())
				Result.m_Items.emplace(Rows.GetInt("ItemID"), Rows.GetInt("Quantity"));

			if(Op.m_Killer)
				return PayKiller(Tx, Bag, Op.m_Killer, Result);
			for(const auto& [ID, Amount] : Op.m_Claim)
			{
				auto It = Result.m_Items.find(ID);
				if(It == Result.m_Items.end() || It->second < Amount)
					return false;
				It->second -= Amount;
			}
			return DebitLoot(Tx, Bag, Op.m_Claim, Result.m_Items);
		}

		void RefreshInventory(Key Bag, int Killer)
		{
			auto* pGS = static_cast<CGS*>(Instance::GameServer());
			if(!pGS)
				return;
			if(Killer)
				pGS->ChatAccount(Killer, "Eidolon loot has been sent to your mailbox.");
			if(auto* pOwner = pGS->GetPlayerByUserID(Bag.m_Account))
				pOwner->m_VotesData.UpdateVotesIf(MENU_EIDOLON);
		}

		// Keep the front request queued through delivery so item events cannot start a second claim.
		void Run(Key Bag)
		{
			auto pOp = std::make_shared<InventoryOperation>(std::move(s_Bags.at(Bag).m_Queue.front()));
			auto pReceipt = std::make_shared<Receipt>();
			Db::Transaction(Kind, [Bag, pOp, pReceipt](Db::CTransaction& Tx) {
				return Apply(Tx, Bag, *pOp, *pReceipt);
			}).Then([Bag, pOp, pReceipt](Db::CResultSet&& Result) {
				auto& State = s_Bags.at(Bag);
				State.m_LastUse = Instance::Server()->Tick();
				State.m_Failed = !Result.Ok();
				int NotifiedKiller = 0;
				if(Result.Ok())
				{
					State.m_Items = std::move(pReceipt->m_Items);
					if(pOp->m_pClaimant)
						Receive(Bag, pOp->m_pClaimant->GetPlayer(true), std::move(pOp->m_Claim));
					if(pReceipt->m_Mailed)
						NotifiedKiller = pOp->m_Killer;
				}
				else
					dbg_msg("eidolon", "Inventory transaction failed (database error %d).", Result.Error().m_Code);

				State.m_Queue.pop_front();
				if(!State.m_Queue.empty())
					Run(Bag);
				RefreshInventory(Bag, NotifiedKiller);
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

	void Claim(CPlayer* pPlayer, Key Bag)
	{
		if(!Ready(Bag) || !pPlayer || pPlayer->Account()->GetID() != Bag.m_Account)
			return;

		InventoryOperation Op;
		for(const auto& [ID, Count] : s_Bags.at(Bag).m_Items)
		{
			const int Amount = Claimable(pPlayer, ID, Count);
			if(Amount)
				Op.m_Claim.emplace(ID, Amount);
		}
		if(Op.m_Claim.empty())
		{
			pPlayer->GS()->Chat(pPlayer->GetCID(), "No items can be collected right now.");
			return;
		}
		Op.m_pClaimant = DbAsync::MakeContext(pPlayer->GetCID());
		Enqueue(Bag, std::move(Op));
	}

	void SendPenalty(Key Bag, int Killer)
	{
		if(Killer > 0 && Killer != Bag.m_Account)
			Enqueue(Bag, {{}, Killer});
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
			V.AddOption("EIDOLON_CLAIM", Eidolon, "Collect items");
	}
}
