/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "craft_manager.h"

#include "craft_db.h"
#include <charconv>
#include <limits>
#include <game/server/gamecontext.h>
#include <generated/server_data.h>

#include <components/inventory/inventory_manager.h>
#include <components/mails/mail_wrapper.h>
#include <tools/item_source_helper.h>

void CCraftManager::OnInitWorld(int WorldID)
{
	auto Crafts = CraftDb::ListCrafts(WorldID);
	while(Crafts.Next())
	{
		// initialize variables
		const auto GroupNameSet = DBSet(Crafts.GetString("GroupName"));
		const auto ItemID = Crafts.GetInt("ItemID");
		const auto ItemValue = Crafts.GetInt("ItemValue");
		const auto Price = Crafts.GetInt("Price");
		const auto WorldID = Crafts.GetInt("WorldID");

		// initialize required ingredients
		CItemsContainer RequiredIngredients {};
		DBSet ItemsSet(Crafts.GetString("RequiredItems"));
		const CraftIdentifier ID = Crafts.GetInt("ID");
		bool Valid = ItemValue > 0 && Price >= 0 && CItemDescription::Data().contains(ItemID);
		for(const auto& Elem : ItemsSet.getItems())
		{
			int IngredientID {}, Amount {};
			const char* pEnd = Elem.data() + Elem.size();
			auto Number = std::from_chars(Elem.data() + 1, pEnd, IngredientID);
			if(Elem.front() != '[' || Number.ec != std::errc{} || Number.ptr == pEnd || *Number.ptr != '/')
			{
				Valid = false;
				break;
			}
			Number = std::from_chars(Number.ptr + 1, pEnd, Amount);
			if(Number.ec != std::errc{} || Number.ptr != pEnd - 1 || Elem.back() != ']' ||
				Amount <= 0 || IngredientID <= 0 || !CItemDescription::Data().contains(IngredientID))
			{
				Valid = false;
				break;
			}
			auto It = std::ranges::find(RequiredIngredients, IngredientID, &CItem::GetID);
			if(It == RequiredIngredients.end())
				RequiredIngredients.emplace_back(IngredientID, Amount);
			else if(Amount <= std::numeric_limits<int>::max() - It->GetValue())
				It->SetValue(It->GetValue() + Amount);
			else
				Valid = false;
		}
		if(!Valid)
		{
			dbg_msg("craft", "Skipping invalid recipe %d", ID);
			continue;
		}

		auto* pCraftItem = CCraftItem::CreateElement(ID);
		pCraftItem->Init(RequiredIngredients, CItem(ItemID, ItemValue), Price, WorldID);

		// add to grouped list
		for(const auto& NameFromSet : GroupNameSet.getItems())
		{
			if(!NameFromSet.empty())
			{
				auto [currentParsingGroup, currentParsingSubgroup] = mystd::parse_group_name(NameFromSet, m_vGroupedCrafts.get_default_subgroup_key());
				if(!currentParsingGroup.empty())
					m_vGroupedCrafts.add_item(currentParsingGroup, currentParsingSubgroup, pCraftItem);
			}
		}
	}

	// sort all items
	m_vGroupedCrafts.sort_all_items([](const CCraftItem* a, const CCraftItem* b)
	{
		return a->GetPrice() < b->GetPrice();
	});
}


void CCraftManager::OnCharacterTile(CCharacter* pChr)
{
	CPlayer* pPlayer = pChr->GetPlayer();
	HANDLE_TILE_VOTE_MENU(pPlayer, pChr, TILE_CRAFT_ZONE, MENU_CRAFTING_LIST, {}, {});
}


void CCraftManager::CraftItem(CPlayer* pPlayer, CCraftItem* pCraft, int Value) const
{
	if(!pPlayer || !pCraft || Value <= 0)
		return;

	const auto ClientID = pPlayer->GetCID();
	auto* pPlayerCraftItem = pPlayer->GetItem(*pCraft->GetItem());
	const auto* pSkillCraft = pPlayer->GetSkill(SKILL_CRAFT_DISCOUNT);
	Value = pCraft->GetItem()->Info()->IsEnchantable() ? 1 : Value;

	// Validate the full batch before charging for any part of it.
	const int NumPerCraft = pCraft->GetItem()->GetValue();
	const int pricePerOne = pCraft->GetPrice(pPlayer);
	const int ExtraChance = pSkillCraft->GetMod(SkillMod::MasterCraftExtraItemPct);
	const int64_t MaxOutput = int64_t(NumPerCraft) * Value * (ExtraChance > 0 ? 2 : 1);
	constexpr int MaxCount = std::numeric_limits<int>::max();
	if(NumPerCraft <= 0 || pricePerOne < 0 || pricePerOne > MaxCount / Value ||
		MaxOutput > MaxCount - int64_t(pPlayerCraftItem->GetValue()))
	{
		GS()->Chat(ClientID, "Craft batch is too large.");
		return;
	}

	// check if we have all the necessary items
	std::string missingItems;
	for(const auto& RequiredItem : pCraft->GetRequiredItems())
	{
		const int playerItemCount = pPlayer->GetItem(RequiredItem)->GetValue();
		const int requiredPerOne = RequiredItem.GetValue();
		if(requiredPerOne <= 0 || requiredPerOne > MaxCount / Value)
		{
			GS()->Chat(ClientID, "Craft batch is too large.");
			return;
		}
		const int totalRequiredCount = requiredPerOne * Value;

		if(playerItemCount < totalRequiredCount)
		{
			int itemShortage = totalRequiredCount - playerItemCount;
			missingItems += fmt_default("{} x{} ", RequiredItem.Info()->GetName(), itemShortage);
		}
	}

	if(!missingItems.empty())
	{
		GS()->Chat(ClientID, "Item(s) left to gather: '{~}'", missingItems.c_str());
		return;
	}

	// checking to see if there are enough funds for crafting
	const int totalCraftPrice = pricePerOne * Value;
	if(!pPlayer->Account()->SpendCurrency(totalCraftPrice))
		return;

	// remove necessary items from the player's inventory
	for(const auto& RequiredItem : pCraft->GetRequiredItems())
	{
		const int amountToRemove = RequiredItem.GetValue() * Value;
		pPlayer->GetItem(RequiredItem)->Remove(amountToRemove);
	}

	// calculate extra crafted item
	int ExtraCraftedItemCount = 0;
	if(ExtraChance > 0)
	{
		for(int i = 0; i < Value; ++i)
		{
			if(random_float(100.f) < ExtraChance)
				ExtraCraftedItemCount += NumPerCraft;
		}
	}

	// add the crafted item to the player's inventory
	const int CraftedItemCount = NumPerCraft * Value;
	if(ExtraCraftedItemCount > 0 && pPlayerCraftItem->Info()->IsEnchantable())
	{
		MailWrapper Mail("System", pPlayer->Account()->GetID(), "Extra craft item.");
		Mail.AddDescLine("We can't put it in inventory");
		Mail.AttachItem(*pCraft->GetItem());
		Mail.Send();
		pPlayerCraftItem->Add(CraftedItemCount);
	}
	else
	{
		const int TotalCraftedItemCount = CraftedItemCount + ExtraCraftedItemCount;
		pPlayerCraftItem->Add(TotalCraftedItemCount);

	}

	// report a crafted item, either to everyone or only to a player, depending on its characteristics
	std::string ValueInfo = ExtraCraftedItemCount ? fmt_default("{}(+{})", CraftedItemCount, ExtraCraftedItemCount) : fmt_default("{}", CraftedItemCount);
	if(!pPlayerCraftItem->Info()->IsStackable())
		GS()->Chat(-1, "'{~}' crafted '[{} x{}]'.", Server()->ClientName(ClientID), pPlayerCraftItem->Info()->GetName(), ValueInfo);
	else
		GS()->Chat(ClientID, "You crafted '[{} x{}]'.", pPlayerCraftItem->Info()->GetName(), ValueInfo);

	// notify event and votes
	g_EventListenerManager.Notify<IEventListener::PlayerCraftItem>(pPlayer, pCraft, CraftedItemCount, ExtraCraftedItemCount);
	GS()->CreateSound(pPlayer->m_ViewPos, SOUND_SFX_CRAFT);
	pPlayer->m_VotesData.UpdateCurrentVotes();
}

bool CCraftManager::OnPlayerVoteCommand(CPlayer* pPlayer, const char* pCmd, const std::vector<std::any> &Extras, int ReasonNumber, const char* pReason)
{
	// craft item function
	if(PPSTR(pCmd, "CRAFT") == 0)
	{
        const int CraftID = GetIfExists<int>(Extras, 0, NOPE);
		CraftItem(pPlayer, GetCraftByID(CraftID), ReasonNumber);
		return true;
	}

	if(PPSTR(pCmd, "CRAFT_TAB_SELECT") == 0)
	{
        const int CraftGroupID = GetIfExists<int>(Extras, 0, NOPE);
		pPlayer->m_ActiveCraftGroupID = CraftGroupID;
		pPlayer->m_VotesData.UpdateCurrentVotes();
		return true;
	}

	return false;
}


bool CCraftManager::OnSendMenuVotes(CPlayer* pPlayer, int Menulist)
{
	const int ClientID = pPlayer->GetCID();

	// craft list menu
	if(Menulist == MENU_CRAFTING_LIST)
	{
		ShowGroupedSelector(pPlayer);
		return true;
	}

	// craft selected item
	if(Menulist == MENU_CRAFTING_SELECT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_CRAFTING_LIST);
		pPlayer->m_VotesData.EnableExtraHistory(MENU_CRAFTING_SELECT);

		if(const auto CraftID = pPlayer->m_VotesData.GetExtraID())
		{
			ShowCraftItem(pPlayer, GetCraftByID(CraftID.value()));
			VoteWrapper::AddEmptyline(ClientID);
		}

		// add backpage
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	return false;
}


void CCraftManager::ShowCraftItem(CPlayer* pPlayer, CCraftItem* pCraft) const
{
	const int ClientID = pPlayer->GetCID();
	if(!pCraft || pCraft->GetWorldID() != GS()->GetWorldID())
		return;

	// settings
	const bool SourceView = pPlayer->GetItem(itShowItemSourceHint)->GetSettings() > 0;
	VoteWrapper VSettings(ClientID, VWF_OPEN, "\u2699 Crafting settings");
	VSettings.AddOption("TOGGLE_SETTING", itShowItemSourceHint, "[{}] {}",
		SourceView ? "Enabled" : "Disabled", pPlayer->GetItem(itShowItemSourceHint)->Info()->GetName());
	VoteWrapper::AddEmptyline(ClientID);

	// detail information
	VoteWrapper VCraftItem(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_STRICT_BOLD, "\u2692 Detail information");
	CItemDescription* pCraftItemInfo = pCraft->GetItem()->Info();
	VCraftItem.Add("Crafting: {} x{}", pCraftItemInfo->GetName(), pCraft->GetItem()->GetValue());
	VCraftItem.Add("{}", pCraftItemInfo->GetDescription());
	if(pCraftItemInfo->HasAttributes())
	{
		VCraftItem.Add("{~}", pCraftItemInfo->GetStringAttributesInfo(pPlayer, 0).c_str());
	}
	VoteWrapper::AddEmptyline(ClientID);

	// add craft reciepts
	VoteWrapper VCraftRequired(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_STRICT, "Required items", pCraftItemInfo->GetName());
	{
		// required gold
		int CraftPrice = pCraft->GetPrice(pPlayer);
		if(CraftPrice > 0)
		{
			auto playerGold = pPlayer->Account()->GetTotalGold();
			bool hasEnoughGold = pPlayer->Account()->GetTotalGold() >= CraftPrice;
			VCraftRequired.BeginDepth().Add("{} Gold x{$} ({$})", hasEnoughGold ? "\u2714" : "\u2718", CraftPrice, playerGold).EndDepth();
		}

		// requied items
		for(const auto& pRequiredItem : pCraft->GetRequiredItems())
		{
			CPlayerItem* pPlayerItem = pPlayer->GetItem(pRequiredItem);
			bool hasEnoughItems = pPlayerItem->GetValue() >= pRequiredItem.GetValue();
			auto* pCraftIngredient = GetCraftByItemID(pRequiredItem.GetID());

			// is clickable craft
			if (pCraftIngredient)
			{
				VCraftRequired.AddMenu(MENU_CRAFTING_SELECT, pCraftIngredient->GetID(), "{} {} x{} ({}) →", 
					hasEnoughItems ? "\u2714" : "\u2718", pRequiredItem.Info()->GetName(), pRequiredItem.GetValue(), pPlayerItem->GetValue());

			}
			else
			{
				VCraftRequired.BeginDepth().Add("{} {} x{} ({})", hasEnoughItems ? "\u2714" : "\u2718",
					pRequiredItem.Info()->GetName(), pRequiredItem.GetValue(), pPlayerItem->GetValue()).EndDepth();
			}
			if (SourceView)
			{
				VCraftRequired.BeginDepth().BeginDepth().BeginDepth();
				VCraftRequired.Add("↳ {~}", ItemHelper::BuildSourceHint(GS(), pRequiredItem.GetID()));
				VCraftRequired.EndDepth().EndDepth().EndDepth();
			}
		}
	}
	VoteWrapper::AddEmptyline(ClientID);

	// add craft button
	bool hasCraftItem = pPlayer->GetItem(pCraft->GetItem()->GetID())->HasItem();
	if(!pCraftItemInfo->IsStackable() && hasCraftItem)
		VoteWrapper(ClientID).Add("- You already have the item", pCraft->GetPrice(pPlayer));
	else
		VoteWrapper(ClientID).AddOption("CRAFT", pCraft->GetID(), "\u2699 Craft ({$} gold)", pCraft->GetPrice(pPlayer));
}


void CCraftManager::ShowCraftGroup(CPlayer* pPlayer, const std::string& GroupName, const std::vector<CCraftItem*>& vItems) const
{
	// initialize variables
	const auto ClientID = pPlayer->GetCID();

	// add group menu
    std::unordered_map<int, int> DuplicateItems;
    std::unordered_map<int, int> DuplicateIndex;
    for (const auto& item : vItems) {
        ++DuplicateItems[item->GetItem()->GetID()];
    }

	VoteWrapper VCraftList(ClientID, VWF_STYLE_SIMPLE|VWF_SEPARATE_OPEN, GroupName.c_str());
	for(auto& pCraft : vItems)
	{
		const auto ID = pCraft->GetID();
		const auto ItemID = pCraft->GetItem()->GetID();
		const int Price = pCraft->GetPrice(pPlayer);
		const auto* pCraftItemInfo = pCraft->GetItem()->Info();

        std::optional<int> DuplicateId = std::nullopt;
        if(DuplicateItems[ItemID] > 1)
            DuplicateId = ++DuplicateIndex[ItemID];

		// set title name by enchant type (or stack item, or only once)
		const bool HasAttrs = pCraftItemInfo->HasAttributes();
		const auto pDescription = HasAttrs ? pCraftItemInfo->GetStringAttributesInfo(pPlayer, pCraft->GetItem()->GetEnchant()) : pCraftItemInfo->GetDescription();
		if(!pCraftItemInfo->IsStackable())
		{
            if(DuplicateId)
                VCraftList.AddMenu(MENU_CRAFTING_SELECT, ID, "{}{} ({}) - {$} gold",
                   (pPlayer->GetItem(ItemID)->GetValue() ? "✔ " : "\0"), pCraftItemInfo->GetName(), *DuplicateId, Price);
            else
			    VCraftList.AddMenu(MENU_CRAFTING_SELECT, ID, "{}{} - {$} gold",
				    (pPlayer->GetItem(ItemID)->GetValue() ? "✔ " : "\0"), pCraftItemInfo->GetName(), Price);
			VCraftList.Add(HasAttrs ? "- {~}" : "- {}", pDescription);
			VCraftList.AddLine();
		}
		else
		{
            if(DuplicateId)
                VCraftList.AddMenu(MENU_CRAFTING_SELECT, ID, "[{}]{} ({}) x{} - {$} gold",
                   pPlayer->GetItem(ItemID)->GetValue(), pCraftItemInfo->GetName(), *DuplicateId, pCraft->GetItem()->GetValue(), Price);
            else
			    VCraftList.AddMenu(MENU_CRAFTING_SELECT, ID, "[{}]{} x{} - {$} gold",
				    pPlayer->GetItem(ItemID)->GetValue(), pCraftItemInfo->GetName(), pCraft->GetItem()->GetValue(), Price);
			VCraftList.Add(HasAttrs ? "- {~}" : "- {}", pDescription);
			VCraftList.AddLine();
		}
	}
	VoteWrapper::AddEmptyline(ClientID);
}


void CCraftManager::ShowGroupedSelector(CPlayer* pPlayer) const
{
	if(!pPlayer)
		return;

	// initialize variables
	const auto ClientID = pPlayer->GetCID();
	const auto& groupedTradesContainer = m_vGroupedCrafts;
	const auto& allGroupData = groupedTradesContainer.get_all_data();
	const auto& groupIdOpt = pPlayer->m_GroupFilter;
	const auto& subgroupIdOpt = pPlayer->m_SubgroupFilter;

	// show selector by group
	VoteWrapper VSG(ClientID, VWF_SEPARATE | VWF_ALIGN_TITLE | VWF_STYLE_STRICT, "\u2692 Crafting List");
	std::vector<std::string> SortedGroups;
	SortedGroups.reserve(allGroupData.size());
	for(const auto& [groupName, _] : allGroupData)
		SortedGroups.emplace_back(groupName);
	std::ranges::sort(SortedGroups, [](const std::string& left, const std::string& right)
	{
		const auto [leftMain, leftGroup] = mystd::split_main_group(left);
		const auto [rightMain, rightGroup] = mystd::split_main_group(right);
		if(leftMain.empty() != rightMain.empty())
			return leftMain.empty();

		if(leftMain != rightMain)
			return leftMain < rightMain;
		
		return leftGroup < rightGroup;
	});

	std::string LastMainGroup;
	for(const auto& groupName : SortedGroups)
	{
		const auto [mainGroup, visibleGroup] = mystd::split_main_group(groupName);
		if(!mainGroup.empty() && mainGroup != LastMainGroup)
		{
			VSG.AddLine();
			VSG.Add("# {}", Instance::Localize(ClientID, std::string(mainGroup).c_str()));
			LastMainGroup = mainGroup;
		}
		const auto GroupID = pPlayer->m_VotesData.GetStringMapper().string_to_id(groupName);
		const char* pSelectStr = GetSelectorStringByCondition(groupIdOpt && (*groupIdOpt) == GroupID);
		const auto countItemByGroup = groupedTradesContainer.get_item_group_count(groupName);
		VSG.AddOption("WAREHOUSE_SELECTOR_GROUP", GroupID, "{}({}){SELECTOR}", Instance::Localize(ClientID, std::string(visibleGroup).c_str()), countItemByGroup, pSelectStr);
	}
	VoteWrapper::AddEmptyline(ClientID);

	// show selector by subgroup
	if(groupIdOpt)
	{
		// check valid id by group name and valid group container
		const auto groupNameOpt = pPlayer->m_VotesData.GetStringMapper().id_to_string(*groupIdOpt);
		if(!groupNameOpt || !groupedTradesContainer.has_group(*groupNameOpt))
			return;

		const auto* pSubGroupMap = groupedTradesContainer.get_subgroups(*groupNameOpt);
		if(!pSubGroupMap)
			return;

		bool HasOnlyDefaultGroup = (pSubGroupMap->size() <= 1 &&
			std::ranges::any_of(*pSubGroupMap, [&](const auto& pair) { return pair.first == groupedTradesContainer.get_default_subgroup_key(); }));

		if(!HasOnlyDefaultGroup)
		{
			const auto [mainGroup, visibleGroup] = mystd::split_main_group(*groupNameOpt);
			VoteWrapper VSGSub(ClientID, VWF_SEPARATE | VWF_ALIGN_TITLE | VWF_STYLE_STRICT, "\u2692 {}", std::string(visibleGroup).c_str());
			for(const auto& [subGroupName, itemList] : *pSubGroupMap)
			{
				const auto SubgroupID = pPlayer->m_VotesData.GetStringMapper().string_to_id(subGroupName);
				const char* pSelectStr = GetSelectorStringByCondition(subgroupIdOpt && (*subgroupIdOpt) == SubgroupID);
				VSGSub.AddOption("WAREHOUSE_SELECTOR_SUBGROUP", SubgroupID, "{}({}){SELECTOR}", subGroupName.c_str(), itemList.size(), pSelectStr);
				VSGSub.SetSortPriority(std::isdigit(static_cast<unsigned char>(subGroupName[0])) ? std::atoi(subGroupName.c_str()) : 0);
			}
			VSGSub.Sort([](const CVoteOption& o1, const CVoteOption& o2)
				{ return o1.m_SortPriority < o2.m_SortPriority; });
		}
		else
		{
			pPlayer->m_SubgroupFilter = pPlayer->m_VotesData.GetStringMapper().string_to_id(groupedTradesContainer.get_default_subgroup_key());
		}
	}

	// show all item's by filter
	if(groupIdOpt && subgroupIdOpt)
	{
		// check valid id by group name and valid group container
		const auto groupNameOptStr = pPlayer->m_VotesData.GetStringMapper().id_to_string(*groupIdOpt);
		if(!groupNameOptStr || !groupedTradesContainer.has_group(*groupNameOptStr))
			return;

		// check valid id by subgroup name and valid subgroup container
		const auto subGroupNameOptStr = pPlayer->m_VotesData.GetStringMapper().id_to_string(*subgroupIdOpt);
		if(!subGroupNameOptStr || !groupedTradesContainer.has_subgroup(*groupNameOptStr, *subGroupNameOptStr))
			return;

		const auto* pItemList = groupedTradesContainer.get_items(*groupNameOptStr, *subGroupNameOptStr);
		if(!pItemList)
			return;

		// show all item's by selector filter
		VoteWrapper::AddEmptyline(ClientID);
		const auto [mainGroup, visibleGroup] = mystd::split_main_group(*groupNameOptStr);
		const auto groupName = (*subGroupNameOptStr) != groupedTradesContainer.get_default_subgroup_key()
			? (*subGroupNameOptStr) : std::string(visibleGroup);
		ShowCraftGroup(pPlayer, Instance::Localize(ClientID, groupName.c_str()), *pItemList);
	}
}

CCraftItem* CCraftManager::GetCraftByItemID(int ItemID) const
{
	for (const auto& craftItem : CCraftItem::Data())
	{
		if (craftItem->GetItem()->GetID() == ItemID)
			return craftItem;
	}

	return nullptr;
}


CCraftItem* CCraftManager::GetCraftByID(CraftIdentifier ID) const
{
	for(const auto& craftItem : CCraftItem::Data())
	{
		if(craftItem->GetID() == ID)
			return craftItem;
	}

	return nullptr;
}
