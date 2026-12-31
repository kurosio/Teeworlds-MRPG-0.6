/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "map.h"

#include <base/log.h>
#include <climits>
#include <cstddef>

#include <engine/storage.h>

#include <game/mapitems.h>

CMap::CMap() = default;

int CMap::GetDataSize(int Index) const
{
	return m_DataFile.GetDataSize(Index);
}

void *CMap::GetData(int Index)
{
	return m_DataFile.GetData(Index);
}

void *CMap::GetDataSwapped(int Index)
{
	return m_DataFile.GetDataSwapped(Index);
}

const char *CMap::GetDataString(int Index)
{
	return m_DataFile.GetDataString(Index);
}

void CMap::UnloadData(int Index)
{
	m_DataFile.UnloadData(Index);
}

int CMap::NumData() const
{
	return m_DataFile.NumData();
}

int CMap::GetItemSize(int Index)
{
	return m_DataFile.GetItemSize(Index);
}

void *CMap::GetItem(int Index, int *pType, int *pID)
{
	return m_DataFile.GetItem(Index, pType, pID);
}

void CMap::GetType(int Type, int *pStart, int *pNum)
{
	m_DataFile.GetType(Type, pStart, pNum);
}

int CMap::FindItemIndex(int Type, int ID)
{
	return m_DataFile.FindItemIndex(Type, ID);
}

void *CMap::FindItem(int Type, int ID)
{
	return m_DataFile.FindItem(Type, ID);
}

int CMap::NumItems() const
{
	return m_DataFile.NumItems();
}

bool CMap::Load(const char *pMapName)
{
	IStorageEngine *pStorage = Kernel()->RequestInterface<IStorageEngine>();
	if(!pStorage)
		return false;

	// Ensure current datafile is not left in an inconsistent state if loading fails,
	// by loading the new datafile separately first.
	CDataFileReader NewDataFile;
	if(!NewDataFile.Open(pStorage, pMapName, IStorageEngine::TYPE_ALL))
		return false;

	// Check version
	const CMapItemVersion *pItem = (CMapItemVersion *)NewDataFile.FindItem(MAPITEMTYPE_VERSION, 0);
	if(pItem == nullptr || pItem->m_Version != CMapItemVersion::CURRENT_VERSION)
	{
		log_error("map/load", "Error: map version not supported.");
		NewDataFile.Close();
		return false;
	}

	// Replace compressed tile layers with uncompressed ones
	int GroupsStart, GroupsNum, LayersStart, LayersNum;
	NewDataFile.GetType(MAPITEMTYPE_GROUP, &GroupsStart, &GroupsNum);
	NewDataFile.GetType(MAPITEMTYPE_LAYER, &LayersStart, &LayersNum);
	for(int g = 0; g < GroupsNum; g++)
	{
		const int GroupSize = NewDataFile.GetItemSize(GroupsStart + g);
		if(GroupSize < (int)sizeof(CMapItemGroup_v1))
			return false;
		const CMapItemGroup *pGroup = static_cast<CMapItemGroup *>(NewDataFile.GetItem(GroupsStart + g));
		if(!pGroup || pGroup->m_StartLayer < 0 || pGroup->m_NumLayers < 0 ||
			pGroup->m_StartLayer > LayersNum - pGroup->m_NumLayers ||
			(pGroup->m_Version >= 2 && GroupSize < (int)sizeof(CMapItemGroup_v1) + 5 * (int)sizeof(int)))
			return false;
		for(int l = 0; l < pGroup->m_NumLayers; l++)
		{
			const int Index = LayersStart + pGroup->m_StartLayer + l;
			const int LayerSize = NewDataFile.GetItemSize(Index);
			if(LayerSize < (int)sizeof(CMapItemLayer))
				return false;
			CMapItemLayer *pLayer = static_cast<CMapItemLayer *>(NewDataFile.GetItem(Index));
			if(!pLayer)
				return false;
			if(pLayer->m_Type == LAYERTYPE_TILES)
			{
				CMapItemLayerTilemap *pTilemap = reinterpret_cast<CMapItemLayerTilemap *>(pLayer);
				if(LayerSize < (int)offsetof(CMapItemLayerTilemap, m_aName) ||
					pTilemap->m_Width <= 0 || pTilemap->m_Height <= 0 ||
					pTilemap->m_Width > INT_MAX / (int)sizeof(CTile) / pTilemap->m_Height ||
					pTilemap->m_Data < 0 || pTilemap->m_Data >= NewDataFile.NumData())
					return false;
				const int DataSize = NewDataFile.GetDataSize(pTilemap->m_Data);
				const auto *pSource = static_cast<const CTile *>(NewDataFile.GetData(pTilemap->m_Data));
				if(!pSource || DataSize < (int)sizeof(CTile))
					return false;
				const size_t TilemapSize = (size_t)pTilemap->m_Width * pTilemap->m_Height * sizeof(CTile);
				if(pTilemap->m_Version >= CMapItemLayerTilemap::TILE_SKIP_MIN_VERSION)
				{
					CTile *pTiles = static_cast<CTile *>(calloc(1, TilemapSize));
					if(!pTiles)
						return false;
					ExtractTiles(pTiles, TilemapSize / sizeof(CTile), pSource, DataSize / sizeof(CTile));
					NewDataFile.ReplaceData(pTilemap->m_Data, reinterpret_cast<char *>(pTiles), TilemapSize);
				}
				else if((size_t)DataSize < TilemapSize)
					return false;
			}
		}
	}

	// Replace existing datafile with new datafile
	m_DataFile.Close();
	m_DataFile = std::move(NewDataFile);
	return true;
}

void CMap::Unload()
{
	m_DataFile.Close();
}

bool CMap::IsLoaded() const
{
	return m_DataFile.IsOpen();
}

IOHANDLE CMap::File() const
{
	return m_DataFile.File();
}

SHA256_DIGEST CMap::Sha256() const
{
	return m_DataFile.Sha256();
}

unsigned CMap::Crc() const
{
	return m_DataFile.Crc();
}

int CMap::MapSize() const
{
	return m_DataFile.MapSize();
}

void CMap::ExtractTiles(CTile *pDest, size_t DestSize, const CTile *pSrc, size_t SrcSize)
{
	size_t DestIndex = 0;
	size_t SrcIndex = 0;
	while(DestIndex < DestSize && SrcIndex < SrcSize)
	{
		for(unsigned Counter = 0; Counter <= pSrc[SrcIndex].m_Skip && DestIndex < DestSize; Counter++)
		{
			pDest[DestIndex] = pSrc[SrcIndex];
			pDest[DestIndex].m_Skip = 0;
			DestIndex++;
		}
		SrcIndex++;
	}
}

extern IEngineMap *CreateEngineMap() { return new CMap; }
