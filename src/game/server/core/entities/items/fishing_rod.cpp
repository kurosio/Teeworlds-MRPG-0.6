#include "fishing_rod.h"

#include <game/server/gamecontext.h>
#include <game/server/playerbot.h>
#include <game/server/core/components/eidolon/eidolon_fishing.h>
#include <game/server/core/components/eidolon/eidolon_work.h>
#include <game/server/entity_manager.h>
#include <generated/server_data.h>

CEntityFishingRod::CEntityFishingRod(CGameWorld* pGameWorld, int ClientID, vec2 Position, vec2 Force, bool AutoMode, std::optional<vec2> WorkerTarget)
	: CEntity(pGameWorld, CGameWorld::ENTTYPE_TOOLS, Position, 0, ClientID), m_WorkerTarget(WorkerTarget)
{
	m_EndRodPoint = Position;
	m_Rope.Init(NUM_ROPE_POINTS, Position, Force);
	m_Fishing.m_State = FishingNow::WAITING;
	m_Fishing.m_HookingTime = SERVER_TICK_SPEED * (5 + rand() % 14);
	m_FloatInWater = false;
	m_AutoMode = AutoMode || m_WorkerTarget.has_value();
	m_LastAutoPullTick = 0;

	AddSnappingGroupIds(ROD, NUM_ROD_POINTS);
	AddSnappingGroupIds(ROPE, NUM_ROPE_POINTS);
	GameWorld()->InsertEntity(this);
}

CEntityFishingRod::~CEntityFishingRod()
{
	if(auto* pChar = GS()->GetPlayerChar(m_ClientID); pChar && pChar->m_pFishingRod == this)
		pChar->m_pFishingRod = nullptr;
}

vec2 CEntityFishingRod::CalculateRodPoint(bool FacingRight, size_t Segment) const
{
	if(Segment == NUM_ROD_POINTS - 1)
		return RodTip(m_Pos, FacingRight);
	const vec2 Offset = Segment == 0 ? vec2(100, -60) : vec2(140, -50);
	return m_Pos + vec2(FacingRight ? Offset.x : -Offset.x, Offset.y);
}

void CEntityFishingRod::UpdateRodEndPoint(const CCharacter* pChar)
{
	if(!pChar)
		return;

	const bool FacingRight = pChar->m_LatestInput.m_TargetX > 0.f;
	m_EndRodPoint = CalculateRodPoint(FacingRight, NUM_ROD_POINTS - 1);
}

void CEntityFishingRod::Tick()
{
	// check valid
	auto* pChar = GS()->GetPlayerChar(m_ClientID);
	if(!pChar || pChar->m_pFishingRod != this || IsMarkedForDestroy() || m_Rope.m_vPoints.size() < 2)
	{
		MarkForDestroy();
		return;
	}

	// is success or big distance
	const auto distanceBetween = distance(m_Rope.m_vPoints.front(), m_Rope.m_vPoints.back());
	if(distanceBetween > 800.f || m_Fishing.m_State == FishingNow::SUCCESS)
	{
		MarkForDestroy();
		return;
	}

	// away fish
	if(m_Fishing.m_State == FishingNow::AWAY)
	{
		if(!m_WorkerTarget)
			GS()->Chat(m_ClientID, "The fish got away!");
		MarkForDestroy();
		return;
	}

	if(m_WorkerTarget)
	{
		TickWorker(pChar);
		return;
	}

	// check equip fishing rod
	auto* pPlayer = pChar->GetPlayer();
	const auto EquippedFishrodItemIdOpt = pPlayer->GetEquippedSlotItemID(ItemType::EquipFishrod);
	if(!EquippedFishrodItemIdOpt.has_value())
	{
		GS()->Chat(m_ClientID, "To start fishing, equip a fishing rod.");
		MarkForDestroy();
		return;
	}

	const auto* pRodInfo = GS()->GetItemInfo(*EquippedFishrodItemIdOpt);
	const char* pRodName = pRodInfo->GetName();

	// update
	m_Pos = pChar->m_Core.m_Pos;
	UpdateRodEndPoint(pChar);
	m_Rope.UpdatePhysics(GS()->Collision(), 3.0f, 16.f, 64.f);
	m_Rope.m_vPoints[0] = m_EndRodPoint;

	// view cam effect
	const auto& lastPoint = m_Rope.m_vPoints.back();
	pPlayer->LockedView().ViewLock(lastPoint, true);

	// fishing only water
	const auto& TestBox = vec2(lastPoint.x, lastPoint.y + 18.f);
	if((GS()->Collision()->GetCollisionFlagsAt(TestBox) & CCollision::COLFLAG_WATER) == 0)
	{
		// pulling unground water
		if(m_Fishing.m_State == FishingNow::PULLING)
			m_Fishing.m_State = FishingNow::AWAY;
		m_FloatInWater = false;
		return;
	}

	// mark float in water and send sound
	if(!m_FloatInWater)
	{
		GS()->CreateSound(TestBox, SOUND_SFX_WATER);
		m_FloatInWater = true;
	}

	// check node
	const auto switchNumber = GS()->Collision()->GetSwitchTileNumber(TestBox).value_or(-1);
	auto* pNode = GS()->Collision()->GetFishNode(switchNumber);
	if(!pNode)
	{
		GS()->Broadcast(m_ClientID, BroadcastPriority::GameInformation, 50, "There are no fish in this area.");
		return;
	}

	// check leveling
	auto* pFisherman = pPlayer->Account()->GetProfession(ProfessionIdentifier::Fisherman);
	if(pFisherman->GetLevel() < pNode->Level)
	{
		GS()->Broadcast(m_ClientID, BroadcastPriority::GameWarning, 100, "Your level is too low for '{}'. Required level: {}.", pNode->Name, pNode->Level);
		return;
	}

	// fishing logic
	FishingTick(pPlayer, pFisherman, pNode, pRodName);
}

void CEntityFishingRod::TickWorker(CCharacter* pChar)
{
	auto* pBot = dynamic_cast<CPlayerBot*>(pChar->GetPlayer());
	const vec2 Water = *m_WorkerTarget;
	auto* pCollision = GS()->Collision();
	auto* pNode = pCollision->GetFishNode(pCollision->GetSwitchTileNumber(Water).value_or(-1));
	const auto* pSite = pBot ? EidolonWork::Current(pBot->GetBotMobID()) : nullptr;
	const vec2 Pos = pChar->GetPos();
	if(!pSite || pSite->m_Task != EEidolonTask::Fishing || !EidolonWork::IsWorker(pBot) ||
		!pNode || pNode->m_ID != pSite->m_Source || pNode->m_vItems.isEmpty() ||
		!pCollision->CheckPoint(Water, CCollision::COLFLAG_WATER) || !pChar->IsGrounded() ||
		((Pos != m_Pos || !m_CastTicks) && !EidolonWork::CanCast(GS(), Pos, Water)))
	{
		MarkForDestroy();
		return;
	}

	m_Pos = Pos;
	m_EndRodPoint = RodTip(m_Pos, Water.x > m_Pos.x);
	const float PreviousX = m_Rope.m_vPoints.back().x;
	m_Rope.UpdatePhysics(pCollision, 3.f, 16.f, 64.f);
	m_Rope.m_vPoints.front() = m_EndRodPoint;
	auto& Float = m_Rope.m_vPoints.back();
	const vec2 Surface = Water - vec2(0, 18);
	const int CastDuration = std::max(1, Server()->TickSpeed() / 2);
	if(m_CastTicks < CastDuration)
	{
		const float t = float(++m_CastTicks) / CastDuration;
		Float = mix(m_EndRodPoint, Surface, t);
		return;
	}
	if(!m_FloatInWater)
	{
		GS()->CreateSound(Water, SOUND_SFX_WATER);
		m_FloatInWater = true;
	}
	Float = m_Fishing.m_State == FishingNow::PULLING ? vec2(PreviousX, Surface.y) : Surface;
	FishingTick(pBot, nullptr, pNode, nullptr);
}

bool CEntityFishingRod::PullRequested()
{
	if(!m_WorkerTarget)
		Server()->Input()->BlockInputGroup(m_ClientID, BLOCK_INPUT_FIRE);
	return m_AutoMode ? Server()->Tick() - m_LastAutoPullTick >= Server()->TickSpeed() - 1 :
		Server()->Input()->IsKeyClicked(m_ClientID, KEY_EVENT_FIRE);
}

void CEntityFishingRod::FishingTick(CPlayer* pPlayer, CProfession* pFisherman, GatheringNode* pNode, const char* pRodName)
{
	m_Fishing.m_HookingTime--;

	// left time for fishing
	if(m_Fishing.m_HookingTime <= 0)
	{
		if(m_Fishing.m_State == FishingNow::HOOKING)
		{
			const auto HookingNextTime = !m_WorkerTarget && pPlayer->GetItem(itFishBait)->IsEquipped() ? 10 : 15;
			m_Fishing.m_State = FishingNow::WAITING;
			m_Fishing.m_HookingTime = SERVER_TICK_SPEED * (3 + HookingNextTime);
		}
		else
		{
			m_Fishing.m_State = FishingNow::AWAY;
		}

		return;
	}

	// waiting state
	if(m_Fishing.m_State == FishingNow::WAITING)
	{
		if(m_Fishing.m_HookingTime <= (Server()->TickSpeed() * 3) + 1)
		{
			const auto lastPoint = m_Rope.m_vPoints.back();
			m_Fishing.m_State = FishingNow::HOOKING;
			m_LastAutoPullTick = Server()->Tick();
			GS()->CreateSound(lastPoint, SOUND_SFX_WATER);
		}

		if(!m_WorkerTarget)
			GS()->Broadcast(m_ClientID, BroadcastPriority::GameInformation, 50, "Waiting for fish: '{}' | Rod: {} | Mode: {}",
				pNode->Name, pRodName, m_AutoMode ? "Auto" : "Manual");
		return;
	}

	// hooking state
	if(m_Fishing.m_State == FishingNow::HOOKING)
	{
		// effect hooking
		if(m_Fishing.m_HookingTime % Server()->TickSpeed() == 0)
		{
			const auto lastPoint = m_Rope.m_vPoints.back();
			GS()->CreateDeath(lastPoint, m_ClientID);
			m_Rope.SetForce(vec2(0.f, 5.f));
		}

		if(PullRequested())
		{
			m_Fishing.m_State = FishingNow::PULLING;
			m_Fishing.m_Health = pNode->Health;
			m_Fishing.m_HookingTime = Server()->TickSpeed() * 3;
			m_LastAutoPullTick = Server()->Tick();
		}

		if(!m_WorkerTarget)
			GS()->Broadcast(m_ClientID, BroadcastPriority::GameInformation, 50, "Something's biting. Hook the fish! [{}s]",
				m_Fishing.m_HookingTime / Server()->TickSpeed());
		return;
	}

	// pulling
	if(m_Fishing.m_State == FishingNow::PULLING)
	{
		// set end point
		if(!m_Fishing.m_FromPoint)
		{
			const auto lastPoint = m_Rope.m_vPoints.back();
			m_Fishing.m_FromPoint = lastPoint;
			m_Fishing.m_InterpolatedX = lastPoint.x;
		}

		if(PullRequested())
		{
			auto* pFisher = m_WorkerTarget ? static_cast<CPlayerBot*>(pPlayer)->GetEidolonOwner() : pPlayer;
			if(!pFisher)
			{
				MarkForDestroy();
				return;
			}
			const auto Damage = maximum(1, pFisher->Attributes().Value(AttributeIdentifier::Patience));
			// A worker with low Patience may need more than three automatic pulls.
			if(m_WorkerTarget)
				m_Fishing.m_HookingTime = Server()->TickSpeed() * 3;
			m_Fishing.m_Health = maximum(m_Fishing.m_Health - Damage, 0);
			m_LastAutoPullTick = Server()->Tick();

			const auto totalDamage = pNode->Health - m_Fishing.m_Health;
			float percentDmg = translate_to_percent(pNode->Health, totalDamage);
			m_Fishing.m_InterpolatedX = (*m_Fishing.m_FromPoint).x + ((m_EndRodPoint.x - (*m_Fishing.m_FromPoint).x) * (percentDmg / 100.f));

			constexpr int IGNORE_POINTS = 3;
			float percentHP = translate_to_percent(pNode->Health, m_Fishing.m_Health);
			float percentPoints = translate_to_percent((size_t)NUM_ROPE_POINTS, m_Rope.m_vPoints.size());
			while(percentPoints > percentHP && m_Rope.m_vPoints.size() > IGNORE_POINTS)
			{
				m_Rope.m_vPoints.erase(m_Rope.m_vPoints.begin() + 1);
				percentPoints = translate_to_percent((size_t)NUM_ROPE_POINTS, m_Rope.m_vPoints.size());
			}
		}

		// smooth moving
		if(!m_Rope.m_vPoints.empty())
		{
			auto& lastPointRef = m_Rope.m_vPoints.back();
			if(lastPointRef.x != m_Fishing.m_InterpolatedX)
				lastPointRef.x += (m_Fishing.m_InterpolatedX - lastPointRef.x) * 0.1f;
		}

		// success
		if(m_Fishing.m_Health <= 0)
		{
			auto& lastPointRef = m_Rope.m_vPoints.back();
			const auto ItemID = pNode->m_vItems.getRandomElement();
			int Value = pNode->GetItemAmount(ItemID) + rand() % 2;
			if(m_WorkerTarget)
			{
				if(!EidolonWork::CatchFish(static_cast<CPlayerBot*>(pPlayer), pNode->m_ID, ItemID, Value))
				{
					MarkForDestroy();
					return;
				}
			}
			else
				RewardPlayer(pPlayer, pFisherman, pNode, ItemID, Value);
			lastPointRef = m_EndRodPoint;
			m_Fishing.m_State = FishingNow::SUCCESS;
		}

		if(m_WorkerTarget)
			return;

		// information
		auto health = m_Fishing.m_Health;
		auto maxHP = pNode->Health;
		const auto Sec = m_Fishing.m_HookingTime / Server()->TickSpeed();
		const auto ProgressBar = mystd::string::progressBar(Server()->TickSpeed() * 3, m_Fishing.m_HookingTime, 10, "\u25B0", "\u25B1");
		GS()->Broadcast(m_ClientID, BroadcastPriority::GameInformation, 50, "'{}' (HP {}/{}) [{} | {}s] | Rod: {}",
			pNode->Name, health, maxHP, ProgressBar, Sec, pRodName);
	}
}

void CEntityFishingRod::RewardPlayer(CPlayer* pPlayer, CProfession* pFisherman, GatheringNode* pNode, int ItemID, int Value)
{
	auto* pPlayerItem = pPlayer->GetItem(ItemID);
	pPlayer->Account()->GetBonusManager().ApplyBonuses(MultiplierType::FishingDrop, &Value);
	pFisherman->AddExperience(pNode->Level * 2);

	// Module: double line chance
	Chance DoubleLineChance(10.f);
	if (pPlayer->GetItem(itDoubleLine)->IsEquipped() && DoubleLineChance())
	{
		GS()->Chat(m_ClientID, "Double line activated! You caught double the fish!");
		Value *= 2;
	}

	pPlayerItem->Add(Value);

	// create design drop pickup
	const auto DesignPos = vec2(m_EndRodPoint.x, m_EndRodPoint.y - 24.f);
	GS()->EntityManager()->DesignRandomDrop(2 + rand() % 2, 8.0f, DesignPos, Server()->TickSpeed(), POWERUP_HEALTH, 0, CmaskOne(pPlayer->GetCID()));
}

void CEntityFishingRod::Snap(int SnappingClient)
{
	if(NetworkClipped(SnappingClient))
		return;

	auto* pChar = GS()->GetPlayerChar(m_ClientID);
	if(!pChar || pChar->m_pFishingRod != this || IsMarkedForDestroy())
		return;

	// initialize variables
	const auto* pvRodIds = FindSnappingGroupIds(ROD);
	if(!pvRodIds)
		return;

	const auto curTick = Server()->Tick();
	const bool facingRight = m_WorkerTarget ? m_WorkerTarget->x > m_Pos.x : pChar->m_LatestInput.m_TargetX > 0;

	// draw fishingrod segments
	const auto numSegments = minimum((*pvRodIds).size(), (size_t)NUM_ROD_POINTS);
	for(size_t i = 0; i < numSegments; ++i)
	{
		const auto From = (i == 0) ? m_Pos : CalculateRodPoint(facingRight, i - 1);
		const auto To = CalculateRodPoint(facingRight, i);
		GS()->SnapLaser(SnappingClient, (*pvRodIds)[i], From, To, curTick - 2, LASERTYPE_SHOTGUN);
	}

	// draw rope
	const auto* pvRopeIds = FindSnappingGroupIds(ROPE);
	if(!pvRopeIds)
		return;

	const size_t ropePointCount = m_Rope.m_vPoints.size();
	if(ropePointCount >= 2)
	{
		for(size_t i = 0; i < ropePointCount - 1; ++i)
		{
			const auto& From = m_Rope.m_vPoints[i];
			const auto& To = m_Rope.m_vPoints[i + 1];
			GS()->SnapLaser(SnappingClient, (*pvRopeIds)[i], From, To, curTick - 6, LASERTYPE_DRAGGER);
		}

		// draw rod float
		GS()->SnapPickup(SnappingClient, GetID(), m_Rope.m_vPoints.back(), POWERUP_HEALTH, 0);
	}
}
