#include "eidolon_work.h"
#include "eidolon_search.h"
#include "eidolon_manager.h"
#include "eidolon_inventory.h"

#include <engine/world_status.h>
#include <game/server/core/entities/items/gathering_node.h>
#include <game/server/core/entities/items/fishing_rod.h>
#include <game/server/entities/character_bot.h>
#include <game/server/gamecontext.h>

namespace EidolonWork
{
	namespace
	{
		struct Job
		{
			EidolonInventory::Key m_Bag;
			CEidolonSite m_Site;
			int m_BotCID = -1;
			bool m_Died {};
			SearchTimer m_Search;
			int m_NextHarvestHit {};
			int m_SpawnRequestedAt {};
			std::optional<WorkTarget> m_Target;
			std::optional<vec2> m_Goal;
			ApproachProgress m_Approach;
		};

		// Indexed by owner slot, verified against the account on every world tick.
		std::map<int, Job> s_Jobs;
		std::map<std::pair<int, int>, int> s_Hunts;

		Job* FindJob(const CPlayerBot* pBot)
		{
			if(!pBot || pBot->GetBotType() != TYPE_BOT_EIDOLON)
				return nullptr;

			const auto It = s_Jobs.find(pBot->GetBotMobID());
			if(It == s_Jobs.end())
				return nullptr;

			auto& Work = It->second;
			return Work.m_BotCID == pBot->GetCID() && Work.m_Bag.m_Eidolon == pBot->m_EidolonItemID &&
				Work.m_Site.m_World == pBot->GS()->GetWorldID() ? &Work : nullptr;
		}

		const Job* FishingJob(const CPlayerBot* pBot, vec2 Water)
		{
			const auto* pWork = FindJob(pBot);
			if(!pWork || pWork->m_Died || pWork->m_Goal || !pWork->m_Target || !pWork->m_Target->m_Bank ||
				pWork->m_Target->m_Pos != Water)
				return nullptr;
			return pWork;
		}

		CPlayer* FindOwner(int CID, const Job& Work)
		{
			auto* pGS = static_cast<CGS*>(Instance::Server()->GameServerPlayer(CID));
			auto* pOwner = pGS ? pGS->GetPlayer(CID, true) : nullptr;
			return pOwner && pOwner->Account()->GetID() == Work.m_Bag.m_Account ? pOwner : nullptr;
		}

		void HarvestNode(Job& Work, CPlayerBot* pBot, CCharacterBotAI* pCharacter, CEntityGatheringNode& Node, int Now, int TickSpeed)
		{
			auto* pGS = pBot->GS();
			const vec2 Pos = pCharacter->GetPos();
			const vec2 NodePos = Node.GetPos();
			pCharacter->SetAim(NodePos - Pos, true);
			auto* pOwner = pBot->GetEidolonOwner();
			if(!pOwner || Now < Work.m_NextHarvestHit || !EidolonInventory::Ready(Work.m_Bag))
				return;

			Work.m_NextHarvestHit = Now + TickSpeed;
			const int Damage = GatherDamage(pOwner->Attributes().Value(AttributeIdentifier::DMG));
			pGS->CreateHammerHit(NodePos);
			int ID, Amount;
			if(Node.Harvest(Damage, ID, Amount))
				EidolonInventory::Store(Work.m_Bag, {{ID, Amount}});
		}

		bool InRange(CCharacterBotAI* pCharacter, const WorkPoint& Point)
		{
			const vec2 Pos = pCharacter->GetPos();
			const vec2 Target = Point.m_Target.m_Pos;
			if(Point.m_Target.m_Bank)
				return distance_squared(Pos, Point.m_Destination) <= 16.f * 16.f &&
					pCharacter->IsGrounded() && CanCast(pCharacter->GS(), Pos, Target);

			const float Range = Point.m_pNode ? 64.f : 80.f;
			return distance_squared(Pos, Target) <= Range * Range && CanReach(pCharacter->GS(), Pos, Target);
		}

		void Search(Job& Work, CPlayerBot* pBot, CCharacterBotAI* pCharacter)
		{
			auto* pGS = pBot->GS();
			const int Now = Instance::Server()->Tick();
			const int TickSpeed = Instance::Server()->TickSpeed();
			const vec2 Pos = pCharacter->GetPos();
			bool Teleport = Work.m_Search.m_Waiting;
			auto Point = FindPoint(pGS, Work.m_Site, Pos, Teleport, Work.m_Target, pBot->GetBotMobID());
			Work.m_Goal.reset();
			Work.m_Target.reset();

			bool Arrived = Point && !Teleport && InRange(pCharacter, *Point);
			if(Point && !Teleport && !Arrived)
			{
				const auto* pMob = pGS->GetPlayerChar(Point->m_Target.m_MobCID);
				const float Distance = distance(Pos, Point->m_Destination);
				if(Work.m_Approach.Stalled(Point->m_Target, Distance, pMob ? pMob->Health() : 0, Now, TickSpeed))
				{
					Teleport = true;
					if(pMob)
					{
						if(auto Landing = FindLanding(pGS, Point->m_Target.m_Pos, pBot->GetBotMobID()))
							Point->m_Destination = *Landing;
						else
							Point.reset();
					}
				}
			}
			else
				Work.m_Approach = {};

			if(!Point)
			{
				Work.m_Approach = {};
				Work.m_Search.Miss(Now, TickSpeed);
				return;
			}

			Work.m_Search.Found(Now, TickSpeed);
			if(Teleport)
			{
				pCharacter->PlaceAt(Point->m_Destination, pBot->GetMaskVisibleForClients());
				Arrived = InRange(pCharacter, *Point);
				Work.m_Approach = {};
			}
			Work.m_Target = Point->m_Target;
			if(Point->m_Target.m_MobCID >= 0 || !Arrived)
				Work.m_Goal = Point->m_Destination;
			else if(Point->m_Target.m_Bank)
			{
				if(!pCharacter->m_pFishingRod && EidolonInventory::Ready(Work.m_Bag))
					Cast(pCharacter, Point->m_Target.m_Pos);
			}
			else if(Point->m_pNode)
				HarvestNode(Work, pBot, pCharacter, *Point->m_pNode, Now, TickSpeed);
		}

		void Stop(int CID, CPlayer* pOwner)
		{
			auto It = s_Jobs.find(CID);
			if(It == s_Jobs.end())
				return;
			const auto& Work = It->second;
			const auto& Site = Work.m_Site;
			if(Work.m_BotCID >= 0)
			{
				auto* pGS = static_cast<CGS*>(Instance::GameServer(Site.m_World));
				auto* pBot = pGS ? dynamic_cast<CPlayerBot*>(pGS->GetPlayer(Work.m_BotCID)) : nullptr;
				if(pBot && IsWorker(pBot) && pBot->GetBotMobID() == CID)
					pGS->DestroyPlayer(Work.m_BotCID);
			}
			if(Site.m_Task == EEidolonTask::Farming)
			{
				auto Hunt = s_Hunts.find({Site.m_World, Site.m_Source});
				if(Hunt != s_Hunts.end() && --Hunt->second == 0)
					s_Hunts.erase(Hunt);
			}
			const bool Dead = Work.m_Died;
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

		bool KeepJobRunning(Job& Work, CPlayer* pOwner)
		{
			auto* pServer = Instance::Server();
			const int CID = pOwner->GetCID();
			const int World = Work.m_Site.m_World;
			const int ID = Work.m_Bag.m_Eidolon;
			auto* pItem = pOwner->GetItem(ID);
			const auto* pInfo = pItem->Info()->Eidolon();
			const bool InventoryOpen = EidolonInventory::KeepOpen(Work.m_Bag);
			if(!InventoryOpen)
			{
				pOwner->GS()->Chat(CID, "Eidolon inventory unavailable. Work stopped.");
				return false;
			}
			if(Work.m_Died || !pInfo || !pItem->HasItem() ||
				pOwner->GetEquippedSlotItemID(ItemType::EquipEidolon) != ID || pItem->GetDurability() <= 0)
				return false;
			const auto Status = pServer->PrepareWorld(World); // also keeps the map resident
			if(Status == EWorldStatus::Failed)
			{
				pOwner->GS()->Chat(CID, "Cannot load the work world.");
				return false;
			}
			if(Status != EWorldStatus::Ready)
				return true;
			auto* pWorld = static_cast<CGS*>(pServer->GameServer(World));
			if(!pWorld)
				return false;
			if(Work.m_BotCID < 0)
			{
				if(Work.m_Site.m_Task == EEidolonTask::Fishing &&
					!pWorld->Core()->EidolonManager()->FishingSpots().contains(Work.m_Site.m_Source))
				{
					pOwner->GS()->Chat(CID, "No fishing spot found for '{}' in this world.", Work.m_Site.m_Name);
					return false;
				}
				auto* pBot = pWorld->CreateBot(TYPE_BOT_EIDOLON, pInfo->m_BotID, CID);
				if(!pBot)
				{
					pOwner->GS()->Chat(CID, "No free bot slots in this world.");
					return false;
				}
				pBot->m_EidolonItemID = ID;
				Work.m_BotCID = pBot->GetCID();
				Work.m_SpawnRequestedAt = pServer->Tick();
			}
			auto* pBot = dynamic_cast<CPlayerBot*>(pWorld->GetPlayer(Work.m_BotCID));
			const bool SpawnTimedOut = pServer->Tick() - Work.m_SpawnRequestedAt > 10 * pServer->TickSpeed();
			if(FindJob(pBot) != &Work || pBot->IsMarkedForDestroy() || (!pBot->GetCharacter() && SpawnTimedOut))
			{
				pOwner->GS()->Chat(CID, "Eidolon could not spawn in the work world.");
				return false;
			}
			return true;
		}
	}

	const CEidolonSite* Current(int ClientID)
	{
		const auto It = s_Jobs.find(ClientID);
		return It == s_Jobs.end() ? nullptr : &It->second.m_Site;
	}

	bool IsWorker(const CPlayerBot* pBot)
	{
		return FindJob(pBot) != nullptr;
	}

	CPlayer* Owner(const CPlayerBot* pBot)
	{
		if(const auto* pWork = FindJob(pBot))
			return FindOwner(pBot->GetBotMobID(), *pWork);
		return pBot->GS()->GetPlayer(pBot->GetBotMobID());
	}

	bool KeepActive(const CPlayerBot* pBot)
	{
		return IsWorker(pBot) || (!s_Hunts.empty() && pBot->GetBotType() == TYPE_BOT_MOB &&
			s_Hunts.contains({pBot->GS()->GetWorldID(), pBot->GetBotMobID()}));
	}

	bool CanHunt(const CPlayerBot* pBot, CPlayerBot* pMob)
	{
		const auto* pWork = FindJob(pBot);
		return pWork && !pWork->m_Died && pWork->m_Target && pMob && pBot->GS() == pMob->GS() &&
			pWork->m_Target->m_MobCID == pMob->GetCID() && ValidMob(pMob, pWork->m_Site.m_Source) &&
			!Occupied(pBot->GS(), pMob->GetCharacter()->GetPos(), pBot->GetBotMobID());
	}

	const CEidolonSite* FishingSite(const CPlayerBot* pBot, vec2 Water)
	{
		const auto* pWork = FishingJob(pBot, Water);
		return pWork ? &pWork->m_Site : nullptr;
	}

	bool CatchFish(CPlayerBot* pBot, vec2 Water, int ItemID, int Amount)
	{
		const auto* pWork = FishingJob(pBot, Water);
		if(!pWork || !EidolonInventory::Ready(pWork->m_Bag))
			return false;
		const auto* pChar = pBot->GetCharacter();
		if(!pChar || Occupied(pBot->GS(), pChar->GetPos(), pBot->GetBotMobID()) ||
			Occupied(pBot->GS(), Water, pBot->GetBotMobID()) ||
			!CanCast(pBot->GS(), pChar->GetPos(), Water))
			return false;

		EidolonInventory::Store(pWork->m_Bag, {{ItemID, Amount}});
		return true;
	}

	void Start(CPlayer* pOwner, int ItemID, const CEidolonSite& Site)
	{
		const int CID = pOwner->GetCID();
		if(Current(CID))
			return;
		pOwner->TryRemoveEidolon();
		auto& Work = s_Jobs[CID];
		Work.m_Bag = {pOwner->Account()->GetID(), ItemID};
		Work.m_Site = Site;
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
			const int World = Work.m_Site.m_World;
			auto* pOwner = FindOwner(CID, Work);
			if(!pOwner)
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
			if(!KeepJobRunning(Work, pOwner))
				Stop(CID, pOwner);
		}
	}

	void Process(CPlayerBot* pBot, CCharacterBotAI* pCharacter)
	{
		auto* pWork = FindJob(pBot);
		if(!pWork || pWork->m_Died)
			return;
		auto& Work = *pWork;
		if(Work.m_Search.Due(Instance::Server()->Tick()))
		{
			Search(Work, pBot, pCharacter);
			if(auto* pRod = pCharacter->m_pFishingRod; pRod && (!Work.m_Target || Work.m_Goal || !pRod->Targets(Work.m_Target->m_Pos)))
				pRod->MarkForDestroy();
		}
		const int MobCID = Work.m_Target ? Work.m_Target->m_MobCID : -1;
		pBot->m_TargetPos = Work.m_Goal;
		auto* pTarget = pCharacter->AI()->GetTarget();
		if(MobCID < 0)
			pTarget->Reset();
		if(!Work.m_Goal)
		{
			if(pCharacter->m_Core.m_HookState == HOOK_GRABBED)
				pCharacter->ResetHook();
			return;
		}
		if(MobCID >= 0)
		{
			auto* pMob = dynamic_cast<CPlayerBot*>(pBot->GS()->GetPlayer(MobCID));
			if(!ValidMob(pMob, Work.m_Site.m_Source))
			{
				pTarget->Reset();
				pBot->m_TargetPos.reset();
				Work.m_Search.m_Next = 0;
				return;
			}
			const vec2 Pos = pMob->GetCharacter()->GetPos();
			pBot->m_TargetPos = Pos;
			if(pTarget->GetCID() != MobCID)
				pTarget->Set(MobCID, 100);
			if(EidolonInventory::Ready(Work.m_Bag) && CanReach(pBot->GS(), pCharacter->GetPos(), Pos))
			{
				pCharacter->SetAim(Pos - pCharacter->GetPos(), true);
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
		auto* pWork = FindJob(pBot);
		if(!pWork || pWork->m_Died)
			return;
		pWork->m_Died = true;
		pBot->SetEidolonDead();
		auto* pKiller = pBot->GS()->GetPlayer(Killer, true);
		if(pKiller && !pKiller->IsBot())
		{
			const int KillerAccount = pKiller->Account()->GetID();
			EidolonInventory::SendPenalty(pWork->m_Bag, KillerAccount);
		}
	}

	void OnMobKilled(CPlayerBot* pBot, CPlayerBot* pMob)
	{
		const auto* pWork = FindJob(pBot);
		if(!pWork || pWork->m_Died)
			return;
		const auto& Mob = pMob->GetMobInfo();
		EidolonInventory::Items Loot;
		for(int i = 0; i < MAX_DROPPED_FROM_MOBS; ++i)
		{
			const int ID = Mob.m_aDropItem[i];
			const int Count = Mob.m_aValueItem[i];
			if(ID > 0 && Count > 0 && CItemDescription::Data().contains(ID) && random_float(100.f) < Mob.m_aRandomItem[i])
				Loot[ID] = std::min<int64_t>(int64_t(Loot[ID]) + Count, std::numeric_limits<int>::max());
		}
		EidolonInventory::Store(pWork->m_Bag, std::move(Loot));
	}
}
