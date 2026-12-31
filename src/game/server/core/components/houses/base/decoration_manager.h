#ifndef GAME_SERVER_CORE_COMPONENTS_HOUSES_BASE_DECORATION_MANAGER_H
#define GAME_SERVER_CORE_COMPONENTS_HOUSES_BASE_DECORATION_MANAGER_H

#include "interface_house.h"
#include <engine/server/db/db_async.h>

class CGS;
class CHouse;
class CPlayer;
class EntityPoint;
class CEntityDrawboard;
class CEntityHouseDecoration;

class CDecorationManager
{
	std::string m_DecorationTableName {};
	CEntityDrawboard* m_pDrawBoard {};
	IHouse* m_pHouse {};
	Db::CRequest m_LoadRequest {};
	std::shared_ptr<int> m_pLifetime;
	bool m_DecorationsLoaded {};
	bool m_DecorationsLoading {};
	int64_t m_NextLoadTryTick {};

public:
	CGS* GS() const;
	CDecorationManager(IHouse* pHouse, const std::string& DecorationTableName)
	{
		m_DecorationTableName = DecorationTableName;
		m_pHouse = pHouse;
		Init();
	}
	~CDecorationManager();

	bool StartDrawing(CPlayer* pPlayer) const;
	bool EndDrawing(CPlayer* pPlayer);
	bool Add(const EntityPoint* pPoint) const;
	bool Remove(const EntityPoint* pPoint) const;
	bool HasFreeSlots() const;
	void Update();
	IHouse* GetHouse() const { return m_pHouse; }

	void Init();
	void Detach();
};

#endif