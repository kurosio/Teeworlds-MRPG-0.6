/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef ENGINE_SHARED_CONNECTION_BEHAVIOR_H
#define ENGINE_SHARED_CONNECTION_BEHAVIOR_H

#include <base/system.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class IConsole;

// Records how every connection behaves from the accept up to the first input
// packet: client version, DDNet build, language, protocol dialect and coarse
// log2 buckets of every handshake stage (connect -> info -> ready -> enter ->
// first input). Each session is classified when it ends (fast abort / fast
// leave = suspicious, played or slow timeout = benign) and kept next to its
// fingerprints for a sliding window.
//
// A connection is rejected when either signal matches:
//  - the ready-stage fingerprint or the full one was already seen from several
//    different hosts and all of those sessions died immediately;
//  - the connecting address itself collected enough fast sessions, whatever
//    the interval between them was (a bot that returns every one or two
//    minutes hits this even when its handshake timing differs).
//
// Guards against false positives: sessions that played veto the fingerprint,
// one non-fast session clears an address streak, addresses that really played
// are trusted, rejected connections never feed the tracker, the ambiguous
// middle ground between a fast abort and a slow timeout is not recorded at
// all, and all evidence expires with the window.
class CConnectionBehavior
{
public:
	// everything observed about one connection, times in time_get() ticks
	struct CSample
	{
		int m_Version = 0;
		bool m_GotDDNetVersion = false;
		int m_DDNetVersion = 0;
		const char *m_pDDNetVersionStr = "";
		const char *m_pLanguage = "";
		int64_t m_ConnectStart = 0;
		int64_t m_InfoTime = 0;
		int64_t m_ReadyTime = 0;
		int64_t m_EnterTime = 0;
		int64_t m_FirstInputTime = 0;
	};

	// Now is the observation point: the ready time for the ready-stage
	// fingerprint, the first input time for the full one
	uint64_t MakeFingerprint(const CSample &Sample, int64_t Now) const;

	bool ShouldReject(uint64_t Fingerprint, const NETADDR *pAddr, int64_t Now);

	// classifies the session by how long the client was actually active (from
	// ReadyTime/EnterTime up to LastRecvTime — a bot that joins and then goes
	// silent is dropped a minute later but never played) and records it under
	// both fingerprints when it is conclusive
	void OnSessionEnd(uint64_t ReadyFingerprint, uint64_t InputFingerprint, const NETADDR *pAddr,
		int64_t Now, int64_t ReadyTime, int64_t EnterTime, int64_t LastRecvTime);

	struct CStats
	{
		int m_Fingerprints = 0;
		int m_Records = 0;
		int m_Suspicious = 0;
		int m_Benign = 0;
		int m_Trusted = 0;
		int m_FastStreaks = 0;
	};

	CStats GetStats(int64_t Now);
	void Dump(IConsole *pConsole, int64_t Now);

private:
	struct CRecord
	{
		int64_t m_Time;
		std::string m_Addr;
		bool m_Suspicious;
	};

	static constexpr size_t MAX_RECORDS_PER_FINGERPRINT = 32;
	static constexpr size_t MAX_TRACKED_FINGERPRINTS = 4096;
	static constexpr size_t MAX_TRACKED_ADDRESSES = 8192;
	static constexpr size_t MAX_FAST_SESSIONS_PER_ADDRESS = 64;

	static std::string MakeAddressKey(const NETADDR *pAddr);

	// log2 buckets of ~100ms: identical automated handshakes land in the same
	// bucket while the natural jitter of human clients spreads over several
	static int TimeBucket(int64_t Delta, int64_t Freq);

	static int CountRecent(const std::vector<int64_t> &Times, int64_t MinTime);

	int64_t TrustWindow() const;
	int64_t WindowTicks(int Multiplier) const;
	bool IsTrusted(const std::string &AddrKey, int64_t Now) const;
	bool HasFastSessionStreak(const std::string &AddrKey, int64_t Now) const;
	void RecordSession(uint64_t Fingerprint, const std::string &AddrKey, int64_t Now, bool Suspicious);
	void Prepare(int64_t Now);

	std::unordered_map<uint64_t, std::vector<CRecord>> m_Fingerprints;
	std::unordered_map<std::string, std::vector<int64_t>> m_AddressFastSessions;
	std::unordered_map<std::string, int64_t> m_Trusted;
	int64_t m_LastCleanup = 0;
};

#endif // ENGINE_SHARED_CONNECTION_BEHAVIOR_H
