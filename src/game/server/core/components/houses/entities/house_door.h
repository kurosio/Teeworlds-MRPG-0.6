#ifndef GAME_SERVER_CORE_COMPONENTS_HOUSES_ENTITIES_HOUSE_DOOR_H
#define GAME_SERVER_CORE_COMPONENTS_HOUSES_ENTITIES_HOUSE_DOOR_H

#include <game/server/core/entities/logic/base_door.h>

#include <components/houses/base/interface_house.h>

class CHouse;
class CGuildHouse;

/**
 * @brief The door of a player or a guild house.
 *
 * The owner and his eidolon have a key, and a house without an owner keeps its doors open. The
 * interaction with the hammer lives here, the wall itself in `CBaseDoor`.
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

	bool Blocks(const CCharacter* pChar) const override;
	bool DrawLaser() const override { return IsClosed(); }

public:
	CEntityHouseDoor(CGameWorld* pGameWorld, IHouse* pHouse, const std::string& Name, vec2 Pos);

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
