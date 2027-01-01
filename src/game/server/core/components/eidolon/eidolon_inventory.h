#pragma once

#include <map>

class CPlayer;

namespace EidolonInventory
{
	using Items = std::map<int, int>;
	struct Key
	{
		int m_Account;
		int m_Eidolon;
		auto operator<=>(const Key&) const = default;
	};

	Items TakeShare(Items& Bag);
	void Show(CPlayer* pPlayer, int Eidolon, bool AllowClaim);
	bool KeepOpen(Key Bag);
	void Store(Key Bag, Items Loot);
	void Reload(Key Bag);
	void Claim(CPlayer* pPlayer, Key Bag);
	void SendPenalty(Key Bag, int Killer);
	bool Ready(Key Bag);
	void Tick();
}
