#include "decoration_manager.h"

#include <components/houses/house_db.h>
#include <game/server/gamecontext.h>

#include <game/server/core/entities/tools/draw_board.h>

static bool DrawboardToolEventCallback(DrawboardToolEvent Event, CPlayer* pPlayer, const EntityPoint* pPoint, void* pUser)
{
	// check valid player and manager
	auto* pManager = (CDecorationManager*)pUser;
	if(!pPlayer || !pManager)
		return false;

	// check valid house
	const auto* pHouse = pManager->GetHouse();
	if(!pHouse)
		return false;


	// add point event
	const int ClientID = pPlayer->GetCID();
	if(Event == DrawboardToolEvent::OnPointAdd && pPoint)
	{
		// check free slots
		const auto* pDecorationItem = pPlayer->GetItem(pPoint->m_ItemID);
		if(!pManager->HasFreeSlots())
		{
			pManager->GS()->Chat(ClientID, "You have reached the maximum number of decorations for house!");
			return false;
		}

		// try add item
		if(pManager->Add(pPoint))
		{
			pManager->GS()->Chat(ClientID, "You have added '{}' to house!", pDecorationItem->Info()->GetName());
			return true;
		}

		return false;
	}

	// erase point event
	if(Event == DrawboardToolEvent::OnPointErase)
	{
		// try erase element
		const auto* pDecorationItem = pPlayer->GetItem(pPoint->m_ItemID);
		if(pManager->Remove(pPoint))
		{
			pManager->GS()->Chat(ClientID, "You have removed '{}' from house!", pDecorationItem->Info()->GetName());
			return true;
		}

		return false;
	}

	// update drawing event
	if(Event == DrawboardToolEvent::OnUpdate)
	{
		const auto MousePos = pPlayer->GetCharacter()->GetMousePos();
		const auto optNumber = pManager->GS()->Collision()->GetSwitchTileNumberAtTileIndex(MousePos, TILE_SW_HOUSE_ZONE);

		if(!optNumber || (*optNumber != pHouse->GetID()))
		{
			pHouse->GS()->Chat(ClientID, "Editing is not allowed in your cursor area. Editor closed!");
			return false;
		}

		return true;
	}

	// end drawing event
	if(Event == DrawboardToolEvent::OnEnd)
	{
		pHouse->GS()->Chat(ClientID, "You have finished decorating your house!");
		return true;
	}

	return true;
}


CGS* CDecorationManager::GS() const
{
	return m_pHouse->GS();
}


CDecorationManager::~CDecorationManager()
{
	Detach();
}

void CDecorationManager::Detach()
{
	m_pLifetime.reset();
	m_LoadRequest.Cancel();
	m_DecorationsLoaded = false;
	m_DecorationsLoading = false;
	delete std::exchange(m_pDrawBoard, nullptr);
}


void CDecorationManager::Init()
{
	if(m_pDrawBoard || !GS()->PathFinder())
		return;
	m_pLifetime = std::make_shared<int>(0);
	m_pDrawBoard = new CEntityDrawboard(&GS()->m_World, m_pHouse->GetPos(), 3200.f);
	m_pDrawBoard->RegisterEvent(&DrawboardToolEventCallback, this);
	m_pDrawBoard->SetFlags(DRAWBOARDFLAG_PLAYER_ITEMS);


	Update();
}


void CDecorationManager::Update()
{
	if(!m_pDrawBoard || m_DecorationsLoaded || m_DecorationsLoading || GS()->Server()->Tick() < m_NextLoadTryTick)
		return;

	m_DecorationsLoading = true;
	m_LoadRequest = HouseDb::Shared::ReadDecorations(m_DecorationTableName, GS()->GetWorldID(), m_pHouse->GetID());
	m_LoadRequest.Then([this, Lifetime = std::weak_ptr<int>(m_pLifetime)](Db::CResultSet&& Points)
	{
		if(Lifetime.expired())
			return;
		m_DecorationsLoading = false;
		if(!Points.Ok())
		{
			m_NextLoadTryTick = GS()->Server()->Tick() + GS()->Server()->TickSpeed();
			return;
		}
		while(Points.Next())
		{
			const auto ItemID = Points.GetInt("ItemID");
			const auto Pos = vec2(Points.GetInt("PosX"), Points.GetInt("PosY"));
			m_pDrawBoard->AddPoint(Pos, ItemID);
		}
		m_DecorationsLoaded = true;
	});
}


bool CDecorationManager::StartDrawing(CPlayer* pPlayer) const
{
	if(!m_DecorationsLoaded)
	{
		if(pPlayer)
			GS()->Chat(pPlayer->GetCID(), "House decorations are still loading; try again shortly.");
		return false;
	}

	// check valid
	if(!m_pDrawBoard || !pPlayer || !pPlayer->GetCharacter())
		return false;


	// start drawing
	return m_pDrawBoard->StartDrawing(pPlayer);
}


bool CDecorationManager::EndDrawing(CPlayer* pPlayer)
{
	// check valid
	if(!m_pDrawBoard || !pPlayer || !pPlayer->GetCharacter())
		return false;


	// end drawing
	m_pDrawBoard->EndDrawing(pPlayer);
	return true;
}


bool CDecorationManager::HasFreeSlots() const
{
	if(!m_pDrawBoard)
		return false;
	const int sizePoints = m_pDrawBoard->GetEntityPoints().size();
	const int maxPoints = m_pHouse->GetMaxDecorationSlots();
	return sizePoints < maxPoints;
}


bool CDecorationManager::Add(const EntityPoint* pPoint) const
{
	// check valid point
	if(!pPoint || !pPoint->m_pEntity)
		return false;


	// initialize variables
	const auto* pEntity = pPoint->m_pEntity;
	const auto ItemID = pPoint->m_ItemID;
	const auto Pos = pEntity->GetPos();

	// Execute a database insert query with the values
	HouseDb::Shared::CreateDecoration(m_DecorationTableName, ItemID, m_pHouse->GetID(), round_to_int(Pos.x), round_to_int(Pos.y), GS()->GetWorldID());
	return true;
}


bool CDecorationManager::Remove(const EntityPoint* pPoint) const
{
	// check valid
	if(!pPoint || !pPoint->m_pEntity)
		return false;


	// initialize variables
	const auto* pEntity = pPoint->m_pEntity;
	const auto ItemID = pPoint->m_ItemID;
	const auto Pos = pEntity->GetPos();

	// Remove the decoration from the database
	HouseDb::Shared::DeleteDecoration(m_DecorationTableName, m_pHouse->GetID(), ItemID, round_to_int(Pos.x), round_to_int(Pos.y));
	return true;
}