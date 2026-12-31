/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "gameworld.h"
#include "entity.h"
#include "gamecontext.h"

//////////////////////////////////////////////////
// game world
//////////////////////////////////////////////////
CGameWorld::CGameWorld() : m_pNextTraverseEntity(nullptr)
{
	m_pGS = nullptr;
	m_pServer = nullptr;

	for(int i = 0; i < NUM_ENTTYPES; i++)
		m_apFirstEntityTypes[i] = nullptr;

	m_apEntitiesCollection.max_load_factor(0.8f);
	m_aMarkedBotsActive.reserve(MAX_CLIENTS);
	m_aBotsActive.resize(MAX_CLIENTS, false);
}

CGameWorld::~CGameWorld()
{
	Clear();
}

void CGameWorld::Clear()
{
	m_EntityGroups.clear();
	for(int i = 0; i < NUM_ENTTYPES; i++)
		while(m_apFirstEntityTypes[i])
			delete m_apFirstEntityTypes[i];
	m_pNextTraverseEntity = nullptr;
	m_aMarkedBotsActive.clear();
	m_aBotsActive.assign(MAX_CLIENTS, false);
	m_apEntitiesCollection = {};
	m_ResetRequested = false;
	m_Core = {};
}

void CGameWorld::SetGameServer(CGS* pGS)
{
	m_pGS = pGS;
	m_pServer = m_pGS->Server();
}

CEntity* CGameWorld::FindFirst(int Type)
{
	return Type < 0 || Type >= NUM_ENTTYPES ? nullptr : m_apFirstEntityTypes[Type];
}

bool CGameWorld::ExistEntity(CEntity* pEnt) const
{
	return pEnt && m_apEntitiesCollection.find(pEnt) != m_apEntitiesCollection.end();
}

int CGameWorld::FindEntities(vec2 Pos, float Radius, CEntity** ppEnts, int Max, int Type) const
{
	if(Type < 0 || Type >= NUM_ENTTYPES)
		return 0;

	int Num = 0;
	for(CEntity* pEnt = m_apFirstEntityTypes[Type]; pEnt; pEnt = pEnt->m_pNextTypeEntity)
	{
		if(distance(pEnt->m_Pos, Pos) < Radius + pEnt->m_Radius)
		{
			if(ppEnts)
				ppEnts[Num] = pEnt;
			Num++;
			if(Num == Max)
				break;
		}
	}
	return Num;
}

std::vector<CEntity*> CGameWorld::FindEntities(vec2 Pos, float Radius, int Max, int Type) const
{
	if(Type < 0 || Type >= NUM_ENTTYPES)
		return {};

	std::vector<CEntity*> vEnts(Max);
	for(CEntity* pEnt = m_apFirstEntityTypes[Type]; pEnt; pEnt = pEnt->m_pNextTypeEntity)
	{
		if(distance(pEnt->m_Pos, Pos) < Radius + pEnt->m_Radius)
		{
			vEnts.push_back(pEnt);
			if(vEnts.size() == std::size_t(Max))
				break;
		}
	}
	return vEnts;
}

void CGameWorld::InsertEntity(CEntity* pEnt)
{
#ifdef CONF_DEBUG
	for(CEntity* pCur = m_apFirstEntityTypes[pEnt->m_ObjType]; pCur; pCur = pCur->m_pNextTypeEntity)
		dbg_assert(pCur != pEnt, "err");
#endif

	// insert it
	if(m_apFirstEntityTypes[pEnt->m_ObjType])
		m_apFirstEntityTypes[pEnt->m_ObjType]->m_pPrevTypeEntity = pEnt;
	pEnt->m_pNextTypeEntity = m_apFirstEntityTypes[pEnt->m_ObjType];
	pEnt->m_pPrevTypeEntity = nullptr;
	m_apFirstEntityTypes[pEnt->m_ObjType] = pEnt;
	m_apEntitiesCollection.emplace(pEnt);
}

void CGameWorld::DestroyEntity(CEntity* pEnt)
{
	pEnt->MarkForDestroy();
}

void CGameWorld::RemoveEntity(CEntity* pEnt)
{
	// not in the list
	if(!pEnt->m_pNextTypeEntity && !pEnt->m_pPrevTypeEntity && m_apFirstEntityTypes[pEnt->m_ObjType] != pEnt)
		return;

	// remove
	if(pEnt->m_pPrevTypeEntity)
		pEnt->m_pPrevTypeEntity->m_pNextTypeEntity = pEnt->m_pNextTypeEntity;
	else
		m_apFirstEntityTypes[pEnt->m_ObjType] = pEnt->m_pNextTypeEntity;
	if(pEnt->m_pNextTypeEntity)
		pEnt->m_pNextTypeEntity->m_pPrevTypeEntity = pEnt->m_pPrevTypeEntity;

	// keep list traversing valid
	if(m_pNextTraverseEntity == pEnt)
		m_pNextTraverseEntity = pEnt->m_pNextTypeEntity;

	pEnt->m_pNextTypeEntity = nullptr;
	pEnt->m_pPrevTypeEntity = nullptr;
	m_apEntitiesCollection.erase(pEnt);
}

//
void CGameWorld::Snap(int SnappingClient)
{
	for(int i = 0; i < NUM_ENTTYPES; i++)
	{
		for(CEntity* pEnt = m_apFirstEntityTypes[i]; pEnt; )
		{
			m_pNextTraverseEntity = pEnt->m_pNextTypeEntity;
			pEnt->Snap(SnappingClient);
			pEnt = m_pNextTraverseEntity;
		}
	}
}

//
void CGameWorld::PostSnap()
{
	for(int i = 0; i < NUM_ENTTYPES; i++)
	{
		for(CEntity* pEnt = m_apFirstEntityTypes[i]; pEnt; )
		{
			m_pNextTraverseEntity = pEnt->m_pNextTypeEntity;
			pEnt->PostSnap();
			pEnt = m_pNextTraverseEntity;
		}
	}
}

void CGameWorld::RemoveEntities()
{
	// destroy objects marked for destruction
	for(int i = 0; i < NUM_ENTTYPES; i++)
	{
		for(CEntity* pEnt = m_apFirstEntityTypes[i]; pEnt; )
		{
			m_pNextTraverseEntity = pEnt->m_pNextTypeEntity;
			if(pEnt->IsMarkedForDestroy())
			{
				RemoveEntity(pEnt);
				pEnt->Destroy();
			}
			pEnt = m_pNextTraverseEntity;
		}
	}
}

void CGameWorld::Tick()
{
	// update all objects
	for(int i = 0; i < NUM_ENTTYPES; i++)
	{
		for(CEntity* pEnt = m_apFirstEntityTypes[i]; pEnt; )
		{
			m_pNextTraverseEntity = pEnt->m_pNextTypeEntity;
			pEnt->Tick();
			pEnt = m_pNextTraverseEntity;
		}
	}

	const auto& currentGameTick = Server()->Tick();
	for(int i = 0; i < NUM_ENTTYPES; i++)
	{
		for(CEntity* pEnt = m_apFirstEntityTypes[i]; pEnt; )
		{
			if(g_Config.m_SvHighBandwidth || (currentGameTick % 2) == 0)
			{
				pEnt->m_HasPlayersInView = false;
			}

			m_pNextTraverseEntity = pEnt->m_pNextTypeEntity;
			pEnt->TickDeferred();
			pEnt = m_pNextTraverseEntity;
		}
	}

	RemoveEntities();
	UpdatePlayerMaps();
}


// TODO: should be more general
CCharacter* CGameWorld::IntersectCharacter(vec2 Pos0, vec2 Pos1, float Radius, vec2& NewPos, CEntity* pNotThis)
{
	// Find other players
	float ClosestLen = distance(Pos0, Pos1) * 100.0f;
	CCharacter* pClosest = nullptr;

	CCharacter* p = (CCharacter*)FindFirst(ENTTYPE_CHARACTER);
	for(; p; p = (CCharacter*)p->TypeNext())
	{
		if(p == pNotThis)
			continue;

		vec2 IntersectPos;
		if(closest_point_on_line(Pos0, Pos1, p->m_Pos, IntersectPos))
		{
			float Len = distance(p->m_Pos, IntersectPos);
			if(Len < p->m_Radius + Radius)
			{
				Len = distance(Pos0, IntersectPos);
				if(Len < ClosestLen)
				{
					NewPos = IntersectPos;
					ClosestLen = Len;
					pClosest = p;
				}
			}
		}
	}

	return pClosest;
}

CCharacter* CGameWorld::IntersectAllowedCharacter(vec2 Pos0, vec2 Pos1, float Radius, vec2& NewPos, CEntity* pNotThis, int OwnerCID)
{
	// Find the closest character that can actually receive damage from the owner.
	float ClosestLen = distance(Pos0, Pos1) * 100.0f;
	CCharacter* pClosest = nullptr;

	CCharacter* p = (CCharacter*)FindFirst(ENTTYPE_CHARACTER);
	for(; p; p = (CCharacter*)p->TypeNext())
	{
		if(p == pNotThis || !p->IsAllowedPVP(OwnerCID))
			continue;

		vec2 IntersectPos;
		if(closest_point_on_line(Pos0, Pos1, p->m_Pos, IntersectPos))
		{
			float Len = distance(p->m_Pos, IntersectPos);
			if(Len < p->m_Radius + Radius)
			{
				Len = distance(Pos0, IntersectPos);
				if(Len < ClosestLen)
				{
					NewPos = IntersectPos;
					ClosestLen = Len;
					pClosest = p;
				}
			}
		}
	}

	return pClosest;
}

bool CGameWorld::IntersectClosestEntity(vec2 Pos, float Radius, int EnttypeID)
{
	for(CEntity* pDoor = FindFirst(EnttypeID); pDoor; pDoor = pDoor->TypeNext())
	{
		vec2 IntersectPos = pDoor->m_PosTo;
		if(pDoor->m_Pos != pDoor->m_PosTo)
			closest_point_on_line(pDoor->m_Pos, pDoor->m_PosTo, Pos, IntersectPos);
		if(distance(IntersectPos, Pos) <= Radius)
			return true;
	}
	return false;
}

bool CGameWorld::IntersectClosestDoorEntity(vec2 Pos, float Radius)
{
	if(IntersectClosestEntity(Pos, Radius, ENTTYPE_DUNGEON_DOOR))
		return true;
	if(IntersectClosestEntity(Pos, Radius, ENTTYPE_DEFAULT_DOOR))
		return true;
	return false;
}

CEntity* CGameWorld::ClosestEntity(vec2 Pos, float Radius, int Type, CEntity* pNotThis) const
{
	// Find other players
	float ClosestRange = Radius * 2;
	CEntity* pClosest = nullptr;

	CEntity* p = GS()->m_World.FindFirst(Type);
	for(; p; p = p->TypeNext())
	{
		if(p == pNotThis)
			continue;

		const float Len = distance(Pos, p->m_Pos);
		if(Len < p->m_Radius + Radius)
		{
			if(Len < ClosestRange)
			{
				ClosestRange = Len;
				pClosest = p;
			}
		}
	}

	return pClosest;
}

bool distCompare(std::pair<float, int> a, std::pair<float, int> b)
{
	return (a.first < b.first);
}

void CGameWorld::UpdatePlayerMaps()
{
	if(Server()->Tick() % g_Config.m_SvMapUpdateRate != 0)
		return;

	std::pair<float, int> Dist[MAX_CLIENTS];

	for(int ClientID = 0; ClientID < MAX_PLAYERS; ClientID++)
	{
		CPlayer* pPlayer = GS()->GetPlayer(ClientID);
		int ClientWorldID = Server()->GetClientWorldID(ClientID);
		if(!Server()->ClientIngame(ClientID) || ClientWorldID != GS()->GetWorldID() || !pPlayer)
			continue;

		int* pMap = Server()->GetIdMap(ClientID);

		// compute distances
		for(int j = MAX_PLAYERS; j < MAX_CLIENTS; j++)
		{
			Dist[j].second = j;

			// Check if the player is a bot and is currently in game
			auto* pBotPlayer = static_cast<CPlayerBot*>(GS()->GetPlayer(j));
			if(!Server()->ClientIngame(j) || !pBotPlayer || !pBotPlayer->GetCharacter())
			{
				// If not, set the distance to a very large value and skip to the next player
				Dist[j].first = 1e10;
				continue;
			}

			// Calculate the distance between the player's view position and the bot's position
			const float ActiveBotDistSq = pBotPlayer->GetActiveDistance() * pBotPlayer->GetActiveDistance();
			float DistanceSq = distance_squared(pPlayer->m_ViewPos, pBotPlayer->GetCharacter()->m_Core.m_Pos);
			if(DistanceSq > ActiveBotDistSq)
			{
				// If the distance is greater
				Dist[j].first = 1e10;
				continue;
			}

			// Check if the bot player is not visible for the client
			if(pBotPlayer->IsActiveForClient(ClientID) == ESnappingPriority::None)
			{
				// Set the distance to a very large value to indicate that the bot is not visible
				Dist[j].first = 1e10;
			}
			else
			{
				// Set the distance to 0 and add the actual distance
				Dist[j].first = 0;
				Dist[j].first += DistanceSq;
			}
		}

		// always send the player themselves
		Dist[ClientID].first = 0;

		// compute reverse map
		int aReverseMap[MAX_CLIENTS];
		memset(aReverseMap, -1, sizeof(int) * MAX_CLIENTS);
		for(int j = MAX_PLAYERS; j < VANILLA_MAX_CLIENTS; j++)
		{
			if(pMap[j] == -1)
				continue;

			if(Dist[pMap[j]].first > 5e9f)
				pMap[j] = -1;
			else
				aReverseMap[pMap[j]] = j;
		}

		std::nth_element(&Dist[MAX_PLAYERS], &Dist[VANILLA_MAX_CLIENTS - 1], &Dist[MAX_CLIENTS], distCompare);

		int Mapc = MAX_PLAYERS;
		int Demand = 0;
		for(int j = MAX_PLAYERS; j < VANILLA_MAX_CLIENTS - 1; j++)
		{
			int k = Dist[j].second;

			if(aReverseMap[k] != -1 || Dist[j].first > 5e9f)
				continue;

			while(Mapc < VANILLA_MAX_CLIENTS && pMap[Mapc] != -1)
				Mapc++;

			if(Mapc < VANILLA_MAX_CLIENTS - 1)
				pMap[Mapc] = k;
			else
				Demand++;
		}

		for(int j = MAX_CLIENTS - 1; j > VANILLA_MAX_CLIENTS - 2; j--)
		{
			int k = Dist[j].second;

			if(aReverseMap[k] != -1 && Demand-- > 0)
				pMap[aReverseMap[k]] = -1;
		}

		for(int j = MAX_PLAYERS; j < VANILLA_MAX_CLIENTS - 1; j++)
			m_aMarkedBotsActive.insert(pMap[j]);

		pMap[VANILLA_MAX_CLIENTS - 1] = -1; // player with empty name to say chat msgs
	}

	// Loop through each marked ID in the m_aMarkedBotsActive array
	m_aBotsActive.assign(MAX_CLIENTS, false);
	for(auto& markedID : m_aMarkedBotsActive)
	{
		if(markedID >= 0 && markedID < MAX_CLIENTS)
			m_aBotsActive[markedID] = true;
	}

	// Clear the list of marked active bots.
	m_aMarkedBotsActive.clear();
}

/*
 * Fixed view cam
 */
void FixedViewCam::ViewLock(const vec2& Position, bool Smooth, const void* pOwner)
{
	m_TrackRestoreTicks.reset();
	m_pOwner = pOwner;
	m_OwnerTicks = pOwner ? 2 : 0;
	m_LockedAt = Position;
	m_Smooth = Smooth;
	m_Locked = true;
	m_Moving = true;
	m_Returning = false;
}

void FixedViewCam::Track(const vec2& Position, int RestoreTicks, const void* pOwner)
{
	ViewLock(Position, false, pOwner);
	m_CurrentView = Position;
	m_TrackRestoreTicks = RestoreTicks;
}

void FixedViewCam::Tick(int TickSpeed, vec2& playerView)
{
	if(m_pOwner && --m_OwnerTicks == 0)
		Reset(m_pOwner);


	if(!m_Smooth && !m_Returning && m_CurrentView.has_value())
		playerView = *m_CurrentView;

	if(m_Returning && m_TrackRestoreTicks)
	{
		if(++m_ReturnTick >= *m_TrackRestoreTicks)
		{
			m_Returning = false;
			m_Moving = false;
			m_CurrentView.reset();
			m_TrackRestoreTicks.reset();
			return;
		}
		m_CurrentView = lerp(m_TrackReturnFrom, playerView, float(m_ReturnTick) / *m_TrackRestoreTicks);
		playerView = *m_CurrentView;
		return;
	}

	if(m_Returning)
	{
		const int ReturnSpeed = TickSpeed / 2;
		if(!m_Smooth || m_ReturnTick >= ReturnSpeed)
		{
			m_Returning = false;
			m_Moving = false;
			m_CurrentView.reset();
			return;
		}

		if(!m_CurrentView.has_value())
			m_CurrentView = playerView;

		m_ReturnTick = std::min(m_ReturnTick + 1, ReturnSpeed);
		const float t = static_cast<float>(m_ReturnTick) / static_cast<float>(ReturnSpeed);
		m_CurrentView = lerp(*m_CurrentView, playerView, t);

		if(m_CurrentView.has_value())
			playerView = *m_CurrentView;
		return;
	}

	if(m_Moving)
	{
		const vec2 target = m_LockedAt;

		if(!m_Smooth)
		{
			m_CurrentView = target;
			playerView = target;
			m_Moving = false;
			return;
		}

		if(!m_CurrentView.has_value())
			m_CurrentView = playerView;

		const float distanceToTarget = distance(*m_CurrentView, target);
		const float minDistanceByState = 2.f;

		if(distanceToTarget < minDistanceByState)
		{
			m_CurrentView = target;
			m_Moving = false;
		}
		else
		{
			vec2 nextPos;
			float lerpFactor = (0.05f + distanceToTarget * 0.001f) * 0.16f;
			lerpFactor = std::max(lerpFactor, 0.5f * 0.16f);
			nextPos = lerp(*m_CurrentView, m_LockedAt, lerpFactor);
			float moveLen = length(nextPos - *m_CurrentView);
			if(moveLen > 0.0f)
			{
				float speedLerpFactor = std::min(1.0f, g_Config.m_SvMaxSmoothViewCamSpeed / moveLen);
				nextPos = lerp(*m_CurrentView, nextPos, speedLerpFactor);
			}

			m_CurrentView = nextPos;
		}
	}

	if(m_Smooth && m_CurrentView.has_value())
		playerView = *m_CurrentView;
}

void FixedViewCam::Reset(const void* pOwner)
{
	if(!m_Locked || pOwner != m_pOwner || (!pOwner && m_Moving))
		return;

	m_pOwner = nullptr;
	m_Locked = false;
	m_Moving = true;
	m_Returning = true;
	m_ReturnTick = 0;
	if(m_TrackRestoreTicks)
		m_TrackReturnFrom = m_CurrentView.value_or(m_LockedAt);
}