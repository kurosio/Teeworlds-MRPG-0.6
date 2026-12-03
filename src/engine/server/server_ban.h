/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef ENGINE_SERVER_SERVER_BAN_H
#define ENGINE_SERVER_SERVER_BAN_H
#include <engine/shared/netban.h>

#include <string>
#include <vector>

class CServerBan : public CNetBan
{
	struct CNameBan
	{
		std::string m_Pattern;
		std::string m_Reason;
		int m_Expires;
		bool m_Prefix;
	};

	class IServer* m_pServer;
	class CNetServer* m_pNetServer;
	std::vector<CNameBan> m_vNameBans;
	bool m_LoadingBans = false;

	template<class T> int BanExt(T* pBanPool, const typename T::CDataType* pData, int Seconds, const char* pReason);
	bool NameBanMatches(const CNameBan& Ban, const char* pName) const;
	int BanName(const char* pPattern, bool Prefix, int Minutes, const char* pReason);
	int UnbanName(const char* pPattern, bool Prefix);
	void SaveBans();
	void SaveAdditionalBans(IOHANDLE File) const override;

	static void ConBanNameExact(class IConsole::IResult* pResult, void* pUser);
	static void ConBanNamePrefix(class IConsole::IResult* pResult, void* pUser);
	static void ConUnbanNameExact(class IConsole::IResult* pResult, void* pUser);
	static void ConUnbanNamePrefix(class IConsole::IResult* pResult, void* pUser);
	static void ConBansName(class IConsole::IResult* pResult, void* pUser);

public:
	class IServer* Server() const { return m_pServer; }

	void InitServerBan(class IConsole* pConsole, class IStorageEngine* pStorage, class IServer* pServer, class CNetServer* pNetServer);
	void LoadBans();
	void Update() override;
	void UnbanAll() override;
	bool IsNameBanned(const char* pName, char* pReason, unsigned ReasonSize) const;

	virtual int BanAddr(const NETADDR* pAddr, int Seconds, const char* pReason);
	virtual int BanRange(const CNetRange* pRange, int Seconds, const char* pReason);

	static void ConBanExt(class IConsole::IResult* pResult, void* pUser);
};


#endif
