#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_TARGET_EXPR_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_TARGET_EXPR_H

#include <scenarios/base/scenario_expr.h>

#include <game/server/entities/character.h>
#include <game/server/player.h>

#include <algorithm>
#include <cstdint>

class CScenarioTargetExprContext final : public IScenarioExprContext
{
	IScenarioExprContext& m_Base;
	const CPlayer* m_pTarget;

public:
	CScenarioTargetExprContext(IScenarioExprContext& Base, const CPlayer* pTarget)
		: m_Base(Base), m_pTarget(pTarget) {}

	int Name(std::string_view Name) const override
	{
		const auto* pChr = m_pTarget ? m_pTarget->GetCharacter() : nullptr;
		if(pChr)
		{
			if(Name == "target_hp")
				return pChr->Health();
			if(Name == "target_max_hp")
				return m_pTarget->GetMaxHealth();
			if(Name == "target_hp_pct")
			{
				const int MaxHealth = std::max(1, m_pTarget->GetMaxHealth());
				return static_cast<int>(std::clamp<int64_t>(int64_t{pChr->Health()} * 100 / MaxHealth, 0, 100));
			}
		}
		return m_Base.Name(Name);
	}

	int Variable(std::string_view Name) const override { return m_Base.Variable(Name); }
	int Random(int Min, int Max) override { return m_Base.Random(Min, Max); }
	int Tag(std::string_view Tag, bool Health) const override { return m_Base.Tag(Tag, Health); }
};

#endif
