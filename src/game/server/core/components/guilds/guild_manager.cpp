/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "guild_manager.h"

#include "guild_db.h"
#include <engine/server/links.h>

#include <teeother/tools/nlohmann_json.h>
#include <game/server/core/tools/db_async_context.h>
#include <game/server/gamecontext.h>
#include <generated/server_data.h>

#include <game/server/core/components/inventory/item_info_data.h>
#include <game/server/core/components/mails/mail_wrapper.h>

#include <components/houses/entities/house_door.h>

static constexpr float s_GuildChancePlanting = 0.025f;

// Two creations can read the same next id; each reads it again this many times
// before it gives up.
static constexpr int s_GuildCreateIdAttempts = 10;
// A timed-out insert can commit up to the 30s SQL timeout after cleanup starts.
// Seven missing-row checks cover that window before the ticket is returned.
static constexpr int s_GuildCleanupMissingRowChecks = 7;
static constexpr int s_MySqlDuplicateKeyError = 1062;
static std::unordered_set<int> gs_GuildHouseWorldsLoaded;
static bool gs_InitialGuildListLoaded = false;

// The rows a disband deletes, in order. The guild row goes before its bank
// operation rows, so no late bank change can record an operation after cleanup.
static constexpr std::array<GuildDeleteFn, 5> s_aGuildDisbandDeletes
{
	GuildDb::DeleteInvitesOfGuild, GuildDb::DeleteHistoryOfGuild,
	GuildDb::DeleteRanksOfGuild, GuildDb::DeleteGuild, GuildDb::DeleteBankOpsOfGuild,
};

void CGuildManager::LoadInitialGuilds()
{
	if(m_InitialGuildsLoading || m_InitialGuildsLoaded || Server()->Tick() < m_NextInitialGuildsTryTick)
		return;

	m_InitialGuildsLoading = true;
	m_InitialGuildsRequest = GuildDb::ReadGuilds();
	m_InitialGuildsRequest.Then([this, Lifetime = m_pLifetime](Db::CResultSet&& Guilds)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;
		m_InitialGuildsLoading = false;
		if(!Guilds.Ok())
		{
			m_NextInitialGuildsTryTick = Server()->Tick() + Server()->TickSpeed();
			dbg_msg("guild", "failed to read initial guild list; will retry asynchronously");
			return;
		}

		m_InitialGuildsLoaded = true;
		gs_InitialGuildListLoaded = true;
		while(Guilds.Next())
		{
			const GuildIdentifier ID = Guilds.GetInt("ID");
			auto* pGuild = FindGuildByID(ID);
			if(pGuild && !pGuild->LoadFailed())
				continue;
			if(!pGuild)
				pGuild = CGuild::CreateElement(ID);

			QueueGuildLoad(ID);
			pGuild->InitFromRowAsync(Guilds, [this, ID](bool Success) { if(Success) CompletePendingGuildLoad(ID, false); });
		}
	});
}

void CGuildManager::OnPreInit()
{
	if(!GuildDb::InitSchema())
		dbg_msg("guild", "guild bank operation table is not ready; bank changes will retry");
	LoadInitialGuilds();
}

void CGuildManager::OnInitLink(const std::string& Type, int64_t OwnerID, int64_t TargetID, const std::string& MetaJson)
{
	if(Type != "guild_house")
		return;

	m_LoadedHouseLinks.insert(TargetID);
	m_vPendingGuildHouseLinks.push_back({OwnerID, TargetID, MetaJson});
}

void CGuildManager::LoadGuildHouses(int WorldID)
{
	if(m_HousesLoading || m_HousesLoaded || Server()->Tick() < m_NextHouseLoadTryTick)
		return;

	m_HouseLoadWorldID = WorldID;
	m_HousesLoading = true;
	m_HouseLoadRequest = GuildDb::ReadHouses(WorldID);
	m_HouseLoadRequest.Then([this, WorldID, Lifetime = m_pLifetime](Db::CResultSet&& Houses)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;
		m_HousesLoading = false;
		if(!Houses.Ok())
		{
			m_NextHouseLoadTryTick = Server()->Tick() + Server()->TickSpeed();
			dbg_msg("guild", "failed to read guild houses for world %d; will retry asynchronously", WorldID);
			return;
		}

		while(Houses.Next())
		{
			const GuildHouseIdentifier ID = Houses.GetInt("ID");
			if(GetHouseByID(ID))
				continue;
			const time_t RentEnd = Houses.GetInt64("RentDays");
			const int InitialFee = Houses.GetInt("InitialFee");
			std::string JsonDoors = Houses.GetString("Doors");
			std::string JsonFarmzones = Houses.GetString("Farmzones");
			std::string JsonProperties = Houses.GetString("Properties");
			vec2 KickPos = {};
			mystd::json::parse(Houses.GetString("KickPos"), [&KickPos](nlohmann::json& Json)
			{
				KickPos = Json.get<vec2>();
			});

			auto* pHouse = CGuildHouse::CreateElement(ID);
			pHouse->Init(RentEnd, InitialFee, WorldID, std::move(JsonDoors), std::move(JsonFarmzones), std::move(JsonProperties), KickPos);
		}

		m_HousesLoaded = true;
		gs_GuildHouseWorldsLoaded.insert(WorldID);
		UpdatePendingGuildHouseLinks();
	});
}

void CGuildManager::UpdatePendingGuildHouseLinks()
{
	if(!m_LinksLoaded || !gs_InitialGuildListLoaded || gs_GuildHouseWorldsLoaded.size() < (size_t)Instance::Server()->GetWorldsSize())
		return;

	for(auto It = m_vPendingGuildHouseLinks.begin(); It != m_vPendingGuildHouseLinks.end();)
	{
		auto* pHouse = GetHouseByID(It->m_HouseID);
		if(!pHouse)
		{
			It = m_vPendingGuildHouseLinks.erase(It);
			continue;
		}

		CGuild* pGuild = nullptr;
		if(It->m_OwnerID > 0)
		{
			pGuild = FindGuildByID(It->m_OwnerID);
			if(!pGuild || !pGuild->IsReady())
			{
				++It;
				continue;
			}
		}

		const auto Meta = nlohmann::json::parse(It->m_MetaJson, nullptr, false);
		if(Meta.is_object())
		{
			if(const auto RentEnd = Meta.find("rent_end"); RentEnd != Meta.end() && RentEnd->is_number_integer())
				pHouse->SetRentEndTimestamp(RentEnd->get<int64_t>());
			if(const auto FarmItems = Meta.find("farm_items"); FarmItems != Meta.end())
				pHouse->GetFarmzonesManager()->LoadItems(FarmItems->dump());
		}

		if(It->m_OwnerID > 0)
		{
			if(pGuild->HasHouse() || (pHouse->IsPurchased() && pHouse->GetGuild() != pGuild))
			{
				It = m_vPendingGuildHouseLinks.erase(It);
				continue;
			}
			pHouse->UpdateGuild(pGuild);
			for(auto& [Number, pDoor] : pHouse->GetDoorManager()->GetContainer())
				pDoor->Close();
		}
		It = m_vPendingGuildHouseLinks.erase(It);
	}
	m_LinksFinalized = true;
	EnsureGuildHouseLinks();
}

void CGuildManager::EnsureGuildHouseLinks()
{
	if(!m_LinksFinalized)
		return;

	for(const auto* pHouse : CGuildHouse::Data())
	{
		if(m_LoadedHouseLinks.contains(pHouse->GetID()))
			continue;

		nlohmann::json MetaJson = {
			{"rent_end", pHouse->GetRentEndTimestamp()},
			{"farm_items", nlohmann::json::parse(pHouse->GetFarmzonesManager()->GetItemsJson())}
		};
		m_LoadedHouseLinks.insert(pHouse->GetID());
		Links::Add("guild_house", 0, pHouse->GetID(), MetaJson.dump()).Then(
			[HouseID = pHouse->GetID()](Db::CResultSet&& Result)
			{
				if(!Result.Ok())
					dbg_msg("guild", "failed to create local link for house %d", HouseID);
			});
	}
}

void CGuildManager::OnInitWorld(int WorldID)
{
	LoadGuildHouses(WorldID);
}

void CGuildManager::OnLinksLoaded()
{
	m_LinksLoaded = true;
	UpdatePendingGuildHouseLinks();
}

void CGuildManager::OnTick()
{
	if(GS()->GetWorldID() == INITIALIZER_WORLD_ID)
		LoadInitialGuilds();
	LoadGuildHouses(GS()->GetWorldID());
	UpdatePendingGuildLoads();
	UpdatePendingGuildDisbands();
	UpdatePendingGuildCleanups();
	UpdatePendingGuildHouseLinks();
	for(auto* pGuild : CGuild::Data())
		pGuild->TickBackgroundLoads();
	for(auto* pHouse : CGuildHouse::Data())
		pHouse->GetDecorationManager()->Update();

	// update guilds only from main world its will call on guilds world
	if(GS()->GetWorldID() == INITIALIZER_WORLD_ID)
	{
		// update guild houses rent expiration each 15 minutes
		if(Server()->Tick() % (Server()->TickSpeed() * 900) == 0)
		{
			for(auto& pGuild : CGuild::Data())
			{
				if(!pGuild->IsReady())
					continue;
				if(pGuild->HasHouse() && pGuild->GetHouse()->IsRentExpired())
				{
					pGuild->SellHouse();
					GS()->ChatGuild(pGuild->GetID(), "Your guild house rent has expired, has been sold.");
					pGuild->GetLogger()->Add(LOGFLAG_HOUSE_MAIN_CHANGES, "House rent has expired, has been sold.");
					GS()->UpdateVotesIfForAll(MENU_GUILD);
				}
			}
		}

		// update guild houses text
		if(Server()->Tick() % g_Config.m_SvUpdateEntityTextNames == 0)
		{
			for(const auto& p : CGuildHouse::Data())
				p->UpdateText(g_Config.m_SvUpdateEntityTextNames);
		}
	}
}

void CGuildManager::QueueGuildLoad(GuildIdentifier ID, bool ForceReload, bool Announce)
{
	// Keep one pending entry per guild; repeated updates coalesce, while an
	// update can upgrade an already queued create/read into a refresh.
	for(auto& Pending : m_vPendingGuildLoads)
	{
		if(Pending.m_ID != ID)
			continue;
		Pending.m_ForceReload |= ForceReload;
		if(ForceReload)
			++Pending.m_UpdateGeneration;
		Pending.m_Announce |= Announce;
		return;
	}

	SPendingGuildLoad Pending;
	Pending.m_ID = ID;
	Pending.m_ForceReload = ForceReload;
	Pending.m_Announce = Announce;
	Pending.m_UpdateGeneration = ForceReload ? 1u : 0u;
	m_vPendingGuildLoads.push_back(Pending);
}

void CGuildManager::CompletePendingGuildLoad(GuildIdentifier ID, bool ClearForceReload, uint64_t UpdateGeneration)
{
	auto Entry = std::find_if(m_vPendingGuildLoads.begin(), m_vPendingGuildLoads.end(), [ID](const SPendingGuildLoad& Pending) { return Pending.m_ID == ID; });
	if(Entry == m_vPendingGuildLoads.end())
		return;

	Entry->m_Loading = false;
	// A good read starts the fast retry budget again.
	Entry->m_Retry.Start(Server()->Tick());
	if(ClearForceReload && Entry->m_UpdateGeneration == UpdateGeneration)
		Entry->m_ForceReload = false;
	const bool Announce = Entry->m_Announce;
	Entry->m_Announce = false;

	if(Announce)
	{
		if(auto* pGuild = FindGuildByID(ID))
			GS()->Chat(-1, "New guilds '{~}' have been created!", pGuild->GetName());
	}
	RefreshOnlineGuildMembership();
}

void CGuildManager::UpdatePendingGuildLoads()
{
	const int64_t Tick = Server()->Tick();
	for(auto It = m_vPendingGuildLoads.begin(); It != m_vPendingGuildLoads.end();)
	{
		const GuildIdentifier GuildID = It->m_ID;
		bool DetachAccounts = false;
		uint64_t BankVersion = 0;

		// A ready guild needs no load unless a sync update explicitly requests a
		// refresh. An in-progress initialization is left alone until it finishes.
		if(auto* pGuild = FindGuildByID(GuildID))
		{
			if(pGuild->IsReady() && !It->m_ForceReload)
			{
				It = m_vPendingGuildLoads.erase(It);
				continue;
			}
			if(!pGuild->IsReady() && !pGuild->LoadFailed())
			{
				++It;
				continue;
			}

			// A local member save must land before a refresh reads the row, or
			// the delayed save could overwrite the newer row after the read.
			if(pGuild->IsReady() && pGuild->GetMembers()->IsSavePending())
			{
				++It;
				continue;
			}
			if(pGuild->GetBankManager())
				BankVersion = pGuild->GetBankManager()->GetStateVersion();

			// A failed initialization reaches this point only on a retry. Keep the
			// guild object so house links stay attached, and detach accounts before
			// its member objects are replaced.
			DetachAccounts = pGuild->LoadFailed() && !pGuild->IsReady();
		}

		if(It->m_Loading || !It->m_Retry.Due(Tick))
		{
			++It;
			continue;
		}

		// Never erase a guild object because a read failed. Fast tries catch a row
		// that is still committing; after that the read keeps trying slowly.
		if(DetachAccounts)
			RefreshOnlineGuildMembership();

		const uint64_t UpdateGeneration = It->m_UpdateGeneration;
		It->m_Loading = true;
		It->m_Retry.Fail(Tick, Server()->TickSpeed());
		if(It->m_Retry.ShouldLog())
			dbg_msg("guild", "guild %d of a sync event is still not readable; will retry asynchronously", GuildID);

		It->m_Request = GuildDb::ReadGuild(GuildID);
		It->m_Request.Then([this, GuildID, UpdateGeneration, BankVersion, Lifetime = m_pLifetime](Db::CResultSet&& Result)
			{
				if(!SGuildAsyncLifetime::Alive(Lifetime))
					return;
				auto Pending = std::find_if(m_vPendingGuildLoads.begin(), m_vPendingGuildLoads.end(), [GuildID](const SPendingGuildLoad& Entry) { return Entry.m_ID == GuildID; });
				if(Pending == m_vPendingGuildLoads.end())
					return; // canceled, for example by a disband event
				if(!Result.Ok() || !Result.HasRows())
				{
					if(Pending != m_vPendingGuildLoads.end())
						Pending->m_Loading = false;
					return;
				}

				if(auto* pGuild = FindGuildByID(GuildID))
				{
					if(pGuild->LoadFailed())
					{
						pGuild->InitFromRowAsync(Result, [this, GuildID, UpdateGeneration, Lifetime = m_pLifetime](bool Success)
						{
							if(!SGuildAsyncLifetime::Alive(Lifetime))
								return;
							if(Success)
							{
								CompletePendingGuildLoad(GuildID, true, UpdateGeneration);
								return;
							}
							const auto Entry = std::find_if(m_vPendingGuildLoads.begin(), m_vPendingGuildLoads.end(), [GuildID](const SPendingGuildLoad& Load) { return Load.m_ID == GuildID; });
							if(Entry != m_vPendingGuildLoads.end())
								Entry->m_Loading = false;
						});
						return;
					}

					if(pGuild->GetBankManager() && pGuild->GetBankManager()->GetStateVersion() != BankVersion)
					{
						Pending->m_Loading = false;
						return;
					}
					pGuild->ReloadFromRowAsync(Result, [this, GuildID, UpdateGeneration, Lifetime = m_pLifetime](bool Success)
					{
						if(!SGuildAsyncLifetime::Alive(Lifetime))
							return;
						if(Success)
							CompletePendingGuildLoad(GuildID, true, UpdateGeneration);
						else
						{
							const auto Entry = std::find_if(m_vPendingGuildLoads.begin(), m_vPendingGuildLoads.end(), [GuildID](const SPendingGuildLoad& Load) { return Load.m_ID == GuildID; });
							if(Entry != m_vPendingGuildLoads.end())
								Entry->m_Loading = false;
						}
					});
					return;
				}

				if(Pending != m_vPendingGuildLoads.end())
					Pending->m_Loading = false;
				auto* pGuild = CGuild::CreateElement(GuildID);
				pGuild->InitFromRowAsync(Result, [this, GuildID, UpdateGeneration, Lifetime = m_pLifetime](bool Success)
				{
					if(!SGuildAsyncLifetime::Alive(Lifetime))
						return;
					if(Success)
					{
						CompletePendingGuildLoad(GuildID, true, UpdateGeneration);
						return;
					}
					const auto Entry = std::find_if(m_vPendingGuildLoads.begin(), m_vPendingGuildLoads.end(), [GuildID](const SPendingGuildLoad& Load) { return Load.m_ID == GuildID; });
					if(Entry != m_vPendingGuildLoads.end())
						Entry->m_Loading = false;
				});
			});

		++It;
	}
}

void CGuildManager::OnCharacterTile(CCharacter* pChr)
{
	auto* pPlayer = pChr->GetPlayer();
	const auto ClientID = pPlayer->GetCID();

	HANDLE_TILE_MOTD_MENU(pPlayer, pChr, TILE_GUILD_HOUSE, MOTD_MENU_GUILD_HOUSE_DETAIL)

	if(pChr->GetTiles()->IsActive(TILE_GUILD_CHAIR))
	{
		if(auto* pGuildHouse = GetHouseByPos(pChr->GetPos()))
		{
			if(pGuildHouse->GetGuild())
			{
				const auto ChairLevel = pGuildHouse->GetGuild()->GetUpgrades().getRef<int>((int)GuildUpgrade::ChairLevel);
				pPlayer->Account()->HandleChair(ChairLevel);
			}
		}
	}
}

bool CGuildManager::OnPlayerVoteCommand(CPlayer* pPlayer, const char* pCmd, const std::vector<std::any> &Extras, int ReasonNumber, const char* pReason)
{
	const int ClientID = pPlayer->GetCID();

	// teleport to house
	if(PPSTR(pCmd, "GUILD_HOUSE_TELEPORT") == 0)
	{
		// check guild valid
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild)
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check guild house valid
		auto* pHouse = pGuild->GetHouse();
		if(!pHouse)
		{
			GS()->Chat(ClientID, "Your guild does not have a house.");
			return true;
		}

		// Check if the player is in a different world than pAether
		if(!GS()->IsPlayerInWorld(ClientID, pHouse->GetWorldID()))
		{
			pPlayer->ChangeWorld(pHouse->GetWorldID(), pHouse->GetPos());
			return true;
		}

		// Change the player's position to pAether's position
		pPlayer->GetCharacter()->ChangePosition(pHouse->GetPos());
		pPlayer->m_VotesData.UpdateCurrentVotes();
		return true;
	}

	// kick player from guild house
	if(PPSTR(pCmd, "GUILD_HOUSE_KICK") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_VISITORS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check house valid
		auto* pHouse = pGuild->GetHouse();
		if(!pHouse)
		{
			GS()->Chat(ClientID, "Your guild does not have a house.");
			return true;
		}

		// get target player
		const int TargetClientID = GetIfExists<int>(Extras, 0, NOPE);
		auto* pHouseGS = (CGS*)Instance::GameServer(pHouse->GetWorldID());
		CPlayer* pTarget = pHouseGS->GetPlayer(TargetClientID, true, true);
		if(!pTarget)
		{
			GS()->Chat(ClientID, "Player is not available.");
			return true;
		}

		// check target is actually inside the house zone
		const auto switchNumber = pHouseGS->Collision()->GetSwitchTileNumberAtTileIndex(
			pTarget->GetCharacter()->GetPos(), TILE_SW_HOUSE_ZONE);
		if(!switchNumber || *switchNumber != pHouse->GetID())
		{
			GS()->Chat(ClientID, "This player is not inside the house.");
			return true;
		}

		// teleport target to house info position
		const vec2 KickPos = pHouse->GetKickPos();
		pTarget->GetCharacter()->ChangePosition(KickPos.x != 0 || KickPos.y != 0 ? KickPos : pHouse->GetPos());

		GS()->Chat(ClientID, "Player has been kicked from the house.");
		GS()->Chat(TargetClientID, "You have been kicked from the guild house.");
		pPlayer->m_VotesData.UpdateCurrentVotes();
		return true;
	}

	// start house decoration edit
	if(PPSTR(pCmd, "GUILD_HOUSE_DECORATION") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_DECORATIONS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check house valid
		auto* pHouse = pGuild->GetHouse();
		if(!pHouse)
		{
			GS()->Chat(ClientID, "Your guild does not have a house.");
			return true;
		}

		// result
		const bool Result = pHouse->GetDecorationManager()->StartDrawing(pPlayer);
		if(Result)
			GS()->Chat(ClientID, "You can now draw decorations.");
		else
			GS()->Chat(ClientID, "You can't draw decorations.");
		return true;
	}

	// set leader
	if(PPSTR(pCmd, "GUILD_SET_LEADER") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

        const int LeaderID = GetIfExists<int>(Extras, 0, NOPE);

		// result
		switch(pGuild->SetLeader(LeaderID))
		{
			default: GS()->Chat(ClientID, "Unforeseen error."); break;
			case GuildResult::SET_LEADER_NON_GUILD_PLAYER: GS()->Chat(ClientID, "The player is not a member of your guild"); break;
			case GuildResult::SET_LEADER_PLAYER_ALREADY_LEADER: GS()->Chat(ClientID, "The player is already a leader"); break;
			case GuildResult::SUCCESSFUL:
				GS()->UpdateVotesIfForAll(MENU_GUILD_MEMBERSHIP);
				pPlayer->m_VotesData.UpdateCurrentVotes();
			break;
		}
		return true;
	}

	// change member rank
	if(PPSTR(pCmd, "GUILD_CHANGE_MEMBER_RANK") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// initialize variables
        const int& MemberUID = GetIfExists<int>(Extras, 0, NOPE);
        const GuildRankIdentifier RankID = GetIfExists<int>(Extras, 1, NOPE);
		auto pMember = pGuild->GetMembers()->Get(MemberUID);

		// check member valid and result from setrank
		if(!pMember || !pMember->SetRank(RankID))
		{
			GS()->Chat(ClientID, "Set a player's rank failed, try again later");
			return true;
		}

		// succesful
		GS()->UpdateVotesIfForAll(MENU_GUILD_MEMBERSHIP);
		pPlayer->m_VotesData.UpdateCurrentVotes();
		return true;
	}

	// disband
	if(PPSTR(pCmd, "GUILD_DISBAND") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// prevent accidental pressing
		if(ReasonNumber != 55428)
		{
			GS()->Chat(ClientID, "Random Touch Security Code has not been entered correctly.");
			return true;
		}

		// disband guild
		Disband(pPlayer->Account()->GetGuild()->GetID());
		return true;
	}

	// kick member
	if(PPSTR(pCmd, "GUILD_KICK_MEMBER") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_KICK_MEMBERS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

        const int AccountID = GetIfExists<int>(Extras, 0, NOPE);

		// check exclude oneself
		if(pPlayer->Account()->GetID() == AccountID)
		{
			GS()->Chat(ClientID, "You can't kick yourself");
			return true;
		}

		// result
		switch(pPlayer->Account()->GetGuild()->GetMembers()->Kick(AccountID))
		{
			default: GS()->Chat(ClientID, "Unforeseen error."); break;
			case GuildResult::MEMBER_KICK_IS_OWNER: GS()->Chat(ClientID, "You can't kick a leader"); break;
			case GuildResult::MEMBER_KICK_DOES_NOT_EXIST: GS()->Chat(ClientID, "The player is no longer on the guild membership lists"); break;
			case GuildResult::MEMBER_SUCCESSFUL:
				GS()->UpdateVotesIfForAll(MENU_GUILD_MEMBERSHIP);
				pPlayer->m_VotesData.UpdateVotes(MENU_GUILD_MEMBERSHIP);
			break;
		}
		return true;
	}

	// deposit gold
	if(PPSTR(pCmd, "GUILD_DEPOSIT_GOLD") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild)
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// minimal 100
		if(ReasonNumber < 100)
		{
			GS()->Chat(ClientID, "Minimum is 100 gold.");
			return true;
		}

		// check member valid
		auto pMember = pPlayer->Account()->GetGuildMember();
		if(!pMember)
		{
			GS()->Chat(ClientID, "Unforeseen error");
			return true;
		}

		// deposit gold
		if(pMember->DepositInBank(ReasonNumber))
			pPlayer->m_VotesData.UpdateVotesIf(MENU_GUILD);
		return true;
	}

	if(PPSTR(pCmd, "GUILD_WITHDRAW_GOLD") == 0)
	{
		auto* pGuild = pPlayer->Account()->GetGuild();
		auto* pMember = pPlayer->Account()->GetGuildMember();
		if(!pGuild || !pMember || !pMember->CheckAccess(RANKFLAG_RIGHT_WITHDRAW_GOLD))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		if(ReasonNumber < 100)
		{
			GS()->Chat(ClientID, "Minimum is 100 gold.");
			return true;
		}

		if(!pMember->WithdrawFromBank(ReasonNumber))
		{
			GS()->Chat(ClientID, "Not enough gold.");
			return true;
		}

		pPlayer->m_VotesData.UpdateVotesIf(MENU_GUILD);
		return true;
	}

	// extend rent
	if(PPSTR(pCmd, "GUILD_HOUSE_EXTEND_RENT") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_RENT))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check valid house
		auto* pHouse = pGuild->GetHouse();
		if(!pHouse)
		{
			GS()->Chat(ClientID, "Your guild does not have a house.");
			return true;
		}

		// check maximal rent days
		if(pHouse->GetRentDays() >= MAX_HOUSE_RENT_DAYS)
		{
			GS()->Chat(ClientID, "You can not extend the rent anymore then {# (day|days)}.", (int)MAX_HOUSE_RENT_DAYS);
			return true;
		}

		// check minimal
		ReasonNumber = clamp(ReasonNumber, 0, MAX_HOUSE_RENT_DAYS - pHouse->GetRentDays());
		if(!ReasonNumber)
		{
			GS()->Chat(ClientID, "Minimum is 1 day. Maximum {# total (day|days)}.", (int)MAX_HOUSE_RENT_DAYS);
			return true;
		}

		// extend
		if(pHouse->ExtendRentDays(ReasonNumber))
		{
			GS()->ChatGuild(pGuild->GetID(), "Your house was extended by {# total (day|days)}.", ReasonNumber);
			pGuild->GetLogger()->Add(LOGFLAG_HOUSE_MAIN_CHANGES, "House extended by %d days.", ReasonNumber);
			pPlayer->m_VotesData.UpdateCurrentVotes();
			return true;
		}

		// failed
		GS()->Chat(ClientID, "Not enough gold.");
		return true;
	}

	// create new rank
	if(PPSTR(pCmd, "GUILD_RANK_CREATE") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check valid text from reason
		if(PPSTR(pReason, "NULL") == 0)
		{
			GS()->Chat(ClientID, "Please use a different name.");
			return true;
		}

		// the rank is written in the answer and the result is reported there
		pGuild->GetRanks()->Add(pReason, ClientID);
		return true;
	}

	// rename rank
	if(PPSTR(pCmd, "GUILD_RANK_RENAME") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check valid text from reason
		if(PPSTR(pReason, "NULL") == 0)
		{
			GS()->Chat(ClientID, "Please use a different name.");
			return true;
		}

        const int GuildRankID = GetIfExists<int>(Extras, 0, NOPE);

		// check rank valid
		auto pRank = pGuild->GetRanks()->Get(GuildRankID);
		if(!pRank)
		{
			GS()->Chat(ClientID, "Unforeseen error.");
			pPlayer->m_VotesData.UpdateCurrentVotes();
			return true;
		}

		// result
		switch(pRank->Rename(pReason))
		{
			default: GS()->Chat(ClientID, "Unforeseen error."); break;
			case GuildResult::RANK_RENAME_ALREADY_NAME_EXISTS: GS()->Chat(ClientID, "The name is already in use by another rank"); break;
			case GuildResult::RANK_WRONG_NUMBER_OF_CHAR_IN_NAME: GS()->Chat(ClientID, "Minimum number of 'characters 2, maximum 16'."); break;
			case GuildResult::RANK_SUCCESSFUL:
				GS()->UpdateVotesIfForAll(MENU_GUILD_RANK_SELECT);
				GS()->UpdateVotesIfForAll(MENU_GUILD_SETTINGS);
			break;
		}
		return true;
	}

	// remove rank
	if(PPSTR(pCmd, "GUILD_RANK_REMOVE") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

        const int GuildRankID = GetIfExists<int>(Extras, 0, NOPE);

		// check rank valid
		auto pRank = pGuild->GetRanks()->Get(GuildRankID);
		if(!pRank)
		{
			GS()->Chat(ClientID, "Unforeseen error.");
			pPlayer->m_VotesData.UpdateCurrentVotes();
			return true;
		}

		// result
		switch(pGuild->GetRanks()->Remove(pRank->GetName()))
		{
			default: GS()->Chat(ClientID, "Unforeseen error."); break;
			case GuildResult::RANK_REMOVE_IS_DEFAULT: GS()->Chat(ClientID, "You can't remove default rank"); break;
			case GuildResult::RANK_REMOVE_DOES_NOT_EXIST: GS()->Chat(ClientID, "There is no such rank"); break;
			case GuildResult::RANK_SUCCESSFUL:
				pPlayer->m_VotesData.UpdateVotes(MENU_GUILD_SETTINGS);
				GS()->UpdateVotesIfForAll(MENU_GUILD_RANK_SELECT);
				GS()->UpdateVotesIfForAll(MENU_GUILD_SETTINGS);
			break;
		}
		return true;
	}

	if(PPSTR(pCmd, "GUILD_RANK_TOGGLE_RIGHT") == 0)
	{
		auto* pGuild = pPlayer->Account()->GetGuild();
		auto* pSelfMember = pPlayer->Account()->GetGuildMember();
		if(!pGuild || !pSelfMember || !pSelfMember->IsLeader())
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		const int RankID = GetIfExists<int>(Extras, 0, NOPE);
		auto* pRank = pGuild->GetRanks()->Get(RankID);
		if(!pRank)
		{
			GS()->Chat(ClientID, "Unforeseen error.");
			pPlayer->m_VotesData.UpdateCurrentVotes();
			return true;
		}

		pRank->ToggleRight(GetIfExists<int64_t>(Extras, 1, 0));
		GS()->UpdateVotesIfForAll(MENU_GUILD_RANK_SELECT);
		GS()->UpdateVotesIfForAll(MENU_GUILD_SETTINGS);
		return true;
	}

	// request accept
	if(PPSTR(pCmd, "GUILD_REQUESTS_ACCEPT") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_ACCEPT_DENY_MEMBERS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

        const int UserID = GetIfExists<int>(Extras, 0, NOPE);

		// result
		switch(pGuild->GetMembers()->GetRequests()->Accept(UserID, pPlayer->Account()->GetGuildMember()))
		{
			default: GS()->Chat(ClientID, "Unforeseen error."); break;
			case GuildResult::MEMBER_JOIN_ALREADY_IN_GUILD: GS()->Chat(ClientID, "The player is already in a guild"); break;
			case GuildResult::MEMBER_NO_AVAILABLE_SLOTS: GS()->Chat(ClientID, "No guild slots available."); break;
			case GuildResult::MEMBER_SUCCESSFUL:
				GS()->UpdateVotesIfForAll(MENU_GUILD_MEMBERSHIP);
			break;
		}
		return true;
	}

	// request deny
	if(PPSTR(pCmd, "GUILD_REQUESTS_DENY") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_ACCEPT_DENY_MEMBERS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

        const int UserID = GetIfExists<int>(Extras, 0, NOPE);

		// deny the request
		pGuild->GetMembers()->GetRequests()->Deny(UserID, pPlayer->Account()->GetGuildMember());
		GS()->UpdateVotesIfForAll(MENU_GUILD_MEMBERSHIP);
		return true;
	}

	// field search guilds
	if(PPSTR(pCmd, "GUILD_FINDER_SEARCH_FIELD") == 0)
	{
		// check text valid
		if(PPSTR(pReason, "NULL") == 0)
		{
			GS()->Chat(ClientID, "Please use a different name.");
			return true;
		}

		// update search buffer and reset votes
		str_copy(pPlayer->GetSharedData().m_aGuildSearchBuf, pReason, sizeof(pPlayer->GetSharedData().m_aGuildSearchBuf));
		pPlayer->m_VotesData.UpdateVotes(MENU_GUILD_FINDER);
		return true;
	}

	// send request
	if(PPSTR(pCmd, "GUILD_SEND_REQUEST") == 0)
	{
		// check guild if have
		if(pPlayer->Account()->HasGuild())
		{
			GS()->Chat(ClientID, "You're already in a guild.");
			return true;
		}

        // initialize variables
        const GuildIdentifier& GuildID = GetIfExists<int>(Extras, 0, NOPE);
        const int AccountID = GetIfExists<int>(Extras, 1, NOPE);

		// check guild valid
		auto* pGuild = GetGuildByID(GuildID);
		if(!pGuild)
		{
			GS()->Chat(ClientID, "Unforeseen error.");
			pPlayer->m_VotesData.UpdateCurrentVotes();
			return true;
		}

		// result
		switch(pGuild->GetMembers()->GetRequests()->Request(AccountID))
		{
			default: GS()->Chat(ClientID, "Unforeseen error."); break;
			case GuildResult::MEMBER_REQUEST_ALREADY_SEND: GS()->Chat(ClientID, "You have already sent a request to this guild."); break;
			case GuildResult::MEMBER_NO_AVAILABLE_SLOTS: GS()->Chat(ClientID, "No guild slots available."); break;
			case GuildResult::MEMBER_SUCCESSFUL: GS()->Chat(ClientID, "You sent a request to join the '{~}' guild.", pGuild->GetName()); break;
		}
		return true;
	}

	// remove plant
	if(PPSTR(pCmd, "GUILD_HOUSE_FARM_ZONE_REMOVE_PLANT") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_FARMS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check house valid
		auto* pHouse = pGuild->GetHouse();
		if(!pHouse)
		{
			GS()->Chat(ClientID, "Your guild does not have a house.");
			return true;
		}

		// initialize variables
		const int& FarmzoneID = GetIfExists<int>(Extras, 0, NOPE);
		const ItemIdentifier& ItemID = GetIfExists<int>(Extras, 1, NOPE);

		// check farmzone valid
		auto* pManager = pHouse->GetFarmzonesManager();
		auto pFarmzone = pManager->GetFarmzoneByID(FarmzoneID);
		if(!pFarmzone)
		{
			GS()->Chat(ClientID, "Farm zone not found.");
			return true;
		}

		// check is same planted item with current
		if(pFarmzone->RemoveItemFromNode(ItemID))
		{
			auto* pItemInfo = GS()->GetItemInfo(ItemID);
			GS()->Chat(ClientID, "You have successfully removed the '{}' from '{}'.", pItemInfo->GetName(), pFarmzone->GetName());
			pManager->Save();
		}

		pPlayer->m_VotesData.UpdateVotesIf(MENU_GUILD_HOUSE_FARMZONE_SELECT);
		return true;
	}

	// try plant to house
	if(PPSTR(pCmd, "GUILD_HOUSE_FARM_ZONE_TRY_PLANT") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_FARMS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check house valid
		auto* pHouse = pGuild->GetHouse();
		if(!pHouse)
		{
			GS()->Chat(ClientID, "Your guild does not have a house.");
			return true;
		}

		// initialize variables
		const int& Useds = maximum(1, ReasonNumber);
		const int& FarmzoneID = GetIfExists<int>(Extras, 0, NOPE);
		const ItemIdentifier& ItemID = GetIfExists<int>(Extras, 1, NOPE);

		// check farmzone valid
		auto* pManager = pHouse->GetFarmzonesManager();
		auto* pFarmzone = pManager->GetFarmzoneByID(FarmzoneID);
		if(!pFarmzone)
		{
			GS()->Chat(ClientID, "Farm zone not found.");
			return true;
		}

		// check is same planted item with current
		if(pFarmzone->GetNode().m_vItems.hasElement(ItemID))
		{
			GS()->Chat(ClientID, "This item has already been planted on this farm.");
			return true;
		}

		// check spend currency (planting item)
		if(pPlayer->Account()->SpendCurrency(Useds, ItemID))
		{
			// Check if the chance result is successful
			bool Success = false;
			Chance result(s_GuildChancePlanting);
			for(int i = 0; i < Useds && !Success; i++)
			{
				Success = result() || Success;
				result.Update();
			}

			// result
			if(Success)
			{
				// update
				GS()->Chat(ClientID, "You have successfully plant to farm zone.");
				pFarmzone->AddItemToNode(ItemID);
				pManager->Save();
			}
			else
			{
				GS()->Chat(ClientID, "You failed plant to farm zone.");
			}
			pPlayer->m_VotesData.UpdateVotesIf(MENU_GUILD_HOUSE_FARMZONE_SELECT);
		}

		return true;
	}

	// house door
	if(PPSTR(pCmd, "GUILD_HOUSE_DOOR") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_DOORS))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// check house valid
		auto* pHouse = pGuild->GetHouse();
		if(!pHouse)
		{
			GS()->Chat(ClientID, "Your guild does not have a house.");
			return true;
		}

		// reverse door house
		int UniqueDoorID = GetIfExists<int>(Extras, 0, NOPE);
		pHouse->GetDoorManager()->Reverse(UniqueDoorID);
		GS()->UpdateVotesIfForAll(MENU_GUILD_HOUSE_DOOR_LIST);
		return true;
	}

	// house sell
	if(PPSTR(pCmd, "GUILD_HOUSE_SELL") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_SELL))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// prevent accidental pressing
		if(ReasonNumber != 3342)
		{
			GS()->Chat(ClientID, "Random Touch Security Code has not been entered correctly.");
			return true;
		}

		// result
		pGuild->SellHouse();
		pPlayer->m_VotesData.UpdateVotes(MENU_GUILD);
		GS()->UpdateVotesIfForAll(MENU_GUILD);
	}

	// upgrade a guild progression tree node
	if(PPSTR(pCmd, "GUILD_PROGRESSION_UPGRADE") == 0)
	{
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_GUILD_PROGRESSION))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		if(pGuild->GetBankManager()->IsProgressionBusy())
		{
			GS()->Chat(ClientID, "The guild is already upgrading a progression, please wait.");
			return true;
		}

		const auto Progression = (GuildProgression)GetIfExists<int>(Extras, 0, NOPE);
		if(!pGuild->UpgradeProgression(Progression))
		{
			GS()->Chat(ClientID, "Your guild does not have enough gold, or this progression is already at maximum level.");
			return true;
		}

		GS()->CreatePlayerSound(ClientID, SOUND_SFX_UPGRADE);
		GS()->UpdateVotesIfForAll(MENU_GUILD_PROGRESSION_TREE);
		GS()->UpdateVotesIfForAll(MENU_GUILD_PROGRESSION_ENTRY);
		return true;
	}

	// upgrade guild
	if(PPSTR(pCmd, "GUILD_UPGRADE") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_UPGRADES))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// result
		const auto UpgrID = (GuildUpgrade)GetIfExists<int>(Extras, 0, NOPE);
		if(!pGuild->Upgrade(UpgrID))
		{
			GS()->Chat(ClientID, "Your guild does not have enough gold, or the maximum upgrade level has been reached.");
			return true;
		}

		GS()->CreatePlayerSound(ClientID, SOUND_SFX_UPGRADE);
		GS()->UpdateVotesIfForAll(MENU_GUILD_UPGRADES);
		return true;
	}

	// logger set activity
	if(PPSTR(pCmd, "GUILD_LOGGER_SET") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// result
		pGuild->GetLogger()->SetActivityFlag(GetIfExists<int>(Extras, 0, NOPE));
		GS()->UpdateVotesIfForAll(MENU_GUILD_LOGS);
		return true;
	}

	// toggle guild PvP
	if(PPSTR(pCmd, "GUILD_PVP_TOGGLE") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !IsGuildLeader(pPlayer))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// result
		pGuild->TogglePvP();
		GS()->UpdateVotesIfForAll(MENU_GUILD_SETTINGS);
		return true;
	}

	return false;
}

bool CGuildManager::OnPlayerMotdCommand(CPlayer* pPlayer, CMotdPlayerData* pMotdData, const char* pCmd)
{
	const auto ClientID = pPlayer->GetCID();

	// buy house
	if(PPSTR(pCmd, "GUILD_HOUSE_BUY") == 0)
	{
		// check guild valid and access rights
		auto* pGuild = pPlayer->Account()->GetGuild();
		if(!pGuild || !HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_BUY))
		{
			GS()->Chat(ClientID, "You have no access, or you are not a member of the guild.");
			return true;
		}

		// result
		const auto& [pHouse] = pMotdData->GetCurrent()->Unpack<CGuildHouse*>();
		if(pHouse)
		{
			switch(pGuild->BuyHouse(pHouse->GetID()))
			{
				default: GS()->Chat(ClientID, "Unforeseen error."); break;
				case GuildResult::BUY_HOUSE_ALREADY_HAVE: GS()->Chat(ClientID, "Your guild already has a house."); break;
				case GuildResult::BUY_HOUSE_ALREADY_PURCHASED: GS()->Chat(ClientID, "This guild house has already been purchased."); break;
				case GuildResult::BUY_HOUSE_NOT_ENOUGH_GOLD: GS()->Chat(ClientID, "Your guild doesn't have enough gold."); break;
				case GuildResult::BUY_HOUSE_UNAVAILABLE: GS()->Chat(ClientID, "This guild house is not available for purchase."); break;
				case GuildResult::SUCCESSFUL: break;
			}
		}

		return true;
	}

	return false;
}

bool CGuildManager::OnSendMenuVotes(CPlayer* pPlayer, int Menulist)
{
	const int ClientID = pPlayer->GetCID();

	// menu finder
	if(Menulist == MENU_GUILD_FINDER)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_MAIN);
		ShowFinder(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}
	if(Menulist == MENU_GUILD_FINDER_SELECT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD_FINDER);

		if(const auto GuildID = pPlayer->m_VotesData.GetExtraID())
		{
			ShowFinderDetail(pPlayer, GuildID.value());
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild
	if(Menulist == MENU_GUILD)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_MAIN);
		ShowMenu(ClientID);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild upgrades
	if(Menulist == MENU_GUILD_UPGRADES)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowUpgrades(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild progression tree
	if(Menulist == MENU_GUILD_PROGRESSION_TREE)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowProgressionTree(pPlayer);
		return true;
	}

	// menu guild progression entry
	if(Menulist == MENU_GUILD_PROGRESSION_ENTRY)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD_PROGRESSION_TREE);
		if(const auto Progression = pPlayer->m_VotesData.GetExtraID())
			ShowProgressionEntry(pPlayer, (GuildProgression)Progression.value());
		return true;
	}

	// menu guild disband
	if(Menulist == MENU_GUILD_DISBAND)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowDisband(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild house sell
	if(Menulist == MENU_GUILD_SELL_HOUSE)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowHouseSell(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild logs
	if(Menulist == MENU_GUILD_LOGS)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowLogsMenu(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild house members
	if(Menulist == MENU_GUILD_HOUSE_MEMBERS)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowHouseMembers(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild house door
	if(Menulist == MENU_GUILD_HOUSE_DOOR_LIST)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowDoorsControl(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild membership settings
	if(Menulist == MENU_GUILD_MEMBERSHIP)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowMembershipSettings(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}
	if(Menulist == MENU_GUILD_MEMBER_SELECT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD_MEMBERSHIP);

		if(const auto AccountID = pPlayer->m_VotesData.GetExtraID())
		{
			ShowMembershipEdit(pPlayer, AccountID.value());
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild settings
	if(Menulist == MENU_GUILD_SETTINGS)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowSettings(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}
	if(Menulist == MENU_GUILD_RANK_SELECT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD_SETTINGS);

		if(const auto RankID = pPlayer->m_VotesData.GetExtraID())
		{
			ShowRankEdit(pPlayer, RankID.value());
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// menu guild house farm zone
	if(Menulist == MENU_GUILD_HOUSE_FARMZONE_LIST)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD);
		ShowFarmzonesControl(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}
	if(Menulist == MENU_GUILD_HOUSE_FARMZONE_SELECT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_GUILD_HOUSE_FARMZONE_LIST);

		if(const auto FarmzoneID = pPlayer->m_VotesData.GetExtraID())
		{
			ShowFarmzoneEdit(pPlayer, FarmzoneID.value());
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	return false;
}

bool CGuildManager::OnSendMenuMotd(CPlayer* pPlayer, int Menulist)
{
	if(Menulist == MOTD_MENU_GUILD_HOUSE_DETAIL)
	{
		auto* pChr = pPlayer->GetCharacter();
		auto* pHouse = GetHouseByPos(pChr->m_Core.m_Pos);
		ShowDetail(pPlayer, pHouse);
		return true;
	}

	return false;
}

void CGuildManager::OnGlobalTimePeriod(ETimePeriod Period)
{
	// handle time period for each guilds
	for(auto& pGuild : CGuild::Data())
		if(pGuild->IsReady())
			pGuild->HandleTimePeriod(Period);
}

void CGuildManager::OnSyncEvent(std::string EventName, const CServerSync::SRequest& Req)
{
	if (Req.Value <= 0 || GS()->GetWorldID() != Req.WorldID)
		return;

	// sync event guild create
	if(EventName == syncevents::GUILD_CREATE)
	{
		if(auto* pGuild = FindGuildByID(Req.Value); pGuild && !pGuild->LoadFailed())
			return;

		// Retry asynchronously if the create event arrives before its row is visible
		// or an earlier initialization attempt failed.
		QueueGuildLoad(Req.Value, false, true);
	}

	// sync event guild update
	else if (EventName == syncevents::GUILD_UPDATE)
	{
		// Coalesce with an in-flight load and retry transient read/rank failures.
		// The current guild state remains available until the refresh completes.
		QueueGuildLoad(Req.Value, true);
	}

	// sync event guild disband
	else if(EventName == syncevents::GUILD_DISBAND)
	{
		m_vPendingGuildLoads.erase(std::remove_if(m_vPendingGuildLoads.begin(), m_vPendingGuildLoads.end(), [GuildID = Req.Value](const SPendingGuildLoad& Pending) { return Pending.m_ID == GuildID; }), m_vPendingGuildLoads.end());
		if (const auto pGuild = FindGuildByID(Req.Value))
		{
			GS()->Chat(-1, "The '{~}' guild has been disbanded.", pGuild->GetName());

			// release the guild house on this server
			if (auto* pHouse = pGuild->GetHouse())
				pHouse->UpdateGuild(nullptr);

			auto& Data = CGuild::Data();
			const auto It = std::find(Data.begin(), Data.end(), pGuild);
			if (It != Data.end())
				Data.erase(It);
			RefreshOnlineGuildMembership();
			delete pGuild;
		}
	}
}

void CGuildManager::Create(CPlayer* pPlayer, const char* pGuildName)
{
	// check validity
	if(!pPlayer)
		return;

	// check if we already in guild
	const int ClientID = pPlayer->GetCID();
	if(pPlayer->Account()->HasGuild())
	{
		GS()->Chat(ClientID, "You already in guild group!");
		return;
	}

	// One creation per account at a time, so cleanup can identify its own row.
	const int AccountID = pPlayer->Account()->GetID();
	for(const auto& pPending : m_vGuildCreates)
	{
		if(pPending->m_AccountID == AccountID)
		{
			GS()->Chat(ClientID, "The guild could not be created, try again later.");
			return;
		}
	}

	// The name has to be free and the guild id comes from the server, so the whole
	// creation runs in the answers: name check, then ticket, then the new guild.
	// The state is stored from the first request so the manager cancels it too.
	auto pContext = DbAsync::MakeContext(ClientID);
	auto pState = std::make_shared<SGuildCreate>();
	pState->m_AccountID = AccountID;
	pState->m_Name = pGuildName;
	pState->m_Members = R"({"members":[{"id":)" + std::to_string(pState->m_AccountID) + R"(,"rank_id":0,"deposit":"0"}]})";
	pState->m_pContext = pContext;
	m_vGuildCreates.push_back(pState);

	pState->m_Request = GuildDb::FindGuildByName(pState->m_Name);
	pState->m_Request.Then([this, pContext, pState, Lifetime = m_pLifetime](Db::CResultSet&& Existing)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		auto RemoveState = [this, pState]()
		{
			m_vGuildCreates.erase(std::remove(m_vGuildCreates.begin(), m_vGuildCreates.end(), pState), m_vGuildCreates.end());
		};

		auto* pPlayer = pContext->GetPlayer();
		if(!pPlayer)
		{
			RemoveState();
			return;
		}

		auto* pGS = pContext->GS();
		const int ClientID = pContext->GetClientID();
		if(!Existing.Ok())
		{
			pGS->Chat(ClientID, "The guild could not be created, try again later.");
			RemoveState();
			return;
		}
		if(Existing.HasRows())
		{
			pGS->Chat(ClientID, "This guild name already useds!");
			RemoveState();
			return;
		}

		// check guild ticket
		if(!pPlayer->Account()->SpendCurrency(1, itTicketGuild))
		{
			pGS->Chat(ClientID, "You need first buy guild ticket on shop!");
			RemoveState();
			return;
		}

		CreateGuildRow(pState);
	});
}

void CGuildManager::CreateGuildRow(std::shared_ptr<SGuildCreate> pState)
{
	// The player can leave or join another guild while the row is written.
	auto pContext = pState->m_pContext;
	if(!pContext)
	{
		RefundGuildTicket(*pState, "The guild could not be created, try again later.");
		m_vGuildCreates.erase(std::remove(m_vGuildCreates.begin(), m_vGuildCreates.end(), pState), m_vGuildCreates.end());
		return;
	}
	if(auto* pPlayer = pContext->GetPlayer())
	{
		if(pPlayer->Account()->HasGuild())
		{
			RefundGuildTicket(*pState, "You already in guild group!");
			m_vGuildCreates.erase(std::remove(m_vGuildCreates.begin(), m_vGuildCreates.end(), pState), m_vGuildCreates.end());
			return;
		}
	}
	else
	{
		RefundGuildTicket(*pState, "The guild was not created because you left the server.");
		m_vGuildCreates.erase(std::remove(m_vGuildCreates.begin(), m_vGuildCreates.end(), pState), m_vGuildCreates.end());
		return;
	}

	pState->m_Request = GuildDb::ReadNextGuildID();
	pState->m_Request.Then([this, pState, Lifetime = m_pLifetime](Db::CResultSet&& NextGuild)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		if(!NextGuild.Ok() || !NextGuild.HasRows())
		{
			AbortGuildCreate(pState, "The guild could not be created, try again later.");
			return;
		}

		pState->m_GuildID = NextGuild.GetInt("NextID");
		pState->m_InsertAttempted = true;
		pState->m_Request = GuildDb::CreateGuild(pState->m_GuildID, pState->m_Name, pState->m_AccountID, pState->m_Members);
		pState->m_Request.Then([this, pState, Lifetime](Db::CResultSet&& CreatedGuild)
		{
			if(!SGuildAsyncLifetime::Alive(Lifetime))
				return;

			if(CreatedGuild.Ok())
			{
				CreateGuildRank(pState);
				return;
			}

			// The duplicate key can be the id of another creation, or a name or
			// leader that the unique indexes already hold. Look which one it is.
			if(CreatedGuild.Error().m_Code == s_MySqlDuplicateKeyError)
			{
				// The duplicate key rejected this insert, so this request owns no row.
				pState->m_InsertAttempted = false;
				ResolveGuildCreateConflict(pState);
				return;
			}

			AbortGuildCreate(pState, "The guild could not be created, try again later.");
		});
	});
}

void CGuildManager::ResolveGuildCreateConflict(std::shared_ptr<SGuildCreate> pState)
{
	// A unique index rejected the row. Two creations can read the same next id,
	// so an id collision gets another try; a taken name or leader stays taken.
	pState->m_Request = GuildDb::FindCreateConflict(pState->m_Name, pState->m_AccountID);
	pState->m_Request.Then([this, pState, Lifetime = m_pLifetime](Db::CResultSet&& Conflict)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		if(++pState->m_Attempts >= s_GuildCreateIdAttempts)
		{
			AbortGuildCreate(pState, "The guild could not be created, try again later.");
			return;
		}

		if(Conflict.Ok())
		{
			if(Conflict.GetBoolean("LeaderTaken"))
			{
				AbortGuildCreate(pState, "You already in guild group!");
				return;
			}
			if(Conflict.GetBoolean("NameTaken"))
			{
				AbortGuildCreate(pState, "This guild name already useds!");
				return;
			}
		}

		// The id was taken, or the check failed; another insert can only tell.
		CreateGuildRow(pState);
	});
}

void CGuildManager::CreateGuildRank(std::shared_ptr<SGuildCreate> pState)
{
	pState->m_Request = GuildDb::ReadNextRankID();
	pState->m_Request.Then([this, pState, Lifetime = m_pLifetime](Db::CResultSet&& NextRank)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		if(!NextRank.Ok() || !NextRank.HasRows())
		{
			AbortGuildCreate(pState, "The guild could not be created, try again later.");
			return;
		}

		const int RankID = NextRank.GetInt("NextID");
		pState->m_Request = GuildDb::CreateRank(RankID, static_cast<int64_t>(RANKFLAG_RIGHT_DEFAULT), pState->m_GuildID, DEFAULT_GUILD_RANK_NAME);
		pState->m_Request.Then([this, pState, RankID, Lifetime](Db::CResultSet&& CreatedRank)
		{
			if(!SGuildAsyncLifetime::Alive(Lifetime))
				return;

			if(!CreatedRank.Ok())
			{
				// A rank id is shared by all guilds, so a create can collide too.
				if(CreatedRank.Error().m_Code == s_MySqlDuplicateKeyError && ++pState->m_Attempts < s_GuildCreateIdAttempts)
				{
					CreateGuildRank(pState);
					return;
				}

				AbortGuildCreate(pState, "The guild could not be created, try again later.");
				return;
			}

			auto pContext = pState->m_pContext;
			if(!pContext)
			{
				AbortGuildCreate(pState, "The guild could not be created, try again later.");
				return;
			}
			auto* pPlayer = pContext->GetPlayer();
			if(pPlayer && pPlayer->Account()->HasGuild())
			{
				// The player joined another guild while the rows were written.
				AbortGuildCreate(pState, "You already in guild group!");
				return;
			}

			int WorldID = GS()->GetWorldID();
			if(pPlayer)
			{
				if(auto* pGS = pContext->GS())
					WorldID = pGS->GetWorldID();
			}

			// Add the guild to the world only after both shared rows are committed.
			CGuild* pGuild = FindGuildByID(pState->m_GuildID);
			if(!pGuild)
			{
				pGuild = CGuild::CreateElement(pState->m_GuildID);
				pGuild->InitAsync(pState->m_Name, pState->m_Members, RankID, 1, 0, 0, pState->m_AccountID, 0, -1, nullptr,
					[pContext, Name = pState->m_Name](bool Success)
					{
						if(!Success)
							return;
						if(auto* pPlayer = pContext->GetPlayer())
					{
						pPlayer->Account()->ReinitializeGuild();
						pPlayer->m_VotesData.UpdateVotesIf(MENU_MAIN);
					}
					if(auto* pGS = pContext->GS())
						pGS->Chat(-1, "New guilds '{~}' have been created!", Name.c_str());
				});
			}

			QueueGuildLoad(pState->m_GuildID);
			Sync->Push(syncevents::GUILD_CREATE, WorldID, pState->m_GuildID);
			m_vGuildCreates.erase(std::remove(m_vGuildCreates.begin(), m_vGuildCreates.end(), pState), m_vGuildCreates.end());
		});
	});
}

void CGuildManager::AbortGuildCreate(const std::shared_ptr<SGuildCreate>& pState, const char* pReason)
{
	// The ticket is refunded only after cleanup confirms this request's row is gone
	// or was never inserted. A failed cleanup keeps trying.
	if(!pState || pState->m_pCleanup)
		return;

	pState->m_Reason = pReason;
	pState->m_pCleanup = std::make_shared<SGuildDeleteChain>();
	pState->m_pCleanup->m_Retry.Start(Server()->Tick());
}

void CGuildManager::UpdatePendingGuildCleanups()
{
	for(auto It = m_vGuildCreates.begin(); It != m_vGuildCreates.end();)
	{
		const auto& pState = *It;
		if(!pState->m_pCleanup)
		{
			++It;
			continue;
		}

		if(pState->m_pCleanup->m_Step >= 1 || !pState->m_InsertAttempted)
		{
			// Nothing was inserted, or cleanup is done. Only now is the ticket returned.
			RefundGuildTicket(*pState, pState->m_Reason.c_str());
			It = m_vGuildCreates.erase(It);
			continue;
		}

		auto& pChain = pState->m_pCleanup;
		if(pChain->m_Running || !pChain->m_Retry.Due(Server()->Tick()))
		{
			++It;
			continue;
		}

		pChain->m_Running = true;
		pChain->m_Request = GuildDb::DeleteCreatedGuild(pState->m_GuildID, pState->m_Name, pState->m_AccountID);
		pChain->m_Request.Then([this, pState, Lifetime = m_pLifetime](Db::CResultSet&& Result)
		{
			if(!SGuildAsyncLifetime::Alive(Lifetime))
				return;

			auto& pChain = pState->m_pCleanup;
			pChain->m_Running = false;
			if(!Result.Ok())
			{
				pChain->m_Retry.Fail(Server()->Tick(), Server()->TickSpeed());
				if(pChain->m_Retry.ShouldLog())
					dbg_msg("guild", "failed to clean up guild %d; will retry asynchronously", pState->m_GuildID);
				return;
			}
			// A timed-out insert can still commit after the first cleanup read.
			// Check a few more times before returning the ticket.
			if(!Result.Changed() && pState->m_MissingRowChecks < s_GuildCleanupMissingRowChecks)
			{
				++pState->m_MissingRowChecks;
				pChain->m_Retry.Fail(Server()->Tick(), Server()->TickSpeed());
				return;
			}
			++pChain->m_Step;
			pChain->m_Retry.Start(Server()->Tick());
		});
		++It;
	}
}

void CGuildManager::RunGuildDeleteChain(const std::shared_ptr<SGuildDeleteChain>& pChain, GuildIdentifier GuildID,
	std::span<const GuildDeleteFn> Deletes) const
{
	// One delete per try. The chain keeps its step, so a retry runs the step that
	// failed and never skips one.
	if(pChain->m_Running || !pChain->m_Retry.Due(Server()->Tick()))
		return;

	pChain->m_Running = true;
	pChain->m_Request = Deletes[pChain->m_Step](GuildID);
	pChain->m_Request.Then([this, pChain, GuildID, Deletes, Lifetime = m_pLifetime](Db::CResultSet&& Result)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		pChain->m_Running = false;
		if(!Result.Ok())
		{
			pChain->m_Retry.Fail(Server()->Tick(), Server()->TickSpeed());
			if(pChain->m_Retry.ShouldLog())
				dbg_msg("guild", "failed to delete a row of guild %d; will retry asynchronously", GuildID);
			return;
		}

		++pChain->m_Step;
		pChain->m_Retry.Start(Server()->Tick());
	});
}

void CGuildManager::RefundGuildTicket(const SGuildCreate& State, const char* pReason) const
{
	if(State.m_pContext)
	{
		if(CPlayer* pPlayer = State.m_pContext->GetPlayer())
		{
			pPlayer->GetItem(itTicketGuild)->Add(1);
			if(auto* pGS = State.m_pContext->GS())
				pGS->Chat(State.m_pContext->GetClientID(), "{}", pReason);
			return;
		}
	}

	// The player is gone: return the ticket by mail instead of keeping it.
	MailWrapper Mail("System", State.m_AccountID, "Your guild was not created.");
	Mail.AddDescLine("{}", pReason);
	Mail.AddDescLine("We returned your guild ticket.");
	Mail.AttachItem(CItem(itTicketGuild, 1));
	Mail.Send();
}

void CGuildManager::Disband(GuildIdentifier ID) const
{
	// check if guild exists
	auto pGuild = GetGuildByID(ID);
	if(!pGuild)
		return;

	// if guild has house then sell it
	if(pGuild->HasHouse())
	{
		pGuild->SellHouse();
		GS()->Chat(-1, "The guild '{~}' has lost house.", pGuild->GetName());
	}

	// send mail
	BigInt ReturnsGold = std::max((BigInt)1, pGuild->GetBankManager()->Get());
	MailWrapper Mail("System", pGuild->GetLeaderUID(), "Your guild was disbanded.");
	Mail.AddDescLine("We returned some gold from your guild.");
	mystd::process_bigint_in_chunks<int>(ReturnsGold, [&Mail](int chunk)
	{
		Mail.AttachItem(CItem(itGold, chunk));
	});
	Mail.Send();
	GS()->Chat(-1, "The '{~}' guild has been disbanded.", pGuild->GetName());

	// The shared rows are deleted in a chain that retries a failed step. The event
	// goes out only after the guild row is confirmed deleted, so another server
	// cannot reload the guild from a row that is still there.
	const int GuildID = pGuild->GetID();
	const int WorldID = GS()->GetWorldID();
	auto pChain = std::make_shared<SGuildDeleteChain>();
	pChain->m_Retry.Start(Server()->Tick());
	m_vPendingGuildDisbands.push_back({GuildID, WorldID, pChain});

	// A read that is already running must not recreate the row we are deleting.
	m_vPendingGuildLoads.erase(std::remove_if(m_vPendingGuildLoads.begin(), m_vPendingGuildLoads.end(),
		[GuildID](const SPendingGuildLoad& Pending) { return Pending.m_ID == GuildID; }), m_vPendingGuildLoads.end());

	// Detach online accounts before releasing their raw member pointers.
	auto& Guilds = CGuild::Data();
	const auto It = std::find(Guilds.begin(), Guilds.end(), pGuild);
	if(It != Guilds.end())
		Guilds.erase(It);
	RefreshOnlineGuildMembership();
	delete pGuild;
}

void CGuildManager::UpdatePendingGuildDisbands() const
{
	for(auto It = m_vPendingGuildDisbands.begin(); It != m_vPendingGuildDisbands.end();)
	{
		if(It->m_pChain->m_Step >= (int)s_aGuildDisbandDeletes.size())
		{
			// The guild row is gone. Only now may the other servers drop it.
			Sync->Push(syncevents::GUILD_DISBAND, It->m_WorldID, It->m_ID);
			It = m_vPendingGuildDisbands.erase(It);
			continue;
		}

		RunGuildDeleteChain(It->m_pChain, It->m_ID, s_aGuildDisbandDeletes);
		++It;
	}
}

void CGuildManager::ShowMenu(int ClientID) const
{
	// If the player object does not exist, return from the function
	CPlayer* pPlayer = GS()->GetPlayer(ClientID, true);
	if(!pPlayer)
		return;

	// If the player is not in a guild
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	bool HasHouse = pGuild->HasHouse();
	const auto ExpNeed = computeExperience(pGuild->GetLevel());
	const int MemberUsedSlots = (int)pGuild->GetMembers()->GetContainer().size();
	const int MemberMaxSlots = pGuild->GetUpgrades().getRef<int>((int)GuildUpgrade::AvailableSlots);

	// Guild information
	VoteWrapper VInfo(ClientID, VWF_ALIGN_TITLE|VWF_SEPARATE|VWF_STYLE_STRICT_BOLD, "{~}", pGuild->GetName());
	VInfo.Add("Leader: {~}", Server()->GetAccountNickname(pGuild->GetLeaderUID()));
	VInfo.Add("Level: {} Exp: {}/{}", pGuild->GetLevel(), pGuild->GetExperience(), ExpNeed);
	VInfo.Add("Members: {} of {}", MemberUsedSlots, MemberMaxSlots);
	VInfo.Add("Bank: {$} gold", pGuild->GetBankManager()->Get());
	VoteWrapper::AddEmptyline(ClientID);

	// Guild management
	VoteWrapper VManagement(ClientID, VWF_SEPARATE_OPEN|VWF_STYLE_SIMPLE, "\u262B Guild Management");
	VManagement.Add("Your: {$} | Bank: {$} gold", pPlayer->Account()->GetTotalGold(), pGuild->GetBankManager()->Get());
	VManagement.AddOption("GUILD_DEPOSIT_GOLD", "Deposit. (Amount in a reason)");
	if(HasAccess(pPlayer, RANKFLAG_RIGHT_WITHDRAW_GOLD))
		VManagement.AddOption("GUILD_WITHDRAW_GOLD", "Withdraw. (Amount in a reason)");
	VManagement.AddLine();
	if(HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_UPGRADES))
		VManagement.AddMenu(MENU_GUILD_UPGRADES, "Improvements & Upgrades");
	VManagement.AddMenu(MENU_GUILD_PROGRESSION_TREE, "Progression tree");
	VManagement.AddMenu(MENU_GUILD_MEMBERSHIP, "Membership settings");
	VManagement.AddMenu(MENU_GUILD_LOGS, "Activity Logs");
	VManagement.AddMenu(MENU_GUILD_SETTINGS, "Settings");
	if(IsGuildLeader(pPlayer))
		VManagement.AddMenu(MENU_GUILD_DISBAND, "Disband");

	// Guild append house menu
	if(HasHouse)
	{
		// House management
		auto* pHouse = pGuild->GetHouse();
		VoteWrapper::AddEmptyline(ClientID);
		VoteWrapper VHouse(ClientID, VWF_SEPARATE_OPEN|VWF_STYLE_SIMPLE, "\u2302 House Management (rented for {# (day|days)})", pHouse->GetRentDays());
		VHouse.Add("Bank: {$} | Rent per day: {$} gold", pGuild->GetBankManager()->Get(), pHouse->GetRentPrice());
		if(HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_RENT))
			VHouse.AddOption("GUILD_HOUSE_EXTEND_RENT", "Extend. (Amount in a reason)");
		VHouse.AddLine();
		VHouse.AddOption("GUILD_HOUSE_TELEPORT", "Teleport to house");
		if(HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_DECORATIONS))
			VHouse.AddOption("GUILD_HOUSE_DECORATION", "Decoration editor");
		if(HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_DOORS))
			VHouse.AddMenu(MENU_GUILD_HOUSE_DOOR_LIST, "Doors");
		if(HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_FARMS))
			VHouse.AddMenu(MENU_GUILD_HOUSE_FARMZONE_LIST, "Farms");
		if(HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_VISITORS))
			VHouse.AddMenu(MENU_GUILD_HOUSE_MEMBERS, "House members");
		if(HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_SELL))
			VHouse.AddMenu(MENU_GUILD_SELL_HOUSE, "Sell");
	}
}

static std::string GetGuildProgressionEffect(GuildProgression Type, int Level)
{
	const int Percent = Level * 5;
	switch(Type)
	{
		case GuildProgression::QuestExperience:
			return fmt_default("+{}% quest exp", Percent);
		case GuildProgression::QuestGold:
			return fmt_default("+{}% quest gold", Percent);
		case GuildProgression::MobDropChance:
			return fmt_default("+{}% mob drop", Percent);
		case GuildProgression::FarmGrowth:
			return fmt_default("{}s respawn", GUILD_FARM_RESPAWN_SECONDS - GUILD_FARM_RESPAWN_REDUCTION_PER_LEVEL * Level);
		case GuildProgression::GuildExperience:
			return fmt_default("+{} guild XP", Level);
	}
	return std::string("Unknown progression");
}

void CGuildManager::ShowProgressionTree(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	const int ClientID = pPlayer->GetCID();

	VoteWrapper VInfo(ClientID, VWF_SEPARATE_OPEN | VWF_ALIGN_TITLE | VWF_STYLE_STRICT_BOLD, "\u2324 Guild progression tree");
	VInfo.Add("Guild level: {}", pGuild->GetLevel());
	VInfo.Add("Guild bank: {$} gold", pGuild->GetBankManager()->Get());
	VoteWrapper::AddEmptyline(ClientID);

	const auto Available = pGuild->GetBankManager()->GetAvailable();
	const bool ProgressionBusy = pGuild->GetBankManager()->IsProgressionBusy();
	const bool CanUpgrade = HasAccess(pPlayer, RANKFLAG_RIGHT_GUILD_PROGRESSION);
	const auto AddBranchSection = [&](VoteWrapper& VSection, const char* pBranch)
	{
		struct CEntry
		{
			const GuildProgressionInfo* pInfo {};
			int Level {};
			int Price {};
			bool CanBuy {};
		};

		std::vector<CEntry> vEntries;
		int Bought = 0;
		int Ready = 0;
		for(const auto& Info : s_aGuildProgressions)
		{
			if(str_comp(Info.Branch, pBranch) != 0)
				continue;

			const int Level = pGuild->GetProgressionLevel(Info.Type);
			const int Price = pGuild->GetProgressionPrice(Info.Type);
			const bool CanBuy = CanUpgrade && !ProgressionBusy && Level < GUILD_PROGRESSION_MAX_LEVEL && !(Available < Price);
			vEntries.push_back({&Info, Level, Price, CanBuy});
			if(Level > 0)
				Bought++;
			if(CanBuy)
				Ready++;
		}

		VSection.Add("Bought: {}/{}  |  Ready to buy: {}", Bought, (int)vEntries.size(), Ready);
		VSection.AddLine();

		for(const auto& Entry : vEntries)
		{
			const bool Max = Entry.Level >= GUILD_PROGRESSION_MAX_LEVEL;
			const char* pIcon = Max ? "\u2714" : (Entry.CanBuy ? "\u2726" : "\u2022");
			const auto Status = fmt_default("{} of {}", Entry.Level, GUILD_PROGRESSION_MAX_LEVEL);
			if(Max)
			{
				VSection.AddMenu(MENU_GUILD_PROGRESSION_ENTRY, (int)Entry.pInfo->Type, "{} {} - Max | {}",
					pIcon, Entry.pInfo->Name, Status);
			}
			else
			{
				VSection.AddMenu(MENU_GUILD_PROGRESSION_ENTRY, (int)Entry.pInfo->Type, "{} {} - {$} | {}",
					pIcon, Entry.pInfo->Name, Entry.Price, Status);
			}
		}
	};

	VoteWrapper VMoney(ClientID, VWF_SEPARATE_OPEN | VWF_ALIGN_TITLE | VWF_STYLE_STRICT_BOLD, "\u0024 Money & progress");
	AddBranchSection(VMoney, "Money & progress");
	VoteWrapper::AddEmptyline(ClientID);

	VoteWrapper VLife(ClientID, VWF_SEPARATE_OPEN | VWF_ALIGN_TITLE | VWF_STYLE_STRICT_BOLD, "\u2730 Guild life");
	AddBranchSection(VLife, "Guild life");
	VoteWrapper::AddEmptyline(ClientID);

	VoteWrapper::AddBackpage(ClientID);
}

void CGuildManager::ShowProgressionEntry(CPlayer* pPlayer, GuildProgression Type) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	const auto* pInfo = FindGuildProgression(Type);
	if(!pInfo)
		return;

	const int ClientID = pPlayer->GetCID();
	const int CurrentLevel = pGuild->GetProgressionLevel(Type);
	const int NextLevel = CurrentLevel + 1;
	const bool HasNextLevel = CurrentLevel < GUILD_PROGRESSION_MAX_LEVEL;
	const int NextPrice = HasNextLevel ? pGuild->GetProgressionPrice(Type) : 0;
	const std::string NextEffect = HasNextLevel ? GetGuildProgressionEffect(Type, NextLevel) : std::string();
	const bool CanUpgrade = HasAccess(pPlayer, RANKFLAG_RIGHT_GUILD_PROGRESSION);

	// Header
	VoteWrapper VHeader(ClientID, VWF_SEPARATE | VWF_STYLE_STRICT_BOLD, "{}", pInfo->Name);
	VHeader.Add("Bought: {}/{}", CurrentLevel, GUILD_PROGRESSION_MAX_LEVEL);
	VHeader.Add("Guild bank: {$} gold", pGuild->GetBankManager()->Get());
	VoteWrapper::AddEmptyline(ClientID);

	// Manage
	VoteWrapper VManage(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_STRICT, "Manage");
	if(HasNextLevel)
	{
		if(CanUpgrade)
		{
			VManage.AddOption("GUILD_PROGRESSION_UPGRADE", (int)Type,
				"\u2726 Upgrade to LV{}: {} ({$} gold)", NextLevel, NextEffect, NextPrice);
		}
		else
		{
			VManage.Add("Next: LV{} \u2014 {} (permission needed)", NextLevel, NextEffect);
		}
	}
	else
	{
		VManage.Add("All {} levels are bought.", GUILD_PROGRESSION_MAX_LEVEL);
	}
	VoteWrapper::AddEmptyline(ClientID);

	// Levels
	VoteWrapper VLevels(ClientID, VWF_OPEN | VWF_STYLE_STRICT, "Levels ({} of {})", CurrentLevel, GUILD_PROGRESSION_MAX_LEVEL);
	for(int Level = 1; Level <= GUILD_PROGRESSION_MAX_LEVEL; ++Level)
	{
		const bool Completed = (Level <= CurrentLevel);
		const bool Available = (Level == NextLevel);
		VLevels.Add("{}LV.", Level);

		if(!Completed && !Available)
		{
			VLevels.Add("\u2718 Hidden level");
			VLevels.AddLine();
			continue;
		}

		if(Available)
		{
			if(CanUpgrade)
			{
				VLevels.AddOption("GUILD_PROGRESSION_UPGRADE", (int)Type,
					"\u2726 Upgrade to LV{} ({$} gold) | {}", NextLevel, NextPrice, NextEffect);
			}
			else
			{
				VLevels.Add("\u2726 Next: LV{} \u2014 {} (permission needed)", NextLevel, NextEffect);
			}
			VLevels.AddLine();
			continue;
		}

		VLevels.Add("\u2714 {}", GetGuildProgressionEffect(Type, Level));
		VLevels.AddLine();
	}
	VoteWrapper::AddEmptyline(ClientID);

	VoteWrapper::AddBackpage(ClientID);
}

void CGuildManager::ShowUpgrades(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	int ClientID = pPlayer->GetCID();

	// information
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD|VWF_SEPARATE, "\u2324 Guild upgrades (Information)");
	VInfo.Add("All improvements are solely related to the guild itself.");
	VInfo.Add("Bank: {$}", pGuild->GetBankManager()->Get());
	VoteWrapper::AddEmptyline(ClientID);

	// guild-related upgrades
	VoteWrapper VUpgr(ClientID, VWF_ALIGN_TITLE|VWF_STYLE_SIMPLE, "\u2730 Guild-related upgrades");
	for(int i = (int)GuildUpgrade::AvailableSlots; i < (int)GuildUpgrade::NumGuildUpgr; i++)
	{
		const int Price = pGuild->GetUpgradePrice(static_cast<GuildUpgrade>(i));
		const auto* pUpgradeField = &pGuild->GetUpgrades().getField<int>(i);

		VUpgr.AddOption("GUILD_UPGRADE", i, "Upgrade {} ({}) {$} gold",
			pUpgradeField->getDescription(), pUpgradeField->m_Value, Price);
	}
	VoteWrapper::AddEmptyline(ClientID);

	// house-related upgrades
	if(pGuild->HasHouse())
	{
		VoteWrapper VUpgrHouse(ClientID, VWF_ALIGN_TITLE|VWF_STYLE_SIMPLE, "\u2725 House-related upgrades");
		for(const auto Upgrade : {GuildUpgrade::ChairLevel, GuildUpgrade::DecorationSlots})
		{
			const int i = static_cast<int>(Upgrade);
			const auto Price = pGuild->GetUpgradePrice(Upgrade);
			const auto* pUpgrade = &pGuild->GetUpgrades().getField<int>(i);

			VUpgrHouse.AddOption("GUILD_UPGRADE", i, "Upgrade {} ({}) {$} gold",
				pUpgrade->getDescription(), pUpgrade->m_Value, Price);
		}
		VoteWrapper::AddEmptyline(ClientID);
	}
}

void CGuildManager::ShowDisband(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	// information
	int ClientID = pPlayer->GetCID();
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD | VWF_SEPARATE, "\u2324 Guild disbandment (Information)");
	VInfo.Add("Gold spent on upgrades will not be refunded.");
	VInfo.Add("The gold will be returned to the leader.");
	VoteWrapper::AddEmptyline(ClientID);

	// disband
	VoteWrapper(ClientID).AddOption("GUILD_DISBAND", "Disband. (in reason send 55428)");
	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowHouseSell(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	auto* pHouse = pGuild->GetHouse();
	if(!pHouse)
		return;

	// information
	int ClientID = pPlayer->GetCID();
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD | VWF_SEPARATE, "\u2324 Selling a house (Information)");
	VInfo.Add("The gold will be returned to the leader.");
	VoteWrapper::AddEmptyline(ClientID);

	// disband
	VoteWrapper(ClientID).AddOption("GUILD_HOUSE_SELL", "Sell. (in reason send 3342)");
	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowMembershipSettings(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	// initialize variables
	const int ClientID = pPlayer->GetCID();
	auto CurrentSlots = pGuild->GetMembers()->GetCurrentSlots();

	// information
	VoteWrapper VInfo(ClientID, VWF_SEPARATE | VWF_STYLE_STRICT_BOLD, "\u2324 Membership information", pGuild->GetName());
	VInfo.Add("Guild name: {~}", pGuild->GetName());
	VInfo.Add("Leader: {~}", Server()->GetAccountNickname(pGuild->GetLeaderUID()));
	VoteWrapper::AddEmptyline(ClientID);

	// membership list panel (closed by default)
	VoteWrapper VList(ClientID, VWF_CLOSED | VWF_STYLE_SIMPLE, "Membership list");
	VList.Add("List of membership ({} of {})", CurrentSlots.first, CurrentSlots.second);
	int MemberNumber = 1;
	for(auto& pIterMember : pGuild->GetMembers()->GetContainer())
	{
		auto pMember = pIterMember.second;
		const int& UID = pMember->GetAccountID();
		const char* pNickname = Server()->GetAccountNickname(UID);
		VList.AddMenu(MENU_GUILD_MEMBER_SELECT, UID, "{}. {~} {~} Deposit: {}",
			MemberNumber++, pMember->GetRank()->GetName(), pNickname, pMember->GetDeposit());
	}
	VoteWrapper::AddEmptyline(ClientID);

	// membership request panel (closed by default)
	if(HasAccess(pPlayer, RANKFLAG_RIGHT_ACCEPT_DENY_MEMBERS))
	{
		VoteWrapper VRequests(ClientID, VWF_CLOSED | VWF_STYLE_SIMPLE, "Membership request");
		auto& vRequests = pGuild->GetMembers()->GetRequests()->GetContainer();
		if(vRequests.empty())
		{
			VRequests.Add("Requests is empty");
		}
		else
		{
			for(const auto& pRequest : vRequests)
			{
				VRequests.Add("Request from {~}", Server()->GetAccountNickname(pRequest->GetFromUID()));
				VRequests.AddOption("GUILD_REQUESTS_ACCEPT", pRequest->GetFromUID(), "Accept");
				VRequests.AddOption("GUILD_REQUESTS_DENY", pRequest->GetFromUID(), "Deny");
			}
		}
		VoteWrapper::AddEmptyline(ClientID);
	}
}

void CGuildManager::ShowMembershipEdit(CPlayer* pPlayer, int AccountID) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	auto* pMember = pGuild->GetMembers()->Get(AccountID);
	auto* pSelfMember = pPlayer->Account()->GetGuildMember();
	if(!pMember || !pSelfMember)
		return;

	const bool IsLeader = pSelfMember->IsLeader();
	const bool CanKick = pSelfMember->CheckAccess(RANKFLAG_RIGHT_KICK_MEMBERS);
	const bool SelfSlot = (pMember->GetAccountID() == pSelfMember->GetAccountID());

	// top-middle
	int ClientID = pPlayer->GetCID();
	VoteWrapper VTop(ClientID, VWF_ALIGN_TITLE | VWF_SEPARATE | VWF_STYLE_SIMPLE, "Editing member '{~}'", Server()->GetAccountNickname(pMember->GetAccountID()));
	VTop.Add("Deposit: {}", pMember->GetDeposit());
	VTop.Add("Rank: {~}", pMember->GetRank()->GetName());
	VTop.AddLine();
	if(!SelfSlot)
	{
		if(IsLeader)
			VTop.AddOption("GUILD_SET_LEADER", "Give Leader (in reason 134)");
		if(CanKick)
			VTop.AddOption("GUILD_KICK_MEMBER", AccountID, "Kick");
	}
	VoteWrapper::AddEmptyline(ClientID);

	// selector rights
	if(IsLeader)
	{
		VoteWrapper VSelector(ClientID, VWF_OPEN | VWF_STYLE_SIMPLE, "Set new rank for {~}", Server()->GetAccountNickname(pMember->GetAccountID()));
		VSelector.ReinitNumeralDepthStyles({ {DEPTH_LVL1, DEPTH_LIST_STYLE_BOLD} });
		for(auto& pRank : pGuild->GetRanks()->GetContainer())
		{
			if(pMember->GetRank()->GetID() != pRank->GetID())
			{
				VSelector.MarkList().AddOption("GUILD_CHANGE_MEMBER_RANK", MakeAnyList(AccountID, pRank->GetID()), "Change rank to: {~}", pRank->GetName());
			}
		}
		VoteWrapper::AddEmptyline(ClientID);
	}
}

void CGuildManager::ShowSettings(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	// initialize variables
	const int ClientID = pPlayer->GetCID();

	// information
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD | VWF_SEPARATE, "\u2324 Guild settings (Information)");
	VInfo.Add("Settings of the guild are shared by all members.");
	VoteWrapper::AddEmptyline(ClientID);

	// rank management panel (closed by default)
	const int CurrentRanksNum = (int)pGuild->GetRanks()->GetContainer().size();
	VoteWrapper VRanks(ClientID, VWF_CLOSED | VWF_STYLE_SIMPLE, "Rank management");
	VRanks.Add("Maximal {} ranks for one guild", (int)GUILD_RANKS_MAX_COUNT);
	VRanks.Add("Guild leader ignores rank rights");
	VRanks.Add("Use the reason as a text field.");
	VRanks.Add("Current ranks: {} of {}", CurrentRanksNum, (int)GUILD_RANKS_MAX_COUNT);
	if(IsGuildLeader(pPlayer))
		VRanks.AddOption("GUILD_RANK_CREATE", "New rank (by reason field)");
	VRanks.ReinitNumeralDepthStyles({ {DEPTH_LVL1, DEPTH_LIST_STYLE_BOLD} });
	for(auto* pRank : pGuild->GetRanks()->GetContainer())
	{
		const auto RightsCount = std::popcount(static_cast<uint64_t>(pRank->GetRights()));
		VRanks.MarkList().AddMenu(MENU_GUILD_RANK_SELECT, pRank->GetID(), "{~} - {} of {} rights",
			pRank->GetName(), RightsCount, s_aGuildRankRights.size());
	}
	VoteWrapper::AddEmptyline(ClientID);

	// guild PvP panel (closed by default) — only the leader can see it
	if(IsGuildLeader(pPlayer))
	{
		VoteWrapper VPvP(ClientID, VWF_CLOSED | VWF_STYLE_SIMPLE, "Guild PvP");
		VPvP.Add("Damage between members of the same guild: {}", pGuild->IsPvPEnabled() ? "Allowed" : "Blocked");
		VPvP.AddOption("GUILD_PVP_TOGGLE", "[{}] {}", pGuild->IsPvPEnabled() ? "\u2714" : "\u2715",
			pGuild->IsPvPEnabled() ? "Disable PvP" : "Enable PvP");
		VoteWrapper::AddEmptyline(ClientID);
	}
}

void CGuildManager::ShowRankEdit(CPlayer* pPlayer, GuildRankIdentifier ID) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	auto* pRank = pGuild->GetRanks()->Get(ID);
	if(!pRank)
		return;

	const int ClientID = pPlayer->GetCID();
	const bool IsLeader = IsGuildLeader(pPlayer);
	const auto RightsCount = std::popcount(static_cast<uint64_t>(pRank->GetRights()));

	// top-middle
	VoteWrapper VTop(ClientID, VWF_ALIGN_TITLE|VWF_SEPARATE|VWF_STYLE_SIMPLE, "Editing rank '{~}'", pRank->GetName());
	VTop.Add("Rights: {} of {}", RightsCount, s_aGuildRankRights.size());
	VTop.AddLine();
	if(IsLeader)
	{
		VTop.AddOption("GUILD_RANK_RENAME", pRank->GetID(), "Rename (by reason field)");
		VTop.AddOption("GUILD_RANK_REMOVE", pRank->GetID(), "Remove");
	}
	VoteWrapper::AddEmptyline(ClientID);

	// right settings only for leader
	if(!IsLeader)
		return;

	auto AddRights = [&](VoteWrapper& V, bool House)
	{
		for(const auto& Info : s_aGuildRankRights)
		{
			if(Info.IsHouse != House)
				continue;

			V.AddOption("GUILD_RANK_TOGGLE_RIGHT", MakeAnyList(pRank->GetID(), Info.Flag), "[{}] {}",
				pRank->HasRight(Info.Flag) ? "✔" : "×", Instance::Localize(ClientID, Info.Name));
		}
	};

	VoteWrapper VGuild(ClientID, VWF_ALIGN_TITLE|VWF_SEPARATE|VWF_STYLE_SIMPLE, "\u262B Guild rights");
	AddRights(VGuild, false);
	VoteWrapper::AddEmptyline(ClientID);

	VoteWrapper VHouse(ClientID, VWF_ALIGN_TITLE|VWF_SEPARATE|VWF_STYLE_SIMPLE, "\u2302 House rights");
	AddRights(VHouse, true);
	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowDoorsControl(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	auto* pHouse = pGuild->GetHouse();
	if(!pHouse)
		return;

	int ClientID = pPlayer->GetCID();
	int DoorsNum = (int)pHouse->GetDoorManager()->GetContainer().size();

	// information
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD | VWF_SEPARATE, "\u2324 House doors information");
	VInfo.Add("You can control your doors in the house");
	VInfo.Add("Your home has: {} doors.", DoorsNum);
	VoteWrapper::AddEmptyline(ClientID);

	// doors control
	VoteWrapper VDoors(ClientID, VWF_OPEN|VWF_STYLE_SIMPLE, "\u2743 Door's control");
	for(auto& [Number, DoorData] : pHouse->GetDoorManager()->GetContainer())
	{
		bool StateDoor = DoorData->IsClosed();
		VDoors.AddOption("GUILD_HOUSE_DOOR", Number, "[{}] {} door", StateDoor ? "Closed" : "Open", DoorData->GetName());
	}
	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowFarmzonesControl(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	auto* pHouse = pGuild->GetHouse();
	if(!pHouse)
		return;

	const auto ClientID = pPlayer->GetCID();
	const auto FarmzonesSize = (int)pHouse->GetFarmzonesManager()->GetContainer().size();

	// information
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD | VWF_SEPARATE, "\u2324 Farm zones information");
	VInfo.Add("You can control your farm zones in the house");
	VInfo.Add("Your home has: {} farm zones.", FarmzonesSize);
	VoteWrapper::AddEmptyline(ClientID);

	// farm zones control
	VoteWrapper VFarmzones(ClientID, VWF_OPEN|VWF_STYLE_SIMPLE, "\u2743 Farm zone's control");
	for(auto& [ID, Farmzone] : pHouse->GetFarmzonesManager()->GetContainer())
	{
		const auto sizeItems = Farmzone.GetNode().m_vItems.size();
		VFarmzones.AddMenu(MENU_GUILD_HOUSE_FARMZONE_SELECT, ID, "Farm {} zone / {} variety", Farmzone.GetName(), sizeItems);
	}

	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowFarmzoneEdit(CPlayer* pPlayer, int FarmzoneID) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	auto* pHouse = pGuild->GetHouse();
	if(!pHouse)
		return;

	auto* pFarmzone = pHouse->GetFarmzonesManager()->GetFarmzoneByID(FarmzoneID);
	if(!pFarmzone)
		return;

	const auto ClientID = pPlayer->GetCID();
	auto& Node = pFarmzone->GetNode();

	// information
	VoteWrapper VInfo(ClientID, VWF_ALIGN_TITLE|VWF_SEPARATE|VWF_STYLE_STRICT_BOLD, "\u2741 Farm {} zone", pFarmzone->GetName());
	VInfo.Add("You can grow a plant on the property");
	VInfo.Add("Chance: {}%", s_GuildChancePlanting);
	VoteWrapper::AddEmptyline(ClientID);

	// planted list
	for(auto& Elem : Node.m_vItems)
	{
		auto ItemID = Elem.Element;
		auto* pItemInfo = GS()->GetItemInfo(ItemID);
		VoteWrapper VPlanted(ClientID, VWF_UNIQUE | VWF_STYLE_SIMPLE, "{} - chance {~.2}%", pItemInfo->GetName(), Elem.Chance);
		VPlanted.AddOption("GUILD_HOUSE_FARM_ZONE_REMOVE_PLANT", MakeAnyList(FarmzoneID, ItemID), "Remove {} from plant", pItemInfo->GetName());
	}
	VoteWrapper::AddEmptyline(ClientID);

	// items list availables can be planted
	auto vItems = CItemDescription::CollectIDs(std::nullopt, ItemType::ResourceHarvestable);
	VoteWrapper VPossiblePlanting(ClientID, VWF_OPEN|VWF_STYLE_SIMPLE, "\u2741 Possible items for planting");
	for(auto& ID : vItems)
	{
		bool AllowPlant = true;
		for(auto& Elem : Node.m_vItems)
		{
			if(Elem.Element == ID)
			{
				AllowPlant = false;
				break;
			}
		}

		auto* pPlayerItem = pPlayer->GetItem(ID);
		if(AllowPlant && pPlayerItem->HasItem())
		{
			VPossiblePlanting.AddOption("GUILD_HOUSE_FARM_ZONE_TRY_PLANT", MakeAnyList(FarmzoneID, ID), "Try plant {} (has {})", pPlayerItem->Info()->GetName(), pPlayerItem->GetValue());
		}
	}

	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowFinder(CPlayer* pPlayer) const
{
	// information
	int ClientID = pPlayer->GetCID();
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD | VWF_SEPARATE, "\u2324 Guild finder information");
	VInfo.Add("You can find a guild by name or select from the list");
	if(pPlayer->Account()->HasGuild())
		VInfo.Add("You already in guild '{~}'!", pPlayer->Account()->GetGuild()->GetName());
	VoteWrapper::AddEmptyline(ClientID);

	// search field
	VoteWrapper VSearch(ClientID, VWF_OPEN | VWF_STYLE_SIMPLE, "\u2732 Search by name");
	VSearch.AddOption("GUILD_FINDER_SEARCH_FIELD", "Search: [{~}]", pPlayer->GetSharedData().m_aGuildSearchBuf[0] == '\0' ? "by reason field" : pPlayer->GetSharedData().m_aGuildSearchBuf);
	VoteWrapper::AddEmptyline(ClientID);

	// search list
	VoteWrapper VList(ClientID, VWF_OPEN | VWF_STYLE_SIMPLE, "Guild list");
	for(auto& pGuild : CGuild::Data())
	{
		if(!pGuild->IsReady())
			continue;
		if(pPlayer->GetSharedData().m_aGuildSearchBuf[0] == '\0' || str_utf8_find_nocase(pGuild->GetName(), pPlayer->GetSharedData().m_aGuildSearchBuf) != nullptr)
		{
			int OwnerUID = pGuild->GetLeaderUID();
			VList.AddMenu(MENU_GUILD_FINDER_SELECT, pGuild->GetID(), "{~} (leader {~})", pGuild->GetName(), Server()->GetAccountNickname(OwnerUID));
		}
	}
	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowFinderDetail(CPlayer* pPlayer, GuildIdentifier ID) const
{
	auto* pGuild = GetGuildByID(ID);
	if(!pGuild)
		return;

	// initialize variables
	int ClientID = pPlayer->GetCID();
	auto CurrentSlots = pGuild->GetMembers()->GetCurrentSlots();

	// information
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD | VWF_SEPARATE, "\u2324 Information about {~}", pGuild->GetName());
	VInfo.Add("Leader: {~}", Server()->GetAccountNickname(pGuild->GetLeaderUID()));
	VInfo.Add("Members: {} of {}", CurrentSlots.first, CurrentSlots.second);
	VInfo.Add("Has house: {}", pGuild->HasHouse() ? "Yes" : "No");
	VInfo.Add("Bank: {$} gold", pGuild->GetBankManager()->Get());
	VoteWrapper::AddEmptyline(ClientID);

	// Memberlist
	VoteWrapper VList(ClientID, VWF_OPEN | VWF_STYLE_SIMPLE, "List of membership");
	for(auto& pIterMember : pGuild->GetMembers()->GetContainer())
	{
		auto pMember = pIterMember.second;
		VList.Add("{}. {~} {~} Deposit: {}", VList.NextPos(), pMember->GetRank()->GetName(), Server()->GetAccountNickname(pMember->GetAccountID()), pMember->GetDeposit());
	}

	// buttom send
	if(!pPlayer->Account()->HasGuild())
		VList.AddOption("GUILD_SEND_REQUEST", MakeAnyList(pGuild->GetID(), pPlayer->Account()->GetID()), "Send request to join");
	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::ShowDetail(CPlayer* pPlayer, CGuildHouse* pHouse) const
{
	if(!pHouse || !pPlayer)
		return;

	// initialze variables
	const auto ClientID = pPlayer->GetCID();
	const auto HouseID = pHouse->GetID();

	// house detail purchease
	MotdMenu MHouseDetail(ClientID, MTFLAG_CLOSE_BUTTON, "Buying a house you will need to constantly the Treasury. In the intervals of time will be paid house.");
	MHouseDetail.AddText("House HID:[{}]", HouseID);
	MHouseDetail.AddText("Farm {(zone|zones): #}", (int)pHouse->GetFarmzonesManager()->GetContainer().size());
	MHouseDetail.AddText("{(Door|Doors): #}", (int)pHouse->GetDoorManager()->GetContainer().size());
	MHouseDetail.AddText("Daily rent: {$}", pHouse->GetRentPrice());
	MHouseDetail.AddSeparateLine();
	if(!pHouse->IsPurchased())
	{
		auto* pGuild = pPlayer->Account()->GetGuild();
		MHouseDetail.AddText("Buying price: {$}", pHouse->GetInitialFee());

		if(pGuild && HasAccess(pPlayer, RANKFLAG_RIGHT_HOUSE_BUY))
		{
			MHouseDetail.AddText("Bank: {$}", pGuild->GetBankManager()->Get());
			MHouseDetail.AddOption("GUILD_HOUSE_BUY", "Purchase").Pack(pHouse);
		}
	}
	else
	{
		MHouseDetail.AddText("Owner: {~}", pHouse->GetOwnerName());
		MHouseDetail.AddText("Days left: {}", pHouse->GetRentDays());
	}
	MHouseDetail.AddSeparateLine();
	MHouseDetail.Send(MOTD_MENU_GUILD_HOUSE_DETAIL);
}

// Function to show guild logs for a specific player
void CGuildManager::ShowLogsMenu(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	// initialize variables
	int ClientID = pPlayer->GetCID();
	auto* pLogger = pGuild->GetLogger();
	auto flagStatus = [&](int flag) { return pLogger->IsActivityFlagSet(flag) ? "[\u2714]" : "[\u2715]"; };

	// logger settings
	VoteWrapper VLogger(ClientID, VWF_ALIGN_TITLE|VWF_SEPARATE|VWF_STYLE_SIMPLE, "Activity log settings");
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_GUILD_FULL, "Full changes {}", flagStatus(LOGFLAG_GUILD_FULL));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_GUILD_MAIN_CHANGES, "Main changes {}", flagStatus(LOGFLAG_GUILD_MAIN_CHANGES));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_MEMBERS_CHANGES, "Members changes {}", flagStatus(LOGFLAG_MEMBERS_CHANGES));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_BANK_CHANGES, "Bank changes {}", flagStatus(LOGFLAG_BANK_CHANGES));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_RANKS_CHANGES, "Ranks changes {}", flagStatus(LOGFLAG_RANKS_CHANGES));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_UPGRADES_CHANGES, "Upgrades changes {}", flagStatus(LOGFLAG_UPGRADES_CHANGES));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_HOUSE_MAIN_CHANGES, "House main changes {}", flagStatus(LOGFLAG_HOUSE_MAIN_CHANGES));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_HOUSE_DOORS_CHANGES, "House doors changes {}", flagStatus(LOGFLAG_HOUSE_DOORS_CHANGES));
	VLogger.AddOption("GUILD_LOGGER_SET", LOGFLAG_HOUSE_DECORATIONS_CHANGES, "House decorations changes {}", flagStatus(LOGFLAG_HOUSE_DECORATIONS_CHANGES));
	VoteWrapper::AddEmptyline(ClientID);

	// Logs
	char aBuf[128];
	VoteWrapper VLogs(ClientID, VWF_CLOSED, "Logs");
	const CGuild::LogContainer& aLogs = pGuild->GetLogger()->GetContainer();
	for(const auto& pLog : aLogs)
	{
		// Format the log entry and display it
		str_format(aBuf, sizeof(aBuf), "[%s] %s", pLog.m_Time.c_str(), pLog.m_Text.c_str());
		VLogs.Add("{~}", aBuf);
	}
	VoteWrapper::AddEmptyline(ClientID);
}

void CGuildManager::RefreshOnlineGuildMembership() const
{
	// Guild membership is shared across worlds, so refresh players in every
	// world rather than only the world whose manager received the callback.
	for(int WorldID = 0; WorldID < Instance::Server()->GetWorldsSize(); ++WorldID)
	{
		auto* pGS = static_cast<CGS*>(Instance::GameServer(WorldID));
		for(int ClientID = 0; ClientID < MAX_PLAYERS; ++ClientID)
		{
			auto* pPlayer = pGS->GetPlayer(ClientID, true);
			if(!pPlayer)
				continue;

			auto* pOldGuild = pPlayer->Account()->GetGuild();
			pPlayer->Account()->ReinitializeGuild();
			if(pOldGuild != pPlayer->Account()->GetGuild())
				pPlayer->m_VotesData.UpdateVotes(MENU_MAIN);
		}
	}
}

CGuild* CGuildManager::FindGuildByID(GuildIdentifier ID) const
{
	auto It = std::ranges::find_if(CGuild::Data(), [ID](CGuild* pGuild)
	{
		return pGuild->GetID() == ID;
	});
	return It != CGuild::Data().end() ? *It : nullptr;
}

CGuild* CGuildManager::GetGuildByID(GuildIdentifier ID) const
{
	auto* pGuild = FindGuildByID(ID);
	return pGuild && pGuild->IsReady() ? pGuild : nullptr;
}

CGuild* CGuildManager::GetGuildByName(const char* pGuildname) const
{
	auto itGuild = std::ranges::find_if(CGuild::Data(), [&pGuildname](CGuild* p)
	{
		return p->IsReady() && str_comp_nocase(p->GetName(), pGuildname) == 0;
	});

	return itGuild != CGuild::Data().end() ? (*itGuild) : nullptr;
}

bool CGuildManager::HasAccess(CPlayer* pPlayer, int64_t Rights) const
{
	auto* pMember = pPlayer->Account()->GetGuildMember();
	return pMember && pMember->CheckAccess(Rights);
}

bool CGuildManager::IsGuildLeader(CPlayer* pPlayer) const
{
	auto* pMember = pPlayer->Account()->GetGuildMember();
	return pMember && pMember->IsLeader();
}

CGuildHouse* CGuildManager::GetHouseByID(const GuildHouseIdentifier& ID) const
{
	auto pHouse = std::ranges::find_if(CGuildHouse::Data(), [&ID](const CGuildHouse* p)
	{
		return ID == p->GetID();
	});

	return pHouse != CGuildHouse::Data().end() ? *pHouse : nullptr;
}

void CGuildManager::ShowHouseMembers(CPlayer* pPlayer) const
{
	auto* pGuild = pPlayer->Account()->GetGuild();
	if(!pGuild)
		return;

	auto* pHouse = pGuild->GetHouse();
	if(!pHouse)
		return;

	int ClientID = pPlayer->GetCID();
	auto* pHouseGS = (CGS*)Instance::GameServer(pHouse->GetWorldID());

	VoteWrapper VMembers(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "\u2302 Players inside house");
	bool bAnyPlayer = false;

	for(int i = 0; i < MAX_PLAYERS; i++)
	{
		CPlayer* pSearchPlayer = pHouseGS->GetPlayer(i, true, true);
		if(!pSearchPlayer)
			continue;

		const auto switchNumber = pHouseGS->Collision()->GetSwitchTileNumberAtTileIndex(
			pSearchPlayer->GetCharacter()->GetPos(), TILE_SW_HOUSE_ZONE);

		if(!switchNumber || *switchNumber != pHouse->GetID())
			continue;

		bAnyPlayer = true;
		VoteWrapper VEntry(ClientID, VWF_UNIQUE | VWF_STYLE_SIMPLE, "{~}", Server()->ClientName(i));
		VEntry.AddOption("GUILD_HOUSE_KICK", i, "Kick {~}", Server()->ClientName(i));
	}

	if(!bAnyPlayer)
		VMembers.Add("No players inside the house.");
}

CGuildHouse* CGuildManager::GetHouseByPos(vec2 Pos) const
{
	const auto switchNumber = GS()->Collision()->GetSwitchTileNumberAtTileIndex(Pos, TILE_SW_HOUSE_ZONE);
	if(!switchNumber)
		return nullptr;

	return GetHouseByID(*switchNumber);
}

CFarmzone* CGuildManager::GetHouseFarmzoneByPos(vec2 Pos) const
{
	const auto switchNumber = GS()->Collision()->GetSwitchTileNumberAtTileIndex(Pos, TILE_SW_HOUSE_ZONE);
	if(!switchNumber)
		return nullptr;

	for(auto& pHouse : CGuildHouse::Data())
	{
		if(*switchNumber != pHouse->GetID())
			continue;

		for(auto& Farmzone : pHouse->GetFarmzonesManager()->GetContainer())
		{
			if(distance(Pos, Farmzone.second.GetPos()) < Farmzone.second.GetRadius())
				return &Farmzone.second;
		}
	}

	return nullptr;
}
