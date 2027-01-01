#include "eidolon_work.h"
#include "eidolon_search.h"
#include "eidolon_inventory.h"

#include <engine/world_status.h>
#include <game/server/core/entities/items/gathering_node.h>
#include <game/server/entities/character_bot.h>
#include <game/server/gamecontext.h>

namespace EidolonWork
{
	namespace
	{
		struct Job
		{
			EidolonInventory::Key m_Bag;
			const CEidolonSite* m_pSite;
			int m_BotCID = -1;
			bool m_Ended {};
			SearchTimer m_Search;
			int m_NextHit {};
			int m_Started {};
			int m_Target = -1;
			std::optional<vec2> m_Goal;
			vec2 m_WalkCheckpoint {};
			int m_WalkCheckAt {};
		};

		// Indexed by owner slot, verified against the account on every world tick.
		std::map<int, Job> s_Jobs;
		std::map<std::pair<int, int>, int> s_Hunts;

		void Search(Job& Work, CPlayerBot* pBot, CCharacterBotAI* pCharacter)
		{
			auto* pGS = pBot->GS();
			const int Now = Instance::Server()->Tick();
			const int Speed = Instance::Server()->TickSpeed();
			const bool Teleport = Work.m_Search.m_Waiting;
			const bool WalkingToNode = Work.m_Goal && Work.m_Target < 0;
			Work.m_Goal.reset();
			Work.m_Target = -1;

			const vec2 Pos = pCharacter->GetPos();
			if(!WalkingToNode)
				Work.m_WalkCheckAt = 0;
			else if(Now >= Work.m_WalkCheckAt)
			{
				if(Work.m_WalkCheckAt && distance_squared(Pos, Work.m_WalkCheckpoint) < 32.f * 32.f)
				{
					Work.m_Search.Miss(Now, Speed);
					Work.m_WalkCheckAt = 0;
					return;
				}
				Work.m_WalkCheckpoint = Pos;
				Work.m_WalkCheckAt = Now + 6 * Speed;
			}

			const auto Point = FindPoint(pGS, *Work.m_pSite, Pos, Teleport);
			if(!Point)
			{
				Work.m_Search.Miss(Now, Speed);
				return;
			}
			Work.m_Search.Found(Now, Speed);
			if(Teleport)
				pCharacter->PlaceAt(Point->m_Destination, pBot->GetMaskVisibleForClients());
			Work.m_Goal = Point->m_Destination;
			Work.m_Target = Point->m_Target;
			auto* pSelected = Point->m_pNode;
			if(!pSelected)
				return;
			if(distance_squared(pCharacter->GetPos(), pSelected->GetPos()) > 64.f * 64.f ||
				!CanReach(pGS, pCharacter->GetPos(), pSelected->GetPos()))
				return;

			Work.m_Goal.reset();
			auto* pOwner = pBot->GetEidolonOwner();
			if(!pOwner || Now < Work.m_NextHit || !EidolonInventory::Ready(Work.m_Bag))
				return;
			Work.m_NextHit = Now + Speed;
			const int Damage = GatherDamage(pOwner->Attributes().Value(AttributeIdentifier::DMG));
			pCharacter->SetAim(pSelected->GetPos() - pCharacter->GetPos(), true);
			pGS->CreateHammerHit(pSelected->GetPos());
			int ID, Amount;
			if(pSelected->Harvest(Damage, ID, Amount))
				EidolonInventory::Store(Work.m_Bag, {{ID, Amount}});
		}

		void Stop(int CID, CPlayer* pOwner)
		{
			auto It = s_Jobs.find(CID);
			if(It == s_Jobs.end())
				return;
			const auto& Work = It->second;
			const auto& Site = *Work.m_pSite;
			if(Work.m_BotCID >= 0)
			{
				auto* pGS = static_cast<CGS*>(Instance::GameServer(Site.m_World));
				auto* pBot = dynamic_cast<CPlayerBot*>(pGS->GetPlayer(Work.m_BotCID));
				if(pBot && IsWorker(pBot) && pBot->GetBotMobID() == CID)
					pGS->DestroyPlayer(Work.m_BotCID);
			}
			if(Site.m_Task == EEidolonTask::Farming)
			{
				auto Hunt = s_Hunts.find({Site.m_World, Site.m_Source});
				if(Hunt != s_Hunts.end() && --Hunt->second == 0)
					s_Hunts.erase(Hunt);
			}
			const bool Dead = Work.m_Ended;
			const int ItemID = Work.m_Bag.m_Eidolon;
			s_Jobs.erase(It);
			if(pOwner)
			{
				if(Dead)
				{
					auto* pItem = pOwner->GetItem(ItemID);
					if(pItem->HasItem() && pItem->GetDurability() > 0)
						pItem->SetDurability(0);
					pOwner->GS()->Chat(CID, "Your eidolon has fallen. Repair its item or respawn to summon it again.");
				}
				else
					pOwner->TryCreateEidolon();
				pOwner->m_VotesData.UpdateVotesIf(MENU_EIDOLON);
			}
		}
	}

	const CEidolonSite* Current(int ClientID)
	{
		const auto It = s_Jobs.find(ClientID);
		return It == s_Jobs.end() ? nullptr : It->second.m_pSite;
	}

	bool IsWorker(const CPlayerBot* pBot)
	{
		if(!pBot || pBot->GetBotType() != TYPE_BOT_EIDOLON)
			return false;
		const auto It = s_Jobs.find(pBot->GetBotMobID());
		return It != s_Jobs.end() && It->second.m_BotCID == pBot->GetCID() &&
			It->second.m_pSite->m_World == pBot->GS()->GetWorldID();
	}

	bool KeepActive(const CPlayerBot* pBot)
	{
		return IsWorker(pBot) || (pBot->GetBotType() == TYPE_BOT_MOB &&
			s_Hunts.contains({pBot->GS()->GetWorldID(), pBot->GetBotMobID()}));
	}

	bool CanHunt(const CPlayerBot* pBot, const CPlayerBot* pMob)
	{
		if(!pMob || !IsWorker(pBot) || pMob->GetBotType() != TYPE_BOT_MOB || pBot->GS() != pMob->GS())
			return false;
		const auto* pSite = Current(pBot->GetBotMobID());
		const auto* pChar = pMob->GetCharacter();
		return pSite->m_Task == EEidolonTask::Farming && pMob->GetBotMobID() == pSite->m_Source &&
			pChar && !Occupied(pBot->GS(), pChar->GetPos());
	}

	void Start(CPlayer* pOwner, int ItemID, const CEidolonSite& Site)
	{
		const int CID = pOwner->GetCID();
		if(Current(CID))
			return;
		pOwner->TryRemoveEidolon();
		auto& Work = s_Jobs[CID];
		Work.m_Bag = {pOwner->Account()->GetID(), ItemID};
		Work.m_pSite = &Site;
		Work.m_Started = Instance::Server()->Tick();
		if(Site.m_Task == EEidolonTask::Farming)
			++s_Hunts[{Site.m_World, Site.m_Source}];
	}

	void Recall(CPlayer* pOwner)
	{
		Stop(pOwner->GetCID(), pOwner);
	}

	void Reset()
	{
		s_Jobs.clear();
		s_Hunts.clear();
	}

	void Tick()
	{
		auto* pServer = Instance::Server();
		for(auto It = s_Jobs.begin(); It != s_Jobs.end();)
		{
			auto& [CID, Work] = *It++;
			const int World = Work.m_pSite->m_World;
			auto* pGS = static_cast<CGS*>(pServer->GameServerPlayer(CID));
			auto* pOwner = pGS ? pGS->GetPlayer(CID, true) : nullptr;
			if(!pOwner || pOwner->Account()->GetID() != Work.m_Bag.m_Account)
			{
				if(pServer->IsClientChangingWorld(CID))
				{
					pServer->PrepareWorld(World);
					EidolonInventory::KeepOpen(Work.m_Bag);
				}
				else
					Stop(CID, nullptr);
				continue;
			}
			const int ID = Work.m_Bag.m_Eidolon;
			auto* pItem = pOwner->GetItem(ID);
			const auto* pInfo = pItem->Info()->Eidolon();
			const bool InventoryOpen = EidolonInventory::KeepOpen(Work.m_Bag);
			if(!InventoryOpen || Work.m_Ended || !pInfo || !pItem->HasItem() ||
				pOwner->GetEquippedSlotItemID(ItemType::EquipEidolon) != ID || pItem->GetDurability() <= 0)
			{
				if(!InventoryOpen)
					pOwner->GS()->Chat(CID, "Eidolon inventory unavailable. Work stopped.");
				Stop(CID, pOwner);
				continue;
			}
			const auto Status = pServer->PrepareWorld(World); // also keeps the map resident
			if(Status == EWorldStatus::Failed)
			{
				pOwner->GS()->Chat(CID, "Cannot load the work world.");
				Stop(CID, pOwner);
				continue;
			}
			if(Status != EWorldStatus::Ready)
				continue;
			auto* pWorld = static_cast<CGS*>(pServer->GameServer(World));
			if(Work.m_BotCID < 0)
			{
				auto* pBot = pWorld->CreateBot(TYPE_BOT_EIDOLON, pInfo->m_BotID, CID);
				if(!pBot)
				{
					pOwner->GS()->Chat(CID, "No free bot slots in this world.");
					Stop(CID, pOwner);
					continue;
				}
				pBot->m_EidolonItemID = ID;
				Work.m_BotCID = pBot->GetCID();
				Work.m_Started = pServer->Tick();
			}
			auto* pBot = dynamic_cast<CPlayerBot*>(pWorld->GetPlayer(Work.m_BotCID));
			if(!IsWorker(pBot) || (!pBot->GetCharacter() && pServer->Tick() - Work.m_Started > 10 * pServer->TickSpeed()))
			{
				pOwner->GS()->Chat(CID, "Eidolon could not spawn in the work world.");
				Stop(CID, pOwner);
			}
		}
	}

	void Process(CPlayerBot* pBot, CCharacterBotAI* pCharacter)
	{
		auto& Work = s_Jobs.at(pBot->GetBotMobID());
		if(Work.m_Search.Due(Instance::Server()->Tick()))
			Search(Work, pBot, pCharacter);
		pBot->m_TargetPos = Work.m_Goal;
		auto* pTarget = pCharacter->AI()->GetTarget();
		if(Work.m_Target < 0)
			pTarget->Reset();
		if(!Work.m_Goal)
			return;
		if(Work.m_Target >= 0)
		{
			auto* pMob = dynamic_cast<CPlayerBot*>(pBot->GS()->GetPlayer(Work.m_Target));
			if(!CanHunt(pBot, pMob))
			{
				pTarget->Reset();
				pBot->m_TargetPos.reset();
				Work.m_Search.m_Next = 0;
				return;
			}
			const vec2 Pos = pMob->GetCharacter()->GetPos();
			pBot->m_TargetPos = Pos;
			pTarget->Set(Work.m_Target, 100);
			if(EidolonInventory::Ready(Work.m_Bag) && CanReach(pBot->GS(), pCharacter->GetPos(), Pos))
			{
				pCharacter->SetAim(Pos - pCharacter->GetPos());
				pCharacter->SelectWeaponAtRandomInterval();
				pCharacter->Fire();
			}
		}
		else if(distance_squared(pCharacter->GetPos(), *Work.m_Goal) < 16.f * 16.f)
		{
			pBot->m_TargetPos.reset();
			return;
		}
		pCharacter->Move();
	}

	void OnDeath(CPlayerBot* pBot, int Killer)
	{
		auto& Work = s_Jobs.at(pBot->GetBotMobID());
		if(Work.m_Ended)
			return;
		Work.m_Ended = true;
		pBot->SetEidolonDead();
		auto* pKiller = pBot->GS()->GetPlayer(Killer, true);
		if(pKiller && !pKiller->IsBot())
			EidolonInventory::Deliver(Work.m_Bag, pKiller->Account()->GetID());
	}

	void OnMobKilled(CPlayerBot* pBot, CPlayerBot* pMob)
	{
		const auto& Mob = pMob->GetMobInfo();
		EidolonInventory::Items Loot;
		for(int i = 0; i < MAX_DROPPED_FROM_MOBS; ++i)
		{
			const int ID = Mob.m_aDropItem[i];
			const int Count = Mob.m_aValueItem[i];
			if(ID > 0 && Count > 0 && CItemDescription::Data().contains(ID) && random_float(100.f) < Mob.m_aRandomItem[i])
				Loot[ID] = std::min<int64_t>(int64_t(Loot[ID]) + Count, std::numeric_limits<int>::max());
		}
		EidolonInventory::Store(s_Jobs.at(pBot->GetBotMobID()).m_Bag, std::move(Loot));
	}
}
