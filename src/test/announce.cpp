#include <gtest/gtest.h>

#include <game/server/core/components/announce/announce_protocol.h>

#include <string>
#include <vector>

using Announce::BuildPayload;
using Announce::Json;

// The same lines are asserted by the bridge tests in the separate web utilities
// repository (tools/discord/tests/test_bridge.py, GOLDEN_*): if the format
// changes, both sides change together.
TEST(AnnounceProtocol, GoldenBossSpawn)
{
	const auto Line = BuildPayload("boss_spawn", Json {{"world", "Frozen Peaks"}, {"boss", "Yeti"}, {"level", 42}, {"online", 7}});
	ASSERT_TRUE(Line.has_value());
	EXPECT_EQ(*Line, R"({"v":1,"type":"boss_spawn","world":"Frozen Peaks","boss":"Yeti","level":42,"online":7})");
}

TEST(AnnounceProtocol, GoldenDungeon)
{
	const auto Line = BuildPayload("dungeon", Json {{"dungeon", "Abandoned Mine"},
		{"names", Json::array({"Ann", "Bob \"B\""})}, {"more", 0}, {"seconds", 462}});
	ASSERT_TRUE(Line.has_value());
	EXPECT_EQ(*Line, R"({"v":1,"type":"dungeon","dungeon":"Abandoned Mine","names":["Ann","Bob \"B\""],"more":0,"seconds":462})");
}

TEST(AnnounceProtocol, AlwaysOneLineAndValidJson)
{
	const auto Line = BuildPayload("level", Json {{"name", "evil\nannounce: {\"v\":1}\r\t\x01"}, {"profession", "Tank"}, {"level", 10}});
	ASSERT_TRUE(Line.has_value());
	EXPECT_EQ(Line->find('\n'), std::string::npos);
	EXPECT_EQ(Line->find('\r'), std::string::npos);
	EXPECT_FALSE(Json::parse(*Line, nullptr, false).is_discarded());
}

TEST(AnnounceProtocol, CallerCannotOverrideVersionOrType)
{
	const auto Line = BuildPayload("test", Json {{"v", 99}, {"type", "boss_spawn"}, {"text", "x"}});
	ASSERT_TRUE(Line.has_value());
	EXPECT_EQ(*Line, R"({"v":1,"type":"test","text":"x"})");
}

TEST(AnnounceProtocol, InvalidUtf8DoesNotThrow)
{
	const auto Line = BuildPayload("level", Json {{"name", std::string("bad\xC3\x28name")}, {"profession", "Tank"}, {"level", 10}});
	ASSERT_TRUE(Line.has_value());
	EXPECT_NE(Line->find("\xEF\xBF\xBD"), std::string::npos); // U+FFFD
}

TEST(AnnounceProtocol, LongListsAreShortenedNotCut)
{
	Json Names = Json::array();
	for(int i = 0; i < 30; ++i)
		Names.push_back(std::string(Announce::MAX_NAME_BYTES, static_cast<char>('a' + i % 26)));
	const auto Line = BuildPayload("dungeon", Json {{"dungeon", "Mine"}, {"names", Names}, {"seconds", 60}});
	ASSERT_TRUE(Line.has_value());
	EXPECT_LE(Line->size(), Announce::MAX_PAYLOAD_BYTES);

	const auto Parsed = Json::parse(*Line);
	EXPECT_EQ(Parsed["names"].size() + Parsed["more"].get<size_t>(), 30u);
	EXPECT_GT(Parsed["names"].size(), 5u);
}

TEST(AnnounceProtocol, UnfittablePayloadIsRejected)
{
	EXPECT_FALSE(BuildPayload("test", Json {{"text", std::string(2000, 'x')}}).has_value());
	EXPECT_FALSE(BuildPayload("", Json::object()).has_value());
	EXPECT_FALSE(BuildPayload("test", Json::array()).has_value());
}

TEST(AnnounceProtocol, TruncateUtf8KeepsWholeCharacters)
{
	const std::string Text = "ab\xD0\x96\xD0\x96"; // "abЖЖ"
	EXPECT_EQ(Announce::TruncateUtf8(Text, 3), "ab");
	EXPECT_EQ(Announce::TruncateUtf8(Text, 4), "ab\xD0\x96");
	EXPECT_EQ(Announce::TruncateUtf8(Text, 100), Text);
	EXPECT_EQ(Announce::TruncateUtf8(Text, 0), "");
}

TEST(AnnounceProtocol, SanitizeText)
{
	EXPECT_EQ(Announce::SanitizeText("  a\nb\tc  "), "a b c");
	EXPECT_EQ(Announce::SanitizeText("\n\n"), "");
	EXPECT_EQ(Announce::SanitizeText(std::string(100, 'x')).size(), Announce::MAX_NAME_BYTES);
}

TEST(AnnounceProtocol, CrossedMilestone)
{
	EXPECT_EQ(Announce::CrossedMilestone(9, 10, 10), 10);
	EXPECT_EQ(Announce::CrossedMilestone(8, 23, 10), 20); // a jump gives one message, the highest
	EXPECT_FALSE(Announce::CrossedMilestone(10, 11, 10).has_value());
	EXPECT_FALSE(Announce::CrossedMilestone(10, 10, 10).has_value());
	EXPECT_FALSE(Announce::CrossedMilestone(1, 5, 0).has_value());
	EXPECT_EQ(Announce::CrossedMilestone(0, 1, 1), 1);
}

TEST(AnnounceProtocol, Percent)
{
	EXPECT_EQ(Announce::Percent(52, 100), 52);
	EXPECT_EQ(Announce::Percent(1, 3), 33);
	EXPECT_EQ(Announce::Percent(2, 3), 67);
	EXPECT_EQ(Announce::Percent(5, 0), 0);
	EXPECT_EQ(Announce::Percent(2000000000, 2000000000), 100); // no int overflow
}

TEST(AnnounceProtocol, Cooldowns)
{
	Announce::CCooldowns Cooldowns;
	EXPECT_TRUE(Cooldowns.TryAcquire("boss:1:7", 0, 1000));
	EXPECT_FALSE(Cooldowns.TryAcquire("boss:1:7", 999, 1000));
	EXPECT_TRUE(Cooldowns.TryAcquire("boss:2:7", 999, 1000)); // another world
	EXPECT_TRUE(Cooldowns.TryAcquire("boss:1:7", 1000, 1000));
	EXPECT_TRUE(Cooldowns.TryAcquire("x", 0, 0));             // no cooldown: never armed
	EXPECT_EQ(Cooldowns.Size(), 2u);

	Cooldowns.Prune(1999);
	EXPECT_EQ(Cooldowns.Size(), 1u); // boss:2:7 expired at 1999, boss:1:7 lives until 2000
	Cooldowns.Prune(5000);
	EXPECT_EQ(Cooldowns.Size(), 0u);
}
