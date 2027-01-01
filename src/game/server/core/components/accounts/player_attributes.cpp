#include <game/server/core/components/accounts/profession_bonuses.h>
#include "player_attributes.h"

#include <game/server/core/balance/balance.h>
#include <game/server/core/components/inventory/attribute_data.h>
#include <game/server/player.h>

void CPlayerAttributes::Recalculate() const
{
	for(auto& [ID, Attribute] : m_Attributes)
		Attribute.m_Raw = 0;

	const auto AddValue = [this](AttributeIdentifier ID, int Value)
	{
		auto& Raw = m_Attributes[ID].m_Raw;
		Raw = static_cast<int>(std::clamp<int64_t>(int64_t(Raw) + Value, 0, std::numeric_limits<int>::max()));
	};

	const auto AddItem = [&](const CPlayerItem& Item)
	{
		if(Item.GetDurability() <= 0 || !Item.Info()->HasAttributes())
			return;
		for(const auto& Attribute : Item.Info()->GetAttributes())
			AddValue(Attribute.GetID(), Item.GetEnchantAttributeValue(Attribute.GetID()));
	};

	const auto& Items = CPlayerItem::Data()[m_Player.GetCID()];
	for(const auto& [ID, Item] : Items)
	{
		if(Item.HasItem() && Item.Info()->IsEquipmentModules() && Item.IsEquipped())
			AddItem(Item);
	}

	const auto AddSlots = [&](const EquippedSlots& Slots)
	{
		for(const auto& [Type, ItemID] : Slots.getSlots())
		{
			if(!ItemID)
				continue;
			const auto It = Items.find(*ItemID);
			if(It != Items.end() && It->second.HasItem() && It->second.Info()->IsEquipmentSlot())
				AddItem(It->second);
		}
	};

	const auto AddProfession = [&](CProfession& Profession)
	{
		AddSlots(Profession.GetEquippedSlots());
		for(const auto& [ID, Value] : Profession.GetAttributes())
			AddValue(ID, Value);
	};

	auto* pAccount = m_Player.Account();
	AddSlots(pAccount->GetEquippedSlots());
	if(auto* pActive = pAccount->GetActiveProfession(); pActive && pActive->IsProfessionType(PROFESSION_TYPE_WAR))
	{
		AddProfession(*pActive);
		// Secondary professions do not receive the active profession's multiplier.
		for(const auto& [ID, Amplifier] : pActive->GetAmplifiers())
		{
			if(Amplifier > 0.f)
				AddValue(ID, translate_to_percent_rest(m_Attributes[ID].m_Raw, Amplifier));
		}
	}
	for(auto& Profession : pAccount->GetProfessions())
	{
		if(!Profession.IsProfessionType(PROFESSION_TYPE_OTHER))
			continue;
		AddProfession(Profession);
		const auto ID = ProfessionBonuses::Specialty(Profession.GetProfessionID());
		if(ID != AttributeIdentifier::Unknown)
			AddValue(ID, ProfessionBonuses::Points(Profession.GetLevel()));
	}
	m_Dirty = false;
}

int CPlayerAttributes::RawValue(AttributeIdentifier ID) const
{
	if(m_Dirty)
		Recalculate();
	const auto It = m_Attributes.find(ID);
	return It == m_Attributes.end() ? 0 : It->second.m_Raw;
}

int CPlayerAttributes::Refresh(AttributeIdentifier ID)
{
	const int Value = m_Player.GetTotalRawAttributeValue(ID);
	m_Attributes[ID].m_Value = Value;
	return Value;
}

int CPlayerAttributes::Value(AttributeIdentifier ID) const
{
	const auto It = m_Attributes.find(ID);
	return It == m_Attributes.end() ? 0 : It->second.m_Value;
}

std::optional<float> CPlayerAttributes::Chance(AttributeIdentifier ID) const
{
	const auto Chance = CAttributeDescription::CalculateChance(ID, Value(ID));
	if(!Chance)
		return std::nullopt;

	float Base = 0.f;
	switch(ID)
	{
	case AttributeIdentifier::AttackSPD:
	case AttributeIdentifier::AmmoRegen:
		Base = 100.f;
		break;
	case AttributeIdentifier::Vampirism:
	case AttributeIdentifier::Crit:
	case AttributeIdentifier::Lucky:
		Base = 5.f;
		break;
	default:
		break;
	}
	return std::min(Base + *Chance, Balance::Get().GetAttributeCap(ID));
}

int CPlayerAttributes::MaxHealth() const
{
	auto Health = Balance::Get().GetAttributeBase(AttributeIdentifier::HP) + Value(AttributeIdentifier::HP);
	m_Player.Account()->GetBonusManager().ApplyBonuses(MultiplierType::Health, &Health);
	return Health;
}

int CPlayerAttributes::MaxMana() const
{
	auto Mana = Balance::Get().GetAttributeBase(AttributeIdentifier::MP) + Value(AttributeIdentifier::MP);
	m_Player.Account()->GetBonusManager().ApplyBonuses(MultiplierType::Mana, &Mana);
	return Mana;
}

int CPlayerAttributes::MaxAmmo() const
{
	return 10 + Value(AttributeIdentifier::Ammo);
}

int CPlayerAttributes::WeaponDamage(int Weapon) const
{
	switch(Weapon)
	{
	case WEAPON_HAMMER: return Value(AttributeIdentifier::HammerDMG);
	case WEAPON_GUN: return Value(AttributeIdentifier::GunDMG);
	case WEAPON_SHOTGUN: return Value(AttributeIdentifier::ShotgunDMG);
	case WEAPON_GRENADE: return Value(AttributeIdentifier::GrenadeDMG);
	case WEAPON_LASER: return Value(AttributeIdentifier::RifleDMG);
	default: return 0;
	}
}
