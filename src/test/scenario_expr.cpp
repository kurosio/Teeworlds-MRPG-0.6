#include <gtest/gtest.h>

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
