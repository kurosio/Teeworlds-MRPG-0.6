#ifndef GAME_SERVER_CORE_COMPONENTS_HOUSES_ENTITIES_HOUSE_DOOR_H
#define GAME_SERVER_CORE_COMPONENTS_HOUSES_ENTITIES_HOUSE_DOOR_H

#include <game/server/core/entities/logic/base_door.h>

#include <components/houses/base/interface_house.h>

class CHouse;
class CGuildHouse;

/**
 * @brief The door of a player or a guild house.
 *
 * The owner (and his eidolon) has a key: the closed door stops everybody else. A house without an
 * owner keeps its doors open. The wall itself is the common door logic of `CBaseDoor` — this class
 * only answers `Blocks()` and handles the interaction with the hammer.
 */
class CEntityHouseDoor : public CBaseDoor
{
	enum class State
	{
		Closed,
		Opened
	};

	IHouse* m_pHouse {};
	std::string m_Name {};
	vec2 m_PosControll {};
	State m_State {};

	//! Closed and the character has no key for this house.
	bool Blocks(const CCharacter* pChar) const override;
	//! An open door draws nothing.
	bool DrawLaser() const override { return IsClosed(); }

public:
	CEntityHouseDoor(CGameWorld* pGameWorld, IHouse* pHouse, const std::string& Name, vec2 Pos);

	//! Keeps the door alive for its owner, handles the interaction and marks the characters.
	void Tick() override;

	void Open();
	void Close();
	void Reverse();

	constexpr bool IsClosed() const { return m_State == State::Closed; }
	const std::string& GetName() const { return m_Name; }

private:
	bool PlayerHouseTick(CHouse* pHouse);
	bool GuildHouseTick(CGuildHouse* pHouse);
};

#endif
