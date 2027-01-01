#include <game/server/core/balance/tuning_store.h>
/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "item_info_data.h"
#include <game/server/gamecontext.h>

namespace
{
	std::optional<MultiplierType> ParseMultiplierType(const nlohmann::json& Value)
	{
		if (Value.is_string())
			return CMultiplierManager::ParseType(Value.get<std::string>());

		if (Value.is_number_integer())
		{
			const auto ID = Value.get<int64_t>();
			if (ID < 0 || ID > std::numeric_limits<int>::max())
				return std::nullopt;

			return CMultiplierManager::FromId(static_cast<int>(ID));
		}

		if (Value.is_number_unsigned())
		{
			const auto ID = Value.get<uint64_t>();
			if (ID == 0 || ID > static_cast<uint64_t>(std::numeric_limits<int>::max()))
				return std::nullopt;

			return CMultiplierManager::FromId(static_cast<int>(ID));
		}

		return std::nullopt;
	}
}

std::vector<ItemIdentifier> CItemDescription::CollectIDs(std::optional<ItemGroup> Group, std::optional<ItemType> Type)
{
	std::vector<ItemIdentifier> IDs;
	if(!Group && !Type)
		return IDs;

	for(const auto& [ID, Info] : Data())
	{
		if(Group && !Info.IsGroup(*Group))
			continue;
		if(Type && !Info.IsType(*Type))
			continue;
		IDs.push_back(ID);
	}
	return IDs;
}

int CItemDescription::GetEnchantAttributeValue(AttributeIdentifier ID) const
{
	for (const auto& Att : m_aAttributes)
	{
		AttributeIdentifier SearchID = Att.GetID();
		if(SearchID != ID)
			continue;

		if(SearchID < AttributeIdentifier::DMG || SearchID >= AttributeIdentifier::ATTRIBUTES_NUM)
			continue;

		return Att.GetValue();
	}

	return 0;
}

int CItemDescription::GetEnchantAttributeValue(AttributeIdentifier ID, int Enchant) const
{
	const int StatSize = GetEnchantAttributeValue(ID);
	if(StatSize <= 0)
		return 0;

	const int PercentEnchant = translate_to_percent_rest(StatSize, PERCENT_OF_ENCHANT);
	const int64_t Bonus = int64_t(maximum(1, PercentEnchant)) * maximum(0, Enchant);
	return static_cast<int>(std::min<int64_t>(StatSize + Bonus, std::numeric_limits<int>::max()));
}

std::optional<float> CItemDescription::GetEnchantAttributeChance(AttributeIdentifier ID, int Enchant) const
{
	int totalValue = GetEnchantAttributeValue(ID, Enchant);
	if(!totalValue)
		return std::nullopt;

	return CAttributeDescription::CalculateChance(ID, totalValue);
}

int CItemDescription::GetEnchantPrice(int EnchantLevel) const
{
	int FinishedPrice = 0;
	for (const auto& Att : m_aAttributes)
	{
		if(Att.HasValue())
		{
			const float UpgradePriceInfluence = powf((float)(maximum(0, Att.Info()->GetUpgradePrice()) + 1.f), (float)(TuningStore::Int("attributes.upgrade")) / 100.f);
			const float LevelInfluence = powf((float)(maximum(0, EnchantLevel) + 1.f), (float)(TuningStore::Int("attributes.increase")) / 100.f);
			const float BaseAttributeCost = ((float)TuningStore::Int("attributes.price_factor") * UpgradePriceInfluence);
			const float Cost = BaseAttributeCost * Att.GetValue() * LevelInfluence;
			if(!std::isfinite(Cost) || Cost >= static_cast<float>(std::numeric_limits<int>::max() - FinishedPrice))
				return std::numeric_limits<int>::max();
			FinishedPrice += round_to_int(maximum(0.f, Cost));
		}
	}
	return FinishedPrice;
}

void CItemDescription::InitData(const DBSet& GroupSet, const DBSet& TypeSet)
{
	// initialize group and type
	const auto Group = GetItemGroupFromDBSet(GroupSet);
	const auto Type = GetItemTypeFromDBSet(TypeSet);
	if(Group == ItemGroup::Unknown || Type == ItemType::Unknown)
	{
		dbg_assert(false, "item group or type initialization error by (dbset initilization)");
		return;
	}

	m_Group = Group;
	m_Type = Type;

	m_Eidolon.reset();
	if(Group == ItemGroup::Equipment && Type == ItemType::EquipEidolon)
	{
		CEidolonInfoData Info;
		if(Info.Load(m_Data))
			m_Eidolon = std::move(Info);
		else
			dbg_msg("eidolon", "Invalid Data.eidolon on item %d", m_ID);
		return;
	}

	// load data context for item
	mystd::json::parse(m_Data, [this](nlohmann::json& pJson)
	{
		// try to initialize potion
		if(const auto& pPotionJson = pJson["potion"]; !pPotionJson.is_null())
		{
			PotionContext Potion;
			Potion.Effect = EffectName(pPotionJson.value("effect", ""));
			Potion.Value = pPotionJson.value("value", 0);
			Potion.Lifetime = pPotionJson.value("lifetime", 0);
			Potion.Recasttime = pPotionJson.value("recast", POTION_RECAST_DEFAULT_TIME);
			s_vTotalPotionByItemIDList[m_ID] = Potion;
			m_PotionContext = Potion;
		}

		// try to initialize apply bonuses item
		if(const auto& pBonusJson = pJson["bonus"]; !pBonusJson.is_null())
		{
			BonusesContext Bonus;
			Bonus.Amount = pBonusJson.value("amount", 0.f);
			Bonus.DurationDays = pBonusJson.value("duration_days", 0);
			Bonus.DurationHours = pBonusJson.value("duration_hours", 0);
			Bonus.DurationMinutes = pBonusJson.value("duration_minutes", 0);
			const auto& TypeJson = pBonusJson["type"];
			if(TypeJson.is_null())
				Bonus.Type = MultiplierType::Experience;
			else if(const auto Type = ParseMultiplierType(TypeJson))
				Bonus.Type = *Type;
			if(CMultiplierManager::IsValidType(Bonus.Type))
				m_BonusContext = Bonus;
		}

		// try to initialize random box
		if(const auto& pRandomBoxJson = pJson["random_box"]; !pRandomBoxJson.is_null())
		{
			for(auto& p : pRandomBoxJson)
			{
				const auto ItemID = p.value("item_id", -1);
				const auto Value = p.value("value", 1);
				const auto Chance = p.value("chance", 100.0f);
				m_RandomBox.Add(ItemID, Value, Chance);
			}
			m_RandomBox.NormalizeChances();
		}

		// try to initialize deterministic box
		if(const auto& pBoxJson = pJson["box"]; !pBoxJson.is_null())
		{
			for(auto& p : pBoxJson)
			{
				const auto ItemID = p.value("item_id", -1);
				const auto Value = p.value("value", 1);
				m_Box.Add(ItemID, Value);
			}
		}

		// use context for item-triggered scenarios
		if(const auto& pUseDataJson = pJson["use_scenario"]; !pUseDataJson.is_null())
		{
			UseScenarioContext UseData;
			UseData.Name = pUseDataJson.value("name", "");
			UseData.WorldID = pUseDataJson.value("world_id", -1);
			UseData.Single = pUseDataJson.value("single", false);
			UseData.DurationSeconds = maximum(0, pUseDataJson.value("duration", 0));
			if(const auto& pRewardsJson = pUseDataJson["rewards"]; pRewardsJson.is_array())
			{
				for(const auto& RewardJson : pRewardsJson)
				{
					const int ItemID = RewardJson.value("item_id", -1);
					const int Value = RewardJson.value("value", 0);
					if(ItemID <= 0 || Value <= 0 || !CItemDescription::Data().contains(ItemID))
						continue;

					UseScenarioContext::RewardEntry RewardEntry;
					RewardEntry.ItemID = ItemID;
					RewardEntry.Value = Value;
					RewardEntry.Chance = clamp(RewardJson.value("chance", 100.0f), 0.0f, 100.0f);
					UseData.vRewards.push_back(RewardEntry);
				}
			}
			m_UseScenarioContext = std::move(UseData);
		}
	});
}

void CItemDescription::InitUniqueName(const std::string& Name)
{
	// prefix
	std::string_view Prefix {};
	switch(m_Type)
	{
		case ItemType::EquipArmorTank:
		case ItemType::EquipHelmetTank:
			Prefix = "T";
			break;

		case ItemType::EquipArmorDPS:
		case ItemType::EquipHelmetDPS:
			Prefix = "D";
			break;

		case ItemType::EquipArmorHealer:
		case ItemType::EquipHelmetHealer:
			Prefix = "H";
			break;

		case ItemType::EquipHammer:
		case ItemType::EquipGun:
		case ItemType::EquipShotgun:
		case ItemType::EquipGrenade:
		case ItemType::EquipLaser:
			Prefix = "W";
			break;

		case ItemType::EquipPickaxe:
		case ItemType::EquipFishrod:
		case ItemType::EquipGloves:
		case ItemType::EquipRake:
			Prefix = "J";
			break;

		default: break;
	}

	if(m_Group == ItemGroup::Equipment && m_Type == ItemType::Default)
		Prefix = "M";

	// prepare result
	std::string Result {};
	if(Prefix.empty())
		Result = Name;
	else
		Result = fmt_default("{}: {}", Prefix, Name);
	str_copy(m_aName, Result.c_str(), sizeof(m_aName));
}

bool CItemDescription::IsStackable() const
{
	return !(IsEnchantable() || IsGroup(ItemGroup::Settings) || IsGroup(ItemGroup::Equipment));
}

bool CItemDescription::IsEnchantable() const
{
	return !m_aAttributes.empty();
}

bool CItemDescription::IsEnchantMaxLevel(int Enchant) const
{
	for (const auto& Att : m_aAttributes)
	{
		if(Att.HasValue())
		{
			const int EnchantMax = Att.GetValue() + translate_to_percent_rest(Att.GetValue(), PERCENT_MAXIMUM_ENCHANT);
			if(GetEnchantAttributeValue(Att.GetID(), Enchant) > EnchantMax)
				return true;
		}
	}
	return false;
}

bool CItemDescription::HasAttributes() const
{
	return !m_aAttributes.empty();
}

int CItemDescription::GetTotalAttributesLevel(int Enchant) const
{
	if(m_aAttributes.empty())
		return 0;

	int Total = 0;
	for(auto& Attribute : m_aAttributes)
	{
		const int Value = GetEnchantAttributeValue(Attribute.GetID(), Enchant);
		const int64_t Cost = int64_t(Value) * maximum(0, Attribute.Info()->GetUpgradePrice());
		if(Cost > std::numeric_limits<int>::max() - Total)
			return std::numeric_limits<int>::max();
		Total += static_cast<int>(Cost);
	}

	return Total;
}

std::string CItemDescription::GetStringAttributesInfo(CPlayer* pPlayer, int Enchant) const
{
	if(m_aAttributes.empty())
		return "unattributed";

	std::string strAttributes {};
	for(const auto& Att : m_aAttributes)
	{
		if(Att.HasValue())
		{
			if(auto chanceOpt = GetEnchantAttributeChance(Att.GetID(), Enchant))
			{
				strAttributes += fmt_localize(pPlayer->GetCID(), "{}+{~.2}% ", Att.Info()->GetName(), (*chanceOpt));
			}
			else
			{
				const int BonusIncreaseValue = GetEnchantAttributeValue(Att.GetID(), Enchant);
				strAttributes += fmt_localize(pPlayer->GetCID(), "{}+{$} ", Att.Info()->GetName(), BonusIncreaseValue);
			}
		}
	}
	return strAttributes;
}

std::string CItemDescription::GetStringEnchantLevel(int Enchant) const
{
	if(Enchant > 0)
		return "[" + (IsEnchantMaxLevel(Enchant) ? "Max" : std::string("+" + std::to_string(Enchant))) + "]";
	return "\0";
}
