#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace BroadcastText
{
inline size_t Utf8SequenceLength(std::string_view Text, size_t Position)
{
	const unsigned char First = static_cast<unsigned char>(Text[Position]);
	if(First < 0x80)
		return 1;

	const size_t Length = First >= 0xF0 && First <= 0xF4 ? 4 :
		First >= 0xE0 && First <= 0xEF ? 3 :
		First >= 0xC2 && First <= 0xDF ? 2 : 1;
	if(Position + Length > Text.size())
		return 1;

	for(size_t Offset = 1; Offset < Length; ++Offset)
	{
		const unsigned char Continuation = static_cast<unsigned char>(Text[Position + Offset]);
		if((Continuation & 0xC0) != 0x80)
			return 1;
	}
	return Length;
}

inline size_t ByteOffsetForCharacters(std::string_view Text, size_t Characters)
{
	size_t Position = 0;
	while(Position < Text.size() && Characters > 0)
	{
		Position += Utf8SequenceLength(Text, Position);
		--Characters;
	}
	return Position;
}

// Wrap each explicit line by Unicode characters, preferring word boundaries.
// A single long word is split only between complete UTF-8 sequences.
inline std::string WrapAppend(std::string_view Text, size_t MaxCharactersPerLine)
{
	if(MaxCharactersPerLine == 0 || Text.empty())
		return std::string(Text);

	std::string Result;
	size_t InputPosition = 0;
	while(InputPosition < Text.size())
	{
		const size_t SourceNewline = Text.find('\n', InputPosition);
		const size_t SourceEnd = SourceNewline == std::string_view::npos ? Text.size() : SourceNewline;
		std::string_view Line = Text.substr(InputPosition, SourceEnd - InputPosition);

		while(!Line.empty())
		{
			const size_t Limit = ByteOffsetForCharacters(Line, MaxCharactersPerLine);
			if(Limit >= Line.size())
			{
				Result.append(Line);
				break;
			}

			const size_t Space = Line.rfind(' ', Limit - 1);
			if(Space != std::string_view::npos && Space > 0)
			{
				Result.append(Line.substr(0, Space));
				Result.push_back('\n');
				size_t Consumed = Space + 1;
				while(Consumed < Line.size() && Line[Consumed] == ' ')
					++Consumed;
				Line.remove_prefix(Consumed);
			}
			else
			{
				Result.append(Line.substr(0, Limit));
				Result.push_back('\n');
				Line.remove_prefix(Limit);
			}
		}

		if(SourceNewline == std::string_view::npos)
			break;
		Result.push_back('\n');
		InputPosition = SourceNewline + 1;
	}
	return Result;
}

inline size_t CountUtf8Characters(std::string_view Text)
{
	size_t Characters = 0;
	for(size_t Position = 0; Position < Text.size();)
	{
		Position += Utf8SequenceLength(Text, Position);
		++Characters;
	}
	return Characters;
}

// Recreate the width anchor historically provided by "%-200s". The client
// centers the full broadcast block using its widest line; padding the last
// visible append line keeps every stats line anchored at the same left edge.
// The spaces are trailing and invisible, and do not add another display line.
inline void PadLastVisibleLineToWidth(std::string &Text, size_t TargetCharacters)
{
	size_t LastLineEnd = Text.size();
	while(LastLineEnd > 0 && Text[LastLineEnd - 1] == '\\n')
		--LastLineEnd;

	if(LastLineEnd == 0)
	{
		Text.insert(0, TargetCharacters, ' ');
		return;
	}

	const size_t Newline = Text.rfind('\\n', LastLineEnd - 1);
	const size_t LastLineStart = Newline == std::string::npos ? 0 : Newline + 1;
	const size_t CurrentCharacters = CountUtf8Characters(
		std::string_view(Text).substr(LastLineStart, LastLineEnd - LastLineStart));
	if(CurrentCharacters < TargetCharacters)
		Text.insert(LastLineEnd, TargetCharacters - CurrentCharacters, ' ');
}

inline size_t CountLineBreaks(std::string_view Text)
{
	return static_cast<size_t>(std::count(Text.begin(), Text.end(), '\\n'));
}

// Reserve the vertical line budget for the complete broadcast, including lines
// created by wrapping the appended objective/message. Padding before the append
// keeps the message near the bottom without pushing its final line outside the HUD.
inline void PadBeforeAppend(std::string &Base, std::string_view Append, size_t MaxLineBreaks)
{
	const size_t UsedLineBreaks = CountLineBreaks(Base) + CountLineBreaks(Append);
	if(UsedLineBreaks < MaxLineBreaks)
		Base.append(MaxLineBreaks - UsedLineBreaks, '\n');
}
} // namespace BroadcastText
