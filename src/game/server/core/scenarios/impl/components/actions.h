#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ACTIONS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ACTIONS_H

#include <scenarios/base/scenario_base.h>

#include <generated/server_data.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include "base.h"
#include "mobs_common.h"

#include <algorithm>
#include <random>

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

//! Draw once on entry, so messages, timers and routes can reuse the same result.
class ScenarioCinematicComponent final : public StepComponent
{
	bool m_On;

public:
	static constexpr std::string_view Name = "cinematic";
	explicit ScenarioCinematicComponent(const nlohmann::json& j) : m_On(j.value("on", true))
	{
		InitCommonFields(j);
	}

private:
	void OnStartImpl() override
	{
		Scenario()->SetCinematic(m_On);
		Finish();
	}
};

class ScenarioSoundComponent final : public StepComponent
{
	int m_SoundID {};
	bool m_Global {};
	std::optional<vec2> m_Position;

public:
	static constexpr std::string_view Name = "sound";
	explicit ScenarioSoundComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		const auto ID = j.at("id").get<std::string>();
		const auto Mode = j.value("mode", "player");
		const auto It = std::ranges::find(g_apSpecialSoundNames, ID);
		if(It == std::end(g_apSpecialSoundNames) || (Mode != "player" && Mode != "global"))
			throw std::invalid_argument("invalid sound id or mode");
		m_SoundID = SOUND_FIRST_CUSTOM + (It - std::begin(g_apSpecialSoundNames));
		m_Global = Mode == "global";
		if(j.contains("position"))
		{
			const auto& Position = j.at("position");
			m_Position = vec2(Position.at("x").get<float>(), Position.at("y").get<float>());
			if(!std::isfinite(m_Position->x) || !std::isfinite(m_Position->y))
				throw std::invalid_argument("invalid sound position");
		}
	}

private:
	void OnStartImpl() override
	{
		if(Scenario()->ClaimSound(this))
		{
			if(m_Global && m_Position)
				GS()->CreateSound(*m_Position, m_SoundID);
			else if(m_Global)
			{
				std::optional<vec2> Position;
				Scenario()->ForEachClientID([&](int ClientID)
				{
					if(!Position)
						if(const auto* pCharacter = GS()->GetPlayerChar(ClientID))
							Position = pCharacter->GetPos();
				});
				if(Position)
					GS()->CreateSound(*Position, m_SoundID);
			}
			else
				Scenario()->ForEachClientID([this](int ClientID) { GS()->CreatePlayerSound(ClientID, m_SoundID); });
		}
		Finish();
	}
};

class ScenarioRandomVariable final : public StepComponent
{
	std::string m_Name;
	ScenarioNumberField m_Min, m_Max;

public:
	static constexpr std::string_view Name = "random_variable";
	explicit ScenarioRandomVariable(const nlohmann::json& j)
		: m_Name(VariableName(j, "variable", true)), m_Min(ParseNumberField(j, "minimum", 0)), m_Max(ParseNumberField(j, "maximum", 0))
	{
		InitCommonFields(j);
		if(std::holds_alternative<int>(m_Min) && std::holds_alternative<int>(m_Max) && std::get<int>(m_Min) > std::get<int>(m_Max))
			throw std::invalid_argument("minimum > maximum");
	}

private:
	void OnStartImpl() override
	{
		static thread_local std::mt19937 Generator(static_cast<unsigned>(std::rand()));
		const int Minimum = EvalNumberField(m_Min);
		const int Maximum = EvalNumberField(m_Max);
		const auto Bounds = std::minmax(Minimum, Maximum);
		Scenario()->SetVariable(m_Name, std::uniform_int_distribution<int>(Bounds.first, Bounds.second)(Generator));
		Finish();
	}
};

//! Updates the shared counter once when the component starts, including on loop re-entry.
class ScenarioSetVariable final : public StepComponent
{
	std::string m_Name, m_Source, m_Operation;
	ScenarioNumberField m_Value;

public:
	static constexpr std::string_view Name = "set_variable";

	explicit ScenarioSetVariable(const nlohmann::json& j)
		: m_Name(VariableName(j, "variable", true)), m_Source(VariableName(j, "source_variable")),
		  m_Operation(j.value("operation", "set")), m_Value(ParseNumberField(j, "value", 0))
	{
		InitCommonFields(j);
		if(m_Operation != "set" && m_Operation != "add" && m_Operation != "sub" && m_Operation != "min" && m_Operation != "max")
			throw std::invalid_argument("operation");
	}

private:
	void OnStartImpl() override
	{
		const int Value = m_Source.empty() ? EvalNumberField(m_Value) : Scenario()->GetVariable(m_Source);
		Scenario()->UpdateVariable(m_Name, m_Operation, Value);
		Finish();
	}
};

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
	std::string m_ActorTag;

public:
	explicit ScenarioMessageComponent(const nlohmann::json& j) : m_ActorTag(j.value("actor_tag", ""))
	{
		InitCommonFields(j);
		const auto Mode = j.value("mode", "");
		if(Mode != "" && Mode != "chat" && Mode != "broadcast" && Mode != "full")
			throw std::invalid_argument("mode must be chat, broadcast or full");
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
		std::string Prefix;
		if(!m_ActorTag.empty())
		{
			if(const auto* pActor = Scenario()->FindActor(m_ActorTag))
				Prefix = std::string(Server()->ClientName(pActor->GetCID())) + ": ";
		}
		const auto Chat = Prefix + Scenario()->ExpandVariables(m_Chat);
		const auto Broadcast = Prefix + Scenario()->ExpandVariables(m_Broadcast);
		ForEachScenarioPlayer([this, Time, &Chat, &Broadcast](CPlayer* pPlayer)
		{
			if(!m_Chat.empty())
				GS()->Chat(pPlayer->GetCID(), Chat.c_str());

			if(!m_Broadcast.empty())
				GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::TitleInformation, Time, Broadcast.c_str());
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
class ScenarioFollowCameraComponent : public PlayerAwareComponent
{
protected:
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

protected:
	void OnActiveImpl() override
	{
		if(GetExecutionTimeTick() <= 0)
		{
			Finish();
			return;
		}

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			pPlayer->LockedView().ViewLock(m_Pos, m_Smooth, this);
		});
	}

	void OnEndImpl() override
	{
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			pPlayer->LockedView().Reset(this);
		});
	}
};

// -------------------------------------------------------
// Player actions
// -------------------------------------------------------

class ScenarioCameraComponent final : public ScenarioFollowCameraComponent
{
	enum class EEase { Linear, In, Out, InOut };
	struct Key
	{
		vec2 m_Pos;
		double m_Time;
		EEase m_Ease;
	};
	std::vector<Key> m_Keys;
	std::string m_FollowTag;
	std::optional<vec2> m_Anchor;
	double m_RestoreSeconds;
	int m_StartTick {};
	bool m_Legacy;

	static EEase ParseEase(const std::string& Ease)
	{
		if(Ease == "linear") return EEase::Linear;
		if(Ease == "ease_in") return EEase::In;
		if(Ease == "ease_out") return EEase::Out;
		if(Ease == "ease_in_out") return EEase::InOut;
		throw std::invalid_argument("invalid camera ease");
	}

	vec2 PositionAt(double Time) const
	{
		const auto Next = std::ranges::upper_bound(m_Keys, Time, {}, &Key::m_Time);
		if(Next == m_Keys.begin())
			return Next->m_Pos;
		const auto& Previous = *std::prev(Next);
		if(Next == m_Keys.end())
			return Previous.m_Pos;
		const float t = (Time - Previous.m_Time) / (Next->m_Time - Previous.m_Time);
		float Amount = t;
		switch(Next->m_Ease)
		{
		case EEase::Linear: break;
		case EEase::In: Amount = t * t; break;
		case EEase::Out: Amount = t * (2.f - t); break;
		case EEase::InOut: Amount = t * t * (3.f - 2.f * t); break;
		}
		return lerp(Previous.m_Pos, Next->m_Pos, Amount);
	}

	bool Apply(double Time)
	{
		if(!m_FollowTag.empty())
		{
			if(const auto Position = Scenario()->ActorPosition(m_FollowTag))
			{
				if(!m_Anchor)
				{
					m_StartTick = Server()->Tick();
					Time = 0;
				}
				m_Anchor = Position;
			}
			else if(!m_Anchor)
				return false;
		}

		const vec2 Position = PositionAt(Time) + m_Anchor.value_or(vec2 {});
		const int Restore = ScenarioSecondsToTicks(m_RestoreSeconds, Server()->TickSpeed());
		ForEachScenarioPlayer([&](CPlayer* pPlayer)
		{
			if(pPlayer->GetCharacter())
			{
				pPlayer->LockedView().Track(Position, Restore, this);
				pPlayer->m_ViewPos = Position;
			}
		});
		return true;
	}

public:
	static constexpr std::string_view Name = "camera";
	explicit ScenarioCameraComponent(const nlohmann::json& j)
		: ScenarioFollowCameraComponent(j), m_FollowTag(j.value("follow_tag", "")),
		  m_RestoreSeconds(ParseScenarioSeconds(j, "restore_seconds", 0.5)), m_Legacy(j.value("mode", "track") == "legacy")
	{
		if(const auto Mode = j.value("mode", "track"); Mode != "legacy" && Mode != "track")
			throw std::invalid_argument("invalid camera mode");
		if(m_Legacy && !j.contains("keys"))
			return;
		const auto& Keys = j.at("keys");
		if(!Keys.is_array() || Keys.empty() || Keys.size() > 128)
			throw std::invalid_argument("camera needs 1..128 keys");
		for(const auto& Json : Keys)
		{
			const auto Pos = Json.at("pos");
			const vec2 Position(Pos.at("x").get<float>(), Pos.at("y").get<float>());
			const double Time = ParseScenarioSeconds(Json, "t");
			if(!Json.contains("t") || !std::isfinite(Position.x) || !std::isfinite(Position.y) ||
				(!m_Keys.empty() && Time <= m_Keys.back().m_Time))
				throw std::invalid_argument("invalid camera position or key time");
			m_Keys.push_back({Position, Time, ParseEase(Json.value("ease", "linear"))});
		}
		m_Pos = m_Keys.front().m_Pos;
	}

private:
	void OnStartImpl() override
	{
		m_StartTick = Server()->Tick();
		if(m_Legacy)
			return;
		m_Anchor.reset();
		Apply(0);
	}

	void OnActiveImpl() override
	{
		double Elapsed = (int64_t(Server()->Tick()) - m_StartTick) / double(Server()->TickSpeed());
		if(m_Legacy)
		{
			if(!m_Keys.empty() && Elapsed < m_Keys.back().m_Time)
				ForEachScenarioPlayer([this](CPlayer* pPlayer) { pPlayer->LockedView().ViewLock(m_Pos, m_Smooth, this); });
			else
				ScenarioFollowCameraComponent::OnActiveImpl();
			return;
		}
		if(Apply(Elapsed))
			Elapsed = (int64_t(Server()->Tick()) - m_StartTick) / double(Server()->TickSpeed());
		if(Elapsed >= m_Keys.back().m_Time && GetExecutionTimeTick() <= 0)
			Finish();
	}

	void OnEndImpl() override
	{
		if(m_Legacy)
			ScenarioFollowCameraComponent::OnEndImpl();
		else
			ForEachScenarioPlayer([this](CPlayer* pPlayer) { pPlayer->LockedView().Reset(this); });
	}
};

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
 * @class ScenarioCharacterRestrictionsComponent
 * @brief Sets movement, damage and weapon-fire restrictions for participants with a character.
 *
 * `movement_disabled` is the soft freeze: input, control, jump and hook are blocked,
 * but gravity still applies, so a restricted player in the air falls to the ground
 * instead of hanging there. This is distinct from the hard pin used by `mob_attack`,
 * which holds a casting mob exactly in place with gravity suspended.
 * `fire_disabled` blocks firing from every weapon until it is cleared.
 */
class ScenarioCharacterRestrictionsComponent final : public PlayerAwareComponent
{
	bool m_MovementDisabled {};
	bool m_IncomingDamageDisabled {};
	bool m_OutgoingDamageDisabled {};
	bool m_FireDisabled {};

public:
	explicit ScenarioCharacterRestrictionsComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_MovementDisabled = j.contains("movement_disabled") ? j.at("movement_disabled").get<bool>() : j.value("state", true);
		m_IncomingDamageDisabled = j.value("incoming_damage_disabled", false);
		m_OutgoingDamageDisabled = j.value("outgoing_damage_disabled", false);
		m_FireDisabled = j.value("fire_disabled", false);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "character_restrictions";

private:
	void OnActiveImpl() override
	{
		// like teleport: a participant that is still spawning must not be left behind
		const auto Participants = GetParticipants();
		if(Participants.Any([](CPlayer* pPlayer) { return pPlayer->GetCharacter() == nullptr; }))
			return;

		Participants.ForEach([this](CPlayer* pPlayer)
		{
			if(auto* pChr = pPlayer->GetCharacter(); pChr)
				pChr->SetScenarioRestrictions(m_MovementDisabled, m_IncomingDamageDisabled, m_OutgoingDamageDisabled, m_FireDisabled);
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
		const auto Action = j.value("action", "reset");
		if(Action != "reset" && Action != "accept")
			throw std::invalid_argument("quest action must be reset or accept");
		m_Action = Action == "accept" ? EAction::Accept : EAction::Reset;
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
 * @brief Creates or removes a door of the scenario — one implementation and one JSON name for
 *        every kind and every form.
 *
 * A door belongs to the scenario and is addressed by `key`, so one step can create it and a
 * later step can remove it. Who the door blocks (and who sees it) is decided by the scenario:
 * the participants of a single-player scenario, of a dungeon or of a world. That is why the name
 * carries no scope prefix: `universal_door_control` and `dungeon_door_control` are aliases of
 * this type (see ComponentRegistry::Aliases()).
 *
 * @code{.json}
 * { "type": "door_control", "key": "door_1_1",
 *   "position": { "x": 1049, "y": 1009 }, "action": "create" }
 * { "type": "door_control", "key": "door_1_1", "action": "remove",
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
		const auto Action = j.value("action", "create");
		if(Action != "create" && Action != "remove")
			throw std::invalid_argument("door action must be create or remove");
		m_Action = Action == "remove" ? EAction::Remove : EAction::Create;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "door_control";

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
	static constexpr std::string_view Name = "group_set_flags";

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
 * JSON fields: action (set/add/sub), value (int). The type owns group state, so the name carries
 * the `group_` prefix; the legacy `world_group_lives` and `set_group_lives` names are aliases of
 * this type (see ComponentRegistry::Aliases()).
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
		else if(Action != "set")
			throw std::invalid_argument("group lives action must be set, add or sub");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "group_set_lives";

private:
	void OnStartImpl() override
	{
		switch(m_Action)
		{
			case EAction::Set: Scenario()->SetLives(m_Value); break;
			case EAction::Add: Scenario()->AddLives(m_Value); break;
			case EAction::Subtract: Scenario()->AddLives(-int64_t(m_Value)); break;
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
	static constexpr std::string_view Name = "group_set_spawn";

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
 * @class ScenarioCompleteComponent
 * @brief Ends the scenario, plays the completion sound and hands out the rewards.
 *
 * Rewards come from the context that started the scenario (see ScenarioBase::RewardEntry),
 * so a scenario without rewards completes without them. The scenario itself decides what
 * completing means (OnScenarioComplete()), so the component only asks for it.
 *
 * This is the completion of every kind and every form, which is why the name carries no scope
 * prefix; `world_complete` is its alias. The dungeon finish (DungeonCompleteComponent) derives
 * from it and only drops the sound and the rewards. A dungeon that wants to hand out its own
 * rewards uses this type as well.
 *
 * JSON fields: successful (bool, default true).
 */
class ScenarioCompleteComponent : public PlayerAwareComponent
{
protected:
	bool m_Successful { true };
	//! Legacy names complete the scenario silently (no sound, no rewards).
	bool m_CompletionEffects { true };

public:
	explicit ScenarioCompleteComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Successful = j.value("successful", true);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "scenario_complete";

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
					Scenario()->GrantCompletionRewards(pPlayer);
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
 * The same completion as `scenario_complete`, without the sound and the rewards — exactly as
 * before, so an existing dungeon keeps its presentation and its reward flow (the mode awards the
 * group itself). The legacy name now selects silent completion in any mode.
 */
class DungeonCompleteComponent final : public ScenarioCompleteComponent
{
public:
	explicit DungeonCompleteComponent(const nlohmann::json& j) : ScenarioCompleteComponent(j)
	{
		m_CompletionEffects = false;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dungeon_complete";
};

class ScenarioSpawnMobs final : public StepComponent
{
	ScenarioMobSpawn m_Spawn;

public:
	static constexpr std::string_view Name = "spawn_mobs";
	explicit ScenarioSpawnMobs(const nlohmann::json& j) : m_Spawn(j, true) { InitCommonFields(j); }

private:
	void OnStartImpl() override
	{
		m_Spawn.SpawnMobs(*Scenario());
		Finish();
	}
};

/**
 * @brief Changes a tagged mob group in place: behavior, shield or the health it keeps.
 *
 * `hp_percent` (0..100, integer or expression) writes the health of every mob with a character
 * to that share of its own maximum, so a boss phase neither respawns the mob nor resets the
 * target it is chasing. `0` is a kill: it runs the normal death, so the death events fire.
 */
class ScenarioMobControl final : public StepComponent
{
	std::string m_Tag, m_Behavior;
	std::optional<bool> m_Invulnerable;
	std::optional<ScenarioNumberField> m_HealthPercent;
	bool m_Despawn;

public:
	static constexpr std::string_view Name = "mob_control";

	explicit ScenarioMobControl(const nlohmann::json& j)
		: m_Tag(j.value("tag", "")), m_Despawn(j.value("despawn", false))
	{
		InitCommonFields(j);
		if(m_Tag.empty())
			throw std::invalid_argument("tag is required");
		if(m_Despawn)
			return;
		m_Behavior = ScenarioMobSpawn::JoinStringValues(j.value("behavior", nlohmann::json::array()));
		if(j.contains("invulnerable"))
			m_Invulnerable = j.at("invulnerable").get<bool>();
		if(j.contains("hp_percent"))
		{
			m_HealthPercent = ParseNumberField(j, "hp_percent", 100);
			if(const auto* pFixed = std::get_if<int>(&*m_HealthPercent); pFixed && (*pFixed < 0 || *pFixed > 100))
				throw std::invalid_argument("hp_percent must be between 0 and 100");
		}
	}

private:
	void OnStartImpl() override
	{
		if(m_Despawn)
			Scenario()->DespawnTagged(m_Tag);
		else
		{
			const int Percent = m_HealthPercent ? std::clamp(EvalNumberField(*m_HealthPercent), 0, 100) : 0;
			Scenario()->ForEachTagged(m_Tag, [this, Percent](CPlayerBot& Bot)
			{
				auto& Info = Bot.GetMobInfo();
				if(m_Invulnerable)
					Info.m_Invulnerable = *m_Invulnerable;
				if(!m_Behavior.empty())
					Info.InitBehaviors(DBSet(m_Behavior));
				if(m_HealthPercent)
				{
					if(auto* pChr = Bot.GetCharacter(); pChr && pChr->IsAlive())
						pChr->SetHealthPercent(Percent);
				}
			});
		}
		Finish();
	}
};

#endif
