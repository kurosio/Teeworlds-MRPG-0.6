/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "playerbot.h"
#include "core/balance/mob_scaling.h"
#include "core/balance/tuning_store.h"

#include <game/server/core/balance/balance.h>
#include "gamecontext.h"

#include "entities/character_bot.h"
#include "worldmodes/dungeon/dungeon.h"

#include "core/components/bots/bot_manager.h"
#include "core/scenarios/base/scenario_actors.h"
#include "core/scenarios/managers/scenario_player_manager.h"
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
	if(m_BotType != TYPE_BOT_ACTOR)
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

void CPlayerBot::InitBotMobInfo(const MobBotInfo& elem)
{
	if(m_BotType == TYPE_BOT_MOB)
		m_MobInfo = elem;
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
	if(m_pCharacter)
	{
		if(m_pCharacter->IsAlive())
		{
			if(m_BotType == TYPE_BOT_EIDOLON)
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

	return GS()->GetPlayer(m_MobID);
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
	return GS()->m_World.IsBotActive(m_ClientID);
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

	const int SyncPercentSize = maximum(1, translate_to_percent_rest(AttributeValue + PowerLevel, Percent));
	return SyncPercentSize;
}

// Fix the reference player at spawn. Changing equipment or moving away mid-fight
// must not heal the mob or reroll its reward.
void CPlayerBot::PrepareTargetFight(vec2 Spawn)
{
	m_TargetHpPower = m_TargetDamagePower = m_TargetGold = 0;
	m_TargetXpFactor = 1.;
	const bool Quest = m_BotType == TYPE_BOT_QUEST_MOB;
	if((!Quest && m_BotType != TYPE_BOT_MOB) || !TuningStore::Targets())
		return;

	CPlayer *pNearest = nullptr;
	float Best = std::numeric_limits<float>::max();
	for(int i = 0; i < MAX_PLAYERS; ++i)
	{
		auto *p = GS()->GetPlayer(i, true, true);
		if(!p || !p->GetCharacter() || (Quest && !m_QuestMobInfo.m_ActiveForClient[i]))
			continue;
		const float Distance = distance(Spawn, p->GetCharacter()->GetPos());
		if(Distance < Best)
		{
			Best = Distance;
			pNearest = p;
		}
	}
	if(!pNearest)
		return;

	using A = AttributeIdentifier;
	const auto Chance = [&](A Id) { return pNearest->GetTotalAttributeChance(Id).value_or(0) / 100.; };
	double Equipment = 0;
	for(int i = 0; i < static_cast<int>(ItemType::NUM_EQUIPPED); ++i)
	{
		const auto Item = pNearest->GetEquippedSlotItemID(static_cast<ItemType>(i));
		if(!Item)
			continue;
		auto *pItem = pNearest->GetItem(*Item);
		if(!pItem || pItem->GetDurability() <= 0)
			continue;
		for(const auto &Attr : pItem->Info()->GetAttributes())
			Equipment += double(pItem->GetEnchantAttributeValue(Attr.GetID())) * Attr.Info()->GetUpgradePrice();
	}
	const int Level = std::max(pNearest->Account()->GetLevel(), TuningStore::Int("mobs.level_floor", 15));
	const double Dps = std::max(1, pNearest->GetTotalAttributeValue(A::DMG)) * std::max(1., Chance(A::AttackSPD)) *
		(1 + Chance(A::Crit) * pNearest->GetTotalAttributeValue(A::CritDMG) / 100.);
	const double Ehp = std::max(1, pNearest->GetMaxHealth()) * (1 + Chance(A::Vampirism));
	const bool Dungeon = GS()->IsWorldType(WorldType::Dungeon);
	const auto Fight = MobScaling::Calculate({Dps, Ehp, Equipment / TuningStore::Curve("targets.player_power_curve", Level, 1)},
		Quest ? "quest" : Dungeon ? "dungeon" : m_MobID < 0 ? "scenario" : "map",
		Quest ? "quest" : m_MobInfo.m_Profile.empty() ? (m_MobInfo.m_Boss ? "boss" : "trash") : m_MobInfo.m_Profile,
		Quest ? 100 : m_MobInfo.m_Scale, Quest ? 1 : m_MobInfo.m_PartySize, m_MobInfo.m_Tier, m_MobInfo.m_Depth);
	const int Base = Quest ? m_QuestMobInfo.m_AttributePower : m_MobInfo.m_Power;
	const int Min = TuningStore::Int("mobs.min_power", 1);
	const int Cap = static_cast<int>(std::clamp(Base * TuningStore::Number("mobs.power_cap", 300) / 100,
		double(Min), TuningStore::Number("mobs.max_power", 10000)));
	const auto Inverse = [&](A Id, double Value) {
		int Low = Min, High = Cap;
		while(Low < High)
		{
			const int Mid = Low + (High - Low) / 2;
			if(CalculateAttribute(Id, Mid, false) < Value)
				Low = Mid + 1;
			else
				High = Mid;
		}
		return Low;
	};
	m_TargetHpPower = Inverse(A::HP, Fight.Hp - Balance::Get().GetAttributeBase(A::HP));
	m_TargetDamagePower = Inverse(A::DMG, Fight.Damage);
	// Never pay for power that did not fit below the actor cap.
	const double Hp = CalculateAttribute(A::HP, m_TargetHpPower, false) + Balance::Get().GetAttributeBase(A::HP);
	const double Damage = CalculateAttribute(A::DMG, m_TargetDamagePower, false);
	const double ActualThreat = std::min(Fight.Threat, std::sqrt(Hp * Damage));
	const double Paid = Fight.Gold * std::pow(ActualThreat / Fight.Threat, TuningStore::Number("rewards.reward_exponent", 85) / 100);
	m_TargetGold = static_cast<int>(std::clamp(std::round(Paid), 1., 1000000.));
	const double Expected = TuningStore::Curve("targets.player_power_curve", m_MobInfo.m_Level, 1);
	m_TargetXpFactor = std::sqrt(ActualThreat / Expected);
}

int CPlayerBot::GetTotalRawAttributeValue(AttributeIdentifier ID) const
{
	if(m_TargetHpPower && (ID == AttributeIdentifier::HP || ID == AttributeIdentifier::DMG))
		return CalculateAttribute(ID, ID == AttributeIdentifier::HP ? m_TargetHpPower : m_TargetDamagePower, false);
	int AttributeValue = 10;

	if(m_BotType == TYPE_BOT_EIDOLON)
	{
		const auto* pOwner = GetEidolonOwner();
		AttributeValue = CalculateAttribute(ID, pOwner->GetTotalAttributeValue(AttributeIdentifier::EidolonPWR), false);
	}
	else if(m_BotType == TYPE_BOT_MOB)
	{
		const int PowerMob = m_MobInfo.m_Power;
		const bool IsBoss = m_MobInfo.m_Boss;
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
		if(!pOwner || !pOwner->GetCharacter())
			return;

		if(auto EquippedItemIdOpt = pOwner->GetEquippedSlotItemID(ItemType::EquipEidolon);
			EquippedItemIdOpt && *EquippedItemIdOpt == m_EidolonItemID)
		{
			auto* pOwnerItem = pOwner->GetItem(*EquippedItemIdOpt);
			if(pOwnerItem->GetDurability() <= 0)
				return;

			FinalSpawnPos = pOwner->GetCharacter()->GetPos();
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
	if(FinalSpawnPos.has_value())
	{
		PrepareTargetFight(*FinalSpawnPos);
		const int AllocMemoryCell = m_ClientID + GS()->GetWorldID() * MAX_CLIENTS;
		m_pCharacter = new(AllocMemoryCell) CCharacterBotAI(&GS()->m_World);
		const bool Spawned = m_pCharacter->Spawn(this, *FinalSpawnPos);
		if(Spawned)
		{
			GS()->CreatePlayerSpawn(*FinalSpawnPos, GetMaskVisibleForClients());
		}
		else
		{
			delete m_pCharacter;
			m_pCharacter = nullptr;
		}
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

	// an actor always holds a hammer: a fighting actor whose database bot carries no weapon can
	// still strike (FireHammer() needs an equipped hammer item)
	if(m_BotType == TYPE_BOT_ACTOR && EquipID == ItemType::EquipHammer)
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
		case TYPE_BOT_EIDOLON: return Server()->GetClientWorldID(m_MobID);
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

		if(pPlayerOwner && m_TargetPos.has_value())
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
