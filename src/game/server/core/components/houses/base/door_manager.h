#ifndef GAME_SERVER_CORE_COMPONENTS_HOUSES_BASE_DOOR_MANAGER_H
#define GAME_SERVER_CORE_COMPONENTS_HOUSES_BASE_DOOR_MANAGER_H

#include "interface_house.h"

class CEntityHouseDoor;
class CDoorManager
{
	CGS* GS() const;
	IHouse* m_pHouse {};
	std::string m_DoorsData;
	std::set<int> m_OpenDoors;
	ska::unordered_map<int, CEntityHouseDoor*> m_apEntDoors {};

public:
	CDoorManager() = delete;
	CDoorManager(IHouse* pHouse, const std::string& DoorsData);
	~CDoorManager();
	void Attach();
	void Detach();

	ska::unordered_map<int, CEntityHouseDoor*>& GetContainer() { return m_apEntDoors; }
	void Open(int Number);
	void Close(int Number);
	void Reverse(int Number);
	void OpenAll();
	void CloseAll();
	void ReverseAll();

	void AddDoor(const std::string& Doorname, vec2 Position);
	void RemoveDoor(const std::string& Doorname, vec2 Position);
};

#endif