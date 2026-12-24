#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ATTACKS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_ATTACKS_H

#include <scenarios/base/scenario_base.h>

#include <generated/server_data.h>

#include <game/server/core/entities/group/entitiy_group.h>
#include <game/server/core/scenarios/entities/attack_area_fill.h>
#include <game/server/core/scenarios/base/scenario_target_expr.h>
#include <game/server/core/scenarios/entities/scenario_visuals.h>
#include <game/server/entity_manager.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/playerbot.h>

#include "base.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>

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
 * seconds. A typed Laser Snap outline shows the exact collision shape (circle, ring, rectangle,
 * line or cone sector) during the wind-up, filled with jittering projectiles that mark the area
 * where damage will land. The markers are visible only to scenario participants, change to the
 * urgent laser type shortly before impact, and remain fixed for the full round. Moving outside
 * the marked shape is a valid dodge.
 *
 * Strike centers are positioned relative to the tagged mobs (`mob` — one area per living mob),
 * the participants (`player`), a fixed map point (`position`) or random points around a point
 * (`random`, `count` of them within `radius`); every center gets `offset`. Multiple strikes are
 * supported: `strikes` rounds (1 — single, N — repeat N times, 0 — repeat until the component
 * stops), `interval` seconds between rounds, and `simultaneous` decides whether all areas in a
 * round strike together or one after another.
 *
 * Directional shapes (rectangle, line and cone) automatically pin the tagged mobs while a
 * strike is telegraphed and lands; other shapes can opt into `freeze`. Between rounds the
 * mobs are released and keep fighting with their normal AI. The freeze is the hard,
 * pinned kind: the mob is held exactly at the round's start position in the air
 * (gravity suspended), unlike a soft freeze (`character_restrictions` on players),
 * where gravity still applies and the character falls to the ground. Incoming
 * damage remains enabled. `invulnerable` is an independent optional shield
 * override and its original value is restored when the component ends.
 *
 * A round only happens when it can reach somebody: a mob-anchored area needs a live
 * participant within `trigger_range` (0 — inside the shape itself), and an authored
 * `position`/`random` area only when `trigger_range` is set above 0. Without a target the
 * component waits in cooldown instead of striking empty air while the mob stands still.
 * The `ring` shape hits an annulus between `inner_radius` (0 — half of `radius`) and
 * `radius`; the `blast` effect detonates around the shape perimeter instead of its center.
 */
class ScenarioMobAttackComponent final : public PlayerAwareComponent
{
	struct Center
	{
		vec2 Pos {};
		int FromCID {-1};
		float AngleDeg {};
		bool TargetResolved {true};
	};

	// a mob the component froze or re-shielded: remembered to put it back on end
	struct FrozenMob
	{
		int CID {};
		vec2 Pos {};
		bool OriginalInvulnerable {};
		bool OriginalMovementDisabled {};
		bool Applied {};
	};

	enum Phase
	{
		PhaseWarning,
		PhaseStriking,
		PhaseCooldown
	};

	std::string m_Tag;
	std::string m_Shape;
	std::string m_Anchor;
	std::string m_DirectionMode;
	vec2 m_Position {};
	vec2 m_Offset {};
	ScenarioNumberField m_Radius {100}, m_InnerRadius {0}, m_Width {0}, m_Height {0}, m_Length {0}, m_TargetRange {0}, m_TriggerRange {0};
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
	int m_IntervalTick {};
	std::vector<FrozenMob> m_vFrozen;
	std::vector<Center> m_vStrikeCenters;
	std::shared_ptr<CEntityGroup> m_pMarkerGroup;
	int64_t m_MarkerMask {};
	bool m_MarkerUrgent {};
	float m_ResolvedRadius {100.f};
	float m_ResolvedInnerRadius {};
	float m_ResolvedWidth {};
	float m_ResolvedHeight {};
	float m_ResolvedLength {};
	float m_ResolvedSpread {90.f};
	bool m_FreezeApplied {};

public:
	static constexpr std::string_view Name = "mob_attack";

	explicit ScenarioMobAttackComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Tag = j.value("tag", std::string{});
		if(m_Tag.empty())
			throw std::invalid_argument("tag is required");
		m_Shape = j.value("shape", std::string("circle"));
		if(m_Shape != "circle" && m_Shape != "ring" && m_Shape != "rect" && m_Shape != "line" && m_Shape != "cone")
			throw std::invalid_argument("shape must be circle, ring, rect, line or cone");
		m_Anchor = j.value("anchor", std::string("mob"));
		if(m_Anchor != "mob" && m_Anchor != "player" && m_Anchor != "position" && m_Anchor != "random")
			throw std::invalid_argument("anchor must be mob, player, position or random");
		m_DirectionMode = j.value("direction", std::string("target"));
		if(m_DirectionMode != "target" && m_DirectionMode != "angle")
			throw std::invalid_argument("direction must be target or angle");
		m_Position = j.value("position", vec2 {});
		m_Offset = j.value("offset", vec2 {});
		m_Radius = ParseNumberField(j, "radius", 100);
		m_Width = ParseNumberField(j, "width", 0);
		m_Height = ParseNumberField(j, "height", 0);
		m_Length = ParseNumberField(j, "length", 0);
		m_TargetRange = ParseNumberField(j, "target_range", 0);
		m_InnerRadius = ParseNumberField(j, "inner_radius", 0);
		m_TriggerRange = ParseNumberField(j, "trigger_range", 0);
		m_Angle = ParseNumberField(j, "angle", 0);
		m_Spread = ParseNumberField(j, "spread", 90);
		m_Prepare = ParseNumberField(j, "prepare", 2);
		m_Damage = ParseNumberField(j, "damage", 10, true);
		m_Strikes = ParseNumberField(j, "strikes", 1);
		m_Interval = ParseNumberField(j, "interval", 1);
		m_Count = j.value("count", 1);
		if(m_Count < 1 || m_Count > 32)
			throw std::invalid_argument("count must be between 1 and 32");
		m_Simultaneous = j.value("simultaneous", true);
		m_Freeze = IsDirectionalShape() || j.value("freeze", false);
		m_Invulnerable = j.value("invulnerable", std::string(""));
		if(!m_Invulnerable.empty() && m_Invulnerable != "true" && m_Invulnerable != "false")
			throw std::invalid_argument("invulnerable must be true or false");
		m_Effect = j.value("effect", std::string("explosion"));
		if(m_Effect != "hammer" && m_Effect != "explosion" && m_Effect != "blast")
			throw std::invalid_argument("effect must be hammer, explosion or blast");
	}

private:
	bool IsDirectionalShape() const
	{
		return m_Shape == "rect" || m_Shape == "line" || m_Shape == "cone";
	}

	bool HasValidResolvedShape() const
	{
		if(m_Shape == "circle" || m_Shape == "cone")
			return m_ResolvedRadius > 0.f;
		if(m_Shape == "ring")
			return m_ResolvedRadius > 0.f && m_ResolvedInnerRadius >= 0.f && m_ResolvedInnerRadius < m_ResolvedRadius;
		if(m_Shape == "rect")
			return m_ResolvedWidth > 0.f && m_ResolvedHeight > 0.f;
		if(m_Shape == "line")
			return m_ResolvedLength > 0.f && m_ResolvedWidth > 0.f;
		return false;
	}

	//! Farthest distance from the center to a point of the shape: the default trigger reach.
	float ShapeExtent() const
	{
		if(m_Shape == "rect")
			return 0.5f * sqrtf(m_ResolvedWidth * m_ResolvedWidth + m_ResolvedHeight * m_ResolvedHeight);
		if(m_Shape == "line")
			return 0.5f * sqrtf(m_ResolvedLength * m_ResolvedLength + m_ResolvedWidth * m_ResolvedWidth);
		return m_ResolvedRadius;
	}

	//! True when a live participant is within `Range` of the center: the strike can reach somebody.
	bool HasTargetNear(vec2 Center, float Range) const
	{
		bool Found = false;
		ForEachScenarioPlayer([&](CPlayer* pPlayer)
		{
			const auto* pChr = pPlayer->GetCharacter();
			if(!Found && pChr && pChr->IsAlive() && distance(pChr->GetPos(), Center) <= Range)
				Found = true;
		});
		return Found;
	}

	float AngleFromTo(vec2 From, vec2 To, float FallbackAngle) const
	{
		const vec2 Diff = To - From;
		if(length(Diff) < 0.01f)
			return FallbackAngle;
		return std::atan2(Diff.y, Diff.x) * 180.f / pi;
	}

	bool Hits(vec2 Pos, vec2 Center, float AngleDeg) const
	{
		if(m_Shape == "rect")
			return m_ResolvedWidth > 0.f && m_ResolvedHeight > 0.f &&
				IsInRotatedRect(Pos, Center, m_ResolvedWidth, m_ResolvedHeight, AngleDeg);
		if(m_Shape == "line")
			return m_ResolvedLength > 0.f && m_ResolvedWidth > 0.f &&
				IsInRotatedRect(Pos, Center, m_ResolvedLength, m_ResolvedWidth, AngleDeg);
		if(m_Shape == "cone")
			return m_ResolvedRadius > 0.f && IsInCone(Pos, Center, m_ResolvedRadius, AngleDeg, m_ResolvedSpread);
		if(m_Shape == "ring")
		{
			const float Distance = distance(Pos, Center);
			return Distance >= m_ResolvedInnerRadius && Distance <= m_ResolvedRadius;
		}
		return IsInCircle(Pos, Center, m_ResolvedRadius);
	}

	vec2 RotateOffset(vec2 Offset, float AngleDeg) const
	{
		const float Angle = AngleDeg * pi / 180.f;
		const float CosAngle = std::cos(Angle);
		const float SinAngle = std::sin(Angle);
		return vec2(
			Offset.x * CosAngle - Offset.y * SinAngle,
			Offset.x * SinAngle + Offset.y * CosAngle);
	}

	void ClearMarkers()
	{
		if(m_pMarkerGroup)
		{
			m_pMarkerGroup->ForEachEntity([](CBaseEntity* pEntity)
			{
				pEntity->MarkForDestroy();
			});
		}
		m_pMarkerGroup.reset();
		m_MarkerMask = 0;
		m_MarkerUrgent = false;
	}

	void SetMarkerLaserType(int LaserType)
	{
		if(!m_pMarkerGroup)
			return;

		m_pMarkerGroup->ForEachEntity([LaserType](CBaseEntity* pEntity)
		{
			if(auto* pLaser = dynamic_cast<CLaserEntity*>(pEntity))
				pLaser->GetOptions().LaserType = LaserType;
		});
	}

	void CreateMarkers()
	{
		if(!m_MarkerMask || m_vStrikeCenters.empty() || m_pMarkerGroup)
			return;

		m_pMarkerGroup = CEntityGroup::NewGroup(&GS()->m_World, CGameWorld::ENTTYPE_VISUAL);
		if(!m_pMarkerGroup)
		{
			m_vStrikeCenters.clear();
			Finish();
			return;
		}

		for(size_t i = 0; i < m_vStrikeCenters.size(); ++i)
		{
			const auto& Center = m_vStrikeCenters[i];
			DrawArea(Center);
			DrawAreaPriority(Center, i);
		}

		CreateAreaFill();

		// A failed warning must cancel the strike rather than hit without a readable warning.
		if(!m_pMarkerGroup->IsActive())
		{
			ClearMarkers();
			m_vStrikeCenters.clear();
			Finish();
			return;
		}

		// A participant joining after the phase began still gets a full warning window.
		const int PrepareTicks = std::max(1, round_to_int(std::max(0.f, float(EvalNumberField(m_Prepare))) * Server()->TickSpeed()));
		m_DeadlineTick = int64_t(Server()->Tick()) + PrepareTicks;
	}

	void RefreshMarkerMask()
	{
		int64_t CurrentMask = 0;
		ForEachScenarioPlayer([&CurrentMask](CPlayer* pPlayer)
		{
			CurrentMask |= CmaskOne(pPlayer->GetCID());
		});

		if(!m_pMarkerGroup)
		{
			m_MarkerMask = CurrentMask;
			CreateMarkers();
			return;
		}
		if(CurrentMask == m_MarkerMask)
			return;

		const int64_t PreviousMask = m_MarkerMask;
		m_MarkerMask = CurrentMask;
		m_pMarkerGroup->ForEachEntity([CurrentMask](CBaseEntity* pEntity)
		{
			pEntity->SetMask(CurrentMask);
		});

		if(PreviousMask == 0 && CurrentMask != 0)
		{
			const int PrepareTicks = std::max(1, round_to_int(std::max(0.f, float(EvalNumberField(m_Prepare))) * Server()->TickSpeed()));
			m_DeadlineTick = int64_t(Server()->Tick()) + PrepareTicks;
		}
	}

	void AddMarker(vec2 From, vec2 To) const
	{
		if(!m_pMarkerGroup || distance(From, To) < 1.f)
			return;

		if(auto* pLaser = m_pMarkerGroup->CreateLaser(From, To, LASERTYPE_FREEZE))
			pLaser->SetMask(m_MarkerMask);
	}

	void DrawClosedOutline(const std::vector<vec2>& vPoints) const
	{
		if(vPoints.size() < 2)
			return;
		for(size_t i = 0; i < vPoints.size(); ++i)
			AddMarker(vPoints[i], vPoints[(i + 1) % vPoints.size()]);
	}

	vec2 RandomPointInShape(const Center& Area) const
	{
		const float U = (float)rand() / (float)RAND_MAX;
		const float V = (float)rand() / (float)RAND_MAX;
		if(m_Shape == "circle")
			return RandomPointInCircle(Area.Pos, m_ResolvedRadius);
		if(m_Shape == "ring")
		{
			const float Inner = m_ResolvedInnerRadius;
			const float Outer = m_ResolvedRadius;
			const float Radius = sqrtf(Inner * Inner + U * (Outer * Outer - Inner * Inner));
			const float Angle = V * 2.f * pi;
			return Area.Pos + vec2(cos(Angle) * Radius, sin(Angle) * Radius);
		}
		if(m_Shape == "rect" || m_Shape == "line")
		{
			const float HalfWidth = (m_Shape == "line" ? m_ResolvedLength : m_ResolvedWidth) * 0.5f;
			const float HalfHeight = (m_Shape == "line" ? m_ResolvedWidth : m_ResolvedHeight) * 0.5f;
			return Area.Pos + RotateOffset(vec2((2.f * U - 1.f) * HalfWidth, (2.f * V - 1.f) * HalfHeight), Area.AngleDeg);
		}
		const float Angle = (Area.AngleDeg - m_ResolvedSpread * 0.5f + U * m_ResolvedSpread) * pi / 180.f;
		return Area.Pos + vec2(cos(Angle) * sqrtf(V) * m_ResolvedRadius, sin(Angle) * sqrtf(V) * m_ResolvedRadius);
	}

	void CreateAreaFill() const
	{
		if(!m_pMarkerGroup || m_vStrikeCenters.empty())
			return;
		const int Count = std::clamp(4 * (int)m_vStrikeCenters.size(), 4, 10);
		const auto vCenters = m_vStrikeCenters;
		auto* pFill = new CAttackAreaFill(&GS()->m_World, m_pMarkerGroup, vCenters[0].Pos, Count,
			[this, vCenters]
			{
				const auto& Area = vCenters[rand() % vCenters.size()];
				return RandomPointInShape(Area);
			});
		pFill->SetMask(m_MarkerMask);
	}

	void DrawAreaPriority(const Center& Center, size_t Index) const
	{
		if(!m_pMarkerGroup)
			return;

		const float PrepareSeconds = std::max(0.f, float(EvalNumberField(m_Prepare)));
		const float IntervalSeconds = std::max(0.5f, float(EvalNumberField(m_Interval)));
		const float ImpactSeconds = PrepareSeconds + (m_Simultaneous ? 0.f : IntervalSeconds * static_cast<float>(Index));
		char aLabel[32];
		if(m_Simultaneous)
			str_copy(aLabel, "ALL", sizeof(aLabel));
		else
			str_format(aLabel, sizeof(aLabel), "%d  %.1fs", static_cast<int>(Index + 1), ImpactSeconds);

		// Use a compact label above the danger area instead of placing large text
		// over the center, where it obscures the player and overlapping outlines.
		const float LabelOffset = ShapeExtent() * 0.18f + 32.f;
		GS()->EntityManager()->TextMask(m_MarkerMask, Center.Pos - vec2(0.f, LabelOffset),
			std::max(1, round_to_int(PrepareSeconds * Server()->TickSpeed())), EEntityTextType::Projectile, aLabel);

		// The first impact is explicitly bracketed. Later areas keep a small center
		// cross so their actual hit centers remain easy to distinguish.
		const bool IsFirstImpact = !m_Simultaneous && Index == 0;
		const float Arm = IsFirstImpact ? 24.f : 12.f;
		const float Gap = IsFirstImpact ? 8.f : 5.f;
		AddMarker(Center.Pos - vec2(Arm, 0.f), Center.Pos - vec2(Gap, 0.f));
		AddMarker(Center.Pos + vec2(Gap, 0.f), Center.Pos + vec2(Arm, 0.f));
		AddMarker(Center.Pos - vec2(0.f, Arm), Center.Pos - vec2(0.f, Gap));
		AddMarker(Center.Pos + vec2(0.f, Gap), Center.Pos + vec2(0.f, Arm));

		if(IsFirstImpact)
		{
			// Four corner brackets make the first strike zone stand out without
			// drawing another full circle over the existing hitbox boundary.
			const float Bracket = 34.f;
			const float Inset = 12.f;
			const vec2 Corners[] = {
				Center.Pos + vec2(-Bracket, -Bracket), Center.Pos + vec2(Bracket, -Bracket),
				Center.Pos + vec2(Bracket, Bracket), Center.Pos + vec2(-Bracket, Bracket)};
			for(const auto& Corner : Corners)
			{
				const vec2 Horizontal = vec2(Corner.x < Center.Pos.x ? Inset : -Inset, 0.f);
				const vec2 Vertical = vec2(0.f, Corner.y < Center.Pos.y ? Inset : -Inset);
				AddMarker(Corner, Corner + Horizontal);
				AddMarker(Corner, Corner + Vertical);
			}
		}
	}

	void DrawArea(const Center& Center) const
	{
		if(m_Shape == "circle")
		{
			ScenarioVisuals::DrawCircleOutline(Center.Pos, m_ResolvedRadius,
				[this](vec2 From, vec2 To) { AddMarker(From, To); });

			// Four short inward ticks distinguish the warning radius from ordinary map geometry.
			for(int i = 0; i < 4; ++i)
			{
				const float Angle = i * pi * 0.5f;
				const vec2 Direction = vec2(cos(Angle), sin(Angle));
				AddMarker(Center.Pos + Direction * (m_ResolvedRadius * 0.82f),
					Center.Pos + Direction * (m_ResolvedRadius * 0.98f));
			}
			return;
		}

		if(m_Shape == "ring")
		{
			ScenarioVisuals::DrawCircleOutline(Center.Pos, m_ResolvedRadius,
				[this](vec2 From, vec2 To) { AddMarker(From, To); });
			ScenarioVisuals::DrawCircleOutline(Center.Pos, m_ResolvedInnerRadius,
				[this](vec2 From, vec2 To) { AddMarker(From, To); });
			// Four spokes tie the two outlines into one readable annulus.
			for(int i = 0; i < 4; ++i)
			{
				const float Angle = i * pi * 0.5f;
				const vec2 Direction = vec2(cos(Angle), sin(Angle));
				AddMarker(Center.Pos + Direction * m_ResolvedInnerRadius,
					Center.Pos + Direction * m_ResolvedRadius);
			}
			return;
		}

		if(m_Shape == "rect" || m_Shape == "line")
		{
			const float HalfWidth = (m_Shape == "line" ? m_ResolvedLength : m_ResolvedWidth) * 0.5f;
			const float HalfHeight = (m_Shape == "line" ? m_ResolvedWidth : m_ResolvedHeight) * 0.5f;
			DrawClosedOutline({
				Center.Pos + RotateOffset(vec2(-HalfWidth, -HalfHeight), Center.AngleDeg),
				Center.Pos + RotateOffset(vec2(HalfWidth, -HalfHeight), Center.AngleDeg),
				Center.Pos + RotateOffset(vec2(HalfWidth, HalfHeight), Center.AngleDeg),
				Center.Pos + RotateOffset(vec2(-HalfWidth, HalfHeight), Center.AngleDeg)
			});
			return;
		}

		// A cone is drawn as two straight sides and a segmented arc.
		const float StartAngle = (Center.AngleDeg - m_ResolvedSpread * 0.5f) * pi / 180.f;
		const float EndAngle = (Center.AngleDeg + m_ResolvedSpread * 0.5f) * pi / 180.f;
		const int FullCircleSegments = ScenarioVisuals::CircleSegmentCount(m_ResolvedRadius);
		const int Segments = std::max(4, round_to_int(FullCircleSegments * m_ResolvedSpread / 360.f));
		vec2 Previous = Center.Pos + vec2(cos(StartAngle), sin(StartAngle)) * m_ResolvedRadius;
		AddMarker(Center.Pos, Previous);
		for(int i = 1; i <= Segments; ++i)
		{
			const float Angle = StartAngle + (EndAngle - StartAngle) * i / Segments;
			const vec2 Next = Center.Pos + vec2(cos(Angle), sin(Angle)) * m_ResolvedRadius;
			AddMarker(Previous, Next);
			Previous = Next;
		}
		AddMarker(Previous, Center.Pos);
	}

	std::vector<Center> Centers() const
	{
		std::vector<Center> m_vStrikeCenters;
		if(m_Anchor == "position")
		{
			m_vStrikeCenters.push_back({m_Position + m_Offset, -1});
			return m_vStrikeCenters;
		}
		if(m_Anchor == "player")
		{
			ForEachScenarioPlayer([&](CPlayer* pPlayer)
			{
				if(auto* pChr = pPlayer->GetCharacter())
					m_vStrikeCenters.push_back({pChr->GetPos() + m_Offset, -1});
			});
			return m_vStrikeCenters;
		}
		if(m_Anchor == "random")
		{
			const float Radius = float(EvalNumberField(m_Radius));
			for(int i = 0; i < std::max(1, m_Count); ++i)
				m_vStrikeCenters.push_back({RandomPointInCircle(m_Position + m_Offset, Radius), -1});
			return m_vStrikeCenters;
		}
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
		{
			if(auto* pChr = Bot.GetCharacter())
				m_vStrikeCenters.push_back({pChr->GetPos() + m_Offset, Bot.GetCID()});
		});
		return m_vStrikeCenters;
	}

	void BeginRound()
	{
		ClearMarkers();
		m_Phase = PhaseWarning;
		m_AreaIndex = 0;
		m_ResolvedRadius = std::max(0.f, float(EvalNumberField(m_Radius)));
		m_ResolvedInnerRadius = std::max(0.f, float(EvalNumberField(m_InnerRadius)));
		if(m_Shape == "ring" && m_ResolvedInnerRadius <= 0.f)
			m_ResolvedInnerRadius = m_ResolvedRadius * 0.5f;
		m_ResolvedWidth = std::max(0.f, float(EvalNumberField(m_Width)));
		m_ResolvedHeight = std::max(0.f, float(EvalNumberField(m_Height)));
		m_ResolvedLength = std::max(0.f, float(EvalNumberField(m_Length)));
		m_ResolvedSpread = clamp(float(EvalNumberField(m_Spread)), 1.f, 360.f);
		if(!HasValidResolvedShape())
		{
			m_vStrikeCenters.clear();
			Finish();
			return;
		}

		// Lock both the centers and dimensions for this entire wind-up. A telegraph must never
		// chase a participant after it has appeared on the map.
		m_vStrikeCenters = Centers();
		const float FixedAngle = float(EvalNumberField(m_Angle));
		const float TargetRange = float(EvalNumberField(m_TargetRange));
		for(auto& Center : m_vStrikeCenters)
		{
			Center.AngleDeg = FixedAngle;
			if(m_DirectionMode != "target" || !IsDirectionalShape())
				continue;

			Center.TargetResolved = false;
			std::optional<vec2> Target;
			if(m_Anchor == "player")
			{
				// A player-anchored area points back toward the nearest attacking mob.
				Target = FindNearestPosition(Center.Pos, TargetRange, [&](const auto& Consider)
				{
					Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
					{
						auto* pChr = Bot.GetCharacter();
						if(pChr && pChr->IsAlive())
							Consider(pChr->GetPos());
					});
				});
			}
			else
			{
				Target = FindNearestPosition(Center.Pos, TargetRange, [&](const auto& Consider)
				{
					ForEachScenarioPlayer([&](CPlayer* pPlayer)
					{
						auto* pChr = pPlayer->GetCharacter();
						if(pChr && pChr->IsAlive())
							Consider(pChr->GetPos());
					});
				});
			}
			if(Target)
			{
				Center.AngleDeg = AngleFromTo(Center.Pos, *Target, FixedAngle);
				Center.TargetResolved = true;
			}
		}
		m_vStrikeCenters.erase(
			std::remove_if(m_vStrikeCenters.begin(), m_vStrikeCenters.end(),
				[](const Center& Area) { return !Area.TargetResolved; }),
			m_vStrikeCenters.end());

		// No empty strikes: a mob-anchored area needs a participant it can reach, an
		// authored area only when the author set a trigger range. With nobody in reach
		// the round is skipped (not counted) and retried after the interval.
		const float TriggerRange = std::max(0.f, float(EvalNumberField(m_TriggerRange)));
		const bool GateByPresence = m_Anchor == "mob" || TriggerRange > 0.f;
		if(GateByPresence)
		{
			const float Reach = TriggerRange > 0.f ? TriggerRange : ShapeExtent();
			std::erase_if(m_vStrikeCenters, [&](const Center& Area) { return !HasTargetNear(Area.Pos, Reach); });
		}
		if(m_vStrikeCenters.empty())
		{
			ApplyFreeze(false);
			ClearMarkers();
			m_Phase = PhaseCooldown;
			m_DeadlineTick = int64_t(Server()->Tick()) + m_IntervalTick;
			return;
		}

		// Pin the attackers exactly at the locked centers for this round only.
		ApplyFreeze(true);
		const int PrepareTicks = std::max(1, round_to_int(std::max(0.f, float(EvalNumberField(m_Prepare))) * Server()->TickSpeed()));
		m_DeadlineTick = int64_t(Server()->Tick()) + PrepareTicks;

		// Keep the laser outline private to the participants of this scenario.
		m_MarkerMask = 0;
		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			m_MarkerMask |= CmaskOne(pPlayer->GetCID());
		});
		CreateMarkers();
	}

	void AdvanceOrFinish()
	{
		++m_Round;
		const int Strikes = EvalNumberField(m_Strikes);
		if(Strikes <= 0 || m_Round < Strikes)
		{
			// Separate repeated rounds. Without a cooldown, strikes: 0 and prepare: 0
			// can redraw and hit every server tick. The mobs are free during the
			// cooldown, so between rounds they reposition and fight normally.
			ApplyFreeze(false);
			ClearMarkers();
			m_Phase = PhaseCooldown;
			m_DeadlineTick = int64_t(Server()->Tick()) + m_IntervalTick;
		}
		else
			Finish();
	}

	// remembers every attacking mob once (including late spawns) and applies the shield
	// override for the component lifetime; movement itself is toggled by ApplyFreeze
	void RegisterMobs()
	{
		if(!m_Freeze && m_Invulnerable.empty())
			return;
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
		{
			const int CID = Bot.GetCID();
			for(const auto& Frozen : m_vFrozen)
			{
				if(Frozen.CID == CID)
					return;
			}
			auto* pChr = Bot.GetCharacter();
			const bool OriginalMovementDisabled = pChr ? pChr->m_Core.m_MovingDisabled : false;
			const bool OriginalInvulnerable = Bot.GetMobInfo().m_Invulnerable;
			if(!m_Invulnerable.empty())
				Bot.GetMobInfo().m_Invulnerable = (m_Invulnerable == "true");
			m_vFrozen.push_back({CID, pChr ? pChr->GetPos() : vec2 {}, OriginalInvulnerable, OriginalMovementDisabled});
		});
	}

	//! Pins or releases the attacking mobs. Pinning refreshes the held position to the
	//! mob's current one, so each round freezes the mob where the round started.
	void ApplyFreeze(bool Freeze)
	{
		if(!m_Freeze)
			return;
		RegisterMobs();
		m_FreezeApplied = Freeze;
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
		{
			auto* pChr = Bot.GetCharacter();
			if(!pChr)
				return;
			for(auto& Frozen : m_vFrozen)
			{
				if(Frozen.CID != Bot.GetCID())
					continue;
				// per-mob state: a mob spawned mid-round is pinned on the next pass
				// without refreshing the position of the mobs already held
				if(Freeze && !Frozen.Applied)
				{
					Frozen.Pos = pChr->GetPos();
					// Hard freeze: pin in place, gravity suspended — the mob must
					// stay where the round started, not fall to the ground.
					pChr->SetScenarioPositionPinned(true, Frozen.Pos);
					Frozen.Applied = true;
				}
				else if(!Freeze && Frozen.Applied)
				{
					pChr->SetScenarioPositionPinned(false, Frozen.Pos);
					pChr->SetScenarioMovementDisabled(Frozen.OriginalMovementDisabled);
					Frozen.Applied = false;
				}
				return;
			}
		});
	}

	// holds the frozen mobs exactly where the round pinned them, gravity included:
	// every tick, entity and core position alike (SetPos alone is overwritten by the core)
	void EnforceFreeze()
	{
		if(!m_Freeze || !m_FreezeApplied || !Server())
			return;
		RegisterMobs();
		Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot)
		{
			auto* pChr = Bot.GetCharacter();
			if(!pChr)
				return;
			for(const auto& Frozen : m_vFrozen)
			{
				if(Frozen.CID == Bot.GetCID())
				{
					pChr->PinPosition(Frozen.Pos);
					return;
				}
			}
		});
	}

	void OnStartImpl() override
	{
		m_IntervalTick = Server() ? std::max(1, round_to_int(std::max(0.5f, float(EvalNumberField(m_Interval))) * Server()->TickSpeed())) : 1;

		// the attacking mobs are the only ones this component may pin down; the freeze
		// itself is applied per round by BeginRound, the shield lasts the whole component
		RegisterMobs();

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
		const int Tick = Server()->Tick();

		// The prior round's warning must stay hidden during cooldown.
		if(m_Phase == PhaseCooldown)
		{
			if(Tick >= m_DeadlineTick)
				BeginRound();
			return;
		}

		RefreshMarkerMask();
		if(m_vStrikeCenters.empty())
		{
			Finish();
			return;
		}
		if(m_MarkerMask == 0)
		{
			// No participant can see or receive this attack yet; pause until one returns.
			m_DeadlineTick = int64_t(Tick) + 1;
			return;
		}

		// The freeze-type outline and jittering projectile fill show the exact damage area;
		// switch to the urgent shotgun laser for the final 750 ms before impact.
		const int UrgentTicks = std::max(1, Server()->TickSpeed() * 3 / 4);
		if(m_pMarkerGroup && !m_MarkerUrgent && m_DeadlineTick - Tick <= UrgentTicks)
		{
			SetMarkerLaserType(LASERTYPE_SHOTGUN);
			m_MarkerUrgent = true;
		}

		if(m_Phase == PhaseWarning)
		{
			// The fixed danger outline and its urgent color change are the warning. Replaying
			// an explosion before damage is resolved makes a warning look like a confirmed hit.
			if(Tick >= m_DeadlineTick)
			{
				if(m_Simultaneous)
				{
					for(const auto& Center : m_vStrikeCenters)
						Strike(Center);
					AdvanceOrFinish();
				}
				else
				{
					m_Phase = PhaseStriking;
					m_AreaIndex = 0;
					Strike(m_vStrikeCenters[0]);
					if(m_vStrikeCenters.size() > 1)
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
			Strike(m_vStrikeCenters[m_AreaIndex]);
			++m_AreaIndex;
			if(m_AreaIndex >= int(m_vStrikeCenters.size()))
				AdvanceOrFinish();
			else
				m_AreaDeadlineTick = Tick + m_IntervalTick;
		}
	}

	void Strike(const Center& Center)
	{
		const int FixedDamage = std::get_if<int>(&m_Damage) ? std::max(0, EvalNumberField(m_Damage)) : 0;
		if(m_Effect == "hammer")
			GS()->CreateHammerHit(Center.Pos);
		else if(m_Effect == "blast")
		{
			// Detonations walk the shape perimeter instead of piling up in its center.
			const float BlastRadius = std::max(30.f, ShapeExtent() * 0.8f);
			const int Count = std::clamp(round_to_int(2.f * pi * BlastRadius / 90.f), 6, 20);
			GS()->CreateCircleExplosion(Count, BlastRadius, Center.Pos, -1, WEAPON_WORLD, 0);
		}
		else
			GS()->CreateExplosion(Center.Pos, -1, WEAPON_WORLD, 0);

		ForEachScenarioPlayer([&](CPlayer* pPlayer)
		{
			auto* pChr = pPlayer->GetCharacter();
			if(!pChr || !Hits(pChr->GetPos(), Center.Pos, Center.AngleDeg))
				return;

			int Damage = FixedDamage;
			if(!std::holds_alternative<int>(m_Damage))
			{
				CScenarioTargetExprContext Context(*Scenario(), pPlayer);
				Damage = std::max(0, EvalScenarioNumberField(m_Damage, Context));
			}

			// TakeDamage can return false for lethal hits, while auto-healing may restore HP
			// before this check. Combine its result with health and alive-state changes.
			const vec2 HitPos = pChr->GetPos();
			const int HealthBefore = pChr->Health();
			const bool DamageApplied = pChr->TakeDamage({}, Damage, Center.FromCID, WEAPON_WORLD);
			if(!DamageApplied && pChr->IsAlive() && pChr->Health() >= HealthBefore)
				return;

			// The per-target spark is only shown after health decreases. The area impact alone
			// therefore represents the strike, while this additional event confirms a real hit.
			GS()->CreateHammerHit(HitPos);

			// Apply the shockwave only after confirmed damage, so blocked hits cannot push players.
			vec2 Knockback = HitPos - Center.Pos;
			if(length(Knockback) < 0.01f)
				Knockback = vec2(0.f, -1.f);
			Knockback = normalize(Knockback) * (m_Effect == "hammer" ? 11.f : 7.f);
			Knockback.y -= 2.f;
			if(pChr->IsAlive())
				pChr->AddVelocity(Knockback);
		});
	}

	void OnEndImpl() override
	{
		ClearMarkers();
		m_vStrikeCenters.clear();

		// put every pinned mob back: movement, damage and its original shield
		if(Server())
			RegisterMobs();
		m_FreezeApplied = false;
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
				{
					if(m_Freeze)
					{
						pChr->SetScenarioPositionPinned(false, Frozen.Pos);
						pChr->SetScenarioMovementDisabled(Frozen.OriginalMovementDisabled);
					}
				}
				if(!m_Invulnerable.empty())
					Bot.GetMobInfo().m_Invulnerable = Frozen.OriginalInvulnerable;
				return;
			}
		});
		m_vFrozen.clear();
	}
};

#endif
