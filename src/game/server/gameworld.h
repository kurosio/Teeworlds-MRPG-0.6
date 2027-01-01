/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_GAMEWORLD_H
#define GAME_SERVER_GAMEWORLD_H

class CGS;
class CEntity;
class CEntityGroup;
class CCharacter;

/*
	Class: Game World
		Tracks all entities in the game. Propagates tick and
		snap calls to all entities.
*/
class CGameWorld
{
public:
	enum
	{
		ENTTYPE_PROJECTILE = 0,
		ENTTYPE_LASER,
		ENTTYPE_PICKUP,
		ENTTYPE_CHARACTER,
		ENTTYPE_PICKUP_ITEM,
		ENTTYPE_PICKUP_QUEST,
		ENTTYPE_GATHERING_NODE,

		// quest
		ENTTYPE_QUEST_OBJECTIVE,
		ENTTYPE_DIR_NAVIGATOR,
		ENTTYPE_PATH_NAVIGATOR,

		// door's
		ENTTYPE_DEFAULT_DOOR,
		ENTTYPE_DUNGEON_DOOR,
		ENTTYPE_BOT_DOOR,

		// by groups
		ENTTYPE_ACTION,
		ENTTYPE_SKILL,
		ENTTYPE_VISUAL,
		ENTTYPE_TOOLS,

		ENTTYPE_DRAW_BOARD,
		ENTTYPE_GRAVITY_GUN,

		ENTYPE_LASER_ORBIT, // always end
		NUM_ENTTYPES
	};

private:
	CEntity *m_pNextTraverseEntity;
	CEntity *m_apFirstEntityTypes[NUM_ENTTYPES];
	std::vector<bool> m_aBotsActive;
	ska::unordered_set<int> m_aMarkedBotsActive;
	ska::flat_hash_set<CEntity*> m_apEntitiesCollection;

	CGS *m_pGS;
	IServer *m_pServer;

public:
	CGS *GS() const { return m_pGS; }
	IServer *Server() const { return m_pServer; }

	ska::unordered_set<std::shared_ptr<CEntityGroup>> m_EntityGroups;
	bool m_ResetRequested {};
	CWorldCore m_Core;

	CGameWorld();
	~CGameWorld();
	void Clear();

	bool ExistEntity(CEntity* pEnt) const;
	bool IsBotActive(int ClientID) { return m_aBotsActive[ClientID]; }
	void ActivateBot(int ClientID) { m_aBotsActive[ClientID] = true; }

	void SetGameServer(CGS *pGS);
	void UpdatePlayerMaps();

	CEntity *FindFirst(int Type);
	int FindEntities(vec2 Pos, float Radius, CEntity **ppEnts, int Max, int Type) const;
	std::vector<CEntity*> FindEntities(vec2 Pos, float Radius, int Max, int Type) const;
	CEntity *ClosestEntity(vec2 Pos, float Radius, int Type, CEntity *pNotThis) const;
	CCharacter *IntersectCharacter(vec2 Pos0, vec2 Pos1, float Radius, vec2 &NewPos, CEntity *pNotThis = nullptr);
	CCharacter *IntersectAllowedCharacter(vec2 Pos0, vec2 Pos1, float Radius, vec2 &NewPos, CEntity *pNotThis, int OwnerCID);
	bool IntersectClosestEntity(vec2 Pos, float Radius, int EnttypeID);
	bool IntersectClosestDoorEntity(vec2 Pos, float Radius);

	void InsertEntity(CEntity *pEntity);
	void RemoveEntity(CEntity *pEntity);
	void DestroyEntity(CEntity *pEntity);
	void Snap(int SnappingClient);
	void PostSnap();
	void Tick();

private:
	void RemoveEntities();
};

struct FixedViewCam
{
	std::optional<vec2> GetCurrentView() const { return m_CurrentView; }

	void ViewLock(const vec2& Position, bool Smooth = false, const void* pOwner = nullptr);
	bool Focus(vec2 Position, bool Smooth, int Tick, int TickSpeed, int RestoreTicks, const void* pOwner, vec2& PlayerView);
	void Track(const vec2& Position, int RestoreTicks, const void* pOwner);
	void Tick(int TickSpeed, vec2& PlayerView);
	void Reset(const void* pOwner = nullptr);

private:
	const void* m_pOwner {};
	int m_OwnerTicks {};
	std::optional<vec2> m_CurrentView;
	vec2 m_Target {};
	vec2 m_From {};
	int m_StartTick {};
	int m_MoveTicks {};
	int m_RestoreTicks {};
	int m_ReturnTick {};
	bool m_Smooth {};
	bool m_Returning {};
};

#endif
