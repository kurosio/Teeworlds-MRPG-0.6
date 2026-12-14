/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include <base/hash_ctxt.h>
#include <base/system.h>

#include "config.h"
#include "netban.h"
#include "network.h"
#include <engine/shared/compression.h>
#include <engine/shared/packer.h>
#include <engine/shared/protocol.h>

const int g_DummyMapCrc = 0xD6909B17;
namespace
{
NETADDR NormalizeClientAddress(NETADDR Addr)
{
	if(Addr.type == NETTYPE_WEBSOCKET_IPV4)
		Addr.type = NETTYPE_IPV4;
	return Addr;
}
}

const unsigned char g_aDummyMapData[] = {
	0x44, 0x41, 0x54, 0x41, 0x04, 0x00, 0x00, 0x00, 0xFA, 0x00, 0x00, 0x00,
	0xEC, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
	0x01, 0x00, 0x00, 0x00, 0xAC, 0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00,
	0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
	0x05, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
	0x1C, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00,
	0x3C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x02, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
	0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x05, 0x00, 0x3C, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
	0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
	0x78, 0x9C, 0x63, 0x64, 0x60, 0x60, 0x60, 0x44, 0xC2, 0x00, 0x00, 0x38,
	0x00, 0x05};

bool CNetServer::Open(NETADDR BindAddr, CNetBan *pNetBan, int MaxClients, int MaxClientsPerIP)
{
	// zero out the whole structure
	this->~CNetServer();
	new(this) CNetServer{};

	// invalidate lookup caches (the implicit initialization leaves m_Slot == 0,
	// which is a valid slot, so reset to the empty sentinel explicitly)
	for(auto &Entry : m_aSlotCache)
		Entry.m_Slot = -1;
	for(auto &Entry : m_aTokenCache)
		Entry.m_Token = 0;
	m_TokenCacheCursor = 0;
	m_SlotCacheCursor = 0;

	// open socket
	m_Socket = net_udp_create(BindAddr);
	if(!m_Socket)
		return false;

	// Apply operator-tunable kernel socket buffer sizes. 0 means "keep the
	// engine default" so an admin can override just one direction.
	if(g_Config.m_SvNetRcvbuf > 0 || g_Config.m_SvNetSndbuf > 0)
	{
		const int Rcv = g_Config.m_SvNetRcvbuf > 0 ? g_Config.m_SvNetRcvbuf * 1024 : 0;
		const int Snd = g_Config.m_SvNetSndbuf > 0 ? g_Config.m_SvNetSndbuf * 1024 : 0;
		net_udp_set_buffer_sizes(m_Socket, Rcv, Snd);
	}

	m_Address = BindAddr;
	m_pNetBan = pNetBan;

	m_MaxClients = clamp(MaxClients, 1, (int)MAX_PLAYERS);
	m_MaxClientsPerIP = MaxClientsPerIP;

	m_VConnNum = 0;
	m_VConnFirst = 0;
	m_ConnectionFloodProtection.Reset();

	secure_random_fill(m_aSecurityTokenSeed, sizeof(m_aSecurityTokenSeed));

	for(auto &Slot : m_aSlots)
		Slot.m_Connection.Init(m_Socket, true);

	return true;
}

int CNetServer::SetCallbacks(NETFUNC_NEWCLIENT pfnNewClient, NETFUNC_DELCLIENT pfnDelClient, void *pUser)
{
	m_pfnNewClient = pfnNewClient;
	m_pfnDelClient = pfnDelClient;
	m_pUser = pUser;
	return 0;
}

int CNetServer::SetCallbacks(NETFUNC_NEWCLIENT pfnNewClient, NETFUNC_NEWCLIENT_NOAUTH pfnNewClientNoAuth, NETFUNC_CLIENTREJOIN pfnClientRejoin, NETFUNC_DELCLIENT pfnDelClient, void *pUser)
{
	m_pfnNewClient = pfnNewClient;
	m_pfnNewClientNoAuth = pfnNewClientNoAuth;
	m_pfnClientRejoin = pfnClientRejoin;
	m_pfnDelClient = pfnDelClient;
	m_pUser = pUser;
	return 0;
}

int CNetServer::Close()
{
	if(!m_Socket)
		return 0;
	return net_udp_close(m_Socket);
}

int CNetServer::Drop(int ClientID, const char *pReason)
{
	if(ClientID < 0 || ClientID >= MaxClients() || m_aSlots[ClientID].m_Connection.State() == NET_CONNSTATE_OFFLINE)
		return -1;

	if(m_pfnDelClient)
		m_pfnDelClient(ClientID, pReason, m_pUser);

	m_aSlots[ClientID].m_Connection.Disconnect(pReason);
	return 0;
}

void CNetServer::MarkClientTrusted(int ClientID)
{
	if(ClientID < 0 || ClientID >= MaxClients() || m_aSlots[ClientID].m_Connection.State() != NET_CONNSTATE_ONLINE)
		return;

	m_ConnectionFloodProtection.OnClientEnteredGame(*m_aSlots[ClientID].m_Connection.PeerAddress());
}

int CNetServer::Update()
{
	for(int i = 0; i < MaxClients(); i++)
	{
		m_aSlots[i].m_Connection.Update();
		if(m_aSlots[i].m_Connection.State() == NET_CONNSTATE_ERROR &&
			(!m_aSlots[i].m_Connection.m_TimeoutProtected ||
				!m_aSlots[i].m_Connection.m_TimeoutSituation))
		{
			Drop(i, m_aSlots[i].m_Connection.ErrorString());
		}
	}

	return 0;
}

SECURITY_TOKEN CNetServer::GetGlobalToken()
{
	static NETADDR NullAddr = {0};
	return GetToken(NullAddr);
}
SECURITY_TOKEN CNetServer::GetToken(const NETADDR &Addr)
{
	// Memoized: the token seed is fixed for the lifetime of the server, so the
	// token is a pure function of the address. The plain SHA256-per-call cost
	// is paid once per distinct address instead of on every packet.
	for(int i = 0; i < 8; ++i)
	{
		if(m_aTokenCache[i].m_Token != 0 && mem_comp(m_aTokenCache[i].m_Addr, &Addr, 20) == 0)
			return m_aTokenCache[i].m_Token;
	}

	SHA256_CTX Sha256;
	sha256_init(&Sha256);
	sha256_update(&Sha256, (unsigned char *)m_aSecurityTokenSeed, sizeof(m_aSecurityTokenSeed));
	sha256_update(&Sha256, (unsigned char *)&Addr, 20); // omit port, bad idea!

	SECURITY_TOKEN SecurityToken = ToSecurityToken(sha256_finish(&Sha256).data);

	if(SecurityToken == NET_SECURITY_TOKEN_UNKNOWN ||
		SecurityToken == NET_SECURITY_TOKEN_UNSUPPORTED)
		SecurityToken = 1;

	// Insert into the cache: use the first invalid slot, else round-robin overwrite.
	{
		bool done = false;
		for(int i = 0; i < 8; ++i)
		{
			if(m_aTokenCache[i].m_Token == 0)
			{
				mem_copy(m_aTokenCache[i].m_Addr, &Addr, 20);
				m_aTokenCache[i].m_Token = SecurityToken;
				done = true;
				break;
			}
		}
		if(!done)
		{
			m_TokenCacheCursor = (m_TokenCacheCursor + 1) & 7;
			mem_copy(m_aTokenCache[m_TokenCacheCursor].m_Addr, &Addr, 20);
			m_aTokenCache[m_TokenCacheCursor].m_Token = SecurityToken;
		}
	}
	return SecurityToken;
}

void CNetServer::SendControl(NETADDR &Addr, int ControlMsg, const void *pExtra, int ExtraSize, SECURITY_TOKEN SecurityToken)
{
	CNetBase::SendControlMsg(m_Socket, &Addr, 0, ControlMsg, pExtra, ExtraSize, SecurityToken);
}

int CNetServer::NumClientsWithAddr(NETADDR Addr)
{
	Addr = NormalizeClientAddress(Addr);
	int FoundAddr = 0;
	for(int i = 0; i < MaxClients(); ++i)
	{
		if(m_aSlots[i].m_Connection.State() == NET_CONNSTATE_OFFLINE ||
			(m_aSlots[i].m_Connection.State() == NET_CONNSTATE_ERROR &&
				(!m_aSlots[i].m_Connection.m_TimeoutProtected ||
					!m_aSlots[i].m_Connection.m_TimeoutSituation)))
			continue;

		const NETADDR Peer = NormalizeClientAddress(*m_aSlots[i].m_Connection.PeerAddress());
		if(!net_addr_comp_noport(&Addr, &Peer))
			FoundAddr++;
	}

	return FoundAddr;
}

bool CNetServer::HasTimedOutClientWithAddr(NETADDR Addr) const
{
	Addr = NormalizeClientAddress(Addr);
	for(int i = 0; i < MaxClients(); ++i)
	{
		const auto &Connection = m_aSlots[i].m_Connection;
		if(Connection.State() != NET_CONNSTATE_ERROR || !Connection.m_TimeoutProtected || !Connection.m_TimeoutSituation)
			continue;

		const NETADDR Peer = NormalizeClientAddress(*Connection.PeerAddress());
		if(!net_addr_comp_noport(&Addr, &Peer))
			return true;
	}
	return false;
}

bool CNetServer::Connlimit(NETADDR Addr)
{
	Addr = NormalizeClientAddress(Addr);
	int Limit = g_Config.m_SvConnlimit;
	int Window = g_Config.m_SvConnlimitTime;
	// sv_connlimit 0 = no limit; a profile only tightens a limit that is on
	if(g_Config.m_SvJoinSpamProtection == 1)
	{
		// keep the regular per-ip limits, they are enough to stop a single host without hitting players that reconnect
		Limit = Limit > 0 ? minimum(Limit, 8) : 0;
		Window = Limit > 0 ? maximum(Window, 20) : Window;
	}
	else if(g_Config.m_SvJoinSpamProtection >= 2)
	{
		Limit = Limit > 0 ? minimum(Limit, 5) : 0;
		Window = Limit > 0 ? maximum(Window, 30) : Window;
	}

	const int64_t Now = time_get();
	int Oldest = 0;
	for(int i = 0; i < NET_CONNLIMIT_IPS; ++i)
	{
		const NETADDR EntryAddr = NormalizeClientAddress(m_aSpamConns[i].m_Addr);
		if(!net_addr_comp_noport(&EntryAddr, &Addr))
		{
			if(m_aSpamConns[i].m_Time > Now - time_freq() * Window)
			{
				if(Limit > 0 && m_aSpamConns[i].m_Conns >= Limit)
					return true;
			}
			else
			{
				m_aSpamConns[i].m_Time = Now;
				m_aSpamConns[i].m_Conns = 0;
			}
			m_aSpamConns[i].m_Conns++;
			return false;
		}

		if(m_aSpamConns[i].m_Time < m_aSpamConns[Oldest].m_Time)
			Oldest = i;
	}

	m_aSpamConns[Oldest].m_Addr = Addr;
	m_aSpamConns[Oldest].m_Time = Now;
	m_aSpamConns[Oldest].m_Conns = 1;
	return false;
}

int CNetServer::TryAcceptClient(NETADDR &Addr, SECURITY_TOKEN SecurityToken, bool VanillaAuth, SECURITY_TOKEN Token, bool FloodCheckPassed)
{
	if(Connlimit(Addr))
	{
		const char aReason[] = "Too many connections in a short time";
		CNetBase::SendControlMsg(m_Socket, &Addr, 0, NET_CTRLMSG_CLOSE, aReason, sizeof(aReason), SecurityToken);
		return -1;
	}

	const int TimedOutClientAllowance = HasTimedOutClientWithAddr(Addr) ? 1 : 0;
	if(NumClientsWithAddr(Addr) + 1 > m_MaxClientsPerIP + TimedOutClientAllowance)
	{
		char aReason[128];
		str_format(aReason, sizeof(aReason), "Only %d players with the same IP are allowed", m_MaxClientsPerIP);
		CNetBase::SendControlMsg(m_Socket, &Addr, 0, NET_CTRLMSG_CLOSE, aReason, str_length(aReason) + 1, SecurityToken);
		return -1;
	}

	int Slot = -1;
	for(int i = 0; i < MaxClients(); ++i)
	{
		if(m_aSlots[i].m_Connection.State() == NET_CONNSTATE_OFFLINE)
		{
			Slot = i;
			break;
		}
	}
	if(Slot < 0)
	{
		const char aReason[] = "This server is full";
		CNetBase::SendControlMsg(m_Socket, &Addr, 0, NET_CTRLMSG_CLOSE, aReason, sizeof(aReason), SecurityToken);
		return -1;
	}

	if(!VanillaAuth && !FloodCheckPassed)
	{
		const auto FloodDecision = m_ConnectionFloodProtection.OnConnectionAttempt(Addr, NumOccupiedClientSlots(), MaxClients());
		if(FloodDecision != CConnectionFloodProtection::DECISION_ALLOW)
		{
			const char *pReason = FloodDecision == CConnectionFloodProtection::DECISION_DROP_SUBNET ?
				"Connection flood detected from your network" : "Server is temporarily busy, try again in a moment";
			CNetBase::SendControlMsg(m_Socket, &Addr, 0, NET_CTRLMSG_CLOSE, pReason, str_length(pReason) + 1, SecurityToken);
			return -1;
		}
	}

	if((VanillaAuth && !m_pfnNewClientNoAuth) || (!VanillaAuth && !m_pfnNewClient))
		return -1;

	m_aSlots[Slot].m_Connection.DirectInit(Addr, SecurityToken, Token);
	if(VanillaAuth)
	{
		m_aSlots[Slot].m_Connection.SetUnknownSeq();
		m_aSlots[Slot].m_Connection.SetSequence(6);
	}

	if(g_Config.m_Debug)
	{
		char aAddrStr[NETADDR_MAXSTRSIZE];
		net_addr_str(&Addr, aAddrStr, sizeof(aAddrStr), true);
		dbg_msg("security", "client accepted %s", aAddrStr);
	}

	if(VanillaAuth)
		m_pfnNewClientNoAuth(Slot, m_pUser);
	else
		m_pfnNewClient(Slot, m_pUser);
	return Slot;
}

int CNetServer::NumOccupiedClientSlots() const
{
	int Occupied = 0;
	for(int i = 0; i < MaxClients(); ++i)
	{
		if(m_aSlots[i].m_Connection.State() != NET_CONNSTATE_OFFLINE)
			Occupied++;
	}
	return Occupied;
}

void CNetServer::SendMsgs(NETADDR &Addr, const CPacker **ppMsgs, int Num)
{
	CNetPacketConstruct Construct;
	mem_zero(&Construct, sizeof(Construct));
	unsigned char *pChunkData = &Construct.m_aChunkData[Construct.m_DataSize];

	for(int i = 0; i < Num; i++)
	{
		const CPacker *pMsg = ppMsgs[i];
		CNetChunkHeader Header;
		Header.m_Flags = NET_CHUNKFLAG_VITAL;
		Header.m_Size = pMsg->Size();
		Header.m_Sequence = i + 1;
		pChunkData = Header.Pack(pChunkData);
		mem_copy(pChunkData, pMsg->Data(), pMsg->Size());
		pChunkData += pMsg->Size();
		Construct.m_NumChunks++;
	}

	Construct.m_DataSize = (int)(pChunkData - Construct.m_aChunkData);
	CNetBase::SendPacket(m_Socket, &Addr, &Construct, NET_SECURITY_TOKEN_UNSUPPORTED);
}

// connection-less msg packet without token-support
void CNetServer::OnPreConnMsg(NETADDR &Addr, CNetPacketConstruct &Packet)
{
	if(Packet.m_DataSize <= 0)
		return;

	const bool IsCtrl = Packet.m_Flags & NET_PACKETFLAG_CONTROL;
	const int CtrlMsg = Packet.m_aChunkData[0];

	if(IsCtrl && CtrlMsg == NET_CTRLMSG_CONNECT)
	{
		if(Packet.m_DataSize != 1 && Packet.m_DataSize != 1 + (int)sizeof(SECURITY_TOKEN_MAGIC) &&
			Packet.m_DataSize != 1 + (int)sizeof(SECURITY_TOKEN_MAGIC) + (int)sizeof(SECURITY_TOKEN))
			return;
		if(g_Config.m_SvVanillaAntiSpoof && g_Config.m_Password[0] == '\0')
		{
			if(m_ConnectionFloodProtection.OnConnectionAttempt(Addr, NumOccupiedClientSlots(), MaxClients()) != CConnectionFloodProtection::DECISION_ALLOW)
				return;

			bool Flooding = false;

			if(g_Config.m_SvVanConnPerSecond)
			{
				// detect flooding
				Flooding = m_VConnNum > g_Config.m_SvVanConnPerSecond;
				const int64_t Now = time_get();

				if(Now <= m_VConnFirst + time_freq())
				{
					m_VConnNum++;
				}
				else
				{
					m_VConnNum = 1;
					m_VConnFirst = Now;
				}
			}

			if(g_Config.m_Debug && Flooding)
			{
				dbg_msg("security", "vanilla connection flooding detected");
			}

			// simulate accept
			SendControl(Addr, NET_CTRLMSG_CONNECTACCEPT, NULL, 0, NET_SECURITY_TOKEN_UNSUPPORTED);

			// Begin vanilla compatible token handshake
			// The idea is to pack a security token in the gametick
			// parameter of NETMSG_SNAPEMPTY. The Client then will
			// return the token/gametick in NETMSG_INPUT, allowing
			// us to validate the token.
			// https://github.com/eeeee/ddnet/commit/b8e40a244af4e242dc568aa34854c5754c75a39a

			// Before we can send NETMSG_SNAPEMPTY, the client needs
			// to load a map, otherwise it might crash. The map
			// should be as small as is possible and directly available
			// to the client. Therefore a dummy map is sent in the same
			// packet. To reduce the traffic we'll fallback to a default
			// map if there are too many connection attempts at once.

			// send mapchange + map data + con_ready + 3 x empty snap (with token)
			CPacker MapChangeMsg;
			MapChangeMsg.Reset();
			MapChangeMsg.AddInt((NETMSG_MAP_CHANGE << 1) | 1);
			if(Flooding)
			{
				// Fallback to dm1
				MapChangeMsg.AddString("dm1", 0);
				MapChangeMsg.AddInt(0xf2159e6e);
				MapChangeMsg.AddInt(5805);
			}
			else
			{
				// dummy map
				MapChangeMsg.AddString("dummy", 0);
				MapChangeMsg.AddInt(g_DummyMapCrc);
				MapChangeMsg.AddInt(sizeof(g_aDummyMapData));
			}

			CPacker MapDataMsg;
			MapDataMsg.Reset();
			MapDataMsg.AddInt((NETMSG_MAP_DATA << 1) | 1);
			if(Flooding)
			{
				// send empty map data to keep 0.6.4 support
				MapDataMsg.AddInt(1); // last chunk
				MapDataMsg.AddInt(0); // crc
				MapDataMsg.AddInt(0); // chunk index
				MapDataMsg.AddInt(0); // map size
				MapDataMsg.AddRaw(NULL, 0); // map data
			}
			else
			{
				// send dummy map data
				MapDataMsg.AddInt(1); // last chunk
				MapDataMsg.AddInt(g_DummyMapCrc); // crc
				MapDataMsg.AddInt(0); // chunk index
				MapDataMsg.AddInt(sizeof(g_aDummyMapData)); // map size
				MapDataMsg.AddRaw(g_aDummyMapData, sizeof(g_aDummyMapData)); // map data
			}

			CPacker ConReadyMsg;
			ConReadyMsg.Reset();
			ConReadyMsg.AddInt((NETMSG_CON_READY << 1) | 1);

			CPacker SnapEmptyMsg;
			SnapEmptyMsg.Reset();
			SnapEmptyMsg.AddInt((NETMSG_SNAPEMPTY << 1) | 1);
			SECURITY_TOKEN SecurityToken = GetVanillaToken(Addr);
			SnapEmptyMsg.AddInt(SecurityToken);
			SnapEmptyMsg.AddInt(SecurityToken + 1);

			// send all chunks/msgs in one packet
			const CPacker *apMsgs[] = {&MapChangeMsg, &MapDataMsg, &ConReadyMsg,
				&SnapEmptyMsg, &SnapEmptyMsg, &SnapEmptyMsg};
			SendMsgs(Addr, apMsgs, std::size(apMsgs));
		}
		else
		{
			// accept client directly
			SendControl(Addr, NET_CTRLMSG_CONNECTACCEPT, NULL, 0, NET_SECURITY_TOKEN_UNSUPPORTED);

			// The flood limiter was already checked above for this vanilla
			// pre-connect message, so pass FloodCheckPassed to avoid charging
			// the same connection attempt twice and starving legitimate joins.
			TryAcceptClient(Addr, NET_SECURITY_TOKEN_UNSUPPORTED, false, 0, true);
		}
	}
	else if(!IsCtrl && g_Config.m_SvVanillaAntiSpoof && g_Config.m_Password[0] == '\0')
	{
		if(Packet.m_NumChunks <= 0 || Packet.m_DataSize < 2)
			return;

		CNetChunkHeader Header;
		unsigned char *pData = Packet.m_aChunkData;
		const int HeaderSize = ((pData[0] >> 6) & NET_CHUNKFLAG_VITAL) ? 3 : 2;
		if(Packet.m_DataSize < HeaderSize)
			return;
		pData = Header.Unpack(pData);
		if(Header.m_Size <= 0 || Header.m_Size > Packet.m_DataSize - HeaderSize)
			return;

		CUnpacker Unpacker;
		Unpacker.Reset(pData, Header.m_Size);
		const int PackedMessage = Unpacker.GetInt();
		if(Unpacker.Error())
			return;
		const int Msg = PackedMessage >> 1;

		if(Msg == NETMSG_INPUT)
		{
			const SECURITY_TOKEN SecurityToken = Unpacker.GetInt();
			if(!Unpacker.Error() && SecurityToken == GetVanillaToken(Addr))
			{
				if(g_Config.m_Debug)
					dbg_msg("security", "new client (vanilla handshake)");
				// try to accept client skipping auth state
				TryAcceptClient(Addr, NET_SECURITY_TOKEN_UNSUPPORTED, true);
			}
			else if(g_Config.m_Debug)
				dbg_msg("security", "invalid token (vanilla handshake)");
		}
		else
		{
			if(g_Config.m_Debug)
			{
				dbg_msg("security", "invalid preconn msg %d", Msg);
			}
		}
	}
}

void CNetServer::OnConnCtrlMsg(NETADDR &Addr, int ClientID, int ControlMsg, const CNetPacketConstruct &Packet)
{
	if(ControlMsg == NET_CTRLMSG_CONNECT)
	{
		// got connection attempt inside of valid session
		// the client probably wants to reconnect
		bool SupportsToken = Packet.m_DataSize >=
					     (int)(1 + sizeof(SECURITY_TOKEN_MAGIC) + sizeof(SECURITY_TOKEN)) &&
				     !mem_comp(&Packet.m_aChunkData[1], SECURITY_TOKEN_MAGIC, sizeof(SECURITY_TOKEN_MAGIC));

		if(SupportsToken)
		{
			// response connection request with token
			SECURITY_TOKEN Token = GetToken(Addr);
			SendControl(Addr, NET_CTRLMSG_CONNECTACCEPT, SECURITY_TOKEN_MAGIC, sizeof(SECURITY_TOKEN_MAGIC), Token);
		}

		if(g_Config.m_Debug)
			dbg_msg("security", "client %d wants to reconnect", ClientID);
	}
	else if(ControlMsg == NET_CTRLMSG_ACCEPT && Packet.m_DataSize == 1 + sizeof(SECURITY_TOKEN))
	{
		SECURITY_TOKEN Token = ToSecurityToken(&Packet.m_aChunkData[1]);
		if(Token == GetToken(Addr))
		{
			// correct token
			// try to accept client
			if(g_Config.m_Debug)
				dbg_msg("security", "client %d reconnect", ClientID);

			// reset netconn and process rejoin
			m_aSlots[ClientID].m_Connection.Reset(true);
			m_pfnClientRejoin(ClientID, m_pUser);
		}
	}
}

void CNetServer::OnTokenCtrlMsg(NETADDR &Addr, int ControlMsg, const CNetPacketConstruct &Packet)
{
	if(ClientExists(Addr))
		return; // silently ignore

	if(Addr.type == NETTYPE_WEBSOCKET_IPV4)
	{
		// websocket client doesn't send token
		// direct accept
		SendControl(Addr, NET_CTRLMSG_CONNECTACCEPT, SECURITY_TOKEN_MAGIC, sizeof(SECURITY_TOKEN_MAGIC), NET_SECURITY_TOKEN_UNSUPPORTED);
		TryAcceptClient(Addr, NET_SECURITY_TOKEN_UNSUPPORTED);
	}
	else if(ControlMsg == NET_CTRLMSG_CONNECT)
	{
		// response connection request with token
		SECURITY_TOKEN Token = GetToken(Addr);
		SendControl(Addr, NET_CTRLMSG_CONNECTACCEPT, SECURITY_TOKEN_MAGIC, sizeof(SECURITY_TOKEN_MAGIC), Token);
	}
	else if(ControlMsg == NET_CTRLMSG_ACCEPT)
	{
		SECURITY_TOKEN Token = ToSecurityToken(&Packet.m_aChunkData[1]);
		if(Token == GetToken(Addr))
		{
			// correct token
			// try to accept client
			if(g_Config.m_Debug)
				dbg_msg("security", "new client (ddnet token)");
			TryAcceptClient(Addr, Token);
		}
		else
		{
			// invalid token
			if(g_Config.m_Debug)
				dbg_msg("security", "invalid token");
		}
	}
}

int CNetServer::GetClientSlot(const NETADDR &Addr)
{
	// Memoized lookup: verify the cached entry (state + full address) before
	// trusting it, so a stale entry can never pin a wrong slot.
	for(int i = 0; i < 6; ++i)
	{
		if(m_aSlotCache[i].m_Slot < 0)
			continue;
		const auto &Connection = m_aSlots[m_aSlotCache[i].m_Slot].m_Connection;
		const auto State = Connection.State();
		if(State == NET_CONNSTATE_OFFLINE || State == NET_CONNSTATE_ERROR)
			continue; // stale: slot is gone, fall through to the full scan
		if(net_addr_comp(Connection.PeerAddress(), &Addr) == 0)
			return m_aSlotCache[i].m_Slot;
	}

	int Slot = -1;

	for(int i = 0; i < MaxClients(); i++)
	{
		if(m_aSlots[i].m_Connection.State() != NET_CONNSTATE_OFFLINE &&
			m_aSlots[i].m_Connection.State() != NET_CONNSTATE_ERROR &&
			net_addr_comp(m_aSlots[i].m_Connection.PeerAddress(), &Addr) == 0)

		{
			Slot = i;
		}
	}

	// cache the result (including "not found" is intentionally NOT stored:
	// the address space is large and most lookups miss)
	if(Slot != -1)
	{
		// use the first empty slot, else round-robin overwrite
		bool done = false;
		for(int i = 0; i < 6; ++i)
		{
			if(m_aSlotCache[i].m_Slot < 0)
			{
				m_aSlotCache[i].m_Slot = Slot;
				done = true;
				break;
			}
		}
		if(!done)
		{
			m_SlotCacheCursor = (m_SlotCacheCursor + 1) % 6;
			m_aSlotCache[m_SlotCacheCursor].m_Slot = Slot;
		}
	}
	return Slot;
}

static bool IsDDNetControlMsg(const CNetPacketConstruct *pPacket)
{
	if(!(pPacket->m_Flags & NET_PACKETFLAG_CONTROL) || pPacket->m_DataSize < 1)
	{
		return false;
	}
	if(pPacket->m_aChunkData[0] == NET_CTRLMSG_CONNECT && pPacket->m_DataSize >= (int)(1 + sizeof(SECURITY_TOKEN_MAGIC) + sizeof(SECURITY_TOKEN)) && mem_comp(&pPacket->m_aChunkData[1], SECURITY_TOKEN_MAGIC, sizeof(SECURITY_TOKEN_MAGIC)) == 0)
	{
		// DDNet CONNECT
		return true;
	}
	if(pPacket->m_aChunkData[0] == NET_CTRLMSG_ACCEPT && pPacket->m_DataSize >= 1 + (int)sizeof(SECURITY_TOKEN))
	{
		// DDNet ACCEPT
		return true;
	}
	return false;
}

int CNetServer::Recv(CNetChunk *pChunk, SECURITY_TOKEN *pResponseToken)
{
	constexpr int MAX_PACKETS_PER_CALL = 256;
	int PacketsProcessed = 0;
	while(PacketsProcessed < MAX_PACKETS_PER_CALL)
	{
		NETADDR Addr;

		// check for a chunk
		if(m_RecvUnpacker.FetchChunk(pChunk))
			return 1;

		// TODO: empty the recvinfo
		unsigned char *pData;
		int Bytes = net_udp_recv(m_Socket, &Addr, &pData);

		if(Bytes <= 0)
			break;
		++PacketsProcessed;

		// check if we just should drop the packet
		char aBuf[128];
		if(NetBan() && NetBan()->IsBanned(&Addr, aBuf, sizeof(aBuf)))
		{
			// banned, reply with a message
			CNetBase::SendControlMsg(m_Socket, &Addr, 0, NET_CTRLMSG_CLOSE, aBuf, str_length(aBuf) + 1, NET_SECURITY_TOKEN_UNSUPPORTED);
			continue;
		}

		SECURITY_TOKEN Token;
		*pResponseToken = NET_SECURITY_TOKEN_UNKNOWN;
		if(CNetBase::UnpackPacket(pData, Bytes, &m_RecvUnpacker.m_Data, &Token, pResponseToken) == 0)
		{
			if(m_RecvUnpacker.m_Data.m_Flags & NET_PACKETFLAG_CONNLESS)
			{
				pChunk->m_Flags = NETSENDFLAG_CONNLESS;
				pChunk->m_ClientID = -1;
				pChunk->m_Address = Addr;
				pChunk->m_DataSize = m_RecvUnpacker.m_Data.m_DataSize;
				pChunk->m_pData = m_RecvUnpacker.m_Data.m_aChunkData;
				if(m_RecvUnpacker.m_Data.m_Flags & NET_PACKETFLAG_EXTENDED)
				{
					pChunk->m_Flags |= NETSENDFLAG_EXTENDED;
					mem_copy(pChunk->m_aExtraData, m_RecvUnpacker.m_Data.m_aExtraData, sizeof(pChunk->m_aExtraData));
				}
				return 1;
			}
			else
			{
				// normal packet, find matching slot
				int Slot = GetClientSlot(Addr);
				if(Slot != -1)
				{
					// found

					// control
					if(m_RecvUnpacker.m_Data.m_Flags & NET_PACKETFLAG_CONTROL)
						OnConnCtrlMsg(Addr, Slot, m_RecvUnpacker.m_Data.m_aChunkData[0], m_RecvUnpacker.m_Data);

					if(m_aSlots[Slot].m_Connection.Feed(&m_RecvUnpacker.m_Data, &Addr, Token))
					{
						if(!(m_RecvUnpacker.m_Data.m_Flags & NET_PACKETFLAG_CONTROL) && m_RecvUnpacker.m_Data.m_NumChunks > 0)
							m_RecvUnpacker.Start(&Addr, &m_aSlots[Slot].m_Connection, Slot);
					}
				}
				else
				{
					// not found, client that wants to connect
					if(IsDDNetControlMsg(&m_RecvUnpacker.m_Data))
					{
						// got ddnet control msg
						OnTokenCtrlMsg(Addr, m_RecvUnpacker.m_Data.m_aChunkData[0], m_RecvUnpacker.m_Data);
					}
					else
					{
						// got connection-less ctrl or sys msg
						OnPreConnMsg(Addr, m_RecvUnpacker.m_Data);
					}
				}
			}
		}
	}
	return 0;
}

int CNetServer::Send(CNetChunk *pChunk)
{
	if(!pChunk || pChunk->m_DataSize < 0 ||
		((pChunk->m_Flags & NETSENDFLAG_CONNLESS) ? pChunk->m_DataSize >= NET_MAX_PAYLOAD : pChunk->m_DataSize > NET_MAX_CHUNK_SIZE) ||
		(pChunk->m_DataSize > 0 && !pChunk->m_pData))
		return -1;

	if(pChunk->m_Flags & NETSENDFLAG_CONNLESS)
	{
		// send connectionless packet
		CNetBase::SendPacketConnless(m_Socket, &pChunk->m_Address, pChunk->m_pData, pChunk->m_DataSize,
			pChunk->m_Flags & NETSENDFLAG_EXTENDED, pChunk->m_aExtraData);
	}
	else
	{
		int Flags = 0;
		dbg_assert(pChunk->m_ClientID >= 0, "erroneous client id");
		dbg_assert(pChunk->m_ClientID < MaxClients(), "erroneous client id");

		if(pChunk->m_Flags & NETSENDFLAG_VITAL)
			Flags = NET_CHUNKFLAG_VITAL;

		if(m_aSlots[pChunk->m_ClientID].m_Connection.QueueChunk(Flags, pChunk->m_DataSize, pChunk->m_pData) == 0)
		{
			if(pChunk->m_Flags & NETSENDFLAG_FLUSH)
				m_aSlots[pChunk->m_ClientID].m_Connection.Flush();
		}
		else
		{
			//Drop(pChunk->m_ClientID, "Error sending data");
			return -1;
		}
	}
	return 0;
}

void CNetServer::SetMaxClientsPerIP(int Max)
{
	// clamp
	if(Max < 1)
		Max = 1;
	else if(Max > NET_MAX_CLIENTS)
		Max = NET_MAX_CLIENTS;

	m_MaxClientsPerIP = Max;
}

bool CNetServer::SetTimedOut(int ClientID, int OrigID)
{
	if(m_aSlots[ClientID].m_Connection.State() != NET_CONNSTATE_ERROR)
		return false;

	m_aSlots[ClientID].m_Connection.SetTimedOut(ClientAddr(OrigID), m_aSlots[OrigID].m_Connection.SeqSequence(), m_aSlots[OrigID].m_Connection.AckSequence(), m_aSlots[OrigID].m_Connection.SecurityToken(), m_aSlots[OrigID].m_Connection.ResendBuffer());
	m_aSlots[OrigID].m_Connection.Reset();
	return true;
}

void CNetServer::SetTimeoutProtected(int ClientID)
{
	m_aSlots[ClientID].m_Connection.m_TimeoutProtected = true;
}

int CNetServer::ResetErrorString(int ClientID)
{
	m_aSlots[ClientID].m_Connection.ResetErrorString();
	return 0;
}

const char *CNetServer::ErrorString(int ClientID)
{
	return m_aSlots[ClientID].m_Connection.ErrorString();
}
