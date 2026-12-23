#include <engine/console.h>
#include "server_ban.h"

#include <base/system.h>

#include <engine/server.h>
#include <engine/shared/network.h>
#include <engine/shared/protocol.h>
#include <engine/storage.h>

#include <algorithm>

namespace
{
constexpr int MAX_NAME_BANS = 1024;
constexpr int DEFAULT_BAN_MINUTES = 30;
constexpr int MAX_BAN_MINUTES = 44640;
constexpr const char *DEFAULT_BAN_REASON = "No reason given";

void WriteLine(IOHANDLE File, const char *pLine)
{
	io_write(File, pLine, str_length(pLine));
	io_write_newline(File);
}

void WriteQuoted(char *pBuffer, unsigned BufferSize, const char *pValue)
{
	pBuffer[0] = '"';
	char *pDst = pBuffer + 1;
	str_escape(&pDst, pValue, pBuffer + BufferSize - 2);
	str_append(pBuffer, "\"", BufferSize);
}
}

void CServerBan::InitServerBan(IConsole* pConsole, IStorageEngine* pStorage, IServer* pServer, CNetServer* pNetServer)
{
	CNetBan::Init(pConsole, pStorage);

	m_pServer = pServer;
	m_pNetServer = pNetServer;

	Console()->Register("ban", "s[id|ip|range] ?i[minutes] r[reason]", CFGFLAG_SERVER | CFGFLAG_STORE, ConBanExt, this, "Ban player with IP/IP range/client id for x minutes for any reason");
	Console()->Register("ban_name_exact", "s[name] ?i[minutes] ?s[reason]", CFGFLAG_SERVER | CFGFLAG_MASTER | CFGFLAG_STORE, ConBanNameExact, this, "Ban an exact player name");
	Console()->Register("ban_name_prefix", "s[prefix] ?i[minutes] ?s[reason]", CFGFLAG_SERVER | CFGFLAG_MASTER | CFGFLAG_STORE, ConBanNamePrefix, this, "Ban names starting with a prefix");
	Console()->Register("unban_name_exact", "s[name]", CFGFLAG_SERVER | CFGFLAG_MASTER | CFGFLAG_STORE, ConUnbanNameExact, this, "Remove an exact-name ban");
	Console()->Register("unban_name_prefix", "s[prefix]", CFGFLAG_SERVER | CFGFLAG_MASTER | CFGFLAG_STORE, ConUnbanNamePrefix, this, "Remove a name-prefix ban");
	Console()->Register("bans_name", "", CFGFLAG_SERVER | CFGFLAG_MASTER, ConBansName, this, "List active nickname bans");
}

void CServerBan::LoadBans()
{
	m_LoadingBans = true;
	Console()->ExecuteFile("bans.cfg", -1, false, IStorageEngine::TYPE_SAVE);
	m_LoadingBans = false;
}

void CServerBan::Update()
{
	CNetBan::Update();
	const int Now = time_timestamp();
	std::erase_if(m_vNameBans, [Now](const CNameBan& Ban) {
		return Ban.m_Expires != CBanInfo::EXPIRES_NEVER && Ban.m_Expires < Now;
	});
}

void CServerBan::UnbanAll()
{
	CNetBan::UnbanAll();
	m_vNameBans.clear();
	if(!m_LoadingBans)
		SaveBans();
}

bool CServerBan::NameBanMatches(const CNameBan& Ban, const char* pName) const
{
	if(!pName)
		return false;
	if(!Ban.m_Prefix)
		return str_utf8_comp_nocase(Ban.m_Pattern.c_str(), pName) == 0;

	const int PrefixLength = str_utf8_length(Ban.m_Pattern.c_str());
	return str_utf8_comp_nocase_num(Ban.m_Pattern.c_str(), pName, PrefixLength) == 0;
}

bool CServerBan::IsNameBanned(const char* pName, char* pReason, unsigned ReasonSize) const
{
	const int Now = time_timestamp();
	for(const CNameBan& Ban : m_vNameBans)
	{
		if(Ban.m_Expires != CBanInfo::EXPIRES_NEVER && Ban.m_Expires < Now)
			continue;
		if(NameBanMatches(Ban, pName))
		{
			if(pReason && ReasonSize > 0)
				str_copy(pReason, Ban.m_Reason.c_str(), ReasonSize);
			return true;
		}
	}
	return false;
}

int CServerBan::BanName(const char* pPattern, bool Prefix, int Minutes, const char* pReason)
{
	if(!pPattern)
		return -1;
	pPattern = str_utf8_skip_whitespaces(pPattern);
	if(!*pPattern || !str_utf8_check(pPattern) || str_length(pPattern) >= MAX_NAME_LENGTH)
	{
		Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "nickname ban failed (invalid or empty name)");
		return -1;
	}

	const CNameBan Target{pPattern, "", 0, Prefix};
	const int RconCID = Server()->GetRconCID();
	for(int ClientID = 0; ClientID < MAX_PLAYERS; ++ClientID)
	{
		if(Server()->IsEmpty(ClientID) || !NameBanMatches(Target, Server()->ClientName(ClientID)))
			continue;

		const int Auth = Server()->GetAuthedState(ClientID);
		if((ClientID == RconCID) || (RconCID >= 0 && Auth >= Server()->GetRconAuthLevel()) ||
			(RconCID == IServer::RCON_CID_VOTE && Auth != AUTHED_NO))
		{
			Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "nickname ban denied (would ban an authenticated player)");
			return -1;
		}
	}

	const int Expires = Minutes > 0 ? time_timestamp() + Minutes * 60 : CBanInfo::EXPIRES_NEVER;
	char aReason[CBanInfo::REASON_LENGTH];
	str_copy(aReason, pReason && *pReason ? pReason : DEFAULT_BAN_REASON, sizeof(aReason));
	auto It = std::find_if(m_vNameBans.begin(), m_vNameBans.end(), [&](const CNameBan& Ban) {
		return Ban.m_Prefix == Prefix && str_utf8_comp_nocase(Ban.m_Pattern.c_str(), pPattern) == 0;
	});
	if(It == m_vNameBans.end())
	{
		if(m_vNameBans.size() >= MAX_NAME_BANS)
		{
			Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "nickname ban failed (full banlist)");
			return -1;
		}
		m_vNameBans.push_back({pPattern, aReason, Expires, Prefix});
	}
	else
	{
		It->m_Reason = aReason;
		It->m_Expires = Expires;
	}

	char aMessage[256];
	str_format(aMessage, sizeof(aMessage), "You have been banned: %s", aReason);
	for(int ClientID = 0; ClientID < MAX_PLAYERS; ++ClientID)
	{
		if(!Server()->IsEmpty(ClientID) && NameBanMatches(Target, Server()->ClientName(ClientID)))
			m_pNetServer->Drop(ClientID, aMessage);
	}

	if(!m_LoadingBans)
		SaveBans();
	return 0;
}

int CServerBan::UnbanName(const char* pPattern, bool Prefix)
{
	const auto It = std::find_if(m_vNameBans.begin(), m_vNameBans.end(), [&](const CNameBan& Ban) {
		return Ban.m_Prefix == Prefix && str_utf8_comp_nocase(Ban.m_Pattern.c_str(), pPattern) == 0;
	});
	if(It == m_vNameBans.end())
	{
		Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "nickname unban failed (entry not found)");
		return -1;
	}
	m_vNameBans.erase(It);
	if(!m_LoadingBans)
		SaveBans();
	return 0;
}

void CServerBan::SaveBans()
{
	Console()->ParseCommandArgs("bans.cfg", "s[file]", ConBansSave, this);
}

void CServerBan::SaveAdditionalBans(IOHANDLE File) const
{
	const int Now = time_timestamp();
	char aBuf[1024], aPattern[2 * MAX_NAME_LENGTH + 3], aReason[2 * CBanInfo::REASON_LENGTH + 3];
	for(const CNameBan& Ban : m_vNameBans)
	{
		if(Ban.m_Expires != CBanInfo::EXPIRES_NEVER && Ban.m_Expires < Now)
			continue;
		const int Minutes = Ban.m_Expires == CBanInfo::EXPIRES_NEVER ? 0 : maximum(1, (Ban.m_Expires - Now + 59) / 60);
		WriteQuoted(aPattern, sizeof(aPattern), Ban.m_Pattern.c_str());
		WriteQuoted(aReason, sizeof(aReason), Ban.m_Reason.c_str());
		str_format(aBuf, sizeof(aBuf), "ban_name_%s %s %i %s", Ban.m_Prefix ? "prefix" : "exact", aPattern, Minutes, aReason);
		WriteLine(File, aBuf);
	}
}

void CServerBan::ConBanNameExact(IConsole::IResult* pResult, void* pUser)
{
	CServerBan* pThis = static_cast<CServerBan*>(pUser);
	const int Minutes = pResult->NumArguments() > 1 ? clamp(pResult->GetInteger(1), 0, MAX_BAN_MINUTES) : DEFAULT_BAN_MINUTES;
	pThis->BanName(pResult->GetString(0), false, Minutes, pResult->NumArguments() > 2 ? pResult->GetString(2) : DEFAULT_BAN_REASON);
}

void CServerBan::ConBanNamePrefix(IConsole::IResult* pResult, void* pUser)
{
	CServerBan* pThis = static_cast<CServerBan*>(pUser);
	const int Minutes = pResult->NumArguments() > 1 ? clamp(pResult->GetInteger(1), 0, MAX_BAN_MINUTES) : DEFAULT_BAN_MINUTES;
	pThis->BanName(pResult->GetString(0), true, Minutes, pResult->NumArguments() > 2 ? pResult->GetString(2) : DEFAULT_BAN_REASON);
}

void CServerBan::ConUnbanNameExact(IConsole::IResult* pResult, void* pUser)
{
	static_cast<CServerBan*>(pUser)->UnbanName(pResult->GetString(0), false);
}

void CServerBan::ConUnbanNamePrefix(IConsole::IResult* pResult, void* pUser)
{
	static_cast<CServerBan*>(pUser)->UnbanName(pResult->GetString(0), true);
}

void CServerBan::ConBansName(IConsole::IResult*, void* pUser)
{
	CServerBan* pThis = static_cast<CServerBan*>(pUser);
	const int Now = time_timestamp();
	int Count = 0;
	for(const CNameBan& Ban : pThis->m_vNameBans)
	{
		if(Ban.m_Expires != CBanInfo::EXPIRES_NEVER && Ban.m_Expires < Now)
			continue;
		char aBuf[256];
		if(Ban.m_Expires == CBanInfo::EXPIRES_NEVER)
			str_format(aBuf, sizeof(aBuf), "%s '%s' (permanent; %s)", Ban.m_Prefix ? "prefix" : "exact", Ban.m_Pattern.c_str(), Ban.m_Reason.c_str());
		else
			str_format(aBuf, sizeof(aBuf), "%s '%s' (%d min; %s)", Ban.m_Prefix ? "prefix" : "exact", Ban.m_Pattern.c_str(), maximum(1, (Ban.m_Expires - Now + 59) / 60), Ban.m_Reason.c_str());
		pThis->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", aBuf);
		++Count;
	}
	if(Count == 0)
		pThis->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "no active nickname bans");
}

template<class T>
int CServerBan::BanExt(T* pBanPool, const typename T::CDataType* pData, int Seconds, const char* pReason)
{
	const int RconCID = Server()->GetRconCID();
	if(!Server()->IsEmpty(RconCID))
	{
		if(NetMatch(pData, m_pNetServer->ClientAddr(RconCID)))
		{
			Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "ban error (you can't ban yourself)");
			return -1;
		}

		for(int i = 0; i < MAX_PLAYERS; ++i)
		{
			if(i == RconCID || Server()->IsEmpty(i))
				continue;

			if(Server()->GetAuthedState(i) >= Server()->GetRconAuthLevel() && NetMatch(pData, m_pNetServer->ClientAddr(i)))
			{
				Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "ban error (command denied)");
				return -1;
			}
		}
	}
	else if(RconCID == IServer::RCON_CID_VOTE)
	{
		for(int i = 0; i < MAX_PLAYERS; ++i)
		{
			if(Server()->IsEmpty(i))
				continue;

			if(Server()->GetAuthedState(i) != AUTHED_NO && NetMatch(pData, m_pNetServer->ClientAddr(i)))
			{
				Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "ban error (command denied)");
				return -1;
			}
		}
	}

	int Result = Ban(pBanPool, pData, Seconds, pReason);
	if(Result != 0)
		return Result;

	typename T::CDataType Data = *pData;
	for(int i = 0; i < MAX_PLAYERS; ++i)
	{
		if(Server()->IsEmpty(i))
			continue;

		if(NetMatch(&Data, m_pNetServer->ClientAddr(i)))
		{
			CNetHash NetHash(&Data);
			char aBuf[256];
			MakeBanInfo(pBanPool->Find(&Data, &NetHash), aBuf, sizeof(aBuf), MSGTYPE_PLAYER);
			m_pNetServer->Drop(i, aBuf);
		}
	}

	return Result;
}

int CServerBan::BanAddr(const NETADDR* pAddr, int Seconds, const char* pReason)
{
	return BanExt(&m_BanAddrPool, pAddr, Seconds, pReason);
}

int CServerBan::BanRange(const CNetRange* pRange, int Seconds, const char* pReason)
{
	if(pRange->IsValid())
		return BanExt(&m_BanRangePool, pRange, Seconds, pReason);

	Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "ban failed (invalid range)");
	return -1;
}

void CServerBan::ConBanExt(IConsole::IResult* pResult, void* pUser)
{
	CServerBan* pThis = static_cast<CServerBan*>(pUser);

	const char* pStr = pResult->GetString(0);
	const int Minutes = pResult->NumArguments() > 1 ? clamp(pResult->GetInteger(1), 0, MAX_BAN_MINUTES) : DEFAULT_BAN_MINUTES;
	const char* pReason = pResult->NumArguments() > 2 ? pResult->GetString(2) : DEFAULT_BAN_REASON;

	if(str_isallnum(pStr))
	{
		const int ClientID = str_toint(pStr);
		if(pThis->Server()->IsEmpty(ClientID))
			pThis->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "net_ban", "ban error (invalid client id)");
		else
			pThis->BanAddr(pThis->m_pNetServer->ClientAddr(ClientID), Minutes * 60, pReason);
	}
	else
		ConBan(pResult, pUser);
}
