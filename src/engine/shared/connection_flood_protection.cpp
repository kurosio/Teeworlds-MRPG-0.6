/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "connection_flood_protection.h"

#include "config.h"

#include <base/math.h>

namespace
{
struct CProtectionLimits
{
	int m_GlobalRate;
	int m_GlobalBurst;
	int m_SubnetLimit;
	int m_SubnetWindow;
	int m_SubnetBurst;
	int m_SubnetBlockSeconds;
	int m_Pressure;
};

// caps a positive value to the profile ceiling; 0 always stays 0 ("off")
int CapPositive(int Value, int Cap)
{
	return Value > 0 ? minimum(Value, Cap) : 0;
}

CProtectionLimits GetProtectionLimits()
{
	CProtectionLimits Limits{
		g_Config.m_SvConnFloodGlobalRate,
		g_Config.m_SvConnFloodGlobalBurst,
		g_Config.m_SvConnFloodSubnetLimit,
		g_Config.m_SvConnFloodSubnetWindow,
		g_Config.m_SvConnFloodSubnetBurst,
		g_Config.m_SvConnFloodSubnetBlockSeconds,
		g_Config.m_SvConnFloodPressure};

	if(g_Config.m_SvJoinSpamProtection == 1)
	{
		Limits.m_GlobalRate = CapPositive(Limits.m_GlobalRate, 15);
		Limits.m_GlobalBurst = CapPositive(Limits.m_GlobalBurst, 45);
		Limits.m_SubnetLimit = CapPositive(Limits.m_SubnetLimit, 14);
		Limits.m_SubnetWindow = Limits.m_SubnetWindow > 0 ? maximum(Limits.m_SubnetWindow, 10) : 0;
		Limits.m_SubnetBurst = CapPositive(Limits.m_SubnetBurst, 14);
		Limits.m_SubnetBlockSeconds = maximum(Limits.m_SubnetBlockSeconds, 3);
		Limits.m_Pressure = minimum(Limits.m_Pressure, 75);
	}
	else if(g_Config.m_SvJoinSpamProtection >= 2)
	{
		Limits.m_GlobalRate = CapPositive(Limits.m_GlobalRate, 6);
		Limits.m_GlobalBurst = CapPositive(Limits.m_GlobalBurst, 18);
		Limits.m_SubnetLimit = CapPositive(Limits.m_SubnetLimit, 8);
		Limits.m_SubnetWindow = Limits.m_SubnetWindow > 0 ? maximum(Limits.m_SubnetWindow, 12) : 0;
		Limits.m_SubnetBurst = CapPositive(Limits.m_SubnetBurst, 8);
		Limits.m_SubnetBlockSeconds = maximum(Limits.m_SubnetBlockSeconds, 8);
		Limits.m_Pressure = minimum(Limits.m_Pressure, 65);
	}
	return Limits;
}

uint64_t HashAddressPrefix(const NETADDR &Addr, int PrefixBytes)
{
	const bool IsIpv4 = Addr.type == NETTYPE_IPV4 || Addr.type == NETTYPE_WEBSOCKET_IPV4;
	const unsigned int AddressType = IsIpv4 ? static_cast<unsigned int>(NETTYPE_IPV4) : static_cast<unsigned int>(Addr.type);
	uint64_t Key = (1469598103934665603ULL ^ AddressType) * 1099511628211ULL;
	for(int i = 0; i < PrefixBytes; ++i)
		Key = (Key ^ Addr.ip[i]) * 1099511628211ULL;
	return Key ? Key : 1;
}
}

void CConnectionFloodProtection::Reset()
{
	const auto Limits = GetProtectionLimits();
	m_GlobalTokens = Limits.m_GlobalBurst;
	m_LastTokenUpdate = time_get();
	for(auto &Bucket : m_aSubnetBuckets)
	{
		Bucket.m_Key = 0;
		Bucket.m_Tokens = Limits.m_SubnetBurst;
		Bucket.m_LastUpdate = 0;
		Bucket.m_BlockUntil = 0;
		Bucket.m_Strikes = 0;
	}
	for(auto &Entry : m_aTrustEntries)
	{
		Entry.m_Key = 0;
		Entry.m_LastSeen = 0;
	}
}

void CConnectionFloodProtection::UpdateGlobalTokens(int64_t Now)
{
	if(m_LastTokenUpdate == 0)
	{
		m_LastTokenUpdate = Now;
		m_GlobalTokens = GetProtectionLimits().m_GlobalBurst;
		return;
	}

	const auto Limits = GetProtectionLimits();
	const double PassedSeconds = (double)(Now - m_LastTokenUpdate) / (double)time_freq();
	m_LastTokenUpdate = Now;
	m_GlobalTokens = minimum((double)(m_GlobalTokens + PassedSeconds * Limits.m_GlobalRate), (double)Limits.m_GlobalBurst);
}

double CConnectionFloodProtection::TokenCost(int OccupiedSlots, int MaxSlots, bool TrustedAddress) const
{
	if(MaxSlots <= 0)
		return TrustedAddress ? 0.35 : 1.0;

	const int Pressure = GetProtectionLimits().m_Pressure;
	const double Occupancy = (double)OccupiedSlots * 100.0 / (double)MaxSlots;
	const double BaseCost = TrustedAddress ? 0.35 : 1.0;
	if(Occupancy <= Pressure)
		return BaseCost;

	const double Denominator = maximum(1, 100 - Pressure);
	const double OverPressure = Occupancy - Pressure;
	return BaseCost + 2.0 * clamp(OverPressure / Denominator, 0.0, 1.0);
}

uint64_t CConnectionFloodProtection::MakeSubnetKey(const NETADDR &Addr) const
{
	const bool IsIpv4 = Addr.type == NETTYPE_IPV4 || Addr.type == NETTYPE_WEBSOCKET_IPV4;
	const int PrefixBytes = IsIpv4 ? 3 : Addr.type == NETTYPE_IPV6 ? 7 : 2;
	return HashAddressPrefix(Addr, PrefixBytes);
}

uint64_t CConnectionFloodProtection::MakeAddressKey(const NETADDR &Addr) const
{
	const bool IsIpv4 = Addr.type == NETTYPE_IPV4 || Addr.type == NETTYPE_WEBSOCKET_IPV4;
	return HashAddressPrefix(Addr, IsIpv4 ? 4 : 16);
}

void CConnectionFloodProtection::UpdateSubnetTokens(CSubnetBucket &Bucket, int64_t Now) const
{
	if(Bucket.m_LastUpdate == 0)
	{
		Bucket.m_LastUpdate = Now;
		Bucket.m_Tokens = GetProtectionLimits().m_SubnetBurst;
		return;
	}

	const auto Limits = GetProtectionLimits();
	const double Rate = Limits.m_SubnetWindow > 0 ? (double)Limits.m_SubnetLimit / Limits.m_SubnetWindow : 0.0;
	const double PassedSeconds = (double)(Now - Bucket.m_LastUpdate) / (double)time_freq();
	Bucket.m_LastUpdate = Now;
	Bucket.m_Tokens = minimum<double>(Limits.m_SubnetBurst, Bucket.m_Tokens + PassedSeconds * Rate);
}

bool CConnectionFloodProtection::IsTrustedAddress(const NETADDR &Addr, int64_t Now) const
{
	if(g_Config.m_SvConnFloodTrustSeconds <= 0)
		return false;
	const uint64_t Key = MakeAddressKey(Addr);
	const CTrustEntry *pEntries = &m_aTrustEntries[(Key % TRUST_BUCKETS) * TRUST_WAYS];
	const int64_t MaxAge = (int64_t)g_Config.m_SvConnFloodTrustSeconds * time_freq();
	for(int i = 0; i < TRUST_WAYS; i++)
	{
		if(pEntries[i].m_Key == Key && (Now - pEntries[i].m_LastSeen) <= MaxAge)
			return true;
	}
	return false;
}

CConnectionFloodProtection::EDecision CConnectionFloodProtection::OnConnectionAttempt(const NETADDR &Addr, int OccupiedSlots, int MaxSlots)
{
	const auto Limits = GetProtectionLimits();
	const bool GlobalEnabled = Limits.m_GlobalRate > 0 && Limits.m_GlobalBurst > 0;
	const bool SubnetEnabled = Limits.m_SubnetLimit > 0 && Limits.m_SubnetWindow > 0 && Limits.m_SubnetBurst > 0;
	if(!GlobalEnabled && !SubnetEnabled)
		return DECISION_ALLOW;

	const int64_t Now = time_get();
	const bool TrustedAddress = IsTrustedAddress(Addr, Now);
	if(GlobalEnabled)
	{
		UpdateGlobalTokens(Now);
		const double Cost = TokenCost(OccupiedSlots, MaxSlots, TrustedAddress);
		// an address that already entered the game is a known player and is never dropped here
		if(!TrustedAddress && m_GlobalTokens < Cost)
			return DECISION_DROP_GLOBAL;
		m_GlobalTokens = m_GlobalTokens > Cost ? m_GlobalTokens - Cost : 0.0;
	}

	if(!SubnetEnabled)
		return DECISION_ALLOW;

	const uint64_t Key = MakeSubnetKey(Addr);
	int Candidate = (int)(Key % SUBNET_BUCKETS);
	int Oldest = Candidate;
	bool Found = false;
	for(int i = 0; i < SUBNET_BUCKETS; i++)
	{
		const int Index = (Candidate + i) % SUBNET_BUCKETS;
		auto &Bucket = m_aSubnetBuckets[Index];
		if(Bucket.m_Key == 0 || Bucket.m_Key == Key)
		{
			Candidate = Index;
			Found = true;
			break;
		}

		if(Bucket.m_LastUpdate < m_aSubnetBuckets[Oldest].m_LastUpdate)
			Oldest = Index;
	}
	if(!Found)
		Candidate = Oldest;

	auto &Bucket = m_aSubnetBuckets[Candidate];
	if(Bucket.m_Key != Key)
		Bucket = {};
	Bucket.m_Key = Key;
	UpdateSubnetTokens(Bucket, Now);

	// a known player is never blocked because of other hosts in the same subnet
	if(TrustedAddress)
		return DECISION_ALLOW;

	if(Bucket.m_BlockUntil > Now)
		return DECISION_DROP_SUBNET;

	const double SubnetCost = 1.0;
	if(Bucket.m_Tokens < SubnetCost)
	{
		Bucket.m_Strikes = minimum(Bucket.m_Strikes + 1, 10);
		Bucket.m_BlockUntil = Now + (int64_t)(Limits.m_SubnetBlockSeconds + Bucket.m_Strikes) * time_freq();
		return DECISION_DROP_SUBNET;
	}
	Bucket.m_Strikes = maximum(Bucket.m_Strikes - 1, 0);
	Bucket.m_Tokens -= SubnetCost;

	return DECISION_ALLOW;
}

void CConnectionFloodProtection::OnClientEnteredGame(const NETADDR &Addr)
{
	const int64_t Now = time_get();
	const uint64_t Key = MakeAddressKey(Addr);
	CTrustEntry *pEntries = &m_aTrustEntries[(Key % TRUST_BUCKETS) * TRUST_WAYS];
	int Target = 0;
	for(int i = 0; i < TRUST_WAYS; i++)
	{
		if(pEntries[i].m_Key == Key || pEntries[i].m_Key == 0)
		{
			Target = i;
			break;
		}
		if(pEntries[i].m_LastSeen < pEntries[Target].m_LastSeen)
			Target = i;
	}
	pEntries[Target].m_Key = Key;
	pEntries[Target].m_LastSeen = Now;
}
