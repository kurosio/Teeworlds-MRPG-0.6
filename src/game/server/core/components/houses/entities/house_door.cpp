/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "house_door.h"

#include <game/server/entity_manager.h>
#include <game/server/gamecontext.h>
#include <generated/server_data.h>

#include <components/houses/guild_house_data.h>
#include <components/houses/house_data.h>
#include <game/server/core/components/guilds/guild_data.h>

namespace
{
	//! How close the mouse has to be to the door to use it.
	constexpr float DOOR_CONTROL_RADIUS = 24.f;
}

CEntityHouseDoor::CEntityHouseDoor(CGameWorld* pGameWorld, IHouse* pHouse, const std::string& Name, vec2 Pos)
	: CBaseDoor(pGameWorld, CGameWorld::ENTTYPE_DEFAULT_DOOR, Pos, 0, vec2(0.f, -1.f), false)
{
	GS()->EntityManager()->LaserOrbit(this, 4, LaserOrbitType::Default, 0.f, 16.f, LASERTYPE_DOOR);

	// initialize variables
	m_pHouse = pHouse;
	m_Name = Name;
	m_PosControll = Pos;
	m_State = State::Closed;
}

void CEntityHouseDoor::Tick()
{
	bool IsActive = true;
	if(m_pHouse->GetHouseType() == IHouse::Type::Player)
	{
		IsActive = PlayerHouseTick(static_cast<CHouse*>(m_pHouse));
	}
	else if(m_pHouse->GetHouseType() == IHouse::Type::Guild)
	{
		IsActive = GuildHouseTick(static_cast<CGuildHouse*>(m_pHouse));
	}

	if(!IsActive)
	{
		MarkForDestroy();
		return;
	}

	// the common door logic writes the wall and marks the characters this door stops
	CBaseDoor::Tick();
}

void CEntityHouseDoor::Open()
{
	if(m_State != State::Opened)
	{
		m_State = State::Opened;
		GS()->CreateSound(m_Pos, SOUND_SFX_DOOR);
	}
}

void CEntityHouseDoor::Close()
{
	if(m_State != State::Closed)
	{
		m_State = State::Closed;
		GS()->CreateSound(m_Pos, SOUND_SFX_DOOR);
	}
}

void CEntityHouseDoor::Reverse()
{
	if(m_State == State::Opened)
		Close();
	else
		Open();
}

bool CEntityHouseDoor::Blocks(const CCharacter* pChar) const
{
	if(!IsClosed())
		return false;

	auto* pPlayer = pChar->GetPlayer();
	if(!pPlayer)
		return false;

	if(m_pHouse->GetHouseType() == IHouse::Type::Player)
	{
		auto* pHouse = static_cast<CHouse*>(m_pHouse);

		// the owner has the key of his own door
		if(pHouse->GetAccountID() == pPlayer->Account()->GetID())
			return false;

		// and so does his eidolon
		if(pPlayer->IsBot())
		{
			auto* pPlayerBot = static_cast<CPlayerBot*>(pPlayer);
			if(pPlayerBot->GetEidolonOwner() && pHouse->GetAccountID() == pPlayerBot->GetEidolonOwner()->Account()->GetID())
				return false;
		}

		return true;
	}

	if(m_pHouse->GetHouseType() == IHouse::Type::Guild)
	{
		auto* pHouse = static_cast<CGuildHouse*>(m_pHouse);

		// a purchased house is open for the guild that owns it
		const auto* pGuild = pPlayer->Account()->GetGuild();
		if(pGuild && pHouse->IsPurchased() && pGuild->GetID() == pHouse->GetGuild()->GetID())
			return false;

		return true;
	}

	return true;
}

bool CEntityHouseDoor::PlayerHouseTick(CHouse* pHouse)
{
	if(!pHouse)
		return false;

	// open doors in houses without an owner
	if(!pHouse->HasOwner() && m_State == State::Closed)
	{
		Open();
		return true;
	}

	// player control
	if(auto* pPlayer = GS()->GetPlayerByUserID(pHouse->GetAccountID()))
	{
		if(auto* pChar = pPlayer->GetCharacter())
		{
			const auto ClientID = pPlayer->GetCID();
			if(distance(m_PosControll, pChar->GetMousePos()) < DOOR_CONTROL_RADIUS)
			{
				if(Server()->Input()->IsKeyClicked(ClientID, KEY_EVENT_FIRE_HAMMER))
					Reverse();

				GS()->Broadcast(ClientID, BroadcastPriority::GameInformation, 10, "Use hammer 'fire.' To operate the door '{}'!", m_Name);
			}
		}
	}

	return true;
}

bool CEntityHouseDoor::GuildHouseTick(CGuildHouse* pHouse)
{
	if(!pHouse)
		return false;

	// open doors in houses without an owner
	const bool HouseIsPurchased = pHouse->IsPurchased();
	if(!HouseIsPurchased && m_State == State::Closed)
	{
		Open();
		return true;
	}

	// interact with the door
	for(auto* pChar = (CCharacter*)GameWorld()->FindFirst(CGameWorld::ENTTYPE_CHARACTER); pChar; pChar = (CCharacter*)pChar->TypeNext())
	{
		// interaction by mouse
		if(distance(m_PosControll, pChar->GetMousePos()) < DOOR_CONTROL_RADIUS)
		{
			// initialize variables
			const auto* pPlayer = pChar->GetPlayer();
			const auto* pAccount = pPlayer->Account();
			const auto* pGuild = pAccount->GetGuild();
			const auto* pMember = pAccount->GetGuildMember();
			const auto ClientID = pPlayer->GetCID();

			// check valid
			if(pGuild && pMember && HouseIsPurchased && pGuild->GetID() == pHouse->GetGuild()->GetID() &&
				pMember->CheckAccess(RANKFLAG_RIGHT_HOUSE_DOORS))
			{
				if(Server()->Input()->IsKeyClicked(ClientID, KEY_EVENT_FIRE_HAMMER))
					Reverse();

				GS()->Broadcast(ClientID, BroadcastPriority::GameInformation, 10, "Use hammer 'fire.' To operate the door '{}'!", m_Name);
			}
			else
				GS()->Broadcast(ClientID, BroadcastPriority::GameInformation, 10, "You do not have access to '{}' door!", m_Name);
		}
	}

	return true;
}
