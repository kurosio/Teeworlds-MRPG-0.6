#include "eidolon_info_data.h"

#include <game/server/core/components/bots/bot_data.h>
#include <limits>

const DataBotInfo* CEidolonInfoData::Bot() const
{
	const auto It = DataBotInfo::ms_aDataBot.find(m_BotID);
	return It == DataBotInfo::ms_aDataBot.end() ? nullptr : &It->second;
}

bool CEidolonInfoData::Load(const std::string& Data)
{
	m_BotID = 0;
	m_Story.clear();
	const auto Root = nlohmann::json::parse(Data, nullptr, false);
	if(!Root.contains("eidolon"))
		return false;
	const auto& Config = Root.at("eidolon");
	if(!Config.contains("bot_id") || !Config.at("bot_id").is_number_integer())
		return false;
	const auto& ID = Config.at("bot_id");
	if(ID <= 0 || ID > std::numeric_limits<int>::max())
		return false;

	if(Config.contains("story"))
	{
		if(!Config.at("story").is_string())
			return false;
		const auto& Story = Config.at("story").get_ref<const std::string&>();
		size_t Size, Count;
		str_utf8_stats(Story.c_str(), Story.size() + 1, 600, &Size, &Count);
		if(Size != Story.size())
			return false;

		// Vote rows have a byte limit. Wrap on words without splitting UTF-8.
		for(size_t Start = 0; Start < Story.size();)
		{
			Start = Story.find_first_not_of(" \t\r\n", Start);
			if(Start == std::string::npos)
				break;
			auto End = std::min(Story.find_first_of("\r\n", Start), Story.size());
			if(End - Start > 56)
			{
				End = Start + 56;
				const auto Space = Story.rfind(' ', End);
				if(Space != std::string::npos && Space > Start)
					End = Space;
				while((Story[End] & 0xc0) == 0x80)
					--End;
			}
			m_Story.emplace_back(Story.substr(Start, End - Start));
			Start = End;
		}
	}
	m_BotID = ID.get<int>();
	return true;
}
