#include "world_resources.h"
#include "core/tools/path_finder.h"

CWorldResources::CWorldResources() = default;
CWorldResources::~CWorldResources() = default;

bool CWorldResources::Prepare(IKernel* pKernel, int WorldID)
{
	if(!m_Collision.Init(pKernel, WorldID))
		return false;
	m_pPathFinder = std::make_unique<CPathFinder>(&m_Collision);
	return true;
}
