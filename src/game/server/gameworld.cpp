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
	if(Type < 0 || Type >= NUM_ENTTYPES || Max <= 0)
		return 0;

	int Num = 0;
	for(auto* pEnt = m_apFirstEntityTypes[Type]; pEnt && Num < Max; pEnt = pEnt->m_pNextTypeEntity)
	{
		const float Range = Radius + pEnt->m_Radius;
		if(Range <= 0 || distance_squared(pEnt->m_Pos, Pos) >= Range * Range)
			continue;
		if(ppEnts)
			ppEnts[Num] = pEnt;
		++Num;
	}
	return Num;
}

std::vector<CEntity*> CGameWorld::FindEntities(vec2 Pos, float Radius, int Max, int Type) const
{
	if(Type < 0 || Type >= NUM_ENTTYPES || Max <= 0)
		return {};

	std::vector<CEntity*> vEnts;
	for(auto* pEnt = m_apFirstEntityTypes[Type]; pEnt && vEnts.size() < static_cast<size_t>(Max); pEnt = pEnt->m_pNextTypeEntity)
	{
		const float Range = Radius + pEnt->m_Radius;
		if(Range > 0 && distance_squared(pEnt->m_Pos, Pos) < Range * Range)
			vEnts.push_back(pEnt);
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


static CCharacter* FirstHit(CEntity* pFirst, vec2 From, vec2 To, float Radius, vec2& HitPos, CEntity* pIgnore, std::optional<int> Owner)
{
	const vec2 Min(std::min(From.x, To.x), std::min(From.y, To.y));
	const vec2 Max(std::max(From.x, To.x), std::max(From.y, To.y));
	float Best = std::numeric_limits<float>::max();
	CCharacter* pClosest = nullptr;
	for(auto* pEntity = pFirst; pEntity; pEntity = pEntity->TypeNext())
	{
		if(pEntity == pIgnore)
			continue;
		const vec2 Pos = pEntity->GetPos();
		const float Range = pEntity->GetRadius() + Radius;
		if(Range <= 0 || Pos.x < Min.x - Range || Pos.x > Max.x + Range || Pos.y < Min.y - Range || Pos.y > Max.y + Range)
			continue;

		vec2 Intersection;
		if(!closest_point_on_line(From, To, Pos, Intersection) || distance_squared(Pos, Intersection) >= Range * Range)
			continue;
		const float Distance = distance_squared(From, Intersection);
		auto* pCharacter = static_cast<CCharacter*>(pEntity);
		if(Distance >= Best || (Owner && !pCharacter->IsAllowedPVP(*Owner)))
			continue;
		Best = Distance;
		HitPos = Intersection;
		pClosest = pCharacter;
	}
	return pClosest;
}

CCharacter* CGameWorld::IntersectCharacter(vec2 Pos0, vec2 Pos1, float Radius, vec2& NewPos, CEntity* pNotThis)
{
	return FirstHit(FindFirst(ENTTYPE_CHARACTER), Pos0, Pos1, Radius, NewPos, pNotThis, std::nullopt);
}

CCharacter* CGameWorld::IntersectAllowedCharacter(vec2 Pos0, vec2 Pos1, float Radius, vec2& NewPos, CEntity* pNotThis, int OwnerCID)
{
	return FirstHit(FindFirst(ENTTYPE_CHARACTER), Pos0, Pos1, Radius, NewPos, pNotThis, OwnerCID);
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
static float SmoothView(float t)
{
	return t * t * (3.f - 2.f * t);
}

void FixedViewCam::ViewLock(const vec2& Position, bool Smooth, const void* pOwner)
{
	if(m_pOwner && m_pOwner != pOwner)
		return;

	m_pOwner = pOwner;
	m_OwnerTicks = 2;
	m_Target = Position;
	m_RestoreTicks = 0;
	m_Smooth = Smooth;
	m_Returning = false;
}

bool FixedViewCam::Focus(vec2 Position, bool Smooth, int Tick, int TickSpeed, int RestoreTicks, const void* pOwner, vec2& PlayerView)
{
	if(m_pOwner && m_pOwner != pOwner)
		return false;

	if(m_pOwner != pOwner)
	{
		m_StartTick = Tick;
		m_From = m_CurrentView.value_or(PlayerView);
		const float Distance = distance(m_From, Position);
		const int MaxTicks = TickSpeed + TickSpeed / 2;
		const float Travel = 1.5f * Distance / std::max(1, g_Config.m_SvMaxSmoothViewCamSpeed);
		m_MoveTicks = Smooth && Distance > 0.f ?
			std::clamp(int(std::ceil(std::min(Travel, float(MaxTicks)))), TickSpeed / 4, MaxTicks) : 0;
	}

	const int64_t Elapsed = std::max<int64_t>(0, int64_t(Tick) - m_StartTick);
	const bool Arrived = Elapsed >= m_MoveTicks;
	PlayerView = Arrived ? Position : lerp(m_From, Position, SmoothView(float(Elapsed) / m_MoveTicks));
	Track(PlayerView, RestoreTicks, pOwner);
	return Arrived;
}

void FixedViewCam::Track(const vec2& Position, int RestoreTicks, const void* pOwner)
{
	m_pOwner = pOwner;
	m_OwnerTicks = 2;
	m_CurrentView = Position;
	m_Target = Position;
	m_RestoreTicks = RestoreTicks;
	m_Smooth = false;
	m_Returning = false;
}

void FixedViewCam::Tick(int TickSpeed, vec2& PlayerView)
{
	if(m_OwnerTicks > 0 && --m_OwnerTicks == 0)
		Reset(m_pOwner);

	if(m_Returning)
	{
		if(++m_ReturnTick >= m_RestoreTicks)
		{
			m_Returning = false;
			m_CurrentView.reset();
			return;
		}
		m_CurrentView = lerp(m_From, PlayerView, SmoothView(float(m_ReturnTick) / m_RestoreTicks));
	}
	else if(m_OwnerTicks > 0)
	{
		if(m_Smooth)
		{
			m_RestoreTicks = TickSpeed / 2;
			const vec2 From = m_CurrentView.value_or(PlayerView);
			const float Distance = distance(From, m_Target);
			const float Speed = std::clamp((0.05f + Distance * 0.001f) * 0.16f, 0.08f, 1.f);
			m_CurrentView = Distance < 2.f ? m_Target :
				lerp(From, m_Target, std::min(Speed, g_Config.m_SvMaxSmoothViewCamSpeed / Distance));
		}
		else
			m_CurrentView = m_Target;
	}

	if(m_CurrentView)
		PlayerView = *m_CurrentView;
}

void FixedViewCam::Reset(const void* pOwner)
{
	if(m_pOwner != pOwner || m_Returning)
		return;

	m_pOwner = nullptr;
	m_OwnerTicks = 0;
	if(m_CurrentView)
	{
		m_Returning = true;
		m_ReturnTick = 0;
		m_From = *m_CurrentView;
	}
}
