/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "connection_behavior.h"

#include "config.h"

#include <base/big_int.h> // must precede engine/console.h: base/math.h expects BigInt
#include <engine/console.h>

#include <utility>

namespace
{
// drops the items older than MinTime, keeping the order of the remaining ones
template<typename T, typename GetTimeFn>
void CompactRecent(std::vector<T> &Items, int64_t MinTime, GetTimeFn GetTime)
{
	size_t Keep = 0;
	for(size_t i = 0; i < Items.size(); ++i)
	{
		if(GetTime(Items[i]) >= MinTime)
		{
			// Moving avoids copying address strings during a cleanup pass.
			if(Keep != i)
				Items[Keep] = std::move(Items[i]);
			++Keep;
		}
	}
	Items.resize(Keep);
}

// compacts every value of a map keyed by address/fingerprint and drops empty entries
template<typename Map, typename GetTimeFn>
void CompactMap(Map &Items, int64_t MinTime, GetTimeFn GetTime)
{
	for(auto It = Items.begin(); It != Items.end();)
	{
		CompactRecent(It->second, MinTime, GetTime);
		if(It->second.empty())
			It = Items.erase(It);
		else
			++It;
	}
}
}

std::string CConnectionBehavior::MakeAddressKey(const NETADDR *pAddr)
{
	if(!pAddr)
		return {};
	if(pAddr->type == NETTYPE_IPV4 || pAddr->type == NETTYPE_WEBSOCKET_IPV4)
	{
		char aKey[48];
		str_format(aKey, sizeof(aKey), "4:%u.%u.%u.%u", (unsigned)pAddr->ip[0], (unsigned)pAddr->ip[1], (unsigned)pAddr->ip[2], (unsigned)pAddr->ip[3]);
		return aKey;
	}
	if(pAddr->type == NETTYPE_IPV6)
	{
		std::string Key = "6:";
		for(int i = 0; i < 16; i++)
		{
			char aByte[4];
			str_format(aByte, sizeof(aByte), "%02x", (unsigned)pAddr->ip[i]);
			Key += aByte;
		}
		return Key;
	}
	char aAddr[NETADDR_MAXSTRSIZE] {};
	net_addr_str(pAddr, aAddr, sizeof(aAddr), false);
	return aAddr;
}

int CConnectionBehavior::TimeBucket(int64_t Delta, int64_t Freq)
{
	// log2 buckets of ~100ms: identical automated handshakes land in the same
	// bucket while the natural jitter of human clients spreads over several
	if(Delta <= 0 || Freq <= 10)
		return 0;
	const int64_t Tenths = Delta / (Freq / 10);
	int Bucket = 0;
	while(Bucket < 24 && ((int64_t)1 << Bucket) <= Tenths)
		++Bucket;
	return Bucket;
}

int CConnectionBehavior::CountRecent(const std::vector<int64_t> &Times, int64_t MinTime)
{
	int Hits = 0;
	for(const int64_t Time : Times)
	{
		if(Time >= MinTime)
			++Hits;
	}
	return Hits;
}

uint64_t CConnectionBehavior::MakeFingerprint(const CSample &Sample, int64_t Now) const
{
	uint64_t Hash = 14695981039346656037ULL;
	const auto Mix = [&Hash](uint64_t Value) { Hash = (Hash ^ Value) * 1099511628211ULL; };
	const auto MixString = [&Mix](const char *pStr)
	{
		if(!pStr)
			pStr = "";
		for(const char *p = pStr; *p != '\0'; ++p)
			Mix((uint64_t)(unsigned char)*p);
		Mix(UINT64_C(0xff));
	};

	const bool GotInfo = Sample.m_InfoTime != 0;
	const bool GotEnter = Sample.m_EnterTime != 0;
	const bool GotInput = Sample.m_FirstInputTime != 0;
	const int64_t Freq = time_freq();

	Mix((uint64_t)(int64_t)Sample.m_Version);
	if(Sample.m_GotDDNetVersion)
	{
		Mix((uint64_t)(int64_t)Sample.m_DDNetVersion);
		MixString(Sample.m_pDDNetVersionStr);
	}
	else
		Mix(UINT64_C(0xd1e7));
	MixString(Sample.m_pLanguage);

	// handshake stages, coarse buckets so jitter inside a stage does not split a fingerprint
	Mix(GotInfo ? UINT64_C(1) : UINT64_C(0));
	Mix((uint64_t)TimeBucket(GotInfo ? Sample.m_InfoTime - Sample.m_ConnectStart : 0, Freq));
	Mix((uint64_t)TimeBucket(GotInfo ? Now - Sample.m_InfoTime : 0, Freq));
	Mix((uint64_t)TimeBucket(Now - Sample.m_ConnectStart, Freq));
	Mix(GotEnter ? UINT64_C(1) : UINT64_C(0));
	Mix((uint64_t)TimeBucket(GotEnter ? Sample.m_EnterTime - Sample.m_ReadyTime : 0, Freq));
	Mix(GotInput ? UINT64_C(1) : UINT64_C(0));
	Mix((uint64_t)TimeBucket(GotInput ? Sample.m_FirstInputTime - (GotEnter ? Sample.m_EnterTime : Sample.m_ConnectStart) : 0, Freq));
	return Hash != 0 ? Hash : 1;
}

int64_t CConnectionBehavior::WindowTicks(int Multiplier) const
{
	return (int64_t)maximum(g_Config.m_SvConnBehaviorWindow, 1) * time_freq() * Multiplier;
}

int64_t CConnectionBehavior::TrustWindow() const
{
	const int Seconds = g_Config.m_SvConnFloodTrustSeconds;
	return (Seconds > 0 ? Seconds : maximum(g_Config.m_SvConnBehaviorWindow, 60)) * (int64_t)time_freq();
}

bool CConnectionBehavior::IsTrusted(const std::string &AddrKey, int64_t Now) const
{
	const auto It = m_Trusted.find(AddrKey);
	return It != m_Trusted.end() && Now - It->second <= TrustWindow();
}

bool CConnectionBehavior::HasFastSessionStreak(const std::string &AddrKey, int64_t Now) const
{
	// counts fast sessions of this address over twice the window, so the
	// interval between the sessions of a rotating bot pool does not matter
	const auto It = m_AddressFastSessions.find(AddrKey);
	if(It == m_AddressFastSessions.end())
		return false;
	return CountRecent(It->second, Now - WindowTicks(2)) >= g_Config.m_SvConnBehaviorAddrMatches;
}

bool CConnectionBehavior::ShouldReject(uint64_t Fingerprint, const NETADDR *pAddr, int64_t Now)
{
	if(g_Config.m_SvConnBehaviorCheck < 2 || Fingerprint == 0 || !pAddr)
		return false;

	Prepare(Now);
	const std::string AddrKey = MakeAddressKey(pAddr);
	// a known player is never rejected because of what other hosts did
	if(IsTrusted(AddrKey, Now))
		return false;
	// this address itself died fast often enough, no matter how it spaced the attempts
	if(HasFastSessionStreak(AddrKey, Now))
		return true;

	const auto It = m_Fingerprints.find(Fingerprint);
	if(It == m_Fingerprints.end())
		return false;

	const int64_t MinTime = Now - WindowTicks(1);
	int Suspicious = 0;
	int Benign = 0;
	std::vector<std::string> Addresses;
	for(const CRecord &Record : It->second)
	{
		if(Record.m_Time < MinTime)
			continue;
		if(!Record.m_Suspicious)
		{
			++Benign;
			continue;
		}
		++Suspicious;
		bool Known = false;
		for(const std::string &Key : Addresses)
		{
			if(Key == Record.m_Addr)
			{
				Known = true;
				break;
			}
		}
		if(!Known)
			Addresses.push_back(Record.m_Addr);
	}

	// real players with the same fingerprint veto the rejection
	if(Benign > 0)
		return false;
	if(Suspicious < g_Config.m_SvConnBehaviorMinMatches)
		return false;
	return (int)Addresses.size() >= g_Config.m_SvConnBehaviorMinAddresses;
}

void CConnectionBehavior::RecordSession(uint64_t Fingerprint, const std::string &AddrKey, int64_t Now, bool Suspicious)
{
	if(Fingerprint == 0)
		return;
	if(m_Fingerprints.find(Fingerprint) == m_Fingerprints.end() && m_Fingerprints.size() >= MAX_TRACKED_FINGERPRINTS)
		m_Fingerprints.erase(m_Fingerprints.begin());
	auto &Records = m_Fingerprints[Fingerprint];
	if(Records.size() >= MAX_RECORDS_PER_FINGERPRINT)
		Records.erase(Records.begin());
	Records.push_back(CRecord{Now, AddrKey, Suspicious});
}

void CConnectionBehavior::OnSessionEnd(uint64_t ReadyFingerprint, uint64_t InputFingerprint, const NETADDR *pAddr,
	int64_t Now, int64_t ReadyTime, int64_t EnterTime, int64_t LastRecvTime)
{
	if(ReadyFingerprint == 0 || !pAddr || (ReadyTime == 0 && EnterTime == 0))
		return;

	// classify by how long the client was actually active, not by wall-clock
	// age: a bot that joins, maybe posts once and then goes silent is dropped
	// by the timeout a minute later, but it never played — while a real player
	// keeps sending packets until the very end of the session
	const bool Entered = EnterTime != 0;
	const int64_t FastTicks = (int64_t)maximum(g_Config.m_SvConnBehaviorFastSeconds, 1) * time_freq();
	const int64_t SlowTicks = 60 * time_freq();
	const int64_t StageStart = Entered ? EnterTime : ReadyTime;
	const int64_t ActiveTicks = LastRecvTime > StageStart ? LastRecvTime - StageStart : 0;
	bool Suspicious = false;
	bool Benign = false;
	if(Entered)
	{
		Suspicious = ActiveTicks <= FastTicks;
		Benign = !Suspicious;
	}
	else if(ActiveTicks <= FastTicks)
		Suspicious = true;
	else if(ActiveTicks >= SlowTicks)
		Benign = true;
	if(!Suspicious && !Benign)
		return;

	Prepare(Now);
	const std::string AddrKey = MakeAddressKey(pAddr);
	RecordSession(ReadyFingerprint, AddrKey, Now, Suspicious);
	RecordSession(InputFingerprint, AddrKey, Now, Suspicious);

	// one non-fast session clears the fast streak of the address
	if(!Suspicious)
		m_AddressFastSessions.erase(AddrKey);
	else
	{
		if(m_AddressFastSessions.find(AddrKey) == m_AddressFastSessions.end() && m_AddressFastSessions.size() >= MAX_TRACKED_ADDRESSES)
			m_AddressFastSessions.erase(m_AddressFastSessions.begin());
		auto &Sessions = m_AddressFastSessions[AddrKey];
		if(Sessions.size() >= MAX_FAST_SESSIONS_PER_ADDRESS)
			Sessions.erase(Sessions.begin());
		Sessions.push_back(Now);
	}

	// only addresses that were really active here become known players, so a
	// silent drop or a hang in the pre-join stage never earns immunity
	if(Entered && ActiveTicks >= SlowTicks)
	{
		if(m_Trusted.find(AddrKey) == m_Trusted.end() && m_Trusted.size() >= MAX_TRACKED_ADDRESSES)
			m_Trusted.erase(m_Trusted.begin());
		m_Trusted[AddrKey] = Now;
	}
}

CConnectionBehavior::CStats CConnectionBehavior::GetStats(int64_t Now)
{
	Prepare(Now);
	CStats Stats;
	for(const auto &Pair : m_Fingerprints)
	{
		++Stats.m_Fingerprints;
		for(const CRecord &Record : Pair.second)
		{
			++Stats.m_Records;
			if(Record.m_Suspicious)
				++Stats.m_Suspicious;
			else
				++Stats.m_Benign;
		}
	}
	const int64_t MinTime = Now - WindowTicks(2);
	for(const auto &Pair : m_AddressFastSessions)
	{
		if(CountRecent(Pair.second, MinTime) >= g_Config.m_SvConnBehaviorAddrMatches)
			++Stats.m_FastStreaks;
	}
	Stats.m_Trusted = (int)m_Trusted.size();
	return Stats;
}

void CConnectionBehavior::Dump(IConsole *pConsole, int64_t Now)
{
	const CStats Stats = GetStats(Now);
	pConsole->PrintFormat(IConsole::OUTPUT_LEVEL_STANDARD, "security",
		"conn-behavior: mode=%d window=%ds need %d sessions from %d hosts or %d fast sessions per address, fast=%ds",
		g_Config.m_SvConnBehaviorCheck, g_Config.m_SvConnBehaviorWindow,
		g_Config.m_SvConnBehaviorMinMatches, g_Config.m_SvConnBehaviorMinAddresses,
		g_Config.m_SvConnBehaviorAddrMatches, g_Config.m_SvConnBehaviorFastSeconds);
	pConsole->PrintFormat(IConsole::OUTPUT_LEVEL_STANDARD, "security",
		"conn-behavior: %d fingerprints, %d recorded sessions (%d suspicious, %d played), %d trusted addresses",
		Stats.m_Fingerprints, Stats.m_Records, Stats.m_Suspicious, Stats.m_Benign, Stats.m_Trusted);

	// fast streaks: split into the ones that reject the next connection of that
	// address and the ones shielded by the trust of a player on the same address
	const int64_t StreakMinTime = Now - WindowTicks(2);
	int ActiveStreaks = 0;
	int TrustedStreaks = 0;
	for(const auto &Pair : m_AddressFastSessions)
	{
		if(CountRecent(Pair.second, StreakMinTime) < g_Config.m_SvConnBehaviorAddrMatches)
			continue;
		if(IsTrusted(Pair.first, Now))
			++TrustedStreaks;
		else
			++ActiveStreaks;
	}
	pConsole->PrintFormat(IConsole::OUTPUT_LEVEL_STANDARD, "security",
		"conn-behavior: fast streaks: %d active, %d on trusted addresses",
		ActiveStreaks, TrustedStreaks);

	// the hottest fingerprints and, crucially, why they do or do not reject a
	// fresh connection right now (same window and thresholds as ShouldReject)
	struct CClusterInfo
	{
		uint64_t m_Fingerprint;
		int m_Suspicious;
		int m_Hosts;
		int m_Played;
	};
	std::vector<CClusterInfo> Clusters;
	const int64_t MinTime = Now - WindowTicks(1);
	for(const auto &Pair : m_Fingerprints)
	{
		CClusterInfo Cluster{Pair.first, 0, 0, 0};
		std::vector<std::string> Hosts;
		for(const CRecord &Record : Pair.second)
		{
			if(Record.m_Time < MinTime)
				continue;
			if(!Record.m_Suspicious)
			{
				++Cluster.m_Played;
				continue;
			}
			++Cluster.m_Suspicious;
			bool Known = false;
			for(const std::string &Key : Hosts)
			{
				if(Key == Record.m_Addr)
				{
					Known = true;
					break;
				}
			}
			if(!Known)
				Hosts.push_back(Record.m_Addr);
		}
		Cluster.m_Hosts = (int)Hosts.size();
		if(Cluster.m_Suspicious > 0)
			Clusters.push_back(Cluster);
	}
	for(int Rank = 0; Rank < 3 && !Clusters.empty(); ++Rank)
	{
		size_t Best = 0;
		for(size_t i = 1; i < Clusters.size(); ++i)
		{
			if(Clusters[i].m_Suspicious > Clusters[Best].m_Suspicious)
				Best = i;
		}
		const CClusterInfo &Cluster = Clusters[Best];
		const char *pStatus;
		if(Cluster.m_Played > 0)
			pStatus = "vetoed by a played session";
		else if(Cluster.m_Suspicious < g_Config.m_SvConnBehaviorMinMatches)
			pStatus = "not enough sessions";
		else if(Cluster.m_Hosts < g_Config.m_SvConnBehaviorMinAddresses)
			pStatus = "not enough hosts";
		else
			pStatus = "armed";
		pConsole->PrintFormat(IConsole::OUTPUT_LEVEL_STANDARD, "security",
			"conn-behavior: cluster #%d fp=%016llx susp=%d hosts=%d played=%d: %s",
			Rank + 1, (unsigned long long)Cluster.m_Fingerprint, Cluster.m_Suspicious,
			Cluster.m_Hosts, Cluster.m_Played, pStatus);
		Clusters.erase(Clusters.begin() + Best);
	}
}

void CConnectionBehavior::Prepare(int64_t Now)
{
	if(m_LastCleanup != 0 && Now - m_LastCleanup < time_freq() * 60)
		return;
	m_LastCleanup = Now;

	CompactMap(m_Fingerprints, Now - WindowTicks(1) - time_freq() * 60,
		[](const CRecord &Record) { return Record.m_Time; });
	CompactMap(m_AddressFastSessions, Now - WindowTicks(2),
		[](int64_t Time) { return Time; });

	const int64_t MaxTrustAge = TrustWindow();
	for(auto It = m_Trusted.begin(); It != m_Trusted.end();)
	{
		if(Now - It->second > MaxTrustAge)
			It = m_Trusted.erase(It);
		else
			++It;
	}
}
