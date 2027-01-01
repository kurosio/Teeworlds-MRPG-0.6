/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "gamecontext.h"
#include <engine/shared/world_detail.h>
#include <stdexcept>

#include "world_resources.h"
#include "core/components/houses/house_data.h"
#include "core/components/houses/guild_house_data.h"
#include "core/components/worlds/world_manager.h"
#include "core/components/worlds/world_data.h"
#include "worldmodes/default.h"
#include "worldmodes/rhythm/rhythm.h"
#include "worldmodes/tutorial.h"
#include "worldmodes/dungeon/dungeon.h"
#include "worldmodes/trueorfalse/trueorfalse.h"
#include "core/command_processor.h"
#include "core/tools/path_finder.h"
#include "core/components/bots/bot_manager.h"
#include "core/components/eidolon/eidolon_manager.h"
#include "core/components/duties/duties_manager.h"
#include "core/scenarios/managers/scenario_group_manager.h"
#include "core/scenarios/managers/scenario_player_manager.h"
#include "core/scenarios/managers/scenario_world_manager.h"

CPathFinder* CGS::PathFinder() const
{
	return m_pResources ? m_pResources->m_pPathFinder.get() : nullptr;
}

CCollision* CGS::Collision()
{
	return m_pResources ? &m_pResources->m_Collision : &m_EmptyCollision;
}

namespace
{
	template<typename F>
	void ForWorldHouses(int WorldID, F Visit)
	{
		for(auto* pHouse : CHouse::Data())
			if(pHouse->GetWorldID() == WorldID)
				Visit(pHouse);
		for(auto* pHouse : CGuildHouse::Data())
			if(pHouse->GetWorldID() == WorldID)
				Visit(pHouse);
	}
}

void CGS::ActivateWorld(std::unique_ptr<CWorldResources> pResources)
{
	m_pResources = std::move(pResources);
	Core()->WorldManager()->InitCollectingNodes(std::move(m_pResources->m_Nodes));
	Core()->EidolonManager()->InitFishing(this);
	ForWorldHouses(m_WorldID, [](auto* pHouse) {
		pHouse->GetDoorManager()->Attach();
		pHouse->GetDecorationManager()->Init();
	});
	Core()->BotManager()->SpawnWorldBots(m_WorldID);
	InitWorld();

	// initialize entities
	Collision()->InitEntities([this](int index, vec2 position, int flags)
	{
		m_pController->OnEntity(index, position, flags);
	});

	Collision()->InitSwitchEntities([this](int type, vec2 position, int flags, int number)
	{
		m_pController->OnEntitySwitch(type, position, flags, number);
	});
	m_pController->CanSpawn(SPAWN_HUMAN_PRISON, &m_JailPosition);

	// initialize
	m_pCommandProcessor = new CCommandProcessor(this);
	m_pScenarioPlayerManager = new CScenarioPlayerManager(this);
	m_pScenarioGroupManager = new CScenarioGroupManager(this);
	m_pScenarioWorldManager = new CScenarioWorldManager(this);
}

void CGS::DeactivateWorld()
{
	m_Events.Clear();
	for(auto& pPlayer : m_apPlayers)
		delete std::exchange(pPlayer, nullptr);

	delete std::exchange(m_pScenarioPlayerManager, nullptr);
	delete std::exchange(m_pScenarioGroupManager, nullptr);
	delete std::exchange(m_pScenarioWorldManager, nullptr);
	delete std::exchange(m_pCommandProcessor, nullptr);
	delete std::exchange(m_pController, nullptr);
	ForWorldHouses(m_WorldID, [](auto* pHouse) {
		pHouse->GetDoorManager()->Detach();
		pHouse->GetDecorationManager()->Detach();
		for(auto& [ID, Zone] : pHouse->GetFarmzonesManager()->GetContainer())
			Zone.Detach();
	});
	m_World.Clear();
	m_JailPosition = {};
	m_AllowedPVP = false;
	mem_zero(m_aBroadcastStates, sizeof(m_aBroadcastStates));
	Core()->EidolonManager()->ClearFishing();
	m_pResources.reset();
}

void CGS::InitWorld()
{
	const auto pWorldDetail = Server()->GetWorldDetail(m_WorldID);
	const auto worldType = pWorldDetail->GetType();

	// determine controller and world type
	std::string_view worldTypeStr;
	switch(worldType)
	{
		case WorldType::Dungeon:
		{
			auto* pDungeon = Core()->DutiesManager()->GetDungeonByWorldID(m_WorldID);
			if(!pDungeon)
				throw std::runtime_error("Missing dungeon context");
			m_pController = new CGameControllerDungeon(this, pDungeon);
			worldTypeStr = "Dungeon";
			break;
		}
		case WorldType::Tutorial:
		{
			m_pController = new CGameControllerTutorial(this);
			worldTypeStr = "Tutorial";
			break;
		}
		case WorldType::Rhythm:
		{
			m_pController = new CGameControllerRhythm(this);
			worldTypeStr = "Rhythm";
			break;
		}
		case WorldType::MiniGames:
		{
			m_pController = new CGameControllerTrueOrFalse(this);
			worldTypeStr = "MiniGames";
			break;
		}
		case WorldType::Social:
		{
			m_pController = new CGameControllerDefault(this);
			worldTypeStr = "Social";
			break;
		}
		default:
		{
			m_pController = new CGameControllerDefault(this);
			worldTypeStr = "Default";
			break;
		}
	}

	// Normal world rates are active at night; special worlds keep their own
	// multiplier rules, while daytime worlds start with the base rate.
	if(HasWorldFlag(WORLD_FLAG_NO_DAYTIME) || HasWorldFlag(WORLD_FLAG_NO_MULTIPLIER)
		|| IsWorldType(WorldType::Dungeon) || Server()->GetCurrentTypeday() == NIGHT_TYPE)
		UpdateWorldMultipliers();
	else
		ResetWorldMultipliers();

	// initialize controller and update game state
	m_pController->OnInit();
	m_AllowedPVP = pWorldDetail->HasFlag(WORLD_FLAG_ALLOWED_PVP);

	// Log world initialization details
	const char* pStrStatePvp = m_AllowedPVP ? "yes" : "no";
	dbg_msg("world init", "%s(ID: %d) | %s | PvP: %s",
		Server()->GetWorldName(m_WorldID), m_WorldID,
		worldTypeStr.data(), pStrStatePvp);
}

bool CGS::IsDutyStarted() const
{
	const auto typeWorld = Server()->GetWorldDetail(m_WorldID)->GetType();

	if(typeWorld == WorldType::Dungeon)
	{
		auto pController = dynamic_cast<CGameControllerDungeon*>(m_pController);
		return pController && pController->GetDungeon()->GetState() >= CDungeonData::STATE_ACTIVE;
	}
	else if(typeWorld == WorldType::Rhythm)
	{
		auto pController = dynamic_cast<CGameControllerRhythm*>(m_pController);
		return pController && pController->IsRoundActive();
	}

	return false;
}

CWorldData* CGS::GetWorldData(int ID) const
{
	int WorldID = ID == -1 ? GetWorldID() : ID;
	const auto& p = std::find_if(CWorldData::Data().begin(), CWorldData::Data().end(), [WorldID](const WorldDataPtr& p){return WorldID == p->GetID(); });
	return p != CWorldData::Data().end() ? (*p).get() : nullptr;
}

bool CGS::IsWorldType(WorldType Type) const
{
	return Server()->IsWorldType(m_WorldID, Type);
}

bool CGS::HasWorldFlag(int64_t Flag) const
{
	return Server()->GetWorldDetail(m_WorldID)->HasFlag(Flag);
}

void CGS::UpdateWorldMultipliers()
{
	if(HasWorldFlag(WORLD_FLAG_NO_MULTIPLIER))
	{
		m_Multipliers.SetMultiplier(MultiplierType::Experience, MultiplierSource::World, 0.0f);
		m_Multipliers.SetMultiplier(MultiplierType::Gold, MultiplierSource::World, 0.0f);
		return;
	}

	if(IsWorldType(WorldType::Dungeon))
	{
		m_Multipliers.SetMultiplier(MultiplierType::Experience, MultiplierSource::World, (float)(g_Config.m_SvDungeonExpMultiplier - 100));
		m_Multipliers.SetMultiplier(MultiplierType::Gold, MultiplierSource::World, (float)(g_Config.m_SvDungeonGoldMultiplier - 100));
		return;
	}

	const int ExperienceRate = 100 + maximum(20, rand() % 200);
	const int GoldRate = 100 + maximum(20, rand() % 100);
	m_Multipliers.SetMultiplier(MultiplierType::Experience, MultiplierSource::World, (float)(ExperienceRate - 100));
	m_Multipliers.SetMultiplier(MultiplierType::Gold, MultiplierSource::World, (float)(GoldRate - 100));
	BroadcastWorld(m_WorldID, BroadcastPriority::VeryImportant, 200, "Rates: Exp {}% | Gold {}%", ExperienceRate, GoldRate);
}

void CGS::ResetWorldMultipliers()
{
	if(IsWorldType(WorldType::Dungeon) || HasWorldFlag(WORLD_FLAG_NO_MULTIPLIER))
		return;

	const bool HadWorldRates = m_Multipliers.GetSourcePercent(MultiplierType::Experience, MultiplierSource::World) != 0.0f
		|| m_Multipliers.GetSourcePercent(MultiplierType::Gold, MultiplierSource::World) != 0.0f;
	m_Multipliers.SetMultiplier(MultiplierType::Experience, MultiplierSource::World, 0.0f);
	m_Multipliers.SetMultiplier(MultiplierType::Gold, MultiplierSource::World, 0.0f);
	if(HadWorldRates)
		BroadcastWorld(m_WorldID, BroadcastPriority::VeryImportant, 200, "Rates: Exp {}% | Gold {}%", 100, 100);
}
