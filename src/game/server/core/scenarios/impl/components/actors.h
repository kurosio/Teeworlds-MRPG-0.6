#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ACTORS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ACTORS_H

#include <game/server/core/balance/balance.h>
#include <scenarios/base/scenario_actors.h>
#include <scenarios/base/scenario_base.h>

#include <game/server/entities/character_bot.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/playerbot.h>

#include "base.h"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

/**
 * @file actors.h
 * @brief Scenario actors: actor_create, actor_action and actor_remove.
 *
 * An actor is a bot of the database that only the participants see (scenario_actors.h). The
 * three components address it by its `tag`, so one actor can be driven across many steps, and
 * any number of actors can share a scene:
 *
 * @code
 * actor_create guide (bot 12 at A, follow_camera)           a cutscene: the camera is on the
 *   -> actor_action guide move_to B (follow_camera)         actor while it walks and talks
 *   -> actor_action guide say "Wait here"
 *   -> actor_action guide move_to A (wait: false)           walks back in the background…
 *   -> actor_create smith (bot 7 at C)
 *   -> actor_action smith move_to actor guide (follow_camera)  …while the other one meets it
 *   -> actor_action guide talk [guide: "Hi", smith: "Hello"]   they talk in the chat
 *   -> actor_action smith behavior follow group, fight      the smith escorts the group and
 *                                                            fights the mobs on the way
 * @endcode
 *
 * Without a script an actor plays its role (actor_create / actor_action `behavior`) until another
 * role replaces it: stands, patrols, or follows the group, a player or another actor — and, with
 * `fight`, attacks the mobs of the scenario on the way. A scripted walk only pauses the role. It can
 * also carry a hammer dialogue like an NPC. Every component has `follow_camera`: while it runs,
 * the participants look at the actor. `execution_time` keeps a component — and the camera —
 * running for at least that many ticks after its own work is done. A component whose actor
 * does not exist logs it and lets the wire continue, so a broken blueprint never stalls the run.
 */

/**
 * @class ScenarioActorComponent
 * @brief Base of the actor components: the tag, the camera, targets, behaviours and dialogues.
 */
class ScenarioActorComponent : public PlayerAwareComponent
{
	bool m_Done {};
	int m_CameraHoldTicks {};
	std::optional<int64_t> m_CameraArrival;

protected:
	struct DialogLine
	{
		std::string m_Speaker;
		//! Another actor that speaks the line (speaker "actor"); empty for the component's actor.
		std::string m_Tag;
		std::string m_Text;
	};

	std::string m_Tag;
	bool m_FollowCamera {};
	bool m_SmoothCamera {true};

	void InitActorFields(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Tag = j.value("tag", "");
		if(m_Tag.empty())
			throw std::invalid_argument("tag is required");
		m_FollowCamera = j.value("follow_camera", false);
		m_SmoothCamera = j.value("camera_smooth", true);
	}

	//! Called once when the component starts.
	virtual void StartActor() = 0;
	//! Called every tick until it returns true: the work of the component is done.
	virtual bool TickActor() { return true; }
	//! Where the camera looks while the component runs; the actor by default.
	virtual std::optional<vec2> CameraTarget() const { return Scenario()->ActorPosition(m_Tag); }

	CPlayerBot* Actor() const { return Scenario()->FindActor(m_Tag); }
	ScenarioActorState* ActorState() const { return Scenario()->GetActorState(m_Tag); }
	CCharacterBotAI* ActorCharacter() const
	{
		const auto* pBot = Actor();
		return pBot ? dynamic_cast<CCharacterBotAI*>(pBot->GetCharacter()) : nullptr;
	}
	void LogMissingActor(const char* pComponent) const
	{
		dbg_msg("scenario", "%s: actor '%s' does not exist, the wire continues", pComponent, m_Tag.c_str());
	}

	/**
	 * @brief `target` ("point" | "actor" | "player" | "group"), `position` and `target_tag`.
	 * @param DefaultKind the kind when `target` is missing.
	 */
	static ActorRef ParseRef(const nlohmann::json& j, ActorRef::EKind DefaultKind)
	{
		ActorRef Ref;
		Ref.m_Kind = j.contains("target") ? ActorRef::ParseKind(j.value("target", "point")) : DefaultKind;
		Ref.m_Pos = j.value("position", vec2 {});
		Ref.m_Tag = j.value("target_tag", "");
		if(Ref.m_Kind == ActorRef::EKind::Actor && Ref.m_Tag.empty())
			throw std::invalid_argument("target actor needs a target_tag");
		return Ref;
	}

	/**
	 * @brief The role (`behavior`) with its settings; nullopt when the JSON has none.
	 *
	 *  - patrol: `points` [{position, wait (seconds)}], `loop` (around; else back and forth), `run`;
	 *  - follow: `target` (group | player | actor) + `target_tag`, `distance`, `catch_up`, `run`;
	 *  - any role: `fight` with `fight_tag` (the mob group; empty = every mob of the scenario),
	 *    `radius`. The old role name "fight" is a standing fighter (idle + fight).
	 */
	static std::optional<ActorBehavior> ParseBehavior(const nlohmann::json& j, int TickSpeed)
	{
		if(!j.contains("behavior") && !j.value("fight", false))
			return std::nullopt;
		const std::string Mode = j.value("behavior", "idle");
		const bool FightRole = Mode == "fight";
		const auto Parsed = FightRole ? std::optional(ActorBehavior::EMode::Idle) : ActorBehavior::ParseMode(Mode);
		if(!Parsed)
			throw std::invalid_argument("unknown actor role '" + Mode + "'");

		ActorBehavior Behavior;
		Behavior.m_Mode = *Parsed;
		Behavior.m_Run = j.value("run", false);
		switch(Behavior.m_Mode)
		{
			case ActorBehavior::EMode::Patrol:
				if(const auto It = j.find("points"); It != j.end() && It->is_array())
				{
					for(const auto& Point : *It)
					{
						const int WaitSeconds = std::clamp(Point.value("wait", 0), 0, 3600);
						Behavior.m_vPoints.push_back({Point.value("position", vec2 {}), WaitSeconds * TickSpeed});
					}
				}
				if(Behavior.m_vPoints.empty())
					throw std::invalid_argument("patrol needs at least one point");
				Behavior.m_Loop = j.value("loop", true);
				break;
			case ActorBehavior::EMode::Follow:
			{
				// somebody to follow: a point means the group (the default)
				Behavior.m_Target = ParseRef(j, ActorRef::EKind::Group);
				if(Behavior.m_Target.IsPoint())
					Behavior.m_Target.m_Kind = ActorRef::EKind::Group;
				Behavior.m_Distance = std::clamp(j.value("distance", 64.0f), 24.0f, 2000.0f);
				const float CatchUp = j.value("catch_up", 1200.0f);
				Behavior.m_CatchUp = CatchUp <= 0.0f ? 0.0f : std::clamp(CatchUp, Behavior.m_Distance + 200.0f, 10000.0f);
				break;
			}
			case ActorBehavior::EMode::Idle:
				break;
		}
		Behavior.m_Fight = FightRole || j.value("fight", false);
		if(Behavior.m_Fight)
		{
			Behavior.m_FightTag = j.value("fight_tag", "");
			Behavior.m_Radius = std::clamp(j.value("radius", 400.0f), 64.0f, 3000.0f);
		}
		return Behavior;
	}

	//! Strength of a fighter: `power` (a formula like the mob power) scaled to the participants.
	int EvalPower(const ScenarioNumberField& Power) const
	{
		return Balance::Get().CalculateScenarioActorPower(Scenario()->GetPlayers(),
			EvalScenarioNumberField(Power, *Scenario()), Scenario()->IsGroupScenario());
	}

	//! `dialog`: [{speaker: actor | player | author, tag, text}]; lines without a text are skipped.
	static std::vector<DialogLine> ParseDialog(const nlohmann::json& j)
	{
		std::vector<DialogLine> vLines;
		const auto It = j.find("dialog");
		if(It == j.end())
			return vLines;
		if(!It->is_array())
			throw std::invalid_argument("dialog must be a list of lines");

		for(const auto& Line : *It)
		{
			DialogLine Entry {Line.value("speaker", "actor"), Line.value("tag", ""), Line.value("text", "")};
			if(Entry.m_Speaker != "actor" && Entry.m_Speaker != "player" && Entry.m_Speaker != "author")
				throw std::invalid_argument("dialog speaker must be actor, player or author");
			if(!Entry.m_Text.empty())
				vLines.push_back(std::move(Entry));
		}
		return vLines;
	}

	//! The window lines of `BotID`, with ${...} expanded now. A line of another actor shows
	//! that actor's face and name (its database bot), or this actor's when it does not exist.
	std::shared_ptr<const ActorDialog> BuildDialog(const std::vector<DialogLine>& vLines, int BotID) const
	{
		if(vLines.empty())
			return nullptr;

		auto pDialog = std::make_shared<ActorDialog>();
		pDialog->reserve(vLines.size());
		for(const auto& Line : vLines)
		{
			// the speaker is on the left side of the window, the listener on the right one
			nlohmann::json Step;
			Step["text"] = Scenario()->ExpandVariables(Line.m_Text);
			if(Line.m_Speaker == "author")
			{
				Step["side"] = "author";
			}
			else if(Line.m_Speaker == "player")
			{
				Step["side"] = "left";
				Step["left_speaker_id"] = -1;
				Step["right_speaker_id"] = 0;
			}
			else
			{
				int SpeakerID = 0;
				if(!Line.m_Tag.empty() && Line.m_Tag != m_Tag)
				{
					if(const auto* pOther = Scenario()->GetActorState(Line.m_Tag))
						SpeakerID = pOther->m_BotID;
				}
				Step["side"] = "left";
				Step["left_speaker_id"] = SpeakerID;
				Step["right_speaker_id"] = -1;
			}
			pDialog->emplace_back().Init(BotID, Step);
		}
		return pDialog;
	}

	//! A chat line under the actor's name, for the participants only. The server writes the
	//! name in front of the text for a client that has no slot for the actor (it is far away).
	void Say(const CPlayerBot& Speaker, const std::string& Text) const
	{
		CNetMsg_Sv_Chat Msg;
		Msg.m_Team = 0;
		Msg.m_ClientId = Speaker.GetCID();
		Msg.m_pMessage = Text.c_str();
		ForEachScenarioPlayer([this, &Msg](CPlayer* pPlayer)
		{
			Server()->SendPackMsg(&Msg, MSGFLAG_VITAL, pPlayer->GetCID());
		});
	}

	void SendActorEmoticon(const CPlayerBot& Actor, int Emoticon) const
	{
		CNetMsg_Sv_Emoticon Msg;
		Msg.m_ClientId = Actor.GetCID();
		Msg.m_Emoticon = Emoticon;
		ForEachScenarioPlayer([this, &Msg](CPlayer* pPlayer)
		{
			Server()->SendPackMsg(&Msg, MSGFLAG_VITAL, pPlayer->GetCID());
		});
	}

private:
	bool UpdateCamera()
	{
		const auto Position = CameraTarget();
		if(!Position)
			return true;

		const int Now = Server()->Tick();
		const int Speed = Server()->TickSpeed();
		bool Arrived = true;
		ForEachScenarioPlayer([&](CPlayer* pPlayer)
		{
			Arrived &= pPlayer->LockedView().Focus(*Position, m_SmoothCamera, Now, Speed,
				m_SmoothCamera ? Speed / 2 : 0, this, pPlayer->m_ViewPos);
		});
		if(!Arrived)
			return false;
		if(!m_CameraArrival)
			m_CameraArrival = Now;
		return Now - *m_CameraArrival >= std::max(2, m_CameraHoldTicks);
	}

	void OnStartImpl() final
	{
		m_Done = false;
		m_CameraArrival.reset();
		m_CameraHoldTicks = GetExecutionTimeTick();
		StartActor();
		if(m_FollowCamera)
			UpdateCamera();
	}

	void OnActiveImpl() final
	{
		m_Done = m_Done || TickActor();
		if(m_FollowCamera && !UpdateCamera())
			return;
		if(m_Done && GetExecutionTimeTick() <= 0)
			Finish();
	}

protected:
	void ChangeSpeaker()
	{
		m_CameraArrival.reset();
		ForEachScenarioPlayer([this](CPlayer* pPlayer) { pPlayer->LockedView().Reset(this); });
	}

	std::optional<int64_t> CameraArrival() const { return m_CameraArrival; }

	void OnEndImpl() override
	{
		if(m_FollowCamera)
			ForEachScenarioPlayer([this](CPlayer* pPlayer) { pPlayer->LockedView().Reset(this); });
	}
};

/**
 * @class ScenarioActorCreateComponent
 * @brief Creates the actor of the tag (or replaces it): its look, behaviour and hammer dialogue.
 *
 * Without `behavior` the actor stands. `power` sets how hard a fighter hits (the scale of the
 * scenario mobs, a formula allowed).
 */
class ScenarioActorCreateComponent final : public ScenarioActorComponent
{
	int m_BotID {};
	vec2 m_Position {};
	std::vector<DialogLine> m_vDialog;
	nlohmann::json m_BehaviorJson;
	ScenarioNumberField m_Power {1};

public:
	explicit ScenarioActorCreateComponent(const nlohmann::json& j)
	{
		InitActorFields(j);
		m_BotID = j.value("bot_id", 0);
		if(m_BotID <= 0)
			throw std::invalid_argument("bot_id is required");
		m_Position = j.value("position", vec2 {});
		m_vDialog = ParseDialog(j);
		m_Power = ParseScenarioNumberField(j, "power", 1);
		// validated now (a broken behaviour refuses the blueprint), built at start (tick speed)
		ParseBehavior(j, 50);
		m_BehaviorJson = j;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "actor_create";

private:
	void StartActor() override
	{
		ScenarioActors::CreateParams Params;
		Params.m_BotID = m_BotID;
		Params.m_Position = m_Position;
		Params.m_pDialog = BuildDialog(m_vDialog, m_BotID);
		Params.m_Behavior = ParseBehavior(m_BehaviorJson, Server()->TickSpeed()).value_or(ActorBehavior {});
		if(Params.m_Behavior.m_Fight)
			Params.m_Power = EvalPower(m_Power);
		if(!Scenario()->CreateActor(m_Tag, std::move(Params)))
			dbg_msg("scenario", "actor_create: cannot create actor '%s' (bot %d unknown or no free bot slot)", m_Tag.c_str(), m_BotID);
	}

	// the character appears on the next tick: until then the camera looks at the spawn point
	std::optional<vec2> CameraTarget() const override
	{
		const auto Position = ScenarioActorComponent::CameraTarget();
		return Position ? Position : std::optional<vec2>(m_Position);
	}
};

/**
 * @class ScenarioActorActionComponent
 * @brief One thing the actor of the tag does.
 *
 *  - move_to   walks to the `target` (a point, another actor, the nearest participant, the
 *              group). `wait`
 *              (default) holds the wire until it arrives, `wait: false` lets the actor walk in
 *              the background. After `timeout` seconds without arriving it is placed there;
 *  - teleport  appears at the target at once;
 *  - look_at   faces the target while it stands (an actor or a player is followed with the eyes);
 *  - say       `text` in the chat under the actor's name, for the participants only;
 *  - talk      a conversation in the chat: `lines` [{tag, text, emoticon}], one line every
 *              `interval` seconds; the two speakers turn to each other;
 *  - emote     an eye emote (`emote_type`) for `duration` seconds;
 *  - emoticon  a bubble above the actor (`emoticon_type`);
 *  - dialog    opens the `dialog` window for every participant and waits until all of them
 *              have read it (or left);
 *  - behavior  replaces the role (idle, patrol, follow; `fight` on top of any of them);
 *  - wait_move waits until the walk the actor is on (`wait: false`) has ended.
 */
class ScenarioActorActionComponent final : public ScenarioActorComponent
{
	enum class EAction
	{
		MoveTo,
		Teleport,
		LookAt,
		Say,
		Talk,
		Emote,
		Emoticon,
		Dialog,
		HammerDialog,
		Behavior,
		WaitMove
	};

	struct TalkLine
	{
		std::string m_Tag;
		std::string m_Text;
		int m_Emoticon {-1};
	};

	EAction m_Action {};
	ActorRef m_Target {};
	float m_Distance {};
	bool m_Run {};
	bool m_Wait {};
	ScenarioNumberField m_Timeout {10};
	bool m_TeleportOnTimeout {true};
	std::string m_Text;
	int m_EmoteType {};
	int m_EmoteSeconds {};
	int m_EmoticonType {};
	std::vector<DialogLine> m_vDialog;
	std::vector<TalkLine> m_vTalk;
	int m_IntervalSeconds {};
	nlohmann::json m_BehaviorJson;
	ScenarioNumberField m_Power {1};

	// run state
	uint32_t m_MoveSerial {};
	std::weak_ptr<ScenarioActorState> m_MoveActor;
	std::shared_ptr<const ActorDialog> m_pOpenDialog;
	std::vector<int> m_vReaders;
	size_t m_TalkIndex {};
	int64_t m_NextLineTick {};
	std::string m_TalkSpeaker;

	static EAction ParseAction(const std::string& Action)
	{
		constexpr std::pair<std::string_view, EAction> s_aActions[] = {
			{"move_to", EAction::MoveTo}, {"teleport", EAction::Teleport}, {"look_at", EAction::LookAt},
			{"say", EAction::Say}, {"talk", EAction::Talk}, {"emote", EAction::Emote},
			{"emoticon", EAction::Emoticon}, {"dialog", EAction::Dialog}, {"hammer_dialog", EAction::HammerDialog}, {"behavior", EAction::Behavior},
			{"wait_move", EAction::WaitMove}};
		for(const auto& [Name, Value] : s_aActions)
		{
			if(Name == Action)
				return Value;
		}
		throw std::invalid_argument("unknown actor action '" + Action + "'");
	}

public:
	explicit ScenarioActorActionComponent(const nlohmann::json& j)
	{
		InitActorFields(j);
		m_Action = ParseAction(j.value("action", "move_to"));
		m_Target = ParseRef(j, ActorRef::EKind::Point);
		m_Distance = std::clamp(j.value("distance", 64.0f), 24.0f, 2000.0f);
		m_Run = j.value("run", false);
		m_Wait = j.value("wait", true);
		if(m_Action == EAction::MoveTo)
		{
			m_Timeout = ParseScenarioNumberField(j, "timeout", 10);
			const std::string OnTimeout = j.value("on_move_timeout", "teleport");
			if(OnTimeout != "teleport" && OnTimeout != "stop")
				throw std::invalid_argument("unknown on_move_timeout policy");
			m_TeleportOnTimeout = OnTimeout == "teleport";
		}
		m_Text = j.value("text", "");
		m_EmoteType = std::clamp(j.value("emote_type", (int)EMOTE_HAPPY), (int)EMOTE_NORMAL, (int)NUM_EMOTES - 1);
		m_EmoteSeconds = std::max(1, j.value("duration", 2));
		m_EmoticonType = std::clamp(j.value("emoticon_type", (int)EMOTICON_EXCLAMATION), 0, (int)NUM_EMOTICONS - 1);
		m_vDialog = ParseDialog(j);
		m_IntervalSeconds = std::clamp(j.value("interval", 3), 1, 60);
		m_Power = ParseScenarioNumberField(j, "power", 1);

		if(const auto It = j.find("lines"); It != j.end() && It->is_array())
		{
			for(const auto& Line : *It)
			{
				TalkLine Entry {Line.value("tag", ""), Line.value("text", ""), Line.value("emoticon", -1)};
				if(Entry.m_Emoticon >= NUM_EMOTICONS)
					Entry.m_Emoticon = -1;
				if(!Entry.m_Text.empty())
					m_vTalk.push_back(std::move(Entry));
			}
		}

		if(m_Action == EAction::Say && m_Text.empty())
			throw std::invalid_argument("say needs a text");
		if(m_Action == EAction::Dialog && m_vDialog.empty())
			throw std::invalid_argument("dialog needs at least one line");
		if(m_Action == EAction::Talk && m_vTalk.empty())
			throw std::invalid_argument("talk needs at least one line");
		if(m_Action == EAction::Behavior)
		{
			if(!ParseBehavior(j, 50))
				throw std::invalid_argument("behavior action needs a behavior");
			m_BehaviorJson = j;
		}
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "actor_action";

private:
	void StartActor() override
	{
		m_MoveSerial = 0;
		m_MoveActor.reset();
		m_pOpenDialog.reset();
		m_vReaders.clear();
		m_TalkIndex = 0;
		m_NextLineTick = 0;
		m_TalkSpeaker = m_Tag;

		CPlayerBot* pActor = Actor();
		ScenarioActorState* pState = pActor ? pActor->GetActorState() : nullptr;
		if(!pActor || !pState)
		{
			// a talk can still go on with the other speakers
			if(m_Action != EAction::Talk)
			{
				LogMissingActor("actor_action");
				return;
			}
		}

		switch(m_Action)
		{
			case EAction::MoveTo:
			{
				ActorRef Target = m_Target;
				const auto* pCharacter = pActor->GetCharacter();
				const vec2 From = pCharacter ? pCharacter->GetPos() : pState->m_SpawnPos;
				Scenario()->ResolveActorRef(Target, From);
				const int Timeout = EvalScenarioNumberField(m_Timeout, *Scenario());
				m_MoveActor = pActor->GetActorHandle();
				m_MoveSerial = pState->StartMove(Target, m_Distance, m_Run,
					Deadline(Server()->Tick(), Server()->TickSpeed(), Timeout > 0 ? std::min(Timeout, 999999) : 10),
					m_TeleportOnTimeout);
				break;
			}
			case EAction::Teleport:
				Teleport(*pActor, *pState);
				break;
			case EAction::LookAt:
			{
				ActorRef Target = m_Target;
				const auto* pCharacter = pActor->GetCharacter();
				Scenario()->ResolveActorRef(Target, pCharacter ? pCharacter->GetPos() : pState->m_SpawnPos);
				pState->m_LookAt = Target;
				break;
			}
			case EAction::Say:
				Say(*pActor, Scenario()->ExpandVariables(m_Text));
				break;
			case EAction::Talk:
				m_NextLineTick = Server()->Tick();
				break;
			case EAction::Emote:
				if(auto* pChr = ActorCharacter())
				{
					// reset first: SetEmote() keeps an emote that has not run out yet
					pChr->SetEmote(EMOTE_NORMAL, 0, false);
					pChr->SetEmote(m_EmoteType, m_EmoteSeconds, false);
				}
				break;
			case EAction::Emoticon:
				SendActorEmoticon(*pActor, m_EmoticonType);
				break;
			case EAction::Dialog:
				OpenDialog(*pActor);
				break;
			case EAction::HammerDialog:
				pState->m_pDialog = m_vDialog.empty() ? nullptr : BuildDialog(m_vDialog, pActor->GetBotID());
				break;
			case EAction::Behavior:
				ApplyBehavior(*pState);
				break;
			case EAction::WaitMove:
				if(pState->m_Move)
				{
					m_MoveActor = pActor->GetActorHandle();
					m_MoveSerial = pState->m_Move->m_Serial;
				}
				break;
		}
	}

	bool TickActor() override
	{
		switch(m_Action)
		{
			case EAction::MoveTo:
				return !m_Wait || !IsMoving();
			case EAction::WaitMove:
				return !IsMoving();
			case EAction::Dialog:
				return TickDialog();
			case EAction::Talk:
				return TickTalk();
			default:
				return true;
		}
	}

	void OnEndImpl() override
	{
		// the step ended early (timeout, branch): stop what this component started and waits for
		if(m_Action == EAction::MoveTo && m_Wait && IsMoving())
			ActorState()->m_Move.reset();
		else if(m_Action == EAction::Dialog)
		{
			ForEachReader([](CPlayer* pPlayer) { pPlayer->m_Dialog.End(); });
			m_vReaders.clear();
		}
		ScenarioActorComponent::OnEndImpl();
	}

	bool IsMoving() const
	{
		const auto pMoveActor = m_MoveActor.lock();
		return pMoveActor && pMoveActor.get() == ActorState() && pMoveActor->IsMoving(m_MoveSerial);
	}

	void Teleport(CPlayerBot& Actor, ScenarioActorState& State) const
	{
		ActorRef Target = m_Target;
		const auto Pos = Scenario()->ResolveActorRef(Target, State.m_SpawnPos);
		if(!Pos)
			return;
		// next to an actor or a player, not inside it
		const vec2 Place = Target.IsPoint() ? *Pos : *Pos + vec2(State.m_SpawnPos.x < Pos->x ? -m_Distance : m_Distance, 0.0f);
		State.m_Move.reset();
		State.m_SpawnPos = Place;
		if(auto* pChr = ActorCharacter())
			pChr->PlaceAt(Place, Actor.GetMaskVisibleForClients());
	}

	void ApplyBehavior(ScenarioActorState& State) const
	{
		auto Behavior = ParseBehavior(m_BehaviorJson, Server()->TickSpeed()).value_or(ActorBehavior {});
		if(Behavior.m_Fight)
			State.m_Power = std::max(1, EvalPower(m_Power));
		State.SetBehavior(std::move(Behavior));
		Scenario()->SyncActors();
	}

	bool TickTalk()
	{
		if(m_FollowCamera && m_TalkIndex && CameraTarget())
		{
			const auto Arrival = CameraArrival();
			if(!Arrival)
				return false;
			m_NextLineTick = std::max(m_NextLineTick, *Arrival + int64_t(Server()->TickSpeed()) * m_IntervalSeconds);
		}
		if(Server()->Tick() < m_NextLineTick)
			return false;
		// the last line is on the screen for one interval too, then the wire goes on
		if(m_TalkIndex >= m_vTalk.size())
			return true;

		const auto& Line = m_vTalk[m_TalkIndex];
		const std::string& SpeakerTag = Line.m_Tag.empty() ? m_Tag : Line.m_Tag;
		if(const CPlayerBot* pSpeaker = Scenario()->FindActor(SpeakerTag))
		{
			if(m_FollowCamera && m_TalkSpeaker != SpeakerTag)
				ChangeSpeaker();
			m_TalkSpeaker = SpeakerTag;
			Say(*pSpeaker, Scenario()->ExpandVariables(Line.m_Text));
			if(Line.m_Emoticon >= 0)
				SendActorEmoticon(*pSpeaker, Line.m_Emoticon);
			FaceListener(SpeakerTag);
		}
		else
		{
			dbg_msg("scenario", "actor_action talk: actor '%s' does not exist, its line is skipped", SpeakerTag.c_str());
		}

		++m_TalkIndex;
		m_NextLineTick = Server()->Tick() + int64_t(Server()->TickSpeed()) * m_IntervalSeconds;
		return false;
	}

	//! The speaker and the one it talks to (the nearest other speaker of the talk) face each other.
	void FaceListener(const std::string& SpeakerTag) const
	{
		const auto Other = [&](size_t Index) -> const std::string&
		{
			return m_vTalk[Index].m_Tag.empty() ? m_Tag : m_vTalk[Index].m_Tag;
		};
		const std::string* pListener = nullptr;
		for(size_t Offset = 1; Offset < m_vTalk.size() && !pListener; ++Offset)
		{
			if(m_TalkIndex + Offset < m_vTalk.size() && Other(m_TalkIndex + Offset) != SpeakerTag)
				pListener = &Other(m_TalkIndex + Offset);
			else if(m_TalkIndex >= Offset && Other(m_TalkIndex - Offset) != SpeakerTag)
				pListener = &Other(m_TalkIndex - Offset);
		}
		if(!pListener)
			return;

		ScenarioActorState* pSpeakerState = Scenario()->GetActorState(SpeakerTag);
		ScenarioActorState* pListenerState = Scenario()->GetActorState(*pListener);
		if(!pSpeakerState || !pListenerState || pSpeakerState->m_Move || pListenerState->m_Move)
			return;

		ActorRef ToListener {ActorRef::EKind::Actor, {}, *pListener};
		ActorRef ToSpeaker {ActorRef::EKind::Actor, {}, SpeakerTag};
		Scenario()->ResolveActorRef(ToListener, {});
		Scenario()->ResolveActorRef(ToSpeaker, {});
		pSpeakerState->m_LookAt = ToListener;
		pListenerState->m_LookAt = ToSpeaker;
	}

	bool TickDialog()
	{
		std::erase_if(m_vReaders, [this](int ClientID)
		{
			// a player who left the scenario no longer holds the wire, his window just stays open
			const CPlayer* pPlayer = GS()->GetPlayer(ClientID);
			return !pPlayer || !Scenario()->IsParticipant(ClientID) || !pPlayer->m_Dialog.IsShowing(m_pOpenDialog.get());
		});
		return m_vReaders.empty();
	}

	template<typename F>
	void ForEachReader(F&& Func) const
	{
		for(int ClientID : m_vReaders)
		{
			CPlayer* pPlayer = GS()->GetPlayer(ClientID);
			if(pPlayer && pPlayer->m_Dialog.IsShowing(m_pOpenDialog.get()))
				Func(pPlayer);
		}
	}

	void OpenDialog(const CPlayerBot& Actor)
	{
		m_pOpenDialog = BuildDialog(m_vDialog, Actor.GetBotID());
		ForEachScenarioPlayer([this, &Actor](CPlayer* pPlayer)
		{
			pPlayer->m_Dialog.StartScripted(Actor.GetCID(), m_pOpenDialog);
			if(pPlayer->m_Dialog.IsShowing(m_pOpenDialog.get()))
				m_vReaders.push_back(pPlayer->GetCID());
		});
	}

	std::optional<vec2> CameraTarget() const override
	{
		// a talk follows whoever speaks; a walk to an absent actor still frames its target
		if(m_Action == EAction::Talk)
			return Scenario()->ActorPosition(m_TalkSpeaker);
		const auto Position = ScenarioActorComponent::CameraTarget();
		if(Position || !m_Target.IsPoint() || (m_Action != EAction::MoveTo && m_Action != EAction::Teleport))
			return Position;
		return m_Target.m_Pos;
	}
};

/**
 * @class ScenarioActorRemoveComponent
 * @brief Removes the actor of the tag. With `follow_camera` the camera stays on the spot where
 *        it vanished for `execution_time`. Actors that are never removed vanish with the scenario.
 */
class ScenarioActorRemoveComponent final : public ScenarioActorComponent
{
	std::optional<vec2> m_LastPosition;

public:
	explicit ScenarioActorRemoveComponent(const nlohmann::json& j)
	{
		InitActorFields(j);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "actor_remove";

private:
	void StartActor() override
	{
		m_LastPosition = Scenario()->ActorPosition(m_Tag);
		if(!Scenario()->RemoveActor(m_Tag))
			LogMissingActor("actor_remove");
	}

	std::optional<vec2> CameraTarget() const override { return m_LastPosition; }
};

#endif
