/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "playerbot.h"
#include <game/server/core/components/eidolon/eidolon_work.h>
#include "core/balance/mob_scaling.h"
#include "core/balance/tuning_store.h"

#include <game/server/core/balance/balance.h>
#include "gamecontext.h"

#include "entities/character_bot.h"
#include "worldmodes/dungeon/dungeon.h"

#include "core/components/bots/bot_manager.h"
#include "core/scenarios/base/scenario_actors.h"
#include "core/scenarios/managers/scenario_player_manager.h"
#include "core/scenarios/managers/scenario_group_manager.h"
#include "core/tools/path_finder.h"

CPlayerBot::CPlayerBot(CGS* pGS, int ClientID, int BotID, int MobID, int SpawnPoint)
	: CPlayer(pGS, ClientID), m_BotType(SpawnPoint), m_BotID(BotID), m_MobID(MobID)
{
	m_OldTargetPos = vec2(0, 0);
	m_Items.reserve(CItemDescription::Data().size());

	CPlayerBot::PrepareRespawnTick();
}

CPlayerBot::~CPlayerBot()
{
	// an actor borrows the appearance of a database bot: the quest state of that bot (and of the
	// NPC that shares it) is not the actor's to reset
	if(m_BotType != TYPE_BOT_ACTOR && m_BotType != TYPE_BOT_EIDOLON)
		std::memset(DataBotInfo::ms_aDataBot[m_BotID].m_aActiveByQuest, 0, MAX_PLAYERS * sizeof(bool));
}

void CPlayerBot::InitQuestBotMobInfo(const CQuestBotMobInfo& elem)
{
	if(m_BotType == TYPE_BOT_QUEST_MOB)
	{
		m_QuestMobInfo = elem;
		std::memset(m_QuestMobInfo.m_ActiveForClient, 0, MAX_PLAYERS * sizeof(bool));
	}
}

void CPlayerBot::InitBotMobInfo(const MobBotInfo& elem, std::optional<MobScaling::Roster> Roster)
{
	if(m_BotType == TYPE_BOT_MOB)
	{
		m_MobInfo = elem;
		m_ScenarioRoster = Roster;
	}
}

void CPlayerBot::InitActorState(std::shared_ptr<ScenarioActorState> pState)
{
	if(m_BotType == TYPE_BOT_ACTOR)
		m_pActorState = std::move(pState);
}

std::shared_ptr<const std::vector<CDialogStep>> CPlayerBot::GetActorDialog() const
{
	return m_pActorState ? m_pActorState->m_pDialog : nullptr;
}

void CPlayerBot::Vanish()
{
	m_WantSpawn = false;
	if(m_pCharacter)
	{
		GS()->CreateDeath(m_pCharacter->GetPos(), m_ClientID, GetMaskVisibleForClients());
		delete m_pCharacter;
		m_pCharacter = nullptr;
	}
	MarkForDestroy();
}

void CPlayerBot::InitBasicStats(int StartHP, int StartMP, int MaxHP, int MaxMP)
{
	m_Health = StartHP;
	m_Mana = StartMP;
	m_MaxHealth = MaxHP;
	m_MaxMana = MaxMP;
}

void CPlayerBot::Tick()
{
	if(m_pCharacter && m_DungeonRunID > 0 &&
		m_DungeonRunID != static_cast<const CGameControllerDungeon*>(GS()->m_pController)->GetScenarioID())
	{
		delete m_pCharacter;
		m_pCharacter = nullptr;
		PrepareRespawnTick();
	}
	if(m_pCharacter)
	{
		if(m_pCharacter->IsAlive())
		{
			if(m_BotType == TYPE_BOT_EIDOLON && !EidolonWork::IsWorker(this))
			{
				const auto* pOwner = GetEidolonOwner();
				if(pOwner && pOwner->GetCharacter() && distance(pOwner->GetCharacter()->GetPos(), m_ViewPos) > 1000.f)
				{
					vec2 OwnerPos = pOwner->GetCharacter()->GetPos();
					m_pCharacter->ChangePosition(OwnerPos);

					m_pCharacter->SetVelocity(pOwner->GetCharacter()->GetVelocity());
					m_pCharacter->m_Core.m_Direction = pOwner->GetCharacter()->m_Core.m_Direction;
					m_pCharacter->m_Core.m_Input = pOwner->GetCharacter()->m_Core.m_Input;
				}
			}

			if(IsActive())
			{
				m_ViewPos = m_pCharacter->GetPos();
				HandlePathFinder();
			}
		}
		else
		{
			delete m_pCharacter;
			m_pCharacter = nullptr;
		}
	}
	else if(m_WantSpawn && m_aPlayerTick[Respawn] <= Server()->Tick())
	{
		TryRespawn();
	}
}

void CPlayerBot::PostTick()
{
	HandleTuningParams();
	m_Effects.PostTick();
}

CPlayer* CPlayerBot::GetEidolonOwner() const
{
	if(m_MobID < 0 || m_MobID >= MAX_PLAYERS)
		return nullptr;

	if(m_BotType != TYPE_BOT_EIDOLON)
		return nullptr;

	if(!EidolonWork::IsWorker(this))
		return GS()->GetPlayer(m_MobID);
	auto* pGS = static_cast<CGS*>(Server()->GameServerPlayer(m_MobID));
	return pGS ? pGS->GetPlayer(m_MobID, true) : nullptr;
}

float CPlayerBot::GetActiveDistance() const
{
	if(m_BotType != TYPE_BOT_MOB)
		return g_Config.m_SvMapDistanceActveBot;
	return m_MobInfo.m_ActiveRadius;
}

CPlayerItem* CPlayerBot::GetItem(ItemIdentifier ID)
{
	dbg_assert(CItemDescription::Data().find(ID) != CItemDescription::Data().end(), "invalid referring to the CPlayerItem (from playerbot.h)");

	auto it = m_Items.find(ID);

	if(it == m_Items.end())
	{
		if(DataBotInfo::ms_aDataBot[m_BotID].m_EquippedModules.hasSet(std::to_string(ID)))
		{
			it = m_Items.emplace(ID, std::make_unique<CPlayerItem>(ID, m_ClientID, 1, 0, 100, 1, 0)).first;
		}
		else
		{
			it = m_Items.emplace(ID, std::make_unique<CPlayerItem>(ID, m_ClientID, 0, 0, 0, 0, 0)).first;
		}
	}

	return it->second.get();
}

bool CPlayerBot::IsActive() const
{
	if(m_pActorState)
		return m_pActorState->m_ClientMask != 0 && !IsMarkedForDestroy();
	return GS()->m_World.IsBotActive(m_ClientID) || EidolonWork::KeepActive(this);
}

bool CPlayerBot::IsConversational() const
{
	const auto* pChar = dynamic_cast<CCharacterBotAI*>(m_pCharacter);
	return IsActive() && pChar && pChar->AI()->IsConversational();
}

void CPlayerBot::PrepareRespawnTick()
{
	m_WantSpawn = true;

	// Set interval and some flags
	if(m_BotType == TYPE_BOT_MOB)
	{
		m_DisabledBotDamage = false;
		m_WantSpawn = m_MobInfo.m_Respawn;
		if(!m_WantSpawn)
			MarkForDestroy();
		m_aPlayerTick[Respawn] = Server()->Tick() + Server()->TickSpeed() * m_MobInfo.m_RespawnTick;
	}
	else if(m_BotType == TYPE_BOT_QUEST_MOB)
	{
		m_DisabledBotDamage = false;
		m_aPlayerTick[Respawn] = Server()->Tick() + Server()->TickSpeed();
	}
	else if(m_BotType == TYPE_BOT_NPC && NpcBotInfo::ms_aNpcBot[m_MobID].m_Function == FUNCTION_NPC_GUARDIAN)
	{
		m_DisabledBotDamage = false;
		m_aPlayerTick[Respawn] = Server()->Tick() + Server()->TickSpeed() * 30;
	}
	else if(m_BotType == TYPE_BOT_EIDOLON)
	{
		m_DisabledBotDamage = false;
		m_aPlayerTick[Respawn] = Server()->Tick();
		m_WantSpawn = !m_EidolonDead;
	}
	else if(m_BotType == TYPE_BOT_QUEST || m_BotType == TYPE_BOT_NPC || m_BotType == TYPE_BOT_ACTOR)
	{
		m_DisabledBotDamage = true;
		m_aPlayerTick[Respawn] = Server()->Tick();
	}
	else
	{
		m_DisabledBotDamage = true;
		m_aPlayerTick[Respawn] = Server()->Tick() + Server()->TickSpeed() * 3;
	}
}

int CPlayerBot::CalculateAttribute(AttributeIdentifier ID, int PowerLevel, bool Boss) const
{
	const auto* pAttribute = GS()->GetAttributeInfo(ID);
	if(!pAttribute)
		return 0;

	// dissable lucky (miss damage)
	if(ID == AttributeIdentifier::Lucky)
		return 0;

	// from equipment
	int AttributeValue = 0;
	for(unsigned i = 0; i < (unsigned)ItemType::NUM_EQUIPPED; i++)
	{
		if(const auto ItemID = GetEquippedSlotItemID((ItemType)i))
			AttributeValue += GS()->GetItemInfo(ItemID.value())->GetEnchantAttributeValue(ID);
	}

	// default
	float Percent = Balance::Get().GetBotGroupPercent(pAttribute->GetGroup());

	// downcast for unhardness boss
	if(Boss && ID != AttributeIdentifier::HP)
	{
		const float Divider = Balance::Get().GetBotBossDownscaleDivider();
		if(Divider > 0.0f)
			Percent /= Divider;
	}

	return static_cast<int>(std::clamp((static_cast<double>(AttributeValue) + PowerLevel) * Percent / 100.,
		1., 100000000.));
}

bool CPlayerBot::PrepareTargetFight()
{
	if(!IsCombatMob())
		return true;

	const bool Quest = m_BotType == TYPE_BOT_QUEST_MOB;
	const bool Dungeon = GS()->IsWorldType(WorldType::Dungeon);
	const std::string Context = Quest ? "quest" : Dungeon ? "dungeon" : m_ScenarioRoster ? "scenario" : "map";
	const bool Boss = IsMobBoss();
	const std::string Profile = Quest ? "quest" : m_MobInfo.m_Profile.empty() ? (Boss ? "boss" : "trash") : m_MobInfo.m_Profile;
	const bool Fixed = Context == "map";
	const int AuthoredPower = Quest ? m_QuestMobInfo.m_AttributePower : m_MobInfo.m_Power;
	const int Base = Fixed ? std::max(1, AuthoredPower) : std::clamp(AuthoredPower,
		TuningStore::Int("mobs.min_power", 1), TuningStore::Int("mobs.max_power", 10000));
	using A = AttributeIdentifier;
	const auto Preset = MobScaling::PowerReference(Fixed ? Base : CalculateAttribute(A::HP, Base, false),
		CalculateAttribute(A::DMG, Base, false));

	auto Roster = m_ScenarioRoster.value_or(MobScaling::Roster{});
	if(Quest)
	{
		for(int ClientID = 0; ClientID < MAX_PLAYERS; ++ClientID)
		{
			if(m_QuestMobInfo.m_ActiveForClient[ClientID])
				Roster.Add(GS()->GetPlayer(ClientID, true));
		}
	}
	else if(Dungeon && !m_ScenarioRoster)
	{
		const auto* pDungeon = static_cast<const CGameControllerDungeon*>(GS()->m_pController);
		m_DungeonRunID = pDungeon->GetScenarioID();
		if(const auto pRun = GS()->ScenarioGroupManager()->GetScenario(m_DungeonRunID))
			for(auto* pPlayer : pRun->GetPlayers())
				Roster.Add(pPlayer);
	}
	if(!Fixed && Roster.Count == 0)
		return false;

	const auto Reference = Roster.Count ? Roster.Average() : Preset;
	const auto Fight = MobScaling::Calculate(Reference, Context, Profile,
		m_MobInfo.m_Scale, std::max(1, Roster.Count), m_MobInfo.m_Tier, m_MobInfo.m_Depth, Boss, Base);
	m_BossHitFraction = Boss && !Fixed ? Fight.Damage / Reference.Ehp : 0.;
	const auto Stat = [](double Value) { return static_cast<int>(std::round(std::clamp(Value, 1., 100000000.))); };
	m_TargetHp = Fixed ? Base : Stat(Fight.Hp);
	m_TargetDamage = Stat(Fight.Damage);
	m_TargetGold = 0;
	m_TargetXpFactor = 1.;
	if(TuningStore::MobTargetRewards() && !Quest)
	{
		const auto Reward = MobScaling::Calculate(Preset, Context, Profile,
			m_MobInfo.m_Scale, std::max(1, Roster.Count), m_MobInfo.m_Tier, m_MobInfo.m_Depth, Boss, Base);
		const double Threat = std::min({Reward.Threat, Fight.Threat, std::sqrt(double(m_TargetHp) * m_TargetDamage)});
		const double Paid = Reward.Gold * std::pow(Threat / Reward.Threat, TuningStore::Number("rewards.reward_exponent", 85) / 100);
		m_TargetGold = static_cast<int>(std::clamp(std::round(Paid), 1., 1000000.));
		const double Expected = TuningStore::Curve("targets.player_power_curve", m_MobInfo.m_Level, 1);
		m_TargetXpFactor = std::sqrt(Threat / Expected);
	}
	return true;
}

int CPlayerBot::DamageAgainst(int TargetMaxHealth) const
{
	if(m_BossHitFraction > 0.)
		return std::max(1, static_cast<int>(std::ceil(TargetMaxHealth * m_BossHitFraction)));
	return m_TargetDamage;
}

int CPlayerBot::GetTotalRawAttributeValue(AttributeIdentifier ID) const
{
	if(m_TargetHp > 0 && ID == AttributeIdentifier::HP)
		return m_TargetHp;
	if(m_TargetDamage > 0 && ID == AttributeIdentifier::DMG)
		return m_TargetDamage;
	int AttributeValue = 10;

	if(m_BotType == TYPE_BOT_EIDOLON)
	{
		const auto* pOwner = GetEidolonOwner();
		if(!pOwner)
			return 0;
		AttributeValue = CalculateAttribute(ID, pOwner->Attributes().Value(AttributeIdentifier::EidolonPWR), false);
	}
	else if(m_BotType == TYPE_BOT_MOB)
	{
		const int PowerMob = m_MobInfo.m_Power;
		const bool IsBoss = IsMobBoss();
		AttributeValue = CalculateAttribute(ID, PowerMob, IsBoss);
	}
	else if(m_BotType == TYPE_BOT_QUEST_MOB)
	{
		const int PowerQuestMob = m_QuestMobInfo.m_AttributePower;
		AttributeValue = CalculateAttribute(ID, PowerQuestMob, true);
	}
	else if(m_BotType == TYPE_BOT_NPC)
	{
		AttributeValue = CalculateAttribute(ID, 10, false);
	}
	else if(m_BotType == TYPE_BOT_ACTOR && m_pActorState)
	{
		// a fighting actor hits like a scenario mob of the same power
		AttributeValue = CalculateAttribute(ID, m_pActorState->m_Power, false);
	}

	return AttributeValue;
}

void CPlayerBot::TryRespawn()
{
	std::optional<vec2> FinalSpawnPos = std::nullopt;

	if(m_BotType == TYPE_BOT_MOB)
	{
		vec2 SpawnPos;
		const auto RespawnPosition = m_MobInfo.m_Position;
		const auto Radius = m_MobInfo.m_Radius;

		if(GS()->m_pController->CanSpawn(m_BotType, &SpawnPos, std::make_pair(RespawnPosition, Radius)))
			FinalSpawnPos = SpawnPos;
	}
	else if(m_BotType == TYPE_BOT_NPC)
	{
		FinalSpawnPos = NpcBotInfo::ms_aNpcBot[m_MobID].m_Position;
	}
	else if(m_BotType == TYPE_BOT_QUEST)
	{
		FinalSpawnPos = QuestBotInfo::ms_aQuestBot[m_MobID].m_Position;
	}
	else if(m_BotType == TYPE_BOT_EIDOLON)
	{
		auto* pOwner = GetEidolonOwner();
		if(!pOwner)
			return;

		if(pOwner->GetEquippedSlotItemID(ItemType::EquipEidolon) != m_EidolonItemID)
			return;
		const auto* pItem = pOwner->GetItem(m_EidolonItemID);
		const auto* pEidolon = pItem->Info()->Eidolon();
		if(!pItem->HasItem() || pItem->GetDurability() <= 0 || !pEidolon || pEidolon->m_BotID != m_BotID)
			return;
		if(pOwner->GS() == GS() && pOwner->GetCharacter())
			FinalSpawnPos = pOwner->GetCharacter()->GetPos();
		else if(EidolonWork::IsWorker(this))
		{
			vec2 Spawn;
			if(GS()->m_pController->CanSpawn(SPAWN_HUMAN, &Spawn))
				FinalSpawnPos = Spawn;
		}
	}
	else if(m_BotType == TYPE_BOT_QUEST_MOB)
	{
		FinalSpawnPos = GetQuestBotMobInfo().m_Position;
	}
	else if(m_BotType == TYPE_BOT_ACTOR && m_pActorState)
	{
		FinalSpawnPos = m_pActorState->m_SpawnPos;
	}

	// create character
	if(!FinalSpawnPos.has_value())
		return;
	if(!PrepareTargetFight())
	{
		m_aPlayerTick[Respawn] = Server()->Tick() + Server()->TickSpeed();
		return;
	}
	const int AllocMemoryCell = m_ClientID + GS()->GetWorldID() * MAX_CLIENTS;
	m_pCharacter = new(AllocMemoryCell) CCharacterBotAI(&GS()->m_World);
	if(m_pCharacter->Spawn(this, *FinalSpawnPos))
		GS()->CreatePlayerSpawn(*FinalSpawnPos, GetMaskVisibleForClients());
	else
	{
		delete m_pCharacter;
		m_pCharacter = nullptr;
	}
}

int64_t CPlayerBot::GetMaskVisibleForClients() const
{
	int64_t Mask = 0;
	for(int i = 0; i < MAX_PLAYERS; i++)
	{
		if(IsActiveForClient(i) != ESnappingPriority::None)
			Mask |= CmaskOne(i);
	}

	return Mask;
}

bool CPlayerBot::IsVisibleForClient(int ClientID) const
{
	return IsVisibleForClient(ClientID, ESnappingPriority::None);
}

bool CPlayerBot::IsVisibleForClient(int ClientID, ESnappingPriority RequiredPriority) const
{
	if(!IsActive())
		return false;

	const ESnappingPriority Priority = IsActiveForClient(ClientID);
	if(Priority == ESnappingPriority::None)
		return false;

	return Priority >= RequiredPriority;
}

bool CPlayerBot::IsValidSnappingClient(int ClientID) const
{
	return ClientID >= 0 && ClientID < MAX_PLAYERS && GS()->GetPlayer(ClientID) != nullptr;
}

ESnappingPriority CPlayerBot::GetQuestBotSnappingPriority(const CPlayer* pSnappingPlayer) const
{
	const auto QuestID = QuestBotInfo::ms_aQuestBot[m_MobID].m_QuestID;
	auto* pQuest = pSnappingPlayer->GetQuest(QuestID);
	if(!pQuest)
		return ESnappingPriority::None;

	// is quest not accept
	if(pQuest->GetState() != QuestState::Accepted)
		return ESnappingPriority::None;

	// is step pos not equal current step pos
	if(QuestBotInfo::ms_aQuestBot[m_MobID].m_StepPos != pQuest->GetStepPos())
		return ESnappingPriority::None;

	// is step pos completed
	auto* pStep = pQuest->GetStepByMob(GetBotMobID());
	if(!pStep || pStep->m_StepComplete)
		return ESnappingPriority::None;

	return ESnappingPriority::High;
}

ESnappingPriority CPlayerBot::GetNpcSnappingPriority(const CPlayer* pSnappingPlayer, int ClientID) const
{
	const auto FunctionNPC = NpcBotInfo::ms_aNpcBot[m_MobID].m_Function;

	// always show guardian and nurse
	if(FunctionNPC == FUNCTION_NPC_GUARDIAN || FunctionNPC == FUNCTION_NPC_NURSE)
		return ESnappingPriority::High;

	// does not show npc what active by quest
	if(DataBotInfo::ms_aDataBot[m_BotID].m_aActiveByQuest[ClientID])
		return ESnappingPriority::None;

	// is active or finished quest show only character
	const int GivesQuest = GS()->Core()->BotManager()->GetQuestNPC(m_MobID);
	if(FunctionNPC == FUNCTION_NPC_GIVE_QUEST && pSnappingPlayer->GetQuest(GivesQuest)->GetState() != QuestState::NoAccepted)
		return ESnappingPriority::Lower;

	return ESnappingPriority::High;
}

ESnappingPriority CPlayerBot::IsActiveForClient(int ClientID) const
{
	if(!IsValidSnappingClient(ClientID))
		return ESnappingPriority::None;

	const CPlayer* pSnappingPlayer = GS()->GetPlayer(ClientID);

	if(m_BotType == TYPE_BOT_QUEST)
		return GetQuestBotSnappingPriority(pSnappingPlayer);

	if(m_BotType == TYPE_BOT_NPC)
		return GetNpcSnappingPriority(pSnappingPlayer, ClientID);

	// an actor exists only for the participants of its scenario
	if(m_BotType == TYPE_BOT_ACTOR)
		return m_pActorState && (m_pActorState->m_ClientMask & CmaskOne(ClientID)) ? ESnappingPriority::High : ESnappingPriority::None;

	return ESnappingPriority::High;
}

void CPlayerBot::HandleTuningParams()
{
	if(!(m_PrevTuningParams == m_NextTuningParams))
		m_PrevTuningParams = m_NextTuningParams;

	m_NextTuningParams = *GS()->Tuning();
}

void CPlayerBot::Snap(int SnappingClient)
{
	// Get the client ID
	int ID = m_ClientID;

	// Translate the client ID to the corresponding snapping client
	if(!Server()->Translate(ID, SnappingClient))
		return;

	// Check if the game is active or if it is active for the snapping client
	if(!IsVisibleForClient(SnappingClient))
		return;

	CNetObj_ClientInfo* pClientInfo = static_cast<CNetObj_ClientInfo*>(Server()->SnapNewItem(NETOBJTYPE_CLIENTINFO, ID, sizeof(CNetObj_ClientInfo)));
	if(!pClientInfo)
		return;

	char aNameBuf[MAX_NAME_LENGTH];
	GetFormatedName(aNameBuf, sizeof(aNameBuf));
	StrToInts(&pClientInfo->m_Name0, 4, aNameBuf);
	if(m_BotType == TYPE_BOT_MOB || m_BotType == TYPE_BOT_QUEST_MOB || (m_BotType == TYPE_BOT_NPC && NpcBotInfo::ms_aNpcBot[m_MobID].m_Function == FUNCTION_NPC_GUARDIAN))
	{
		const float Progress = translate_to_percent((float)GetMaxHealth(), (float)GetHealth());

		std::string ProgressBar = mystd::string::progressBar(100, (int)Progress, 3, "\u25B0", "\u25B1");
		StrToInts(&pClientInfo->m_Clan0, 3, ProgressBar.c_str());
	}
	else
	{
		StrToInts(&pClientInfo->m_Clan0, 3, GetStatus());
	}

	pClientInfo->m_Country = 0;
	{
		StrToInts(&pClientInfo->m_Skin0, 6, GetTeeInfo().m_aSkinName);
		pClientInfo->m_UseCustomColor = GetTeeInfo().m_UseCustomColor;
		pClientInfo->m_ColorBody = GetTeeInfo().m_ColorBody;
		pClientInfo->m_ColorFeet = GetTeeInfo().m_ColorFeet;
	}

	CNetObj_PlayerInfo* pPlayerInfo = static_cast<CNetObj_PlayerInfo*>(Server()->SnapNewItem(NETOBJTYPE_PLAYERINFO, ID, sizeof(CNetObj_PlayerInfo)));
	if(!pPlayerInfo)
		return;

	const bool LocalClient = (m_ClientID == SnappingClient);
	pPlayerInfo->m_Latency = 0;
	pPlayerInfo->m_Score = 0;
	pPlayerInfo->m_Local = LocalClient;
	pPlayerInfo->m_ClientId = ID;
	pPlayerInfo->m_Team = TEAM_BLUE;
}

void CPlayerBot::FakeSnap()
{
	CPlayer::FakeSnap();
}

Mood CPlayerBot::GetMoodState() const
{
	CCharacterBotAI* pChar = (CCharacterBotAI*)m_pCharacter;
	if(!pChar)
		return Mood::Normal;

	if(GetBotType() == TYPE_BOT_MOB && !pChar->AI()->GetTarget()->IsEmpty())
		return Mood::Angry;

	if(GetBotType() == TYPE_BOT_QUEST_MOB && !pChar->AI()->GetTarget()->IsEmpty())
		return Mood::Angry;

	if(GetBotType() == TYPE_BOT_EIDOLON || GetBotType() == TYPE_BOT_ACTOR)
		return Mood::Friendly;

	if(GetBotType() == TYPE_BOT_QUEST)
		return Mood::Quest;

	if(GetBotType() == TYPE_BOT_NPC)
	{
		bool IsGuardian = NpcBotInfo::ms_aNpcBot[m_MobID].m_Function == FUNCTION_NPC_GUARDIAN;
		if(IsGuardian && !pChar->AI()->GetTarget()->IsEmpty())
			return Mood::Aggressed;

		return Mood::Friendly;
	}

	return Mood::Normal;
}

int CPlayerBot::GetLevel() const
{
	return (m_BotType == TYPE_BOT_MOB ? m_MobInfo.m_Level : 1);
}

void CPlayerBot::GetFormatedName(char* aBuffer, int BufferSize)
{
	const bool ShowWhenDamaged = m_BotType == TYPE_BOT_EIDOLON || m_BotType == TYPE_BOT_MOB || m_BotType == TYPE_BOT_QUEST_MOB ||
		(m_BotType == TYPE_BOT_NPC && NpcBotInfo::ms_aNpcBot[m_MobID].m_Function == FUNCTION_NPC_GUARDIAN);
	if(ShowWhenDamaged && GetHealth() < GetMaxHealth())
	{
		const int PercentHP = translate_to_percent(GetMaxHealth(), GetHealth());
		str_format(aBuffer, BufferSize, "%s:%d%%", DataBotInfo::ms_aDataBot[m_BotID].m_aNameBot, clamp(PercentHP, 1, 100));
	}
	else
	{
		str_format(aBuffer, BufferSize, "%s", DataBotInfo::ms_aDataBot[m_BotID].m_aNameBot);
	}
}

std::optional<int> CPlayerBot::GetEquippedSlotItemID(ItemType EquipID) const
{
	auto& DataBot = DataBotInfo::ms_aDataBot[m_BotID];
	if(DataBot.m_vEquippedSlot.contains(EquipID))
	{
		int itemID = DataBot.m_vEquippedSlot[EquipID];
		if(itemID > 0)
			return itemID;
	}

	// FireHammer requires an equipped item even for unarmed bot templates.
	if(EquipID == ItemType::EquipHammer && (m_BotType == TYPE_BOT_ACTOR || EidolonWork::IsWorker(this)))
		return itHammer;

	return std::nullopt;
}

const char* CPlayerBot::GetStatus() const
{
	if(m_BotType == TYPE_BOT_MOB && m_MobInfo.m_Boss)
	{
		return GS()->IsWorldType(WorldType::Dungeon) ? "Boss" : "Raid";
	}

	if(m_BotType == TYPE_BOT_QUEST_MOB)
	{
		return "Questing mob";
	}

	if(m_BotType == TYPE_BOT_ACTOR)
	{
		return "";
	}

	if(m_BotType == TYPE_BOT_EIDOLON && GetEidolonOwner())
	{
		int OwnerID = GetEidolonOwner()->GetCID();
		return Server()->ClientName(OwnerID);
	}

	const Mood State = GetMoodState();
	if(State == Mood::Quest)
	{
		const int QuestID = QuestBotInfo::ms_aQuestBot[m_MobID].m_QuestID;
		return GS()->GetQuestInfo(QuestID)->GetName();
	}

	return GetMoodName(State);
}

int CPlayerBot::GetCurrentWorldID() const
{
	switch(m_BotType)
	{
		case TYPE_BOT_MOB: return m_MobInfo.m_WorldID;
		case TYPE_BOT_QUEST_MOB: return m_QuestMobInfo.m_WorldID;
		case TYPE_BOT_NPC: return NpcBotInfo::ms_aNpcBot[m_MobID].m_WorldID;
		case TYPE_BOT_EIDOLON: return GS()->GetWorldID();
		case TYPE_BOT_QUEST: return QuestBotInfo::ms_aQuestBot[m_MobID].m_WorldID;
		case TYPE_BOT_ACTOR: return m_pActorState ? m_pActorState->m_WorldID : -1;
		default: return -1;
	}
}

const CTeeInfo& CPlayerBot::GetTeeInfo() const
{
	dbg_assert(DataBotInfo::IsDataBotValid(m_BotID), "Assert getter TeeInfo from data bot");
	return DataBotInfo::ms_aDataBot[m_BotID].m_TeeInfos;
}

void CPlayerBot::HandlePathFinder()
{
	const auto* pChar = dynamic_cast<CCharacterBotAI*>(m_pCharacter);
	if(!IsActive() || !pChar || !pChar->IsAlive() || Server()->Tick() % 5 != 0)
		return;

	if(GetBotType() == TYPE_BOT_MOB)
	{
		if(m_TargetPos.has_value())
		{
			GS()->PathFinder()->RequestPath(m_PathHandle, pChar->m_Core.m_Pos, m_TargetPos.value());
		}
		else if(m_LastPosTick < Server()->Tick())
		{
			m_LastPosTick = Server()->Tick() + (Server()->TickSpeed() * 2 + rand() % 4);
			GS()->PathFinder()->RequestRandomPath(m_PathHandle, pChar->m_Core.m_Pos, 800.f);
		}
	}

	// Check if the bot type is TYPE_BOT_EIDOLON
	else if(GetBotType() == TYPE_BOT_EIDOLON)
	{
		int OwnerID = m_MobID;
		const auto* pPlayerOwner = GS()->GetPlayer(OwnerID, true, true);

		if(m_TargetPos && (pPlayerOwner || EidolonWork::IsWorker(this)))
		{
			GS()->PathFinder()->RequestPath(m_PathHandle, pChar->m_Core.m_Pos, m_TargetPos.value());
		}
	}

	// Check if the bot type is TYPE_BOT_QUEST_MOB or a scenario actor
	else if(GetBotType() == TYPE_BOT_QUEST_MOB || GetBotType() == TYPE_BOT_ACTOR)
	{
		if(m_TargetPos && GS()->PathFinder())
		{
			GS()->PathFinder()->RequestPath(m_PathHandle, pChar->m_Core.m_Pos, m_TargetPos.value());
		}
	}

	// Check if the bot type is TYPE_BOT_NPC and the function is FUNCTION_NPC_GUARDIAN
	else if(GetBotType() == TYPE_BOT_NPC && NpcBotInfo::ms_aNpcBot[m_MobID].m_Function == FUNCTION_NPC_GUARDIAN)
	{
		if(m_TargetPos.has_value())
		{
			GS()->PathFinder()->RequestPath(m_PathHandle, pChar->m_Core.m_Pos, m_TargetPos.value());
		}
	}
}
