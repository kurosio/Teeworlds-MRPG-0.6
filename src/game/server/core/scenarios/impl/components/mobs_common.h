#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_MOBS_COMMON_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_MOBS_COMMON_H

#include <game/server/core/balance/balance.h>
#include <game/server/gamecontext.h>
#include <scenarios/base/scenario_base.h>

#include <atomic>

class ScenarioMobSpawn
{
	struct Mob
	{
		MobBotInfo m_Info;
		ScenarioNumberField m_Level, m_Power, m_Count;
	};

	std::vector<Mob> m_vMobs;
	std::string m_Tag;
	bool m_KeepScenario {};
	// spawn_mobs.on_spawn: applied to every bot this spawn creates
	std::optional<bool> m_OnSpawnInvulnerable;
	std::string m_OnSpawnBehavior;
	static inline std::atomic<int> ms_NextReservedMobID { -1 };

public:
	static std::string JoinStringValues(const nlohmann::json& JsonValues)
	{
		if(!JsonValues.is_array())
			return {};

		std::string Joined {};
		for(const auto& Value : JsonValues)
		{
			if(!Value.is_string())
				continue;

			if(!Joined.empty())
				Joined.append(",");
			Joined.append(Value.get<std::string>());
		}

		return Joined;
	}

private:
	//! A behaviour list is either one comma separated string or an array of strings.
	static std::string ReadBehaviors(const nlohmann::json& JsonValue)
	{
		if(JsonValue.is_string())
			return JsonValue.get<std::string>();
		return JoinStringValues(JsonValue);
	}

	//! Where the mob appears: its own `position` wins, `offset` moves the step point, and
	//! without either the mob uses the step position. Both are `{"x": .., "y": ..}` vectors.
	static vec2 ResolveMobPosition(const nlohmann::json& Data, const vec2& StepPosition)
	{
		if(Data.contains("position"))
			return Data.at("position").get<vec2>();
		if(Data.contains("offset"))
			return StepPosition + Data.at("offset").get<vec2>();
		return StepPosition;
	}

	static void ApplyBehaviors(MobBotInfo& MobInfo, const nlohmann::json& MobsJson)
	{
		if(const auto Behavior = JoinStringValues(MobsJson.value("Behavior", nlohmann::json::array())); !Behavior.empty())
			MobInfo.InitBehaviors(DBSet(Behavior));
	}

	static void ApplyDebuffs(MobBotInfo& MobInfo, const nlohmann::json& MobsJson)
	{
		if(const auto Debuffs = JoinStringValues(MobsJson.value("Debuffs", nlohmann::json::array())); !Debuffs.empty())
			MobInfo.InitDebuffs(5, 5, 5.0f, DBSet(Debuffs));
	}

	static void ApplyDrops(MobBotInfo& MobInfo, const nlohmann::json& MobsJson)
	{
		const auto DropsJson = MobsJson.value("drops", nlohmann::json::array());
		if(!DropsJson.is_array())
			return;

		for(int i = 0; i < MAX_DROPPED_FROM_MOBS; ++i)
		{
			MobInfo.m_aDropItem[i] = 0;
			MobInfo.m_aValueItem[i] = 0;
			MobInfo.m_aRandomItem[i] = 0.f;
		}

		int Slot = 0;
		for(const auto& DropData : DropsJson)
		{
			if(Slot >= MAX_DROPPED_FROM_MOBS)
				break;

			const int ItemID = DropData.value("item_id", 0);
			if(ItemID <= 0)
				continue;

			MobInfo.m_aDropItem[Slot] = ItemID;
			MobInfo.m_aValueItem[Slot] = maximum(1, DropData.value("count", 1));
			MobInfo.m_aRandomItem[Slot] = maximum(0.0f, DropData.value("chance", 0.0f));
			++Slot;
		}
	}

public:
	explicit ScenarioMobSpawn(const nlohmann::json& j, bool RequireTag = false)
		: m_Tag(j.value("tag", std::string{}))
	{
		const auto Keep = j.value("keep", std::string("step"));
		if(Keep != "step" && Keep != "scenario")
			throw std::invalid_argument("keep must be step or scenario");
		m_KeepScenario = Keep == "scenario" && !m_Tag.empty();
		// Untagged mobs are not tracked, so they cannot outlive the step: say so instead of silently ignoring keep
		if(Keep == "scenario" && m_Tag.empty())
			dbg_msg("scenario", "keep \"scenario\" needs a tag; the mobs stay for the step only");
		if(RequireTag && m_Tag.empty())
			throw std::invalid_argument("tag is required");

		const float ConfigActiveRadius = static_cast<float>(g_Config.m_SvMapDistanceActveBot);
		const float ActiveRadius = j.value("activeradius", ConfigActiveRadius);
		const vec2 StepPosition = j.value("position", vec2 {});

		// a following mob_control cannot reach mobs that have no character yet, on_spawn can
		const auto OnSpawnJson = j.value("on_spawn", nlohmann::json::object());
		if(!OnSpawnJson.is_object())
			throw std::invalid_argument("on_spawn must be an object");
		if(OnSpawnJson.contains("invulnerable"))
			m_OnSpawnInvulnerable = OnSpawnJson.at("invulnerable").get<bool>();
		if(OnSpawnJson.contains("behavior"))
			m_OnSpawnBehavior = ReadBehaviors(OnSpawnJson.at("behavior"));

		const auto Mobs = j.value("mobs", nlohmann::json::array());
		if(!Mobs.is_array())
			throw std::invalid_argument("mobs must be an array");

		for(const auto& Data : Mobs)
		{
			if(!Data.is_object())
				throw std::invalid_argument("mob must be an object");
			Mob Entry {{}, ParseScenarioNumberField(Data, "level", 1),
				ParseScenarioNumberField(Data, "power", 1), ParseScenarioNumberField(Data, "count", 1)};
			auto& Info = Entry.m_Info;
			Info.m_BotID = Data.value("bot_id", (int)NOPE);
			Info.m_Boss = Data.value("boss", false);
			Info.m_Profile = Data.value("profile", Info.m_Boss ? std::string("boss") : std::string("trash"));
			Info.m_Scale = std::clamp(Data.value("scale", 100), 1, 1000);
			Info.m_Tier = std::clamp(Data.value("tier", 1), 1, 3);
			Info.m_Depth = std::clamp(Data.value("depth", 0), 0, 100);
			Info.m_Position = ResolveMobPosition(Data, StepPosition);
			Info.m_Radius = j.value("radius", 800.f);
			Info.m_LimitMoving = true;
			Info.m_ActiveRadius = ActiveRadius > 1.f ? ActiveRadius : ConfigActiveRadius;
			Info.m_WanderRadius = j.value("wanderradius", 0.f);
			Info.m_Respawn = m_Tag.empty();
			ApplyBehaviors(Info, Data);
			ApplyDebuffs(Info, Data);
			ApplyDrops(Info, Data);
			m_vMobs.push_back(std::move(Entry));
		}
	}

	void SpawnMobs(ScenarioBase& Scenario) const
	{
		SpawnMobs(Scenario, [](const CPlayerBot&) {});
	}

	template<typename F>
	void SpawnMobs(ScenarioBase& Scenario, F&& OnSpawn) const
	{
		auto* pGS = Scenario.GS();
		if(!pGS || !Scenario.Server())
			return;
		const auto Players = Scenario.GetPlayers();
		for(const auto& Entry : m_vMobs)
		{
			auto Info = Entry.m_Info;
			if(!DataBotInfo::IsDataBotValid(Info.m_BotID))
				continue;

			const int SpawnMobID = ms_NextReservedMobID.fetch_sub(1);
			Info.m_Level = EvalScenarioNumberField(Entry.m_Level, Scenario);
			Info.m_Power = Balance::Get().CalculateScenarioMobPower(Players,
				EvalScenarioNumberField(Entry.m_Power, Scenario), Scenario.IsGroupScenario());
			Info.m_WorldID = pGS->GetWorldID();
			Info.m_PartySize = Scenario.IsGroupScenario() ? std::max(1, static_cast<int>(Players.size())) : 1;

			for(int Index = 0, Count = EvalScenarioNumberField(Entry.m_Count, Scenario); Index < Count; ++Index)
			{
				auto* pBot = pGS->CreateBot(TYPE_BOT_MOB, Info.m_BotID, SpawnMobID);
				// no free slot for this entry: the next entries may still fit
				if(!pBot)
					break;
				pBot->InitBotMobInfo(Info);
				// the character is created on a later tick and reads these fields from the info
				if(m_OnSpawnInvulnerable)
					pBot->GetMobInfo().m_Invulnerable = *m_OnSpawnInvulnerable;
				if(!m_OnSpawnBehavior.empty())
					pBot->GetMobInfo().InitBehaviors(DBSet(m_OnSpawnBehavior));
				Scenario.AddTagged(m_Tag, *pBot, m_KeepScenario);
				OnSpawn(*pBot);
			}
		}
	}
};

#endif
