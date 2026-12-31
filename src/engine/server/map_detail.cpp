#include "map_detail.h"
#include "multi_worlds.h"

#include <engine/map.h>
#include <engine/shared/http.h>
#include <engine/storage.h>
#include <components/tunes/tune_zone_manager.h>

CMapDetail::CMapDetail(CWorld* pWorld) :
	m_pWorld(pWorld), m_pMap(CreateEngineMap())
{
}

CMapDetail::~CMapDetail()
{
	Unload();
}

bool CMapDetail::Load(IStorageEngine* pStorage)
{
	char aPath[IO_MAX_PATH_LENGTH];
	str_format(aPath, sizeof(aPath), "maps/%s", m_pWorld->GetPath());
	if(!m_pWorld->GetDetail()->HasFlag(WORLD_FLAG_NO_PREPARE_MAP))
	{
		if(auto Path = CTuneZoneManager::GetInstance().BakePreparedMap(aPath, pStorage))
			str_copy(aPath, Path->c_str());
	}

	if(!m_pMap->Load(aPath))
		return false;

	void* pData = nullptr;
	const bool Read = pStorage->ReadFile(aPath, IStorageEngine::TYPE_ALL, &pData, &m_Size);
	m_pData.reset(static_cast<unsigned char*>(pData));
	if(!Read || !m_pData || !m_Size)
		return false;
	m_Sha256 = m_pMap->Sha256();
	m_Crc = m_pMap->Crc();
	return sha256(m_pData.get(), m_Size) == m_Sha256;
}

void CMapDetail::SetDownloadUrl(const char* pBaseUrl)
{
	char aSha256[SHA256_MAXSTRSIZE];
	sha256_str(m_Sha256, aSha256, sizeof(aSha256));
	char aName[256], aEscaped[512];
	str_format(aName, sizeof(aName), "%s_%s.map", m_pWorld->GetName(), aSha256);
	EscapeUrl(aEscaped, aName);
	str_format(m_aMapDownloadUrl, sizeof(m_aMapDownloadUrl), "%s%s", pBaseUrl, aEscaped);
}

void CMapDetail::Unload()
{
	if(m_pMap->IsLoaded())
		m_pMap->Unload();
	m_pData.reset();
	m_Size = 0;
	m_Crc = 0;
	m_Sha256 = {};
	m_aMapDownloadUrl[0] = 0;
}
