#include <gtest/gtest.h>

#include <game/server/core/scenarios/base/component.h>
#include <game/server/core/scenarios/base/scenario_expr.h>
#include <teeother/tools/nlohmann_json.h>

#include <fstream>

namespace
{
struct ExprContext final : IScenarioExprContext
{
	const nlohmann::json& m_Case;
	size_t m_RandomIndex = 0;

	explicit ExprContext(const nlohmann::json& Case) : m_Case(Case) {}

	int Lookup(const char* pGroup, std::string_view Name) const
	{
		auto Group = m_Case.find(pGroup);
		return Group == m_Case.end() ? 0 : Group->value(std::string(Name), 0);
	}

	int Name(std::string_view Name) const override { return Lookup("names", Name); }
	int Variable(std::string_view Name) const override { return Lookup("vars", Name); }
	//! "tags": {"wave": 3} — alive mobs of `@wave`; "hp": {"boss": 40} — `hp(@boss)` (100 when absent)
	int Tag(std::string_view Tag, bool Health) const override
	{
		if(!Health)
			return Lookup("tags", Tag);
		auto Group = m_Case.find("hp");
		return Group == m_Case.end() ? 100 : Group->value(std::string(Tag), 100);
	}
	int Random(int Min, int Max) override
	{
		const auto Values = m_Case.find("rand");
		if(Values == m_Case.end() || m_RandomIndex >= Values->size())
		{
			ADD_FAILURE() << "Unexpected call to rand";
			return Min;
		}
		const int Value = (*Values)[m_RandomIndex++].get<int>();
		EXPECT_GE(Value, Min);
		EXPECT_LE(Value, Max);
		return Value;
	}
};
}

TEST(ScenarioExpr, SharedCases)
{
	std::ifstream File(MRPG_SOURCE_DIR "/web-tools/editor-studio/tests/fixtures/scenario/expr_cases.json");
	ASSERT_TRUE(File.good());
	const auto Cases = nlohmann::json::parse(File);
	ASSERT_GE(Cases.size(), 40u);
	for(const auto& Case : Cases)
	{
		const std::string Text = Case.at("expr");
		SCOPED_TRACE(Text);
		std::string Error;
		const auto Expr = CScenarioExpr::Parse(Text, &Error, Case.value("event", false));
		if(Case.value("error", false))
		{
			EXPECT_FALSE(Expr);
			EXPECT_NE(Error.find(" at "), std::string::npos);
		}
		else
		{
			ASSERT_TRUE(Expr) << Error;
			ExprContext Context(Case);
			EXPECT_EQ(Expr->Eval(Context), Case.at("result").get<int>());
			EXPECT_EQ(Context.m_RandomIndex, Case.value("rand", nlohmann::json::array()).size());
		}
	}
}

TEST(ScenarioExpr, TaggedGroups)
{
	const auto Case = nlohmann::json::parse(R"({"tags":{"wave":3,"boss":1},"hp":{"boss":40},"vars":{"phase":2}})");
	const auto Eval = [&](const char* pText)
	{
		std::string Error;
		const auto Expr = CScenarioExpr::Parse(pText, &Error);
		EXPECT_TRUE(Expr) << pText << ": " << Error;
		ExprContext Context(Case);
		return Expr ? Expr->Eval(Context) : -1;
	};
	EXPECT_EQ(Eval("@wave"), 3);
	EXPECT_EQ(Eval("@wave + @boss * 10"), 13);
	EXPECT_EQ(Eval("@ghost == 0"), 1);
	EXPECT_EQ(Eval("hp(@boss)"), 40);
	EXPECT_EQ(Eval("hp( @boss ) < 50 && ${phase} == 2"), 1);
	EXPECT_EQ(Eval("hp(@ghost)"), 100);
	EXPECT_EQ(Eval("max(hp(@boss), 60)"), 60);

	for(const char* pBad : {"@", "@-wave", "hp()", "hp(boss)", "hp(@boss, 1)", "hp(1)", "hp", "@wave@boss"})
	{
		std::string Error;
		EXPECT_FALSE(CScenarioExpr::Parse(pBad, &Error)) << pBad;
		EXPECT_NE(Error.find(" at "), std::string::npos) << pBad;
	}
}


TEST(ScenarioExpr, DefeatMobsTargetsAndDurationsSupportExpressions)
{
	const auto KillTargetJson = nlohmann::json::parse(R"({"kill_target":"min(16, 10 + 2 * players)"})");
	const auto KillTarget = ParseScenarioNumberField(KillTargetJson, "kill_target", -1);

	const auto DurationJson = nlohmann::json::parse(R"({"duration":"max(20, 30 - 2 * players)"})");
	const auto Duration = ParseScenarioNumberField(DurationJson, "duration", 0);

	for(int Players = 1; Players <= 8; ++Players)
	{
		const auto Case = nlohmann::json{{"names", {{"players", Players}}}};
		ExprContext Context(Case);
		EXPECT_EQ(EvalScenarioNumberField(KillTarget, Context), std::min(16, 10 + 2 * Players));
		EXPECT_EQ(EvalScenarioNumberField(Duration, Context), std::max(20, 30 - 2 * Players));
	}

	const auto StaticJson = nlohmann::json::parse(R"({"kill_target":12})");
	const auto StaticTarget = ParseScenarioNumberField(StaticJson, "kill_target", -1);
	ExprContext Context(nlohmann::json::object());
	EXPECT_EQ(EvalScenarioNumberField(StaticTarget, Context), 12);
}
