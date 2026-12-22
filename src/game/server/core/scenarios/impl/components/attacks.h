#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ATTACKS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ATTACKS_H

#include <scenarios/base/scenario_base.h>

#include <generated/server_data.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/playerbot.h>

#include "base.h"

#include <cmath>
#include <cstdlib>

namespace
{
	// Shape hit tests. Angles are degrees, as stored in the blueprint.
	bool IsInCircle(vec2 Pos, vec2 Center, float Radius)
	{
		return distance(Pos, Center) <= Radius;
	}

	bool IsInRotatedRect(vec2 Pos, vec2 Center, float Width, float Height, float AngleDeg)
	{
		const float Angle = -AngleDeg * pi / 180.f;
		const vec2 Diff = Pos - Center;
		const vec2 Local = vec2(Diff.x * cos(Angle) - Diff.y * sin(Angle), Diff.x * sin(Angle) + Diff.y * cos(Angle));
		return std::abs(Local.x) <= Width / 2.f && std::abs(Local.y) <= Height / 2.f;
	}

	bool IsInCone(vec2 Pos, vec2 Center, float Radius, float DirectionDeg, float SpreadDeg)
	{
		const vec2 Diff = Pos - Center;
		if(length(Diff) > Radius)
			return false;
		const float DiffDeg = std::remainder(atan2(Diff.y, Diff.x) * 180.f / pi - DirectionDeg, 360.f);
		return std::abs(DiffDeg) <= SpreadDeg / 2.f;
	}

	vec2 RandomPointInCircle(vec2 Center, float Radius)
	{
		if(Radius <= 0.f)
			return Center;
		const float Angle = (float)rand() / (float)RAND_MAX * 2.f * pi;
		const float Distance = sqrtf((float)rand() / (float)RAND_MAX) * Radius;
		return Center + vec2(cos(Angle) * Distance, sin(Angle) * Distance);
	}
}

/**
 * @class ScenarioMobAttackComponent
 * @brief A tagged mob group warns a danger area, then strikes the participants inside it.
 *
 * One component is a whole attack pattern. The group warns every strike area for `prepare`
 * seconds (a pulsing explosion at each strike center — the existing area visual, drawn at the
 * exact centers that will be struck, so the warning and the strike always match), then strikes:
 * the participants whose character is inside the shape take `damage`. The shape is a circle, a
 * rotated rectangle, a line (a thin rectangle) or a cone.
 *
 * Strike centers are positioned relative to the tagged mobs (`mob` — one area per living mob),
 * the participants (`player`), a fixed map point (`position`) or random points around a point
 * (`random`, `count` of them within `radius`); every center gets `offset`. Multiple strikes are
 * supported: `strikes` rounds (1 — single, N — repeat N times, 0 — repeat until the component
 * stops), `interval` seconds between rounds, and `simultaneous` decides whether all areas in a
 * round strike together or one after another.
 *
 * During the attack the tagged mobs can be held in place (`freeze`: movement, gravity and
 * incoming damage are blocked, including in the air) and shielded (`invulnerable`); both are
 * restored when the component ends or the scenario stops, so nothing leaks into the next step.
 */
class ScenarioMobAttackComponent final : public PlayerAwareComponent
{
	struct Center
	{
		vec2 Pos {};
		int FromCID {-1};
	};

	// a mob the component froze or re-shielded: remembered to put it back on end
	struct FrozenMob
	{
		int CID {};
		vec2 Pos {};
		bool OriginalInvulnerable {};
	};

	enum Phase
	{
		PhaseWarning,
		PhaseStriking
	};

	std::string m_Tag;
	std::string m_Shape;
	std::string m_Anchor;
	vec2 m_Position {};
	vec2 m_Offset {};
	ScenarioNumberField m_Radius {100}, m_Width {0}, m_Height {0}, m_Length {0};
	ScenarioNumberField m_Angle {0}, m_Spread {90}, m_Prepare {2}, m_Damage {10};
	ScenarioNumberField m_Strikes {1}, m_Interval {0};
	int m_Count {1};
	bool m_Simultaneous {true};
	bool m_Freeze {false};
	std::string m_Invulnerable;
	std::string m_Effect;

	Phase m_Phase {PhaseWarning};
	int m_Round {};
	int m_AreaIndex {};
	int64_t m_DeadlineTick {};
	int64_t m_AreaDeadlineTick {};
	int64_t m_NextWarningTick {};
	int m_IntervalTick {};
	std::vector<FrozenMob> m_vFrozen;

public:
	static constexpr std::string_view Name = "mob_attack";

	explicit ScenarioMobAttackComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Tag = j.value("tag", std::string{});
		if(m_Tag.empty())
			throw std::invalid_argument("tag is required");
		m_Shape = j.value("shape", std::string("circle"));
		m_Anchor = j.value("anchor", std::string("mob"));
		m_Position = j.value("position", vec2 {});
		m_Offset = j.value("offset", vec2 {});
		m_Radius = ParseNumberField(j, "radius", 100);
		m_Width = ParseNumberField(j, "width", 0);
		m_Height = ParseNumberField(j, "height", 0);
		m_Length = ParseNumberField(j, "length", 0);
		m_Angle = ParseNumberField(j, "angle", 0);
		m_Spread = ParseNumberField(j, "spread", 90);
		m_Prepare = ParseNumberField(j, "prepare", 2);
		m_Damage = ParseNumberField(j, "damage", 10);
		m_Strikes = ParseNumberField(j, "strikes", 1);
		m_Interval = ParseNumberField(j, "interval", 0);
		m_Count = j.value("count", 1);
		m_Simultaneous = j.value("simultaneous", true);
		m_Freeze = j.value("freeze", false);
		m_Invulnerable = j.value("invulnerable", std::string(""));
		m_Effect = j.value("effect", std::string("explosion"));
	}

private:
	bool Hits(vec2 Pos, vec2 Center) const
	{
		const float Radius = float(EvalNumberField(m_Radius));
		const float Width = float(EvalNumberField(m_Width));
		const float Height = float(EvalNumberField(m_Height));
		const float Length = float(EvalNumberField(m_Length));
		const float Angle = float(EvalNumberField(m_Angle));
		const float Spread = float(EvalNumberField(m_Spread));
		if(m_Shape == "rect")
			return IsInRotatedRect(Pos, Center, Width, Height, Angle);
		if(m_Shape == "line")
			return IsInRotatedRect(Pos, Center, Length, Width, Angle);
		if(m_Shape == "cone")
			return IsInCone(Pos, Center, Radius, Angle, Spread);
		return IsInCircle(Pos, Center, Radius);
	}

	std::vector<Center> Centers() const
	{
		std::vector<Center> vCenters;
		if(m_Anchor == "position")
		{
			vCenters.push_back({m_Position + m_Offset, -1});
			return vCenters;
		}
		if(m_Anchor == "player")
		{
			ForEachScenarioPlayer([&](CPlayer* pPlayer)
			{
				if(auto* pChr = pPlayer->GetCharacter())
					vCenters.push_back({pChr->GetPos() + m_Offset, -1});
			});
			return vCenters;
		}
		if(m_Anchor == "random")
		{
			const float Radius = float(EvalNumberField(m_Radius));
			for(int i = 0; i < std::max(1, m_Count); ++i)
				vCenters.push_back({RandomPointInCircle(m_Position + m_Offset, Radius), -1});
			return vCenters;
		}
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
		{
			if(auto* pChr = Bot.GetCharacter())
				vCenters.push_back({pChr->GetPos() + m_Offset, Bot.GetCID()});
		});
		return vCenters;
	}

	void BeginRound()
	{
		m_Phase = PhaseWarning;
		m_AreaIndex = 0;
		m_DeadlineTick = Deadline(Server()->Tick(), Server()->TickSpeed(), EvalNumberField(m_Prepare));
		m_NextWarningTick = Server()->Tick() + Server()->TickSpeed();
	}

	void AdvanceOrFinish()
	{
		++m_Round;
		const int Strikes = EvalNumberField(m_Strikes);
		if(Strikes <= 0 || m_Round < Strikes)
			BeginRound();
		else
			Finish();
	}

	// holds the frozen mobs exactly where they were, gravity included
	void EnforceFreeze()
	{
		if(!m_Freeze || m_vFrozen.empty() || !Server())
			return;
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
		{
			const int CID = Bot.GetCID();
			if(auto* pChr = Bot.GetCharacter())
			{
				for(const auto& Frozen : m_vFrozen)
				{
					if(Frozen.CID == CID)
					{
						pChr->SetVelocity({});
						pChr->SetPos(Frozen.Pos);
						return;
					}
				}
			}
		});
	}

	void OnStartImpl() override
	{
		m_IntervalTick = Server() ? std::max(0, Server()->TickSpeed() * int(EvalNumberField(m_Interval))) : 0;

		// the attacking mobs are the only ones this component may pin down
		if(m_Freeze || !m_Invulnerable.empty())
		{
			Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
			{
				auto* pChr = Bot.GetCharacter();
				if(!pChr)
					return;
				const bool OriginalInvulnerable = Bot.GetMobInfo().m_Invulnerable;
				if(m_Freeze)
					pChr->SetScenarioRestrictions(true, true, false);
				// remembered for OnEnd: freeze restores movement, invulnerable restores the shield
				m_vFrozen.push_back({Bot.GetCID(), pChr->GetPos(), OriginalInvulnerable});
				if(!m_Invulnerable.empty())
					Bot.GetMobInfo().m_Invulnerable = (m_Invulnerable == "true");
			});
		}

		BeginRound();
	}

	void OnActiveImpl() override
	{
		if(!Server() || !GS())
			return;

		// a mob group that already spawned and lost all its mobs cannot strike: cancel
		if(m_Anchor == "mob" && Scenario()->WasTagSpawned(m_Tag) && Scenario()->TagAlive(m_Tag) == 0)
		{
			Finish();
			return;
		}

		EnforceFreeze();

		const auto vCenters = Centers();
		const int Tick = Server()->Tick();

		if(vCenters.empty())
		{
			Finish();
			return;
		}

		if(m_Phase == PhaseWarning)
		{
			// the warning: one pulse of the area visual per second, at the exact strike centers
			if(Tick >= m_NextWarningTick)
			{
				for(const auto& Center : vCenters)
					GS()->CreateExplosion(Center.Pos, -1, WEAPON_WORLD, 0);
				m_NextWarningTick = Tick + Server()->TickSpeed();
			}
			if(Tick >= m_DeadlineTick)
			{
				if(m_Simultaneous)
				{
					for(const auto& Center : vCenters)
						Strike(Center);
					AdvanceOrFinish();
				}
				else
				{
					m_Phase = PhaseStriking;
					m_AreaIndex = 0;
					Strike(vCenters[0]);
					if(vCenters.size() > 1)
						m_AreaDeadlineTick = Tick + m_IntervalTick;
					else
						AdvanceOrFinish();
				}
			}
			return;
		}

		// sequential strike: one area every `interval`
		if(Tick >= m_AreaDeadlineTick)
		{
			Strike(vCenters[m_AreaIndex]);
			++m_AreaIndex;
			if(m_AreaIndex >= int(vCenters.size()))
				AdvanceOrFinish();
			else
				m_AreaDeadlineTick = Tick + m_IntervalTick;
		}
	}

	void Strike(const Center& Center)
	{
		const int Damage = EvalNumberField(m_Damage);
		if(m_Effect == "hammer")
			GS()->CreateHammerHit(Center.Pos);
		else
			GS()->CreateExplosion(Center.Pos, -1, WEAPON_WORLD, 0);
		ForEachScenarioPlayer([&](CPlayer* pPlayer)
		{
			auto* pChr = pPlayer->GetCharacter();
			if(pChr && Hits(pChr->GetPos(), Center.Pos))
				pChr->TakeDamage(vec2(0, 0), Damage, Center.FromCID, WEAPON_WORLD);
		});
	}

	void OnEndImpl() override
	{
		// put every pinned mob back: movement, damage and its original shield
		if(m_vFrozen.empty() || !Server())
			return;
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
		{
			const int CID = Bot.GetCID();
			for(const auto& Frozen : m_vFrozen)
			{
				if(Frozen.CID != CID)
					continue;
				if(auto* pChr = Bot.GetCharacter())
					pChr->SetScenarioRestrictions(false, false, false);
				if(!m_Invulnerable.empty())
					Bot.GetMobInfo().m_Invulnerable = Frozen.OriginalInvulnerable;
				return;
			}
		});
		m_vFrozen.clear();
	}
};

#endif
