#include "announce_protocol.h"

#include <algorithm>

namespace Announce
{
namespace
{
	bool IsContinuationByte(char c)
	{
		return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
	}

	std::string Dump(const Json& Value)
	{
		return Value.dump(-1, ' ', false, Json::error_handler_t::replace);
	}

	bool PopBack(Json& Fields, const char* pKey)
	{
		const auto It = Fields.find(pKey);
		if(It == Fields.end() || !It->is_array() || It->empty())
			return false;
		It->erase(It->size() - 1);
		return true;
	}
}

std::string TruncateUtf8(std::string_view Text, size_t MaxBytes)
{
	if(Text.size() <= MaxBytes)
		return std::string(Text);

	size_t Cut = MaxBytes;
	while(Cut > 0 && IsContinuationByte(Text[Cut]))
		--Cut;
	return std::string(Text.substr(0, Cut));
}

std::string SanitizeText(std::string_view Text, size_t MaxBytes)
{
	std::string Clean(Text);
	std::replace_if(Clean.begin(), Clean.end(), [](char c) {
		const auto Byte = static_cast<unsigned char>(c);
		return Byte < 0x20 || Byte == 0x7F;
	}, ' ');

	const auto First = Clean.find_first_not_of(' ');
	if(First == std::string::npos)
		return {};
	const auto Last = Clean.find_last_not_of(' ');
	return TruncateUtf8(std::string_view(Clean).substr(First, Last - First + 1), MaxBytes);
}

std::optional<int> CrossedMilestone(int OldLevel, int NewLevel, int Step)
{
	if(Step <= 0 || NewLevel <= OldLevel || NewLevel <= 0)
		return std::nullopt;

	const int Milestone = NewLevel - NewLevel % Step;
	if(Milestone > OldLevel && Milestone > 0)
		return Milestone;
	return std::nullopt;
}

int Percent(int Part, int Total)
{
	if(Total <= 0 || Part <= 0)
		return 0;
	const auto Value = (static_cast<int64_t>(Part) * 100 + Total / 2) / Total;
	return static_cast<int>(std::min<int64_t>(Value, 100));
}

std::optional<std::string> BuildPayload(std::string_view Type, Json Fields)
{
	if(Type.empty() || !Fields.is_object())
		return std::nullopt;

	for(;;)
	{
		Json Payload = {{"v", PROTOCOL_VERSION}, {"type", std::string(Type)}};
		for(auto It = Fields.begin(); It != Fields.end(); ++It)
		{
			if(It.key() != "v" && It.key() != "type")
				Payload[It.key()] = It.value();
		}

		std::string Line = Dump(Payload);
		if(Line.size() <= MAX_PAYLOAD_BYTES)
			return Line;

		if(PopBack(Fields, "names"))
		{
			const int More = Fields.contains("more") && Fields["more"].is_number_integer() ? Fields["more"].get<int>() : 0;
			Fields["more"] = More + 1;
			continue;
		}
		if(PopBack(Fields, "top"))
			continue;
		return std::nullopt;
	}
}

bool CCooldowns::TryAcquire(std::string_view Key, int64_t NowMs, int64_t CooldownMs)
{
	if(CooldownMs <= 0)
		return true;

	auto [It, Inserted] = m_Until.try_emplace(std::string(Key), NowMs + CooldownMs);
	if(Inserted)
		return true;
	if(NowMs < It->second)
		return false;
	It->second = NowMs + CooldownMs;
	return true;
}

void CCooldowns::Prune(int64_t NowMs)
{
	for(auto It = m_Until.begin(); It != m_Until.end();)
	{
		if(It->second <= NowMs)
			It = m_Until.erase(It);
		else
			++It;
	}
}

} // namespace Announce
