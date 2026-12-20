/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_ENTITIES_LOGIC_H
#define GAME_SERVER_ENTITIES_LOGIC_H

#include <game/server/core/entities/logic/base_door.h>
#include <game/server/entity.h>

class CPlayer;

class CLogicWallLine : public CEntity
{
	bool m_Spawned;

public:
	CLogicWallLine(CGameWorld *pGameWorld, vec2 Pos);
	virtual void Snap(int SnappingClient);
	virtual void Tick();
	void Respawn(bool Spawn);
};

class CLogicWall : public CEntity
{
	int m_RespawnTick;
	CLogicWallLine *pLogicWallLine;

public:
	CLogicWall(CGameWorld *pGameWorld, vec2 Pos);
	virtual void Snap(int SnappingClient);
	virtual void Tick();
	void SetDestroy(int Sec);
private:

	CPlayer *FindPlayerAI(float Distance);
};

class CLogicWallFire : public CEntity
{
	vec2 m_Dir;
	CLogicWall *pLogicWall;

public:
	CLogicWallFire(CGameWorld *pGameWorld, vec2 Pos, vec2 Direction, CLogicWall *Eyes);
	void Snap(int SnappingClient) override;
	void Tick() override;
};

//! A wall of the game logic that can be destroyed for a while: it holds everything while it stands.
class CLogicWallWall : public CBaseDoor
{
	int m_Health;
	int m_SaveHealth;
	int m_RespawnTick;

	bool Blocks(const CCharacter* pChar) const override;
	bool DrawLaser() const override { return m_RespawnTick == 0; }

public:
	CLogicWallWall(CGameWorld *pGameWorld, vec2 Pos, int Mode, int Health);
	void Tick() override;

	void TakeDamage();
	void SetDestroy(int Sec);
	vec2 GetTo() const { return m_PosTo; }
	int GetHealth() const { return m_Health; }
};

//! A door that needs an item: it holds everybody who carries no key.
class CLogicDoorKey : public CBaseDoor
{
	int m_ItemID;

	bool Blocks(const CCharacter* pChar) const override;
	void OnStopped(CCharacter* pChar) const override;

public:
	CLogicDoorKey(CGameWorld *pGameWorld, vec2 Pos, int ItemID, int Mode);
};


#endif
