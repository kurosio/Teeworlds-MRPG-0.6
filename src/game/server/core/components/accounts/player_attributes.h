#ifndef GAME_SERVER_CORE_COMPONENTS_ACCOUNTS_PLAYER_ATTRIBUTES_H
#define GAME_SERVER_CORE_COMPONENTS_ACCOUNTS_PLAYER_ATTRIBUTES_H

#include <optional>
#include <unordered_map>

class CPlayer;
enum class AttributeIdentifier : int;

class CPlayerAttributes
{
	friend class CPlayer;

	struct Attribute
	{
		int m_Raw {};
		int m_Value {};
	};

	const CPlayer& m_Player;
	mutable std::unordered_map<AttributeIdentifier, Attribute> m_Attributes;
	mutable bool m_Dirty {true};

	void Recalculate() const;
	int RawValue(AttributeIdentifier ID) const;
	int MaxHealth() const;
	int MaxMana() const;

public:
	explicit CPlayerAttributes(const CPlayer& Player) : m_Player(Player) {}

	void Invalidate() { m_Dirty = true; }
	int Refresh(AttributeIdentifier ID);
	int Value(AttributeIdentifier ID) const;
	std::optional<float> Chance(AttributeIdentifier ID) const;
	int MaxAmmo() const;
	int WeaponDamage(int Weapon) const;
};

#endif
