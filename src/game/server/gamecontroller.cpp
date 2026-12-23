/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include <game/mapitems.h>
#include "gamecontroller.h"

#include "gamecontext.h"

IGameController::IGameController(CGS* pGS)
{
	m_pGS = pGS;
	m_GameFlags = 0;
	m_pServer = m_pGS->Server();
}

void IGameController::OnCharacterDamage(CPlayer* pFrom, CPlayer* pTo, int Damage) {}
void IGameController::OnCharacterDeath(CPlayer* pVictim, CPlayer* pKiller, int Weapon) {}
bool IGameController::OnCharacterSpawn(CCharacter* pChr)
{
	return true;
}

bool IGameController::OnCharacterBotSpawn(CCharacterBotAI* pChr)
{
	return true;
}

void IGameController::OnEntity(int Index, vec2 Pos, int Flags) {}
void IGameController::OnEntitySwitch(int Index, vec2 Pos, int Flags, int Number) {}
void IGameController::OnPlayerConnect(CPlayer* pPlayer) {}
void IGameController::OnPlayerDisconnect(CPlayer* pPlayer) {}
void IGameController::Tick() { }
void IGameController::UpdateGameInfo(int ClientID) { }

void IGameController::SnapGameInfo(int RoundStartTick, int WarmupTimer, int GameStateFlags, int Flags, int Flags2) const
{
	auto* pGameInfoObj = (CNetObj_GameInfo*)Server()->SnapNewItem(NETOBJTYPE_GAMEINFO, 0, sizeof(CNetObj_GameInfo));
	if(!pGameInfoObj)
		return;

	pGameInfoObj->m_GameFlags = m_GameFlags;
	pGameInfoObj->m_GameStateFlags = GameStateFlags;
	pGameInfoObj->m_RoundStartTick = RoundStartTick;
	pGameInfoObj->m_WarmupTimer = WarmupTimer;
	pGameInfoObj->m_RoundNum = 0;
	pGameInfoObj->m_RoundCurrent = 1;

	auto* pGameInfoEx = (CNetObj_GameInfoEx*)Server()->SnapNewItem(NETOBJTYPE_GAMEINFOEX, 0, sizeof(CNetObj_GameInfoEx));
	if(!pGameInfoEx)
		return;

	pGameInfoEx->m_Flags = Flags;
	pGameInfoEx->m_Flags2 = Flags2;
	pGameInfoEx->m_Version = GAMEINFO_CURVERSION;
}

// general
void IGameController::Snap()
{
	constexpr int Flags = GAMEINFOFLAG_GAMETYPE_PLUS | GAMEINFOFLAG_ALLOW_HOOK_COLL | GAMEINFOFLAG_ALLOW_ZOOM
		| GAMEINFOFLAG_PREDICT_VANILLA | GAMEINFOFLAG_PREDICT_DDRACE_TILES;
	constexpr int Flags2 = GAMEINFOFLAG2_GAMETYPE_CITY | GAMEINFOFLAG2_ALLOW_X_SKINS | GAMEINFOFLAG2_HUD_DDRACE
		| GAMEINFOFLAG2_HUD_HEALTH_ARMOR | GAMEINFOFLAG2_HUD_AMMO | GAMEINFOFLAG2_NO_WEAK_HOOK;
	SnapGameInfo(Server()->GetOffsetGameTime(), 0, 0, Flags, Flags2);
}

bool IGameController::CanSpawn(int SpawnType, vec2* pOutPos, std::pair<vec2, float> LimiterSpread) const
{
	if(SpawnType < SPAWN_HUMAN || SpawnType >= NUM_SPAWN)
		return false;

	CSpawnEval Eval;
	EvaluateSpawnType(&Eval, SpawnType, LimiterSpread);

	*pOutPos = Eval.m_Pos;
	return Eval.m_Got;
}

float IGameController::EvaluateSpawnPos(CSpawnEval* pEval, vec2 Pos) const
{
	float Score = 0.0f;
	CCharacter* pC = dynamic_cast<CCharacter*>(GS()->m_World.FindFirst(CGameWorld::ENTTYPE_CHARACTER));

	while(pC)
	{
		float d = distance(Pos, pC->GetPos());
		Score += (d == 0.f) ? 1000000000.0f : 1.0f / d;
		pC = static_cast<CCharacter*>(pC->TypeNext());
	}

	return Score;
}

bool IsSpawnPointValid(CGS* pGS, const vec2& SpawnPoint, bool CheckCharacters = true)
{
	constexpr int SPAWN_BLOCK_MASK = CCollision::COLFLAG_SOLID | CCollision::COLFLAG_DEATH | CCollision::COLFLAG_NOHOOK;
	const float HalfSize = CCharacter::ms_PhysSize * 0.5f;
	const vec2 aMapCheckOffsets[] = {
		vec2(0.0f, 0.0f),
		vec2(-HalfSize, -HalfSize), vec2(0.0f, -HalfSize), vec2(HalfSize, -HalfSize),
		vec2(-HalfSize, 0.0f), vec2(HalfSize, 0.0f),
		vec2(-HalfSize, HalfSize), vec2(0.0f, HalfSize), vec2(HalfSize, HalfSize),
	};

	for(const auto& Offset : aMapCheckOffsets)
	{
		if(pGS->Collision()->CheckPoint(SpawnPoint + Offset, SPAWN_BLOCK_MASK))
			return false;
	}

	if(!CheckCharacters)
		return true;

	CEntity* apEnts[MAX_CLIENTS];
	const int Num = pGS->m_World.FindEntities(SpawnPoint, 64, apEnts, MAX_CLIENTS, CGameWorld::ENTTYPE_CHARACTER);
	const vec2 aPositions[5] = { vec2(0.0f, 0.0f), vec2(-32.0f, 0.0f), vec2(0.0f, -32.0f), vec2(32.0f, 0.0f), vec2(0.0f, 32.0f) };

	for(const auto& Offset : aPositions)
	{
		for(int c = 0; c < Num; ++c)
		{
			auto* pChr = static_cast<CCharacter*>(apEnts[c]);
			if(distance(pChr->GetPos(), SpawnPoint + Offset) <= pChr->GetRadius())
				return false;
		}
	}

	return true;
}

void IGameController::EvaluateSpawnType(CSpawnEval* pEval, int SpawnType, std::pair<vec2, float> LimiterSpread) const
{
	const auto& vSpawnPoints = m_aaSpawnPoints[SpawnType];
	const bool Limited = LimiterSpread.second >= 1.f;
	const auto InRange = [&](const vec2& Pos) { return !Limited || distance(LimiterSpread.first, Pos) <= LimiterSpread.second; };

	const bool HasFreeSpawnPoint = !Limited || std::ranges::any_of(vSpawnPoints, [&](const vec2& Pos)
	{
		return InRange(Pos) && IsSpawnPointValid(GS(), Pos);
	});
	if(Limited && !HasFreeSpawnPoint)
	{
		constexpr int SPAWN_BLOCK_MASK = CCollision::COLFLAG_SOLID | CCollision::COLFLAG_DEATH | CCollision::COLFLAG_NOHOOK;
		const auto* pCollision = GS()->Collision();
		const auto IsFree = [&](const vec2& Pos)
		{
			return IsSpawnPointValid(GS(), Pos);
		};

		for(int Try = 0; Try < 16 && !pEval->m_Got; ++Try)
		{
			const vec2 Pos = random_range_pos(LimiterSpread.first, LimiterSpread.second);
			if(!IsFree(Pos) || pCollision->IntersectLine(LimiterSpread.first, Pos, nullptr, nullptr, SPAWN_BLOCK_MASK))
				continue;

			pEval->m_Got = true;
			pEval->m_Pos = Pos;
		}

		if(!pEval->m_Got && IsFree(LimiterSpread.first))
		{
			pEval->m_Got = true;
			pEval->m_Pos = LimiterSpread.first;
		}
	}

	for(int j = 0; j < 2 && !pEval->m_Got; ++j)
	{
		// Iterate through spawn points for the given type
		for(const auto& SpawnPoint : vSpawnPoints)
		{
			vec2 P = SpawnPoint;
			if(!InRange(P))
			{
				// Skip if outside the limiter range
				continue;
			}

			if(!IsSpawnPointValid(GS(), SpawnPoint, j == 0))
			{
				// Map collisions are always forbidden, including in the relaxed pass.
				continue;
			}

			float S = EvaluateSpawnPos(pEval, P);
			if(!pEval->m_Got || (j == 0 && pEval->m_Score > S))
			{
				pEval->m_Got = true;
				pEval->m_Score = S;
				pEval->m_Pos = P;
			}
		}
	}
}

void IGameController::DoTeamChange(CPlayer* pPlayer)
{
	const int ClientID = pPlayer->GetCID();
	const int Team = pPlayer->GetTeam();

	pPlayer->GetSharedData().m_LastKilledByWeapon = WEAPON_WORLD;

	char aBuf[128];
	str_format(aBuf, sizeof(aBuf), "team_join player='%d:%s' m_Team=%d", ClientID, Server()->ClientName(ClientID), Team);
	GS()->Console()->Print(IConsole::OUTPUT_LEVEL_DEBUG, "game", aBuf);
	Server()->ExpireServerInfo();
}
