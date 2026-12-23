#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_EXPR_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_EXPR_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct IScenarioExprContext
{
	virtual ~IScenarioExprContext() = default;
	virtual int Name(std::string_view Name) const = 0;
	virtual int Variable(std::string_view Name) const = 0;
	virtual int Random(int Min, int Max) = 0;
	//! `@tag` (Health = false): mobs of the tag that are alive or about to spawn.
	//! `hp(@tag)` (Health = true): the lowest health of its living mobs in percent; 0 once the
	//! spawned group is gone, 100 before it ever spawned.
	virtual int Tag(std::string_view Tag, bool Health) const { return Health ? 100 : 0; }
};

class CScenarioExpr
{
	enum class Op
	{
		NUMBER, NAME, VARIABLE, TAG_ALIVE, TAG_HP, OR, AND, EQ, NE, LT, LE, GT, GE,
		ADD, SUB, MUL, DIV, MOD, NEG, NOT, MIN, MAX, CLAMP, RAND, PCT
	};

	struct Node
	{
		Op m_Op;
		std::vector<size_t> m_Args {};
		int64_t m_Value {};
		std::string m_Name {};
	};

	class Parser;
	std::vector<Node> m_Nodes;
	int64_t EvalNode(size_t Index, IScenarioExprContext& Context) const;

public:
	static std::optional<CScenarioExpr> Parse(std::string_view Text, std::string* pError = nullptr, bool AllowEventValue = false, bool AllowMobAttackDamage = false);
	int Eval(IScenarioExprContext& Context) const;
};

#endif
