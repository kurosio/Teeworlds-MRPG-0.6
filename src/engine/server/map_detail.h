#ifndef ENGINE_SERVER_MAP_DETAIL_H
#define ENGINE_SERVER_MAP_DETAIL_H

#include <base/hash.h>
#include <cstdlib>
#include <memory>

class CWorld;
class IEngineMap;
class IStorageEngine;

class CMapDetail
{
	CWorld* m_pWorld;
	std::unique_ptr<IEngineMap> m_pMap;
	SHA256_DIGEST m_Sha256 {};
	unsigned m_Crc {};
	std::unique_ptr<unsigned char, decltype(&std::free)> m_pData{nullptr, &std::free};
	unsigned m_Size {};
	char m_aMapDownloadUrl[256] {};

public:
	explicit CMapDetail(CWorld* pWorld);
	~CMapDetail();
	bool Load(IStorageEngine* pStorage);
	void SetDownloadUrl(const char* pBaseUrl);
	void Unload();

	IEngineMap* GetMap() const { return m_pMap.get(); }
	unsigned GetCrc() const { return m_Crc; }
	const SHA256_DIGEST& GetSha256() const { return m_Sha256; }
	unsigned char* GetData() const { return m_pData.get(); }
	unsigned GetSize() const { return m_Size; }
	const char* GetMapDownloadUrl() const { return m_aMapDownloadUrl; }
};

#endif
