// Tests for the network stability/robustness fixes in the engine:
//  - SetTimedOut must deliver the resend data to the new connection, including
//    the data pointer fix (regression test for the dangling source pointer).
//  - GetToken must stay deterministic and correct across cache eviction.
#include <gtest/gtest.h>

#include <base/big_int.h>
#include <base/system.h>
#include <engine/shared/network.h>

namespace
{

void FillAddr(NETADDR &Addr, unsigned char a, unsigned char b, unsigned char c, unsigned char d, unsigned short Port)
{
	mem_zero(&Addr, sizeof(Addr));
	Addr.type = NETTYPE_IPV4;
	Addr.ip[0] = a;
	Addr.ip[1] = b;
	Addr.ip[2] = c;
	Addr.ip[3] = d;
	Addr.port = Port;
}

void FillData(unsigned char *pData, int Size, unsigned char Value)
{
	for(int i = 0; i < Size; i++)
		pData[i] = Value;
}

} // namespace

// The timed-out client is re-initialized from the original connection and
// keeps its resend buffer. Regression: the copied chunk's m_pData must point
// into the DESTINATION buffer, not into the source slot's memory (which is
// reused by the next incarnation of that slot).
TEST(NetConnectionTest, SetTimedOutCopiesResendData)
{
	NETADDR SourceAddr = {0};
	FillAddr(SourceAddr, 192, 168, 0, 1, 12345);

	// build the source resend buffer with two chunks
	CStaticRingBuffer<CNetChunkResend, NET_CONN_BUFFERSIZE> SourceBuffer;

	const int DataSize = 300;
	CNetChunkResend *pA = SourceBuffer.Allocate(sizeof(CNetChunkResend) + DataSize);
	ASSERT_TRUE(pA);
	pA->m_Sequence = 7;
	pA->m_Flags = NET_CHUNKFLAG_VITAL;
	pA->m_DataSize = DataSize;
	pA->m_FirstSendTime = pA->m_LastSendTime = time_get();
	pA->m_pData = (unsigned char *)(pA + 1);
	FillData(pA->m_pData, DataSize, 0x11);

	const int BSize = 100;
	CNetChunkResend *pB = SourceBuffer.Allocate(sizeof(CNetChunkResend) + BSize);
	ASSERT_TRUE(pB);
	pB->m_Sequence = 8;
	pB->m_Flags = NET_CHUNKFLAG_VITAL;
	pB->m_DataSize = BSize;
	pB->m_FirstSendTime = pB->m_LastSendTime = time_get();
	pB->m_pData = (unsigned char *)(pB + 1);
	FillData(pB->m_pData, BSize, 0x22);

	// now "time out" the client: the dest connection must hold the same chunks
	CNetConnection Connection;
	Connection.SetTimedOut(&SourceAddr, 9, 7, 0, &SourceBuffer);

	EXPECT_EQ(Connection.State(), NET_CONNSTATE_ONLINE);
	EXPECT_EQ(*Connection.PeerAddress(), SourceAddr);
	EXPECT_EQ(Connection.SeqSequence(), 9);
	EXPECT_EQ(Connection.AckSequence(), 7);

	// iterate the destination resend buffer
	CStaticRingBuffer<CNetChunkResend, NET_CONN_BUFFERSIZE> *pDestBuffer = Connection.ResendBuffer();
	CNetChunkResend *pCur = pDestBuffer->First();
	ASSERT_TRUE(pCur != nullptr);
	EXPECT_EQ(pCur->m_Sequence, 7);
	EXPECT_EQ(pCur->m_DataSize, DataSize);
	for(int i = 0; i < DataSize; i++)
		EXPECT_EQ(pCur->m_pData[i], 0x11);

	pCur = pDestBuffer->Next(pCur);
	ASSERT_TRUE(pCur != nullptr);
	EXPECT_EQ(pCur->m_Sequence, 8);
	EXPECT_EQ(pCur->m_DataSize, BSize);
	for(int i = 0; i < BSize; i++)
		EXPECT_EQ(pCur->m_pData[i], 0x22);

	pCur = pDestBuffer->Next(pCur);
	EXPECT_EQ(pCur, nullptr); // nothing else

	// overwrite the source buffer (simulating the OrigID slot being reused by a
	// new client) and confirm the copied chunks in the dest still hold the data
	SourceBuffer.Init();
	CNetChunkResend *pJunk = SourceBuffer.Allocate(sizeof(CNetChunkResend) + DataSize);
	ASSERT_TRUE(pJunk);
	mem_zero((unsigned char *)(pJunk + 1), DataSize); // poison with zeros

	pCur = Connection.ResendBuffer()->First();
	ASSERT_TRUE(pCur != nullptr);
	EXPECT_EQ(pCur->m_Sequence, 7);
	for(int i = 0; i < DataSize; i++)
		EXPECT_EQ(pCur->m_pData[i], 0x11) << "copied chunk lost its data after source reuse (dangling pointer)";
}

TEST(NetConnectionTest, SetTimedOutWithEmptySourceBuffer)
{
	NETADDR Addr = {0};
	CStaticRingBuffer<CNetChunkResend, NET_CONN_BUFFERSIZE> SourceBuffer;

	CNetConnection Connection;
	EXPECT_NO_THROW(Connection.SetTimedOut(&Addr, 5, 4, 0, &SourceBuffer));
	EXPECT_EQ(Connection.State(), NET_CONNSTATE_ONLINE);
	EXPECT_EQ(Connection.ResendBuffer()->First(), nullptr);
}

// GetToken must be deterministic per address (the security token is a pure
// function of address + fixed seed), and the memoization cache must stay
// correct across eviction (more distinct addresses than cache slots).
TEST(NetServerCacheTest, GetTokenIsDeterministicAcrossCacheEviction)
{
	if(secure_random_init() != 0)
		GTEST_SKIP() << "could not initialize secure random";

	CNetServer NetServer;

	NETADDR BindAddr = {0};
	FillAddr(BindAddr, 127, 0, 0, 1, 0);
	if(!NetServer.Open(BindAddr, nullptr, 4, 1))
		GTEST_SKIP() << "could not open server socket";

	const int NumAddresses = 20; // more than the 8-entry token cache
	SECURITY_TOKEN Tokens[NumAddresses] = {0};
	NETADDR Addresses[NumAddresses];
	for(int i = 0; i < NumAddresses; i++)
	{
		FillAddr(Addresses[i], 10, 0, 0, (unsigned char)(i + 1), (unsigned short)(1024 + i));
		Tokens[i] = NetServer.GetToken(Addresses[i]);
	}

	// every address is stable across repeated lookups (cache-hit path)
	for(int i = 0; i < NumAddresses; i++)
		EXPECT_EQ(NetServer.GetToken(Addresses[i]), Tokens[i]);

	NetServer.Close();
}

// The token intentionally omits the port (security design), so two addresses
// with the same IP but different ports must yield the SAME token.
TEST(NetServerCacheTest, GetTokenIgnoresPort)
{
	if(secure_random_init() != 0)
		GTEST_SKIP() << "could not initialize secure random";

	CNetServer NetServer;

	NETADDR BindAddr = {0};
	FillAddr(BindAddr, 127, 0, 0, 1, 0);
	if(!NetServer.Open(BindAddr, nullptr, 4, 1))
		GTEST_SKIP() << "could not open server socket";

	NETADDR AddrA = {0}, AddrB = {0};
	FillAddr(AddrA, 172, 16, 0, 5, 12000);
	FillAddr(AddrB, 172, 16, 0, 5, 12001); // same IP, different port

	const SECURITY_TOKEN TokenA = NetServer.GetToken(AddrA);
	const SECURITY_TOKEN TokenB = NetServer.GetToken(AddrB);
	EXPECT_EQ(TokenA, TokenB);
	EXPECT_NE(TokenA, 0); // sanity: token is never 0 (UNKNOWN/UNSUPPORTED are replaced by 1)

	NetServer.Close();
}
