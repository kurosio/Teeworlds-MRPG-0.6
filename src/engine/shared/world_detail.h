#ifndef ENGINE_SERVER_WORLD_DETAIL_H
#define ENGINE_SERVER_WORLD_DETAIL_H

#include <cstdint>
#include <string_view>

class DBSet;
enum class WorldType : int;

class CWorldDetail
{
	int64_t m_Flags {};
	int m_RespawnWorldID {};
	int m_JailWorldID {};
	int m_RequiredLevel {};
	WorldType m_Type {};

public:
	CWorldDetail() = default;
	CWorldDetail(std::string_view Type, const DBSet& FlagsSet, int RespawnWorldID, int JailWorldID, int RequiredLevel);
	void InitFlags(const DBSet& FlagsSet);

	int GetRespawnWorldID() const
	{
		return m_RespawnWorldID;
	}

	int GetJailWorldID() const
	{
		return m_JailWorldID;
	}

	int GetRequiredLevel() const
	{
		return m_RequiredLevel;
	}

	bool HasFlag(int64_t Flag) const
	{
		return (m_Flags & Flag) != 0;
	}

	WorldType GetType() const
	{
		return m_Type;
	}
};

#endif
