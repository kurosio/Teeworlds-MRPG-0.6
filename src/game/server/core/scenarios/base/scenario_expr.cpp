#include "scenario_expr.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

namespace
{
constexpr int64_t MIN_VALUE = std::numeric_limits<int64_t>::min();
constexpr int64_t MAX_VALUE = std::numeric_limits<int64_t>::max();

int AsInt(int64_t Value)
{
	return static_cast<int>(std::clamp<int64_t>(Value, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

int64_t Add(int64_t A, int64_t B)
{
	if(B > 0 && A > MAX_VALUE - B)
		return MAX_VALUE;
	if(B < 0 && A < MIN_VALUE - B)
		return MIN_VALUE;
	return A + B;
}

int64_t Sub(int64_t A, int64_t B)
{
	if(B > 0 && A < MIN_VALUE + B)
		return MIN_VALUE;
	if(B < 0 && A > MAX_VALUE + B)
		return MAX_VALUE;
	return A - B;
}

int64_t Mul(int64_t A, int64_t B)
{
	if(A > 0)
	{
		if(B > MAX_VALUE / A)
			return MAX_VALUE;
		if(B < MIN_VALUE / A)
			return MIN_VALUE;
	}
	else if(A < 0)
	{
		if(B > 0 && A < MIN_VALUE / B)
			return MIN_VALUE;
		if(B < 0 && A < MAX_VALUE / B)
			return MAX_VALUE;
	}
	return A * B;
}

int64_t Div(int64_t A, int64_t B)
{
	return B == 0 ? 0 : (A == MIN_VALUE && B == -1 ? MAX_VALUE : A / B);
}

// Calculates percent * base / 100 without multiplying the two full operands.
int64_t PercentOf(int64_t Percent, int64_t Base)
{
	const int64_t BaseQuotient = Base / 100;
	const int64_t BaseRemainder = Base % 100;
	const int64_t PercentQuotient = Percent / 100;
	const int64_t PercentRemainder = Percent % 100;
	const int64_t Fraction = (PercentRemainder * BaseRemainder) / 100;
	return Add(Mul(Percent, BaseQuotient), Add(Mul(PercentQuotient, BaseRemainder), Fraction));
}

bool Digit(char Ch) { return Ch >= '0' && Ch <= '9'; }
bool Letter(char Ch)
{
	return (Ch >= 'a' && Ch <= 'z') || (Ch >= 'A' && Ch <= 'Z') || Ch == '_';
}

constexpr std::array<std::string_view, 8> NAMES = {"players", "alive", "avg_level", "max_level", "step_time", "target_hp", "target_max_hp", "target_hp_pct"};
}

class CScenarioExpr::Parser
{
	std::string_view m_Text;
	size_t m_Pos {};
	bool m_AllowEventValue;
	CScenarioExpr m_Expr;

	[[noreturn]] void Error(const char* pMessage) const
	{
		throw std::invalid_argument(std::string(pMessage) + " at " + std::to_string(m_Pos));
	}

	void Skip()
	{
		while(m_Pos < m_Text.size() && std::string_view(" \t\r\n\f\v").find(m_Text[m_Pos]) != std::string_view::npos)
			++m_Pos;
	}

	bool Consume(std::string_view Token)
	{
		Skip();
		if(!m_Text.substr(m_Pos).starts_with(Token))
			return false;
		m_Pos += Token.size();
		return true;
	}

	//! Tag of a mob group after '@': letters, digits and '_'.
	std::string TagName()
	{
		const size_t Start = m_Pos;
		while(m_Pos < m_Text.size() && (Letter(m_Text[m_Pos]) || Digit(m_Text[m_Pos])))
			++m_Pos;
		if(m_Pos == Start)
			Error("Invalid tag");
		return std::string(m_Text.substr(Start, m_Pos - Start));
	}

	size_t Push(Node N)
	{
		m_Expr.m_Nodes.push_back(std::move(N));
		return m_Expr.m_Nodes.size() - 1;
	}

	size_t Expression(int MinPrecedence, int Depth)
	{
		if(Depth > 128)
			Error("Expression nested too deeply");

		struct Binary
		{
			std::string_view m_Token;
			Op m_Op;
			int m_Precedence;
		};
		static constexpr Binary OPERATORS[] = {
			{"||", Op::OR, 1}, {"&&", Op::AND, 2}, {"==", Op::EQ, 3}, {"!=", Op::NE, 3},
			{"<=", Op::LE, 4}, {">=", Op::GE, 4}, {"<", Op::LT, 4}, {">", Op::GT, 4},
			{"+", Op::ADD, 5}, {"-", Op::SUB, 5}, {"*", Op::MUL, 6}, {"/", Op::DIV, 6}, {"%", Op::MOD, 6},
		};

		size_t Left = Primary(Depth);
		for(;;)
		{
			Skip();
			const auto It = std::ranges::find_if(OPERATORS, [&](const Binary& Candidate)
			{
				return m_Text.substr(m_Pos).starts_with(Candidate.m_Token);
			});
			if(It == std::end(OPERATORS) || It->m_Precedence < MinPrecedence)
				return Left;
			m_Pos += It->m_Token.size();
			Left = Push({It->m_Op, {Left, Expression(It->m_Precedence + 1, Depth + 1)}});
		}
	}

	size_t Primary(int Depth)
	{
		if(Consume("-"))
			return Push({Op::NEG, {Expression(7, Depth + 1)}});
		if(Consume("!"))
			return Push({Op::NOT, {Expression(7, Depth + 1)}});
		if(Consume("("))
		{
			const auto Inner = Expression(1, Depth + 1);
			if(!Consume(")"))
				Error("Expected ')'");
			return Inner;
		}

		if(Consume("${"))
		{
			const size_t Start = m_Pos;
			while(m_Pos < m_Text.size() && (Letter(m_Text[m_Pos]) || Digit(m_Text[m_Pos]) || m_Text[m_Pos] == '.'))
				++m_Pos;
			if(m_Pos == Start || m_Pos == m_Text.size() || m_Text[m_Pos] != '}')
				Error("Invalid variable");
			const auto Name = m_Text.substr(Start, m_Pos++ - Start);
			return Push({Op::VARIABLE, {}, 0, std::string(Name)});
		}

		if(Consume("@"))
			return Push({Op::TAG_ALIVE, {}, 0, TagName()});

		if(m_Pos < m_Text.size() && Digit(m_Text[m_Pos]))
		{
			int64_t Value = 0;
			while(m_Pos < m_Text.size() && Digit(m_Text[m_Pos]))
				Value = Add(Mul(Value, 10), m_Text[m_Pos++] - '0');
			return Push({Op::NUMBER, {}, Value});
		}

		const size_t Start = m_Pos;
		if(m_Pos == m_Text.size() || !Letter(m_Text[m_Pos]))
			Error("Expected a value");
		do
			++m_Pos;
		while(m_Pos < m_Text.size() && (Letter(m_Text[m_Pos]) || Digit(m_Text[m_Pos])));
		const auto Name = m_Text.substr(Start, m_Pos - Start);

		if(!Consume("("))
		{
			if(std::ranges::find(NAMES, Name) == NAMES.end() && !(m_AllowEventValue && Name == "event_value"))
			{
				m_Pos = Start;
				Error("Unknown name");
			}
			return Push({Op::NAME, {}, 0, std::string(Name)});
		}

		if(Name == "hp")
		{
			// hp() reads one group of tagged mobs: hp(@boss)
			if(!Consume("@"))
				Error("Expected @tag");
			auto Tag = TagName();
			if(!Consume(")"))
				Error("Expected ')'");
			return Push({Op::TAG_HP, {}, 0, std::move(Tag)});
		}

		Node Function {Op::MIN};
		if(Name == "max")
			Function.m_Op = Op::MAX;
		else if(Name == "clamp")
			Function.m_Op = Op::CLAMP;
		else if(Name == "rand")
			Function.m_Op = Op::RAND;
		else if(Name == "pct")
			Function.m_Op = Op::PCT;
		else if(Name != "min")
		{
			m_Pos = Start;
			Error("Unknown function");
		}

		if(!Consume(")"))
		{
			do
				Function.m_Args.push_back(Expression(1, Depth + 1));
			while(Consume(","));
			if(!Consume(")"))
				Error("Expected ')'");
		}

		const auto Count = Function.m_Args.size();
		if(Count < 2 || (Function.m_Op == Op::CLAMP && Count != 3) ||
			((Function.m_Op == Op::RAND || Function.m_Op == Op::PCT) && Count != 2))
		{
			m_Pos = Start;
			Error("Wrong argument count");
		}
		return Push(std::move(Function));
	}

public:
	Parser(std::string_view Text, bool AllowEventValue) : m_Text(Text), m_AllowEventValue(AllowEventValue) {}

	CScenarioExpr Parse()
	{
		if(m_Text.size() > 4096)
			Error("Expression too long");
		Expression(1, 0);
		Skip();
		if(m_Pos != m_Text.size())
			Error("Unexpected text");
		return std::move(m_Expr);
	}
};

std::optional<CScenarioExpr> CScenarioExpr::Parse(std::string_view Text, std::string* pError, bool AllowEventValue)
{
	if(pError)
		pError->clear();
	try
	{
		return Parser(Text, AllowEventValue).Parse();
	}
	catch(const std::invalid_argument& Error)
	{
		if(pError)
			*pError = Error.what();
		return std::nullopt;
	}
}

int64_t CScenarioExpr::EvalNode(size_t Index, IScenarioExprContext& Context) const
{
	const auto& N = m_Nodes[Index];
	const auto Arg = [&](size_t I) { return EvalNode(N.m_Args[I], Context); };
	switch(N.m_Op)
	{
	case Op::NUMBER: return N.m_Value;
	case Op::NAME: return Context.Name(N.m_Name);
	case Op::VARIABLE: return Context.Variable(N.m_Name);
	case Op::TAG_ALIVE: return Context.Tag(N.m_Name, false);
	case Op::TAG_HP: return Context.Tag(N.m_Name, true);
	default: break;
	}

	const int64_t A = Arg(0);
	switch(N.m_Op)
	{
	case Op::OR: return A || Arg(1);
	case Op::AND: return A && Arg(1);
	case Op::NEG: return Sub(0, A);
	case Op::NOT: return !A;
	case Op::MIN:
	case Op::MAX:
	{
		int64_t Result = A;
		for(size_t I = 1; I < N.m_Args.size(); ++I)
		{
			const int64_t Value = Arg(I);
			Result = N.m_Op == Op::MIN ? std::min(Result, Value) : std::max(Result, Value);
		}
		return Result;
	}
	default: break;
	}

	const int64_t B = Arg(1);
	switch(N.m_Op)
	{
	case Op::EQ: return A == B;
	case Op::NE: return A != B;
	case Op::LT: return A < B;
	case Op::LE: return A <= B;
	case Op::GT: return A > B;
	case Op::GE: return A >= B;
	case Op::ADD: return Add(A, B);
	case Op::SUB: return Sub(A, B);
	case Op::MUL: return Mul(A, B);
	case Op::DIV: return Div(A, B);
	case Op::MOD: return B == 0 || B == -1 ? 0 : A % B;
	case Op::PCT: return PercentOf(A, B);
	case Op::CLAMP:
	{
		const auto C = Arg(2);
		return std::clamp(A, std::min(B, C), std::max(B, C));
	}
	case Op::RAND: return Context.Random(AsInt(std::min(A, B)), AsInt(std::max(A, B)));
	default: return 0;
	}
}

int CScenarioExpr::Eval(IScenarioExprContext& Context) const
{
	return AsInt(EvalNode(m_Nodes.size() - 1, Context));
}
