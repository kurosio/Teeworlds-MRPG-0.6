#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ACTIONS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ACTIONS_H

#include <scenarios/base/scenario_base.h>

#include <generated/server_data.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include "base.h"

/**
 * @file actions.h
 * @brief Components that do something and are done — they call Finish() in their first hook.
 *
 * They never decide *when* the step ends: the step ends because the action completed, or
 * because the step timer ran out. A look that has to survive the whole step (follow_camera)
 * is here as well: it changes what the participants see, it does not wait for anything.
 *
 * Doors, group settings and "complete the scenario" components belong here too — the file is
 * split by *kind* of component, so a new effect component goes to the end of the matching
 * section instead of creating a file of its own.
 *
 * Waiting components (timers, conditions, objectives, mob waves, chat gates) are in
 * conditions.h; the bases are in base.h.
 */

// -------------------------------------------------------
// Presentation
// -------------------------------------------------------

/**
 * @class ScenarioMessageComponent
 * @brief A component responsible for sending messages to scenario participants.
 *
 * It can deliver both standard in-game chat messages and on-screen "broadcast" messages.
 * The component is configured via a JSON object with the following fields:
 * @param mode (string): Determines where the message is sent. Can be "chat", "broadcast", or "full".
 * @param text (string): The content of the message to be sent.
 *
 * The component executes its logic immediately upon starting and then finishes.
 */
class ScenarioMessageComponent final : public PlayerAwareComponent
{
	std::string m_Broadcast {};
	std::string m_Chat {};

public:
	explicit ScenarioMessageComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		const auto Mode = j.value("mode", "");
		if(Mode == "broadcast" || Mode == "full")
			m_Broadcast = j.value("text", "");
		if(Mode == "chat" || Mode == "full")
			m_Chat = j.value("text", "");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "message";

private:
	void OnStartImpl() override
	{
		const int Time = std::max(GetExecutionTimeTick(), Server()->TickSpeed());
		ForEachScenarioPlayer([this, Time](CPlayer* pPlayer)
		{
			if(!m_Chat.empty())
				GS()->Chat(pPlayer->GetCID(), m_Chat.c_str());

			if(!m_Broadcast.empty())
				GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::TitleInformation, Time, m_Broadcast.c_str());
		});
		Finish();
	}
};

/**
 * @class ScenarioEmoteComponent
 * @brief A component that plays an emote and optional emoticon for all participants.
 */
class ScenarioEmoteComponent final : public PlayerAwareComponent
{
	int m_EmoteType {};
	int m_EmoticonType {};

public:
	explicit ScenarioEmoteComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_EmoteType = j.value("emote_type", (int)EMOTE_NORMAL);
		m_EmoticonType = j.value("emoticon_type", -1);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "emote";

private:
	void OnStartImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			// both the emote and the emoticon need a live character, as before
			auto* pChr = pPlayer->GetCharacter();
			if(!pChr)
				return;

			pChr->SetEmote(m_EmoteType, 1, false);
			if(m_EmoticonType >= 0)
				GS()->SendEmoticon(pPlayer->GetCID(), m_EmoticonType);
		});
		Finish();
	}
};

/**
 * @class ScenarioFollowCameraComponent
 * @brief A component that locks the camera of all participating players onto a specific world position.
 */
class ScenarioFollowCameraComponent final : public PlayerAwareComponent
{
	vec2 m_Pos {};
	bool m_Smooth {};

public:
	explicit ScenarioFollowCameraComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Pos = j.value("position", vec2 {});
		m_Smooth = j.value("smooth", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "follow_camera";

private:
	void OnActiveImpl() override
	{
		if(GetExecutionTimeTick() <= 0)
		{
			Finish();
			return;
		}

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			pPlayer->LockedView().ViewLock(m_Pos, m_Smooth);
		});
	}

	void OnEndImpl() override
	{
		ForEachScenarioPlayer([](CPlayer* pPlayer)
		{
			pPlayer->LockedView().Reset();
		});
	}
};

// -------------------------------------------------------
// Player actions
// -------------------------------------------------------

/**
 * @class ScenarioTeleportComponent
 * @brief A component that teleports all participating players to a new position.
 *
 * The teleport happens only when every participant has a character, so a group is not
 * split by a player that is still spawning.
 */
class ScenarioTeleportComponent final : public PlayerAwareComponent
{
	vec2 m_NewPos {};

public:
	explicit ScenarioTeleportComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_NewPos = j.value("position", vec2 {});
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "teleport";

private:
	void OnActiveImpl() override
	{
		const auto Participants = GetParticipants();

		// a participant that is still spawning would be left behind: wait for him
		if(Participants.Any([](CPlayer* pPlayer) { return pPlayer->GetCharacter() == nullptr; }))
			return;

		Participants.ForEach([this](CPlayer* pPlayer)
		{
			if(auto* pChr = pPlayer->GetCharacter())
				pChr->ChangePosition(m_NewPos);
		});
		Finish();
	}
};

/**
 * @class ScenarioMovingDisableComponent
 * @brief A component that enables or disables movement for all participants.
 */
class ScenarioMovingDisableComponent final : public PlayerAwareComponent
{
	bool m_State {};

public:
	explicit ScenarioMovingDisableComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_State = j.value("state", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "moving_disable";

private:
	void OnActiveImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			if(auto* pChr = pPlayer->GetCharacter(); pChr)
				pChr->MovingDisable(m_State);
		});
		Finish();
	}
};

/**
 * @class ScenarioRestoreResourcesComponent
 * @brief A component that restores health, mana and ammunition of all participants.
 */
class ScenarioRestoreResourcesComponent final : public PlayerAwareComponent
{
	bool m_RestoreHealth {};
	bool m_RestoreMana {};
	bool m_RestoreAmmo {};

public:
	explicit ScenarioRestoreResourcesComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_RestoreHealth = j.value("restore_hp", true);
		m_RestoreMana = j.value("restore_mp", true);
		m_RestoreAmmo = j.value("restore_ammo", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "restore_resources";

private:
	void OnStartImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			auto* pChr = pPlayer->GetCharacter();
			if(!pChr)
				return;

			if(m_RestoreHealth)
				pChr->IncreaseHealth(pPlayer->GetMaxHealth());
			if(m_RestoreMana)
				pChr->IncreaseMana(pPlayer->GetMaxMana());
			if(m_RestoreAmmo)
			{
				const int MaxAmmo = 10 + pPlayer->GetTotalAttributeValue(AttributeIdentifier::Ammo);
				for(int Weapon = WEAPON_GUN; Weapon < NUM_WEAPONS; Weapon++)
					pChr->GiveWeapon(Weapon, MaxAmmo);
			}
		});
		Finish();
	}
};

// -------------------------------------------------------
// Quests
// -------------------------------------------------------

/**
 * @class ScenarioQuestActionComponent
 * @brief Accepts or resets a quest for every participant.
 */
class ScenarioQuestActionComponent final : public PlayerAwareComponent
{
	enum class EAction { Reset, Accept };

	int m_QuestID {};
	EAction m_Action { EAction::Reset };

public:
	explicit ScenarioQuestActionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_QuestID = j.value("quest_id", -1);
		m_Action = j.value("action", "reset") == "accept" ? EAction::Accept : EAction::Reset;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "quest_action";

private:
	void OnStartImpl() override
	{
		if(m_QuestID <= 0)
		{
			Finish();
			return;
		}

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			auto* pQuest = pPlayer->GetQuest(m_QuestID);
			if(!pQuest)
				return;

			if(m_Action == EAction::Reset)
			{
				pQuest->Reset();
				return;
			}

			if(pQuest->IsAccepted())
				pQuest->Reset();
			pQuest->Accept();
		});
		Finish();
	}
};

// -------------------------------------------------------
// Doors
// -------------------------------------------------------

/**
 * @class ScenarioDoorComponent
 * @brief Creates or removes a door of the scenario — one implementation for every kind.
 *
 * A door belongs to the scenario and is addressed by `key`, so one step can create it and a
 * later step can remove it. Who the door blocks (and who sees it) is decided by the scenario:
 * the participants of a single-player scenario, of a dungeon or of a world.
 *
 * @code{.json}
 * { "type": "universal_door_control", "key": "door_1_1",
 *   "position": { "x": 1049, "y": 1009 }, "action": "create" }
 * { "type": "universal_door_control", "key": "door_1_1", "action": "remove",
 *   "next_step_id": "part_1_2" }
 * @endcode
 *
 * JSON fields: `key` (string, required), `position` (vec2, used by "create"), `action`
 * ("create" default, or "remove").
 */
class ScenarioDoorComponent : public PlayerAwareComponent
{
	enum class EAction { Create, Remove };

	std::string m_Key {};
	vec2 m_Position {};
	EAction m_Action { EAction::Create };

public:
	explicit ScenarioDoorComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Key = j.value("key", "");
		m_Position = j.value("position", vec2 {});
		m_Action = j.value("action", "create") == "remove" ? EAction::Remove : EAction::Create;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_door_control";

private:
	void OnStartImpl() override
	{
		// an anonymous door could never be removed again
		if(m_Key.empty())
		{
			Finish();
			return;
		}

		if(m_Action == EAction::Create)
			Scenario()->CreateDoor(m_Key, m_Position);
		else
			Scenario()->RemoveDoor(m_Key);

		Finish();
	}
};

/**
 * @brief The very same door under the JSON name the dungeon blueprints already use.
 *
 * Only the name differs: the fields (`key`, `position`, `action`) and the behaviour are
 * identical, so the two names never drift apart. The name is a dungeon one, so the type itself
 * is a dungeon type — a tutorial or a world event uses `universal_door_control`.
 */
class DungeonDoorControlComponent final : public ScenarioDoorComponent
{
public:
	explicit DungeonDoorControlComponent(const nlohmann::json& j)
		: ScenarioDoorComponent(j) { }

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dungeon_door_control";
	//! Dungeon only, see scenario_kind.h.
	static constexpr int SceneKinds = SCENEKIND_DUNGEON;
};

// -------------------------------------------------------
// Group, world and scenario flags
// -------------------------------------------------------

/**
 * @class ScenarioGroupFlagsComponent
 * @brief Enables or disables interaction rules between the participants (damage, collision,
 * hooking, pvp) for the rest of the scenario — for one player they simply never trigger.
 *
 * JSON fields: disable_group_damage, disable_group_collision, disable_group_hooking,
 * disable_group_pvp.
 */
class ScenarioGroupFlagsComponent final : public PlayerAwareComponent
{
	int m_FlagsToApply { ScenarioBase::SCENARIOFLAG_NONE };

public:
	explicit ScenarioGroupFlagsComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		if(j.value("disable_group_damage", false))
			m_FlagsToApply |= ScenarioBase::SCENARIOFLAG_DISABLE_GROUP_DAMAGE;
		if(j.value("disable_group_collision", false))
			m_FlagsToApply |= ScenarioBase::SCENARIOFLAG_DISABLE_GROUP_COLLISION;
		if(j.value("disable_group_hooking", false))
			m_FlagsToApply |= ScenarioBase::SCENARIOFLAG_DISABLE_GROUP_HOOKING;
		if(j.value("disable_group_pvp", false))
			m_FlagsToApply |= ScenarioBase::SCENARIOFLAG_DISABLE_GROUP_PVP;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "set_group_flags";
	//! Group state of a run of several participants, see scenario_kind.h.
	static constexpr int SceneForms = SCENARIOFORM_GROUP;

private:
	void OnStartImpl() override
	{
		Scenario()->SetScenarioFlags(m_FlagsToApply);
		Finish();
	}
};

/**
 * @class ScenarioGroupLivesComponent
 * @brief Sets, adds or subtracts the lives of the participants.
 *
 * JSON fields: action (set/add/sub), value (int). Not final on purpose: the legacy world name
 * exposes the same behaviour (see WorldGroupLivesComponent below).
 */
class ScenarioGroupLivesComponent : public PlayerAwareComponent
{
	enum class EAction { Set, Add, Subtract };

	EAction m_Action { EAction::Set };
	int m_Value {};

public:
	explicit ScenarioGroupLivesComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		const auto Action = j.value("action", "set");
		m_Value = j.value("value", 0);
		if(Action == "add")
			m_Action = EAction::Add;
		else if(Action == "sub" || Action == "subtract")
			m_Action = EAction::Subtract;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "set_group_lives";
	//! Group state of a run of several participants, see scenario_kind.h.
	static constexpr int SceneForms = SCENARIOFORM_GROUP;

private:
	void OnStartImpl() override
	{
		switch(m_Action)
		{
			case EAction::Set: Scenario()->SetLives(m_Value); break;
			case EAction::Add: Scenario()->AddLives(m_Value); break;
			case EAction::Subtract: Scenario()->AddLives(-m_Value); break;
		}
		Finish();
	}
};

/**
 * @class ScenarioGroupSpawnComponent
 * @brief Sets the respawn point of the participants or resets it.
 *
 * JSON fields: position (vec2), enable_spawn (bool).
 */
class ScenarioGroupSpawnComponent final : public PlayerAwareComponent
{
	bool m_EnableSpawn {};
	vec2 m_SpawnPos {};

public:
	explicit ScenarioGroupSpawnComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_SpawnPos = j.value("position", vec2 {});
		m_EnableSpawn = j.value("enable_spawn", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "set_group_spawn";
	//! Group state of a run of several participants, see scenario_kind.h.
	static constexpr int SceneForms = SCENARIOFORM_GROUP;

private:
	void OnStartImpl() override
	{
		if(m_EnableSpawn)
			Scenario()->SetSpawnPos(m_SpawnPos);
		else
			Scenario()->ResetSpawnPos();

		Finish();
	}
};

/**
 * @class WorldGroupLivesComponent
 * @brief Sets, adds or subtracts the lives under the legacy world name.
 *
 * Same behaviour as set_group_lives, registered under the legacy name that the world
 * blueprints in server_data already use. The JSON contract is unchanged.
 */
class WorldGroupLivesComponent final : public ScenarioGroupLivesComponent
{
public:
	explicit WorldGroupLivesComponent(const nlohmann::json& j)
		: ScenarioGroupLivesComponent(j) { }

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "world_group_lives";
	//! World only: the dungeon and the universal scenarios use `set_group_lives`.
	static constexpr int SceneKinds = SCENEKIND_WORLD;
	//! Group state, as set_group_lives.
	static constexpr int SceneForms = SCENARIOFORM_GROUP;
};

/**
 * @class WorldCompleteComponent
 * @brief Ends the scenario, plays the completion sound and hands out the rewards.
 *
 * Rewards come from the context that started the scenario (see ScenarioBase::RewardEntry),
 * so a scenario without rewards completes without them. The scenario itself decides what
 * completing means (OnScenarioComplete()), so the component only asks for it.
 *
 * This is the completion of every scenario kind: the name is the legacy world one, and the same
 * class is the base of the dungeon finish (DungeonCompleteComponent), which only drops the sound
 * and the rewards. A dungeon that wants to hand out its own rewards uses this type as well.
 *
 * JSON fields: successful (bool, default true).
 */
class WorldCompleteComponent : public PlayerAwareComponent
{
protected:
	bool m_Successful { true };
	//! Legacy names complete the scenario silently (no sound, no rewards).
	bool m_CompletionEffects { true };

private:
	void GiveRewards(CPlayer* pPlayer) const
	{
		for(const auto& Reward : Scenario()->GetCompletionRewards())
		{
			auto* pItem = pPlayer->GetItem(Reward.m_ItemID);
			if(!pItem || random_float(100.0f) > Reward.m_Chance)
				continue;

			pItem->Add(Reward.m_Value, 0, 0, 0, false);
			GS()->Chat(pPlayer->GetCID(), "Scenario reward: {} x{}.", pItem->Info()->GetName(), Reward.m_Value);
		}
	}

public:
	explicit WorldCompleteComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Successful = j.value("successful", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "world_complete";

private:
	void OnStartImpl() override
	{
		if(m_CompletionEffects)
		{
			const int SoundId = m_Successful ? SOUND_GAME_DONE : SOUND_GAME_WANTED;
			ForEachScenarioPlayer([this, SoundId](CPlayer* pPlayer)
			{
				GS()->CreatePlayerSound(pPlayer->GetCID(), SoundId);

				if(m_Successful)
					GiveRewards(pPlayer);
			});
		}

		Scenario()->CompleteScenario();
		Finish();
	}
};

/**
 * @class DungeonCompleteComponent
 * @brief The dungeon finish: it completes the run under the name dungeon blueprints already use.
 *
 * The very same completion as world_complete, registered under the name the dungeon blueprints
 * already use — and without the sound and the rewards, exactly as before, so an existing
 * dungeon keeps its presentation and its reward flow (the mode awards the group itself).
 * The dungeon finish belongs to the dungeon: a tutorial or a world event completes with
 * `world_complete`, or simply ends with its last step.
 */
class DungeonCompleteComponent final : public WorldCompleteComponent
{
public:
	explicit DungeonCompleteComponent(const nlohmann::json& j) : WorldCompleteComponent(j)
	{
		m_CompletionEffects = false;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dungeon_complete";
	//! Dungeon only, see scenario_kind.h. Hides the world mask of the base class.
	static constexpr int SceneKinds = SCENEKIND_DUNGEON;
};

#endif
