#include <span>
#include <game/server/core/balance/tuning_store.h>
#include "mob_ai.h"

#include <scenarios/base/scenario_actors.h>

#include <game/server/gamecontext.h>
#include <game/server/entity_manager.h>
#include <generated/server_data.h>

#include <game/server/entities/character_bot.h>
#include <game/server/playerbot.h>
#include <game/server/core/components/quests/quest_manager.h>
#include <game/server/core/components/guilds/guild_data.h>
#include <game/server/core/components/tunes/tune_zone_manager.h>
#include <game/server/core/components/skills/entities/attack_teleport/attack_teleport.h>

CMobAI::CMobAI(MobBotInfo* pNpcInfo, CPlayerBot* pPlayer, CCharacterBotAI* pCharacter)
	: CBaseAI(pPlayer, pCharacter), m_pMobInfo(pNpcInfo) { }

bool CMobAI::CanDamage(CPlayer* pFrom)
{
	if(!pFrom->IsBot())
		return true;

	const auto* pFromBot = static_cast<CPlayerBot*>(pFrom);
	if(pFromBot && (pFromBot->GetBotType() == TYPE_BOT_EIDOLON || pFromBot->GetBotType() == TYPE_BOT_NPC))
		return true;

	if(const auto* pActor = pFromBot->GetActorState())
		return pActor->m_Behavior.m_Fight && pActor->IsEnemy(m_ClientID, m_pPlayer->GetBotMobID());

	return false;
}

void CMobAI::OnSpawn()
{
	m_EmotionStyle = EMOTE_ANGRY;

	if(m_pMobInfo->m_Boss)
	{
		EnableBotIndicator(POWERUP_WEAPON, WEAPON_HAMMER);
		GS()->ChatWorld(m_pMobInfo->m_WorldID, nullptr, "In your zone emerging {}!", m_pMobInfo->GetName());
		GS()->CreatePlayerSound(-1, SOUND_GAME_BOSS_RESPAWN);
		g_EventListenerManager.Notify<IEventListener::BossSpawn>(m_pPlayer);
	}
}

void CMobAI::OnGiveRandomEffect(int ClientID)
{
	CPlayer* pPlayer = GS()->GetPlayer(ClientID);
	if(!pPlayer)
		return;

	if(const auto* pBuff = m_pMobInfo->GetRandomDebuff())
	{
		pPlayer->m_Effects.Add(pBuff->getEffect(), pBuff->getTime(), pBuff->getChance(), true);
	}
}

void CMobAI::OnHandleTunning(CTuningParams* pTuning)
{
	// behavior slower
	if(m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_SLOWER))
	{
		pTuning->ApplyDiff(CTuneZoneManager::GetInstance().GetParams(ETuneZone::SLOW));
		m_pCharacter->m_TuneZoneOverride = (int)ETuneZone::SLOW;
	}
}

void CMobAI::OnRewardPlayer(CPlayer* pPlayer, vec2 Force) const
{
	const int ClientID = pPlayer->GetCID();
	const int MobLevel = m_pMobInfo->m_Level;
	const int PlayerLevel = pPlayer->Account()->GetLevel();
	const bool showMessages = pPlayer->GetItem(itShowDetailGainMessages)->IsEquipped();

	// grinding gold
	// Keep the runtime formula centralized and explicit for balance analysis.
	// Use floating-point level scaling before rounding; integer division here
	// would silently flatten the curve for every level between 20-level steps.
	{
		const float Power = (float)maximum(1, m_pMobInfo->m_Power);
		const float LevelScale = 1.0f + static_cast<float>(MobLevel) / TuningStore::Int("rewards.gold_level_div", 20);
		int goldGain = m_pPlayer->TargetGold() ? m_pPlayer->TargetGold() : maximum(1, round_to_int((TuningStore::Int("rewards.gold_k", 50) / 100.f) * sqrtf(Power) * LevelScale));
		pPlayer->Account()->GetBonusManager().ApplyBonuses(MultiplierType::Gold, &goldGain);

		if(showMessages)
			GS()->Chat(ClientID, "You gained {} gold.", goldGain);

		pPlayer->Account()->AddGold(goldGain, false);
	}

	// grinding materials
	{
		int materialGain = calculate_loot_gain(MobLevel, TuningStore::Int("rewards.material_divider", 10));
		pPlayer->Account()->GetBonusManager().ApplyBonuses(MultiplierType::MobDrop, &materialGain);
		pPlayer->GetItem(itMaterial)->Add(materialGain);
	}

	// grinding experience
	{
		int expGain = calculate_exp_gain(PlayerLevel, MobLevel);
		if(m_pPlayer->TargetGold())
		{
			const double Floor = MobLevel * TuningStore::Number("rewards.exp_floor", 5) / 100;
			expGain = static_cast<int>(std::clamp(std::max(Floor, expGain * m_pPlayer->TargetXpFactor()), 1., 1000000.));
		}
		const int expBonusDrop = maximum(expGain / TuningStore::Int("rewards.exp_bonus_div", 3), 1);
		pPlayer->Account()->GetBonusManager().ApplyBonuses(MultiplierType::Experience, &expGain);

		if(showMessages)
			GS()->Chat(ClientID, "You gained {} exp.", expGain);

		pPlayer->Account()->AddExperience(expGain, false);
		GS()->EntityManager()->DropPickup(m_pCharacter->m_Core.m_Pos, POWERUP_ARMOR, 0, expBonusDrop, (1 + rand() % 2), Force);
	}

	// drop item's
	{
		const float LuckyScale = 1.0f + pPlayer->Attributes().Chance(AttributeIdentifier::LuckyDropItem).value_or(0.f) / 100.0f;
		auto* pGuild = pPlayer->Account()->GetGuild();
		const float GuildDropChanceBonus = pGuild ? float(GUILD_PROGRESSION_PERCENT_PER_LEVEL * pGuild->GetProgressionLevel(GuildProgression::MobDropChance)) : 0.0f;

		for(int i = 0; i < MAX_DROPPED_FROM_MOBS; i++)
		{
			const int DropID = m_pMobInfo->m_aDropItem[i];
			int DropValue = m_pMobInfo->m_aValueItem[i];
			if(DropID <= 0 || DropValue <= 0)
				continue;

			const auto* pItemInfo = GS()->GetItemInfo(DropID);
			const float FinalChance = minimum(m_pMobInfo->m_aRandomItem[i] * LuckyScale + GuildDropChanceBonus, 100.0f);
			pPlayer->Account()->GetBonusManager().ApplyBonuses(MultiplierType::MobDrop, &DropValue);

			// currency -> direct inventory
			if(g_Config.m_SvDropCurrencyToInventory && pItemInfo->IsGroup(ItemGroup::Currency))
			{
				pPlayer->GetItem(DropID)->Add(DropValue);
				continue;
			}

			// item's -> direct inventory
			if(g_Config.m_SvDropDirectToInventory)
			{
				if(random_float(100.0f) < FinalChance)
					pPlayer->GetItem(DropID)->Add(DropValue);
				continue;
			}

			// pickup drop
			CItem DropItem;
			DropItem.SetID(DropID);
			DropItem.SetValue(DropValue);
			GS()->EntityManager()->RandomDropItem(m_pCharacter->m_Core.m_Pos, ClientID, FinalChance, DropItem, random_range_pos(Force, 4.0f));
		}
	}

	// skill points
	{
		float BaseChance = m_pMobInfo->m_Boss ? TuningStore::Int("progression.sp_drop_rare") : TuningStore::Int("progression.sp_drop_mob");
		const int LevelDifference = PlayerLevel - MobLevel;

		// check leveling difference
		if(LevelDifference > 0)
		{
			const int AdjustmentSteps = LevelDifference / 5;
			BaseChance -= BaseChance * (0.10f * AdjustmentSteps);
		}
		BaseChance = maximum(1.0f, BaseChance);

		// try generate chance
		if(random_float(100.f) <= BaseChance)
		{
			int SkillPointAmount = 1;
			pPlayer->Account()->GetBonusManager().ApplyBonuses(MultiplierType::SkillPointDrop, &SkillPointAmount);
			CPlayerItem* pPlayerItem = pPlayer->GetItem(itSkillPoint);
			pPlayerItem->Add(SkillPointAmount);
			GS()->Chat(ClientID, "Skill points increased. Now you have '{} SP'!", pPlayerItem->GetValue());
		}
	}

	// append defeat mob progress
	GS()->Core()->QuestManager()->TryAppendDefeatProgress(pPlayer, m_pMobInfo->m_BotID);
}

void CMobAI::OnTargetRules(float Radius)
{
	// Players and their eidolons compete on equal terms by distance.
	CPlayer* pTarget = FindClosestAttackablePlayerOrEidolon(Radius);
	if(!pTarget)
	{
		// Keep the existing fallback for other hostile bots (e.g. guardians).
		pTarget = SearchPlayerBotCondition(Radius, [&](CPlayerBot* pCandidate)
		{
			return pCandidate->GetBotType() != TYPE_BOT_EIDOLON &&
				m_pCharacter->IsAllowedPVP(pCandidate->GetCID());
		});
	}
	if(pTarget)
		m_Target.Set(pTarget->GetCID(), 100);
}

void CMobAI::Process()
{
	// handle behaviors
	bool Asleep = false;
	HandleBehaviors(&Asleep);
	HandleAmbientChat();
	if(Asleep)
		return;

	HandleSkillBehaviors();

	// limit moving — the mob may walk only inside its wander radius around the
	// respawn point; crossing it teleports the mob back.
	// Wander radius is independent of the active radius: if it is not set (0),
	// the teleport-back limit is off.
	if (m_pMobInfo->m_LimitMoving && m_pMobInfo->m_WanderRadius > 0.f
		&& distance(m_pCharacter->SpawnPosition(), m_pCharacter->m_Core.m_Pos) > m_pMobInfo->m_WanderRadius)
	{
		GS()->CreateBirthdayEffect(m_pCharacter->m_Core.m_Pos);
		GS()->EntityManager()->FlyingPoint(m_pCharacter->m_Core.m_Pos, m_ClientID, vec2(0.5f, 0.5f), WEAPON_LASER);
		m_pCharacter->ChangePosition(m_pCharacter->SpawnPosition());
	}

	// update — the mob becomes active only inside its field of view (active radius).
	if(!m_BehaviorNeutral)
	{
		const float ActiveRadius = m_pMobInfo->m_ActiveRadius > 0.f
			? m_pMobInfo->m_ActiveRadius
			: static_cast<float>(g_Config.m_SvMapDistanceActveBot);
		m_pCharacter->UpdateTarget(ActiveRadius);

		if(const auto* pTargetChar = GS()->GetPlayerChar(m_Target.GetCID()))
		{
			m_pPlayer->m_TargetPos = pTargetChar->GetPos();
			m_pCharacter->Fire();
		}
		else
		{
			m_pPlayer->m_TargetPos.reset();
		}
	}

	m_pCharacter->SelectWeaponAtRandomInterval();
	m_pCharacter->Move();

	if(m_pMobInfo->m_Boss)
	{
		ShowHealth();
	}
}

void CMobAI::HandleAmbientChat()
{
	if(!m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_AMBIENT_CHAT))
		return;

	// evaluate once per second randomize
	if(Server()->Tick() % Server()->TickSpeed() != 0)
		return;

	if(random_float(100.0f) > 1.5f)
		return;

	// search active player
	const float ActiveDistance = maximum(m_pPlayer->GetActiveDistance(), 200.f);
	const auto* pObserver = SearchPlayerCondition(ActiveDistance, [](const CPlayer* pCandidate)
	{
		return pCandidate && pCandidate->GetCharacter() && !pCandidate->GetCharacter()->m_Core.m_DamageDisabled;
	});
	if(!pObserver)
		return;

	// openers
	static constexpr const char* s_apOpeners[] = {
		"Rrr", "Grr", "Khh", "Hss", "Skrr", "Awooo", "Ugh", "Graw", "Sss-sss", "Hrrm"
	};

	// moods
	static constexpr const char* s_apMoods[] = {
		"angrily", "silently", "viciously", "calmly", "hungrily", "nervously", "steadily"
	};

	// action
	static constexpr const char* s_apActions[] = {
		"protects this land",
		"hunts nearby strangers",
		"sniffs the air for danger",
		"watches every movement",
		"waits for the next victim",
		"guards its territory",
		"sharpens its claws",
		"scans the horizon",
		"bares its teeth at the shadows",
		"stalks through the tall grass",
		"prepares for an ambush",
		"listens to the wind"
	};

	// ending
	static constexpr const char* s_apEndings[] = {
		"carefully.",
		"with rage.",
		"without fear.",
		"and does not sleep.",
		"until the battle begins.",
		"under the moonlight.",
		"ignoring the pain.",
		"ready to strike.",
		"searching for blood.",
		"with glowing eyes.",
		"shaking the ground."
	};

	// random elements
	const char* pOpener = s_apOpeners[rand() % (std::size(s_apOpeners))];
	const char* pMood = s_apMoods[rand() % (std::size(s_apMoods))];
	const char* pAction = s_apActions[rand() % (std::size(s_apActions))];
	const char* pEnding = s_apEndings[rand() % (std::size(s_apEndings))];

	// randomize structure
	std::string ChatText;
	int Layout = rand() % 3;

	if(Layout == 0)
		ChatText = fmt_default("{~}... {~} {~} {~}", pOpener, m_pMobInfo->GetName(), pAction, pEnding);
	else if(Layout == 1)
		ChatText = fmt_default("{~}! {~} {~} {~} {~}", pOpener, m_pMobInfo->GetName(), pMood, pAction, pEnding);
	else
		ChatText = fmt_default("{~} {~}... {~}", m_pMobInfo->GetName(), pAction, pEnding);

	GS()->SendChatRadius(false, m_ClientID, CHAT_ALL, ActiveDistance, ChatText.c_str());
}

void CMobAI::HandleBehaviors(bool* pbAsleep)
{
	// behavior poisonous
	if(m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_POISONOUS) &&
		(m_BehaviorPoisonedNextTick < Server()->Tick()))
	{
		const auto Theta = random_float(0.0f, 2.0f * pi);
		const auto Distance = 32.f + sqrt(random_float()) * 128.f;
		const auto RandomPosition = m_pCharacter->m_Core.m_Pos + vec2(Distance * cos(Theta), Distance * sin(Theta));

		// give poison effect
		if(!GS()->Collision()->CheckPoint(RandomPosition))
		{
			CEntity* apFound[8];
			const int NumFound = GS()->m_World.FindEntities(RandomPosition, 64.f, apFound, 8, CGameWorld::ENTTYPE_CHARACTER);
			const auto vEntities = std::span(apFound, NumFound);
			for(auto* pEnt : vEntities)
			{
				auto* pTarget = dynamic_cast<CCharacter*>(pEnt);
				if(pTarget && pTarget->IsAllowedPVP(m_ClientID))
				{
					pTarget->GetPlayer()->m_Effects.Add(EFFECT_NAME_POISON, Server()->TickSpeed() * 5, 100.f, true);
				}
			}
			GS()->CreateDeath(RandomPosition, m_ClientID);
		}

		m_BehaviorPoisonedNextTick = Server()->Tick() + (5 + rand() % 40);
	}

	// behavior neutral
	m_BehaviorNeutral = false;
	if(m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_NEUTRAL) &&
		(m_pPlayer->m_aPlayerTick[LastDamage] + (Server()->TickSpeed() * 5)) < Server()->Tick())
	{
		m_BehaviorNeutral = true;
	}

	// behavior sleepy
	if(m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_SLEEPY) &&
		(m_pPlayer->m_aPlayerTick[LastDamage] + (Server()->TickSpeed() * 5)) < Server()->Tick())
	{
		if(Server()->Tick() % Server()->TickSpeed() == 0)
		{
			GS()->SendEmoticon(m_ClientID, EMOTICON_ZZZ);
			m_pCharacter->SetEmote(EMOTE_BLINK, 2, false);
		}
		(*pbAsleep) = true;
	}
}

int CMobAI::GetPercentValue(int MaxValue, int Percent)
{
	return maximum(1, translate_to_percent_rest(MaxValue, Percent));
}

void CMobAI::HandleSkillBehaviors()
{
	// recovery mana
	if(Server()->Tick() % (Server()->TickSpeed() * 3) == 0)
	{
		if(m_pPlayer->GetMana() < m_pPlayer->GetMaxMana())
			m_pCharacter->IncreaseMana(m_pPlayer->GetMaxMana() / 10);
	}

	// check next skill tick
	if(m_BehaviorSkillNextTick > Server()->Tick())
		return;

	std::array<bool(CMobAI::*)(), 4> aSkillActions = {
		&CMobAI::TryUseBaseSkill,
		&CMobAI::TryUseHealerSkill,
		&CMobAI::TryUseTankSkill,
		&CMobAI::TryUseDpsSkill,
	};

	// randomize the order every cycle.
	for(size_t i = 0; i < aSkillActions.size(); i++)
	{
		const size_t SwapIndex = i + (size_t)(rand() % (int)(aSkillActions.size() - i));
		std::swap(aSkillActions[i], aSkillActions[SwapIndex]);
	}

	bool UsedSkill = false;
	for(const auto& pAction : aSkillActions)
	{
		if((this->*pAction)())
		{
			UsedSkill = true;
			break;
		}
	}

	const int CooldownSeconds = UsedSkill ? (2 + rand() % 5) : 1;
	m_BehaviorSkillNextTick = Server()->Tick() + (Server()->TickSpeed() * CooldownSeconds);
}

bool CMobAI::TryUseManaAndShowText(int ManaCost, const char* pText, int TextSize)
{
	if(!m_pCharacter->TryUseMana(ManaCost))
		return false;

	GS()->EntityManager()->Text(m_pCharacter->GetPos() + vec2(0, -96), TextSize, pText);
	return true;
}

bool CMobAI::TryUseBaseSkill()
{
	if(!m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_BASE_SKILLS))
		return false;

	const int MaxHealth = m_pPlayer->GetMaxHealth();
	if(MaxHealth <= 0 || m_pCharacter->Health() > GetPercentValue(MaxHealth, 85))
		return false;

	const int ManaCost = GetPercentValue(m_pPlayer->GetMaxMana(), 8);
	if(TryUseManaAndShowText(ManaCost, "MOB CURE"))
	{
		const int Heal = ManaCost + GetPercentValue(ManaCost, 60);
		m_pCharacter->IncreaseHealth(Heal);
		return true;
	}

	return false;
}

bool CMobAI::TryUseHealerSkill()
{
	if(!m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_HEALER_SKILLS))
		return false;

	const auto SelfMaxHealth = m_pPlayer->GetMaxHealth();
	const bool NeedSelfHeal = SelfMaxHealth > 0 && m_pCharacter->Health() <= GetPercentValue(SelfMaxHealth, 70);
	bool NeedPartyHeal = false;

	CEntity* apFound[32];
	const int NumFound = GS()->m_World.FindEntities(m_pCharacter->GetPos(), 280.f, apFound, 32, CGameWorld::ENTTYPE_CHARACTER);
	const auto vEntities = std::span(apFound, NumFound);
	for(auto* pEnt : vEntities)
	{
		auto* pNearby = dynamic_cast<CCharacter*>(pEnt);
		if(!pNearby || pNearby == m_pCharacter || !pNearby->GetPlayer() || !pNearby->GetPlayer()->IsBot())
			continue;

		// Only support allies in party-heal check.
		if(pNearby->IsAllowedPVP(m_ClientID))
			continue;

		const auto NearbyMaxHealth = pNearby->GetPlayer()->GetMaxHealth();
		if(NearbyMaxHealth > 0 && pNearby->Health() <= GetPercentValue(NearbyMaxHealth, 60))
		{
			NeedPartyHeal = true;
			break;
		}
	}

	if(!NeedSelfHeal && !NeedPartyHeal)
		return false;

	const int ManaCost = GetPercentValue(m_pPlayer->GetMaxMana(), 50);
	if(TryUseManaAndShowText(ManaCost, "MOB HEALER"))
	{
		const auto Radius = 128.f;
		const auto Lifetime = 5 * Server()->TickSpeed();
		const auto HealPerTick = maximum(1, ManaCost / 2);
		GS()->EntityManager()->HealingRift(m_ClientID, m_pCharacter->GetPos(), Radius, 400.f, Lifetime, 1.5f, 2, HealPerTick, 6, 3, nullptr);
		return true;
	}

	return false;
}

bool CMobAI::TryUseTankSkill()
{
	if(!m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_TANK_SKILLS))
		return false;

	const int MaxMana = m_pPlayer->GetMaxMana();
	if(MaxMana <= 0)
		return false;

	const int MaxHealth = m_pPlayer->GetMaxHealth();
	const bool NeedProtection = MaxHealth > 0 && m_pCharacter->Health() <= GetPercentValue(MaxHealth, 65);
	if(NeedProtection)
	{
		const int ManaCost = GetPercentValue(MaxMana, 10);
		if(TryUseManaAndShowText(ManaCost, "MOB TANK"))
		{
			GS()->EntityManager()->LastStand(m_ClientID, m_pCharacter->GetPos(), 192.f, maximum(1, ManaCost / 2));
			return true;
		}
		return false;
	}

	// provoke-style aggro usage when there is no active target.
	if(m_Target.IsEmpty())
	{
		const int ManaCost = GetPercentValue(MaxMana, 5);
		return TryUseManaAndShowText(ManaCost, "U NOOB", 40);
	}

	return false;
}

bool CMobAI::TryUseDpsSkill()
{
	if(!m_pMobInfo->HasBehaviorFlag(MOBFLAG_BEHAVIOR_DPS_SKILLS))
		return false;

	const auto* pTargetChar = GS()->GetPlayerChar(m_Target.GetCID());
	if(!pTargetChar || distance(m_pCharacter->GetPos(), pTargetChar->GetPos()) > 512.f)
		return false;

	const int ManaCostAtackTeleport = GetPercentValue(m_pPlayer->GetMaxMana(), 10);
	const int ManaCostFlameWall = GetPercentValue(m_pPlayer->GetMaxMana(), 25);

	if(rand() % 2 == 0 && TryUseManaAndShowText(ManaCostAtackTeleport, "MOB ATTACK TELEPORT"))
	{
		const int DamageBonusPct = clamp(m_pMobInfo->m_Power / 8, 1, 30);
		const vec2 Dir = normalize(pTargetChar->GetPos() - m_pCharacter->GetPos());
		new CAttackTeleport(&GS()->m_World, m_pCharacter->GetPos(), m_pPlayer, DamageBonusPct, Dir);
		return true;
	}

	if(TryUseManaAndShowText(ManaCostFlameWall, "MOB FLAME WALL"))
	{
		const float Radius = 180.0f;
		const int Lifetime = 2 * Server()->TickSpeed();
		GS()->EntityManager()->FlameWall(m_ClientID, m_pCharacter->GetPos(), Radius, Lifetime, 1, 0.45f);
		GS()->EntityManager()->Text(m_pCharacter->GetPos() + vec2(0, -96), 30, "MOB DPS");
		return true;
	}

	return false;
}

void CMobAI::ShowHealth() const
{
	const int BotID = m_pPlayer->GetBotID();
	const int Health = m_pPlayer->GetHealth();
	const int StartHealth = m_pPlayer->GetMaxHealth();
	const float Percent = translate_to_percent((float)StartHealth, (float)Health);
	std::string ProgressBar = mystd::string::progressBar(100, (int)Percent, 10, "\u25B0", "\u25B1");

	for(const auto& [ClientID, Damage] : m_pCharacter->GetListDmgPlayers())
	{
		if(GS()->GetPlayer(ClientID, true))
		{
			GS()->Broadcast(ClientID, BroadcastPriority::GamePriority, 100, "{} {}({}/{})",
				DataBotInfo::ms_aDataBot[BotID].m_aNameBot, ProgressBar.c_str(), Health, StartHealth);
		}
	}
}
