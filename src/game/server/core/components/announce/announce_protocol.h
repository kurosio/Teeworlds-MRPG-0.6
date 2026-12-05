#ifndef GAME_SERVER_CORE_COMPONENTS_ANNOUNCE_ANNOUNCE_PROTOCOL_H
#define GAME_SERVER_CORE_COMPONENTS_ANNOUNCE_ANNOUNCE_PROTOCOL_H

#include <teeother/tools/nlohmann_json.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

// Pure part of the game announcements: no engine state, no config, no I/O.
// An announcement is one console line of the system "announce" holding a single JSON object.
namespace Announce
{
	inline constexpr int PROTOCOL_VERSION = 1;
	inline constexpr const char* CONSOLE_SYSTEM = "announce";

	// CConsoleNetConnection::Send copies at most 1021 bytes of a line, the log prefix takes 32.
	inline constexpr size_t MAX_PAYLOAD_BYTES = 900;
	inline constexpr size_t MAX_NAME_BYTES = 64;
	inline constexpr size_t MAX_TEXT_BYTES = 512;

	using Json = nlohmann::ordered_json;

	std::string TruncateUtf8(std::string_view Text, size_t MaxBytes);
	std::string SanitizeText(std::string_view Text, size_t MaxBytes = MAX_NAME_BYTES);
	std::optional<int> CrossedMilestone(int OldLevel, int NewLevel, int Step);
	int Percent(int Part, int Total);
	std::optional<std::string> BuildPayload(std::string_view Type, Json Fields);

	class CCooldowns
	{
	public:
		bool TryAcquire(std::string_view Key, int64_t NowMs, int64_t CooldownMs);
		void Prune(int64_t NowMs);
		size_t Size() const { return m_Until.size(); }

	private:
		std::unordered_map<std::string, int64_t> m_Until;
	};
}

#endif // GAME_SERVER_CORE_COMPONENTS_ANNOUNCE_ANNOUNCE_PROTOCOL_H
