#include <game/server/core/balance/tuning_store.h>
/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "eidolon_manager.h"
#include "eidolon_inventory.h"
#include "eidolon_work.h"

#include <game/server/gamecontext.h>
#include <game/server/playerbot.h>
#include <game/server/core/components/accounts/profession.h>

namespace
{
	bool ReadProgress(const CPlayerItem* pItem, nlohmann::json& Data, int& Level, uint64_t& Experience, int& Points)
	{
		Data = pItem->GetStringData().empty() ? nlohmann::json::object() : nlohmann::json::parse(pItem->GetStringData(), nullptr, false);
		if(!Data.is_object())
			return false;
		try
		{
			Level = Data.value("level", 1);
			if(Data.contains("exp") && !Data.at("exp").is_number_unsigned())
				return false;
			Experience = Data.value("exp", uint64_t(0));
			Points = Data.value("up", 0);
			return Level >= 1 && Points >= 0;
		}
		catch(const nlohmann::json::exception&)
		{
			return false;
		}
	}
}

void CEidolonManager::OnPreInit()
{
	EidolonWork::Reset();
	EidolonCatalog::Load(Server());
	for(const auto& [ID, Item] : CItemDescription::Data())
	{
		if(Item.IsType(ItemType::EquipEidolon) && !Item.Eidolon())
			dbg_msg("eidolon", "Cannot summon item %d: check Data.eidolon and tw_bots_info", ID);
	}
	m_Events.Init(this, IEventListener::PlayerProfessionExperience);
	m_Events.Register();
}

void CEidolonManager::OnPlayerProfessionExperience(CPlayer* pPlayer, CProfession* pProfession, uint64_t& Experience)
{
	if(!pPlayer || !pPlayer->IsAuthed() || !pProfession || !pProfession->IsProfessionType(PROFESSION_TYPE_WAR) || !Experience)
		return;

	auto* pEidolon = pPlayer->GetEidolon();
	if(!pEidolon || !pEidolon->GetCharacter() || !pEidolon->GetCharacter()->IsAlive())
		return;

	auto* pItem = pPlayer->GetItem(pEidolon->m_EidolonItemID);
	if(!pItem->HasItem() || !pItem->IsEquipped())
		return;

	nlohmann::json Data;
	int Level, Points;
	uint64_t Current;
	if(!ReadProgress(pItem, Data, Level, Current, Points))
		return;

	uint64_t Remaining = Experience;
	const int OldLevel = Level;
	uint64_t Need = TuningStore::Experience(Level);
	while(Need && (Current >= Need || Remaining >= Need - Current))
	{
		if(Level == std::numeric_limits<int>::max())
			return;
		if(Current >= Need)
		{
			Current -= Need;
		}
		else
		{
			Remaining -= Need - Current;
			Current = 0;
		}
		Need = TuningStore::Experience(++Level);
		if(Points < std::numeric_limits<int>::max())
			++Points;
	}

	if(!Need)
		return;
	const uint64_t Room = Need - 1 - Current;
	Current += std::min(Remaining, Room);
	Data["level"] = Level;
	Data["exp"] = Current;
	Data["up"] = Points;

	if(pItem->SetStringData(Data.dump()) && Level > OldLevel)
		static_cast<CGS*>(Instance::GameServerPlayer(pPlayer->GetCID()))->Chat(pPlayer->GetCID(), "Your eidolon reached level {}!", Level);
}

namespace
{
	struct TaskInfo
	{
		const char* m_pName;
		ProfessionIdentifier m_Profession;
	};

	constexpr TaskInfo s_aTasks[] = {
		{"Harvesting", ProfessionIdentifier::Farmer},
		{"Mining", ProfessionIdentifier::Miner},
		{"Farming", ProfessionIdentifier::None},
		{"Fishing", ProfessionIdentifier::Fisherman},
	};

	const CProfession* WorkProfession(CPlayer* pPlayer, EEidolonTask Task)
	{
		if(Task == EEidolonTask::Farming)
		{
			const auto* pClass = pPlayer->Account()->GetActiveProfession();
			return pClass && pClass->IsProfessionType(PROFESSION_TYPE_WAR) ? pClass : nullptr;
		}
		return pPlayer->Account()->GetProfession(s_aTasks[static_cast<int>(Task)].m_Profession);
	}

	CPlayerItem* Equipped(CPlayer* pPlayer)
	{
		auto ID = pPlayer->GetEquippedSlotItemID(ItemType::EquipEidolon);
		auto* pItem = ID ? pPlayer->GetItem(*ID) : nullptr;
		return pItem && pItem->HasItem() && pItem->Info()->Eidolon() ? pItem : nullptr;
	}

	int LevelOf(CPlayerItem* pItem)
	{
		nlohmann::json Data;
		int Level, Points;
		uint64_t Experience;
		return pItem && ReadProgress(pItem, Data, Level, Experience, Points) ? Level : 0;
	}

	void ShowSite(int CID, int ItemID, int Index, const CEidolonSite& Site, const char* pJob)
	{
		const char* pWorld = Instance::Server()->GetWorldName(Site.m_World);
		VoteWrapper Node(CID, VWF_STYLE_SIMPLE | VWF_UNIQUE, "Lv. {} | {} ({})", Site.m_Level, Site.m_Name, pWorld);
		Node.Add("Requires Eidolon Lv. {} | {} Lv. {}", Site.m_Level, pJob, Site.m_ProfessionLevel);
		Node.Add("Possible loot").BeginDepth();
		for(int ID : Site.m_Drops)
			Node.Add("{}", CItemDescription::Data().at(ID).GetName());
		Node.EndDepth();
		Node.AddOption("EIDOLON_START", MakeAnyList(Index, ItemID), "Send Eidolon here");
	}

	void ShowSites(CPlayer* pPlayer, int Task)
	{
		if(Task < 0 || Task >= (int)std::size(s_aTasks))
			return;
		const int CID = pPlayer->GetCID();
		auto* pItem = Equipped(pPlayer);
		const int Level = LevelOf(pItem);
		const auto* pProfession = WorkProfession(pPlayer, static_cast<EEidolonTask>(Task));
		VoteWrapper Header(CID, VWF_STYLE_DOUBLE | VWF_SEPARATE, "{}", s_aTasks[Task].m_pName);
		if(!pItem)
			Header.Add("Equip an Eidolon to send it to work.");
		else if(EidolonWork::Current(CID))
			Header.Add("Recall your Eidolon to choose another job.");
		else if(pItem->GetDurability() <= 0)
			Header.Add("Repair your Eidolon before sending it to work.");
		else if(!pProfession)
			Header.Add("Choose a profession before sending your Eidolon to work.");
		else
		{
			const int JobLevel = pProfession->GetLevel();
			const char* pJob = GetProfessionName(pProfession->GetProfessionID());
			Header.Add("You | Eidolon Lv. {} | {} Lv. {}", Level, pJob, JobLevel);
			Header.Add("Level up your Eidolon and profession to unlock more sites.");
			const auto& Sites = EidolonCatalog::Sites();
			const CEidolonSite* pNext = nullptr;
			bool HasSites = false;
			for(int Index = 0; Index < (int)Sites.size(); ++Index)
			{
				const auto& Site = Sites[Index];
				if((int)Site.m_Task != Task)
					continue;
				if(!Site.Unlocked(Level, JobLevel))
				{
					if(!pNext)
						pNext = &Site;
					continue;
				}

				HasSites = true;
				ShowSite(CID, pItem->GetID(), Index, Site, pJob);
			}
			if(!HasSites)
				Header.Add("No work sites available.");
			if(pNext)
				Header.Add("Next | Eidolon Lv. {} | {} Lv. {}", pNext->m_Level, pJob, pNext->m_ProfessionLevel);
		}
	}
}

void CEidolonManager::OnTick()
{
	if(GS()->GetWorldID() != INITIALIZER_WORLD_ID)
		return;
	EidolonWork::Tick();
	EidolonInventory::Tick();
}

bool CEidolonManager::OnPlayerVoteCommand(CPlayer* pPlayer, const char* pCmd, const std::vector<std::any>& Extras, int, const char*)
{
	const std::string_view Cmd(pCmd);
	if(Cmd != "EIDOLON_START" && Cmd != "EIDOLON_RECALL" && Cmd != "EIDOLON_CLAIM" && Cmd != "EIDOLON_RELOAD_BAG")
		return false;
	const int CID = pPlayer->GetCID();
	auto* pItem = Equipped(pPlayer);
	if(Cmd == "EIDOLON_RECALL")
		EidolonWork::Recall(pPlayer);
	else if(pItem && !EidolonWork::Current(CID))
	{
		const EidolonInventory::Key Bag {pPlayer->Account()->GetID(), pItem->GetID()};
		const int Index = GetIfExists<int>(Extras, 0, -1);
		if(Cmd == "EIDOLON_RELOAD_BAG" && Index == pItem->GetID())
			EidolonInventory::Reload(Bag);
		else if(!EidolonInventory::Ready(Bag))
			GS()->Chat(CID, "Wait for the inventory to load.");
		else if(Cmd == "EIDOLON_CLAIM" && Index == pItem->GetID())
			EidolonInventory::Claim(pPlayer, Bag);
		else if(Cmd == "EIDOLON_START" && Index >= 0 && Index < (int)EidolonCatalog::Sites().size() &&
			GetIfExists<int>(Extras, 1, -1) == pItem->GetID())
		{
			const auto& Site = EidolonCatalog::Sites()[Index];
			const auto* pProfession = WorkProfession(pPlayer, Site.m_Task);
			if(pItem->GetDurability() > 0 && pPlayer->GetCharacter() && pProfession &&
				Site.Unlocked(LevelOf(pItem), pProfession->GetLevel()))
			{
				EidolonWork::Start(pPlayer, pItem->GetID(), Site);
				GS()->Chat(CID, "Eidolon preparing for work in {}.", Server()->GetWorldName(Site.m_World));
			}
		}
	}
	pPlayer->m_VotesData.UpdateVotes(MENU_EIDOLON);
	return true;
}

bool CEidolonManager::OnSendMenuVotes(CPlayer* pPlayer, int Menulist)
{
	const int ClientID = pPlayer->GetCID();

	if(Menulist == MENU_EIDOLON_WORK)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_EIDOLON);
		ShowSites(pPlayer, pPlayer->m_VotesData.GetExtraID().value_or(-1));
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	if(Menulist == MENU_EIDOLON)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_MAIN);

		auto* pEquipped = Equipped(pPlayer);
		const auto* pWork = EidolonWork::Current(ClientID);
		VoteWrapper VInfo(ClientID, VWF_SEPARATE_OPEN, "Eidolon information");
		if(pEquipped)
		{
			VInfo.Add("{} | Level {} | Durability {}%", pEquipped->Info()->Eidolon()->Bot()->m_aNameBot,
				LevelOf(pEquipped), pEquipped->GetDurability());
			if(pWork)
				VInfo.Add("{} | {}", pWork->m_Name, Server()->GetWorldName(pWork->m_World));
		}
		else
			VInfo.Add("Summon a companion from your collection below.");
		VInfo.Add("Players who kill a worker receive 20% of its inventory by mail.");

		VoteWrapper VJobs(ClientID, VWF_SEPARATE_OPEN, "Send to work");
		if(pWork)
			VJobs.AddOption("EIDOLON_RECALL", "Recall Eidolon");
		else
		{
			if(pEquipped && pEquipped->GetDurability() <= 0)
				VJobs.Add("Repair your Eidolon before sending it to work.");
			for(int i = 0; i < (int)std::size(s_aTasks); ++i)
				VJobs.AddMenu(MENU_EIDOLON_WORK, i, "{}", s_aTasks[i].m_pName);
		}

		if(pEquipped)
			EidolonInventory::Show(pPlayer, pEquipped->GetID(), !pWork);
		else
			VoteWrapper(ClientID, VWF_SEPARATE_OPEN, "Eidolon inventory").Add("No companion equipped.");

		std::vector<CPlayerItem*> Collection;
		int Owned = 0;
		for(const auto& [ID, Item] : CItemDescription::Data())
		{
			if(!Item.Eidolon())
				continue;
			auto* pItem = pPlayer->GetItem(ID);
			Owned += pItem->HasItem();
			Collection.push_back(pItem);
		}

		VoteWrapper VEidolon(ClientID, VWF_UNIQUE | VWF_STYLE_SIMPLE, "\u2727 My eidolons (own {} out of {}).", Owned, Collection.size());
		for(const auto* pItem : Collection)
		{
			const auto* pInfo = pItem->Info();
			const char* pUsed = pItem->IsEquipped() ? Instance::Localize(ClientID, "[summoned by you]") : "";
			VEidolon.AddMenu(MENU_EIDOLON_SELECT, pInfo->GetID(), "{} {} {}", pInfo->Eidolon()->Bot()->m_aNameBot, pItem->HasItem() ? "✔" : "", pUsed);
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	if(Menulist == MENU_EIDOLON_SELECT)
	{
		const auto EidolonID = pPlayer->m_VotesData.GetExtraID();
		pPlayer->m_VotesData.SetLastMenuID(MENU_EIDOLON);

		// check is selection valid
		if(!EidolonID.has_value())
		{
			VoteWrapper::AddBackpage(ClientID);
			return true;
		}

		// check valid eidolon info
		const auto It = CItemDescription::Data().find(*EidolonID);
		const auto* pEidolonInfo = It != CItemDescription::Data().end() ? It->second.Eidolon() : nullptr;
		if(!pEidolonInfo)
		{
			VoteWrapper::AddBackpage(ClientID);
			return true;
		}

		// description about eidolon
		const auto* pPlayerItem = pPlayer->GetItem(*EidolonID);
		VoteWrapper VDesc(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "Descriptions of eidolon ({})", pEidolonInfo->Bot()->m_aNameBot);
		for(const auto& Line : pEidolonInfo->m_Story)
		{
			VDesc.Add("{~}", Line.c_str());
		}

		VDesc.AddLine();

		if(pPlayerItem->Info()->HasAttributes())
		{
			VDesc.Add("{~}", pPlayerItem->GetStringAttributesInfo(pPlayer).c_str());
		}

		VDesc.AddLine();

		// summoning
		if(pPlayerItem->HasItem())
		{
			const char* pStateSummon = Instance::Localize(pPlayer->GetCID(), pPlayerItem->IsEquipped() ? "Call off the summoned" : "Summon");
			VoteWrapper(ClientID).AddOption("TOGGLE_EQUIP", *EidolonID, "{} {}", pStateSummon, pEidolonInfo->Bot()->m_aNameBot);
		}
		else
		{
			VoteWrapper(ClientID).Add("To summon it, you must first get it");
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	return false;
}
