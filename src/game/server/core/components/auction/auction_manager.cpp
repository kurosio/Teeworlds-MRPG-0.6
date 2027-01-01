/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "auction_manager.h"

#include "auction_db.h"
#include <game/server/gamecontext.h>
#include <game/server/core/components/inventory/inventory_manager.h>
#include <game/server/core/components/mails/mail_wrapper.h>
#include <game/server/core/tools/db_async_context.h>

static int AuctionMinimum(int Count, int UnitPrice)
{
	const int64_t Price = int64_t(maximum(0, Count)) * maximum(0, UnitPrice);
	return static_cast<int>(std::min<int64_t>(Price, std::numeric_limits<int>::max()));
}

CAuctionManager::~CAuctionManager()
{
	for(auto*& pPtr : CAuctionSlot::Data())
		delete pPtr;
	CAuctionSlot::Data().clear();
}

void CAuctionManager::OnPreInit()
{
	// init auction slots
	auto Slots = AuctionDb::ListSlots();
	while(Slots.Next())
	{
		int ID = Slots.GetInt("ID");
		int ItemID = Slots.GetInt("ItemID");
		int Value = Slots.GetInt("Value");
		int Enchant = Slots.GetInt("Enchant");
		int Price = Slots.GetInt("Price");
		int OwnerID = Slots.GetInt("OwnerID");

		// init by server
		CItem Item(ItemID, Value, Enchant);
		Item.SetStringData(Slots.GetString("Data"));
		CAuctionSlot::CreateElement(ID)->Init(Item, Price, OwnerID);
	}
}

void CAuctionManager::OnSyncEvent(std::string EventName, const CServerSync::SRequest& Req)
{
	if (Req.Value <= 0 || GS()->GetWorldID() != Req.WorldID)
		return;

	// sync auction slot create
	if(EventName == syncevents::AUCTION_SLOT_CREATE)
	{
		if(Req.Value <= 0 || GetSlot(Req.Value))
			return;

		AuctionDb::ReadSlot(Req.Value)
			.Then([this, SlotID = Req.Value](Db::CResultSet&& Result)
		{
			if(GetSlot(SlotID) || !Result.HasRows())
				return;

			CItem Item(Result.GetInt("ItemID"), Result.GetInt("Value"), Result.GetInt("Enchant"));
			Item.SetStringData(Result.GetString("Data"));
			CAuctionSlot::CreateElement(SlotID)->Init(Item, Result.GetInt("Price"), Result.GetInt("OwnerID"));
		});
	}

	// sync auction slot remove
	else if(EventName == syncevents::AUCTION_SLOT_REMOVE)
	{
		if(auto* pSlot = GetSlot(Req.Value))
		{
			std::erase(CAuctionSlot::Data(), pSlot);
			delete pSlot;
		}
	}
}

void CAuctionManager::OnCharacterTile(CCharacter* pChr)
{
	CPlayer* pPlayer = pChr->GetPlayer();

	HANDLE_TILE_VOTE_MENU(pPlayer, pChr, TILE_AUCTION, MENU_AUCTION_LIST, {}, {});
}

bool CAuctionManager::OnSendMenuVotes(CPlayer* pPlayer, int Menulist)
{
	const int ClientID = pPlayer->GetCID();

	if(Menulist == MENU_AUCTION_LIST)
	{
		ShowAuction(pPlayer);
		return true;
	}

	if(Menulist == MENU_AUCTION_SLOT_SELECT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_AUCTION_LIST);

		if(const auto SlotID = pPlayer->m_VotesData.GetExtraID())
			ShowAuctionSlot(pPlayer, SlotID.value());

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	if(Menulist == MENU_AUCTION_CREATE_SLOT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_INVENTORY);
		ShowCreateSlot(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	return false;
}

void CAuctionManager::ShowAuction(CPlayer* pPlayer) const
{
	// initialize variables
	const int ClientID = pPlayer->GetCID();
	const int AccountID = pPlayer->Account()->GetID();
	const int UsedsSlots = GetSlotsCountByAccountID(AccountID);
	const int TotalSlots = GetTotalSlotsCount();

	// information
	VoteWrapper VInfo(ClientID, VWF_SEPARATE | VWF_STYLE_STRICT_BOLD | VWF_ALIGN_TITLE, "Auction");
	VInfo.Add("Create slot via inventory item menu.");
	VInfo.Add("Slots: you {}/{}, all {}/{}.", UsedsSlots, g_Config.m_SvMaxPlayerAuctionSlots, TotalSlots, g_Config.m_SvMaxAuctionSlots);
	VoteWrapper::AddEmptyline(ClientID);

	// show your auction list
	VoteWrapper VSelf(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "Your slots {}/{}", UsedsSlots, g_Config.m_SvMaxPlayerAuctionSlots);
	for(auto& pSlot : CAuctionSlot::Data())
	{
		// self slots
		if(pSlot->GetOwnerID() == AccountID)
		{
			const CItem* pItem = pSlot->GetItem();
			VSelf.AddOption("AUCTION_BUY", pSlot->GetID(), "{}. Cancel: {} x{} ({$})", VSelf.NextPos(), pItem->Info()->GetName(), pItem->GetValue(), pSlot->GetPrice());
		}
	}
	VoteWrapper::AddEmptyline(ClientID);

	// show other auction list
	VoteWrapper VList(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "Market slots");
	std::vector<const CAuctionSlot*> vOtherSlots;
	vOtherSlots.reserve(CAuctionSlot::Data().size());
	for(const auto& pSlot : CAuctionSlot::Data())
	{
		if(pSlot->GetOwnerID() != AccountID)
			vOtherSlots.push_back(pSlot);
	}

	std::ranges::sort(vOtherSlots, [](const CAuctionSlot* pLeft, const CAuctionSlot* pRight)
	{
		if(pLeft->GetPrice() != pRight->GetPrice())
			return pLeft->GetPrice() < pRight->GetPrice();
		return pLeft->GetID() < pRight->GetID();
	});

	for(const auto* pSlot : vOtherSlots)
	{
		const CItem* pItem = pSlot->GetItem();
		VList.AddMenu(MENU_AUCTION_SLOT_SELECT, pSlot->GetID(), "{}. {} x{} | {$} | {~}",
			VList.NextPos(), pItem->Info()->GetName(), pItem->GetValue(), pSlot->GetPrice(), Server()->GetAccountNickname(pSlot->GetOwnerID()));
	}
}

void CAuctionManager::ShowCreateSlot(CPlayer* pPlayer) const
{
	// initialize variables
	const int ClientID = pPlayer->GetCID();
	CAuctionSlot* pAuctionData = &pPlayer->GetSharedData().m_TempAuctionSlot;
	const CItem* pItem = pAuctionData->GetItem();
	const int Value = pItem->GetValue();
	const int Enchant = pItem->GetEnchant();
	const ItemIdentifier ItemID = pItem->GetID();
	const int SlotPrice = pAuctionData->GetPrice();
	const int AvailableValue = Core()->InventoryManager()->GetUnfrozenItemValue(pPlayer, ItemID);
	const int MinimalPrice = AuctionMinimum(Value, pItem->Info()->GetInitialPrice());

	// information
	VoteWrapper(ClientID).Add("Input number in reason.");
	VoteWrapper::AddEmptyline(ClientID);

	VoteWrapper VInfo(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "Create slot: {}", pItem->Info()->GetName());
	VInfo.MarkList().Add("Info:");
	{
		VInfo.BeginDepth();
		VInfo.Add("Available: {}", AvailableValue);
		VInfo.Add("Min price: {$}", MinimalPrice);
		VInfo.Add("Tax: {$}", pAuctionData->GetTaxPrice());
		if(Enchant > 0)
		{
			VInfo.Add("Enchant level: +{}", Enchant);
		}
		VInfo.EndDepth();
	}
	VoteWrapper::AddEmptyline(ClientID);

	// interaction
	VoteWrapper VInteract(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "Actions:");
	VInteract.AddOption("AUCTION_NUMBER", ItemID, "Amount: {}", Value);
	if(AvailableValue > 1 && AvailableValue != Value)
		VInteract.AddOption("AUCTION_NUMBER_MAX", ItemID, "Set max amount ({})", AvailableValue);
	VInteract.AddOption("AUCTION_PRICE", ItemID, "Price: {$}", SlotPrice);
	if(SlotPrice != MinimalPrice)
		VInteract.AddOption("AUCTION_PRICE_MIN", ItemID, "Set min price ({$})", MinimalPrice);
	VInteract.AddOption("AUCTION_ACCEPT", ItemID, "Create slot");
}

void CAuctionManager::ShowAuctionSlot(CPlayer* pPlayer, int ID) const
{
	// initialize variables
	const int ClientID = pPlayer->GetCID();
	const CAuctionSlot* pSlot = GetSlot(ID);
	if(!pSlot)
		return;

	// show slot information
	VoteWrapper VInfo(ClientID, VWF_ALIGN_TITLE|VWF_STYLE_STRICT_BOLD|VWF_SEPARATE, "Slot details");
	VInfo.Add("Item: {} x{}", pSlot->GetItem()->Info()->GetName(), pSlot->GetItem()->GetValue());
	VInfo.Add("Price: {$}", pSlot->GetPrice());
	VInfo.Add("Seller: {~}", Server()->GetAccountNickname(pSlot->GetOwnerID()));
	VoteWrapper::AddEmptyline(ClientID);

	// interaction
	VoteWrapper VInteract(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "Interaction");
	VInteract.AddOption("AUCTION_BUY", ID, "Buy slot");
}

bool CAuctionManager::OnPlayerVoteCommand(CPlayer* pPlayer, const char* pCmd, const std::vector<std::any> &Extras, int ReasonNumber, const char* pReason)
{
	const int ClientID = pPlayer->GetCID();

	if(PPSTR(pCmd, "AUCTION_BUY") == 0)
	{
		// try to buy slot
        const int SlotID = GetIfExists<int>(Extras, 0, NOPE);
		if(BuySlot(pPlayer, SlotID))
			pPlayer->m_VotesData.UpdateVotes(MENU_AUCTION_LIST);
		return true;
	}

	if(PPSTR(pCmd, "AUCTION_NUMBER") == 0)
	{
		// initialize variables
        const int ItemID = GetIfExists<int>(Extras, 0, NOPE);
		const CPlayerItem* pPlayerItem = pPlayer->GetItem(ItemID);
		CAuctionSlot* pAuctionData = &pPlayer->GetSharedData().m_TempAuctionSlot;
		const int AvailableValue = Core()->InventoryManager()->GetUnfrozenItemValue(pPlayer, ItemID);
		ReasonNumber = minimum(ReasonNumber, AvailableValue);
		ReasonNumber = maximum(ReasonNumber, 1);
		const int MinimalPrice = AuctionMinimum(ReasonNumber, pPlayerItem->Info()->GetInitialPrice());

		// update value
		pAuctionData->SetPrice(maximum(MinimalPrice, pAuctionData->GetPrice()));
		pAuctionData->GetItem()->SetValue(ReasonNumber);
		pPlayer->m_VotesData.UpdateVotesIf(MENU_AUCTION_CREATE_SLOT);
		return true;
	}

	if(PPSTR(pCmd, "AUCTION_NUMBER_MAX") == 0)
	{
		const int ItemID = GetIfExists<int>(Extras, 0, NOPE);
		const int AvailableValue = Core()->InventoryManager()->GetUnfrozenItemValue(pPlayer, ItemID);
		if(AvailableValue <= 0)
		{
			GS()->Chat(ClientID, "This item is frozen!");
			return true;
		}

		const CPlayerItem* pPlayerItem = pPlayer->GetItem(ItemID);
		CAuctionSlot* pAuctionData = &pPlayer->GetSharedData().m_TempAuctionSlot;
		const int MinimalPrice = AuctionMinimum(AvailableValue, pPlayerItem->Info()->GetInitialPrice());
		pAuctionData->GetItem()->SetValue(AvailableValue);
		pAuctionData->SetPrice(maximum(MinimalPrice, pAuctionData->GetPrice()));
		pPlayer->m_VotesData.UpdateVotesIf(MENU_AUCTION_CREATE_SLOT);
		return true;
	}

	if(PPSTR(pCmd, "AUCTION_PRICE") == 0)
	{
		// initialize variables
		CAuctionSlot* pAuctionData = &pPlayer->GetSharedData().m_TempAuctionSlot;
		const int MinimalPrice = AuctionMinimum(pAuctionData->GetItem()->GetValue(), pAuctionData->GetItem()->Info()->GetInitialPrice());

		// update slot price
		ReasonNumber = maximum(ReasonNumber, MinimalPrice);
		pAuctionData->SetPrice(ReasonNumber);
		pPlayer->m_VotesData.UpdateVotesIf(MENU_AUCTION_CREATE_SLOT);
		return true;
	}

	if(PPSTR(pCmd, "AUCTION_PRICE_MIN") == 0)
	{
		CAuctionSlot* pAuctionData = &pPlayer->GetSharedData().m_TempAuctionSlot;
		const int MinimalPrice = AuctionMinimum(pAuctionData->GetItem()->GetValue(), pAuctionData->GetItem()->Info()->GetInitialPrice());
		pAuctionData->SetPrice(MinimalPrice);
		pPlayer->m_VotesData.UpdateVotesIf(MENU_AUCTION_CREATE_SLOT);
		return true;
	}

	if(PPSTR(pCmd, "AUCTION_CREATE") == 0)
	{
		// initialize variables
        int ItemID = GetIfExists<int>(Extras, 0, NOPE);
		int AvailableValue = Core()->InventoryManager()->GetUnfrozenItemValue(pPlayer, ItemID);

		// check available value
		if(AvailableValue <= 0)
		{
			GS()->Chat(ClientID, "This item is frozen!");
			return true;
		}

		// start creating new slot
		CAuctionSlot* pAuctionData = &pPlayer->GetSharedData().m_TempAuctionSlot;
		CItem Item(ItemID, 1, pPlayer->GetItem(ItemID)->GetEnchant(), 0, 0);
		Item.SetStringData(pPlayer->GetItem(ItemID)->GetStringData());
		pAuctionData->SetItem(Item);
		pAuctionData->SetPrice(maximum(1, pAuctionData->GetItem()->Info()->GetInitialPrice()));
		pPlayer->m_VotesData.UpdateVotes(MENU_AUCTION_CREATE_SLOT);
		return true;
	}

	if(PPSTR(pCmd, "AUCTION_ACCEPT") == 0)
	{
		// initialize variables
        const int ItemID = GetIfExists<int>(Extras, 0, NOPE);
		const CPlayerItem* pPlayerItem = pPlayer->GetItem(ItemID);
		CAuctionSlot* pTempSlot = &pPlayer->GetSharedData().m_TempAuctionSlot;

		// try to create new slot
		if(pPlayerItem->GetValue() >= pTempSlot->GetItem()->GetValue())
		{
			CreateSlot(pPlayer, pTempSlot);
			pPlayer->m_VotesData.UpdateVotes(MENU_INVENTORY);
			return true;
		}

		pPlayer->m_VotesData.UpdateVotesIf(MENU_AUCTION_CREATE_SLOT);
		return true;
	}

	return false;
}

void CAuctionManager::CreateSlot(CPlayer* pPlayer, CAuctionSlot* pAuctionData) const
{
	// check valid player
	if(!pPlayer)
		return;

	// initialize variables
	const int ClientID = pPlayer->GetCID();
	int AccountID = pPlayer->Account()->GetID();

	// check player slots
	if(GetSlotsCountByAccountID(AccountID) >= g_Config.m_SvMaxPlayerAuctionSlots)
	{
		GS()->Chat(ClientID, "Slot limit reached!");
		return;
	}

	// check total slots
	if(GetTotalSlotsCount() >= g_Config.m_SvMaxAuctionSlots)
	{
		GS()->Chat(ClientID, "Auction is full!");
		return;
	}

	const auto* pListing = pAuctionData->GetItem();
	const int Count = pListing->GetValue();
	if(Count <= 0 || pAuctionData->GetPrice() <= 0 ||
		int64_t(Count) * pListing->Info()->GetInitialPrice() > pAuctionData->GetPrice() ||
		Count > Core()->InventoryManager()->GetUnfrozenItemValue(pPlayer, pListing->GetID()))
		return;

	// check tax price
	if(pPlayer->Account()->GetTotalGold() < pAuctionData->GetTaxPrice())
	{
		GS()->Chat(ClientID, "Not enough gold for tax!");
		return;
	}

	// spend tax price
	if(pPlayer->Account()->SpendCurrency(pAuctionData->GetTaxPrice()))
	{
		// initialize variables
		const CItem* pItem = pAuctionData->GetItem();
		CPlayerItem* pPlayerItem = pPlayer->GetItem(pItem->GetID());

		// Refresh data at listing time, not when the auction menu was opened.
		pAuctionData->GetItem()->SetStringData(pPlayerItem->GetStringData());

		// try to spend selling auction item
		if(pPlayer->Account()->SpendCurrency(pItem->GetValue(), pItem->GetID()))
		{
			// The slot id is assigned by the server, so it is asked for first and the
			// slot is published in the answer. The item is copied out of the player's
			// menu data, which may change before the answer arrives.
			const CItem Item = *pItem;
			const int Price = pAuctionData->GetPrice();
			const std::string ItemName = pPlayerItem->Info()->GetName();
			auto pContext = DbAsync::MakeContext(ClientID);
			AuctionDb::ReadNextSlotID()
				.Then([pContext, AccountID, Item, Price, ItemName](Db::CResultSet&& NextSlot)
			{
				if(!pContext->GetPlayer())
					return;

				auto* pGS = pContext->GS();
				const int ClientID = pContext->GetClientID();
				const int InitID = NextSlot.HasRows() ? NextSlot.GetInt("NextID") : 1;

				// insert new slot
				AuctionDb::CreateSlot(InitID, Item.GetID(), Item.GetValue(), Price, Item.GetEnchant(), AccountID,
					Item.GetStringData());
				CAuctionSlot::CreateElement(InitID)->Init(Item, Price, AccountID);
				Sync->Push(syncevents::AUCTION_SLOT_CREATE, pGS->GetWorldID(), InitID);

				// send messages
				const int AvailableSlots = g_Config.m_SvMaxPlayerAuctionSlots - CAuctionManager::GetSlotsCountByAccountID(AccountID);
				pGS->Chat(-1, "'{~}' listed [{} x{}] on auction.", pGS->Server()->ClientName(ClientID), ItemName.c_str(), Item.GetValue());
				pGS->Chat(ClientID, "Free personal slots: {}.", AvailableSlots);
			});
		}
	}
}

bool CAuctionManager::BuySlot(CPlayer* pPlayer, int ID) const
{
	// check valid slot
	auto pSlot = GetSlot(ID);
	if(!pSlot)
		return false;

	// initialize variables
	const int ClientID = pPlayer->GetCID();
	const int AccountID = pPlayer->Account()->GetID();
	const CItem* pItem = pSlot->GetItem();

	// check for self slot
	if(pSlot->GetOwnerID() == AccountID)
	{
		// send mail for owner
		MailWrapper Mail("Auctionist", AccountID, "Auction alert.");
		Mail.AddDescLine("You canceled your slot");
		Mail.AttachItem(*pItem);
		Mail.Send();

		// update and messages
		GS()->Chat(ClientID, "Slot canceled!");
		RemoveSlotByID(ID);
		return true;
	}

	// player purchasing
	if(pPlayer->Account()->SpendCurrency(pSlot->GetPrice()))
	{
		// send mail for seller
		MailWrapper MailSeller("Auctionist", pSlot->GetOwnerID(), "Auction alert.");
		MailSeller.AddDescLine("Buyer: {~}", Server()->ClientName(ClientID));
		MailSeller.AddDescLine("Item: {} x{}", pItem->Info()->GetName(), pItem->GetValue());
		MailSeller.AttachItem({ itGold, pSlot->GetPrice() });
		MailSeller.Send();

		// send mail for buyer
		MailWrapper MailBuyer("Auctionist", AccountID, "Auction alert.");
		MailBuyer.AddDescLine("Seller: {~}", Server()->GetAccountNickname(pSlot->GetOwnerID()));
		MailBuyer.AddDescLine("Item: {} x{}", pItem->Info()->GetName(), pItem->GetValue());
		MailBuyer.AttachItem(*pItem);
		MailBuyer.Send();

		// update and messages
		GS()->ChatAccount(AccountID, "Purchased {} x{}.", pItem->Info()->GetName(), pItem->GetValue());
		GS()->ChatAccount(pSlot->GetOwnerID(), "Your slot was sold.");
		RemoveSlotByID(ID);
		return true;
	}

	return false;
}

int CAuctionManager::GetSlotsCountByAccountID(int AccountID)
{
	return (int)std::ranges::count_if(CAuctionSlot::Data(), [AccountID](const CAuctionSlot* pSlot)
	{
		return pSlot->GetOwnerID() == AccountID;
	});
}

int CAuctionManager::GetTotalSlotsCount()
{
	return static_cast<int>(CAuctionSlot::Data().size());
}

CAuctionSlot* CAuctionManager::GetSlot(int ID) const
{
	auto it = std::ranges::find_if(CAuctionSlot::Data(), [ID](const CAuctionSlot* pSlot)
	{
		return pSlot->GetID() == ID;
	});
	return it != CAuctionSlot::Data().end() ? *it : nullptr;
}

void CAuctionManager::RemoveSlotByID(int ID) const
{
	if(auto* pSlot = GetSlot(ID))
	{
		AuctionDb::DeleteSlot(ID);
		std::erase(CAuctionSlot::Data(), pSlot);
		delete pSlot;
		Sync->Push(syncevents::AUCTION_SLOT_REMOVE, GS()->GetWorldID(), ID);
	}
}
