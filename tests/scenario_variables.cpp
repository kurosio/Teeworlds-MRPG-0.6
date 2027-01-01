#ifdef NDEBUG
#undef NDEBUG
#endif
#include <array>
#include <set>
#include <vector>
#include <cassert>
#include <fstream>
#include <base/logger.h>
#include <engine/server/server.h>
#include <engine/shared/world_detail.h>
#include <engine/map.h>
#include <game/mapitems.h>
#include <game/server/core/components/accounts/profession_bonuses.h>
#include <game/server/core/components/crafting/craft_data.h>
#include <game/server/core/components/eidolon/eidolon_inventory.h>
#include <game/server/core/components/eidolon/eidolon_catalog.h>
#include <game/server/core/components/eidolon/eidolon_search.h>
#include <game/server/core/components/eidolon/eidolon_manager.h>
#include <game/server/core/entities/items/fishing_rod.h>
#include <game/server/core/entities/items/gathering_node.h>
#include <game/server/core/components/inventory/attribute_data.h>
#include <game/server/gamecontext.h>
#include <game/server/entities/character_bot.h>
#include <scenarios/base/scenario_base.h>
#include <scenarios/base/component_registry.h>
#include <scenarios/base/scenario_expr.h>
#include <scenarios/base/scenario_target_expr.h>
#include <scenarios/managers/scenario_group_manager.h>
#include <scenarios/managers/scenario_player_manager.h>
#include <scenarios/managers/scenario_world_manager.h>
#include <scenarios/impl/scenario_world.h>

class TestScenario final : public ScenarioBase
{
	int m_Kind;
	int m_Participants = 0;
	int m_Completions = 0;
	std::array<bool, MAX_PLAYERS> m_aActiveParticipants {};

public:
	explicit TestScenario(int Kind) : m_Kind(Kind) { }
	int GetSceneKind() const override { return m_Kind; }
	bool IsGroupScenario() const override { return m_Kind != SCENEKIND_UNIVERSAL; }
	using ScenarioBase::SetBlueprint;
	using ScenarioBase::GetCurrentStep;
	void OnScenarioComplete() override { ++m_Completions; }
	int Completions() const { return m_Completions; }
	void SetParticipants(int Count) { m_Participants = Count; }
	bool IsParticipant(int ClientID) const override { return ClientID >= 0 && ClientID < m_Participants; }
	bool IsParticipantActive(int ClientID) const override { return IsParticipant(ClientID) && m_aActiveParticipants[ClientID]; }
	void SetParticipantActive(int ClientID, bool Active) { m_aActiveParticipants[ClientID] = Active; }
	void ForEachClientID(const std::function<void(int)>& Func) const override
	{
		for(int ClientID = 0; ClientID < m_Participants; ++ClientID)
			Func(ClientID);
	}
};

class NestedScenario final : public PlayerScenarioBase
{
	CScenarioPlayerManager* m_pManager;
	bool m_StartChild;

public:
	explicit NestedScenario(CScenarioPlayerManager* pManager = nullptr, bool StartChild = false)
		: m_pManager(pManager), m_StartChild(StartChild)
	{
		SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"only"}]})"));
	}

	int GetSceneKind() const override { return SCENEKIND_UNIVERSAL; }
	void OnScenarioStart() override
	{
		if(m_StartChild)
			assert(m_pManager->RegisterScenario<NestedScenario>(GetClientID()) != GetScenarioID());
	}
	bool OnPauseConditions() override { return false; }
	bool OnStopConditions() override
	{
		if(m_pManager)
			for(int i = 0; i < 32; ++i)
				assert(m_pManager->RegisterScenario<NestedScenario>(GetClientID()) > 0);
		return true;
	}
};

class NestedStopScenario final : public PlayerScenarioBase
{
	CScenarioPlayerManager* m_pManager;
	bool m_StopNested;
	bool m_StopDuringTick;

public:
	NestedStopScenario(CScenarioPlayerManager* pManager, bool StopNested, bool StopDuringTick = false)
		: m_pManager(pManager), m_StopNested(StopNested), m_StopDuringTick(StopDuringTick)
	{
		SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"only"}]})"));
	}
	int GetSceneKind() const override { return SCENEKIND_UNIVERSAL; }
	bool OnStopConditions() override
	{
		if(m_StopDuringTick)
			m_pManager->StopAll(GetClientID());
		return false;
	}
	void OnScenarioEnd() override
	{
		if(m_StopNested)
		{
			assert(m_pManager->RegisterScenario<NestedStopScenario>(GetClientID(), m_pManager, false) > 0);
			m_pManager->StopAll(GetClientID());
		}
	}
};

class ReentrantEndScenario final : public ScenarioBase
{
	struct StopOnEnd final : IStepComponent
	{
		ReentrantEndScenario& m_Run;
		explicit StopOnEnd(ReentrantEndScenario& Run) : m_Run(Run) { }
		void OnEnd() override { ++m_Run.m_Ends; m_Run.Stop(); }
	};

public:
	int m_Ends {};
	int m_Completions {};
	int GetSceneKind() const override { return SCENEKIND_UNIVERSAL; }
	bool IsParticipant(int) const override { return false; }
	void ForEachClientID(const std::function<void(int)>&) const override { }
	void OnSetupScenario() override { AddStep("only").AddComponent(std::make_unique<StopOnEnd>(*this)); }
	void OnScenarioEnd() override { ++m_Completions; }
};

class TestGroupScenario final : public GroupScenarioBase
{
public:
	int m_StartedWith {};

	explicit TestGroupScenario(const nlohmann::json& Blueprint) { SetBlueprint(Blueprint); }
	int GetSceneKind() const override { return SCENEKIND_DUNGEON; }
	void OnScenarioStart() override { ForEachClientID([this](int) { ++m_StartedWith; }); }
};

class ReentrantGroupScenario final : public GroupScenarioBase
{
	CScenarioGroupManager* m_pManager;
	bool m_SpawnChild;
	bool m_StartChild;

public:
	int m_ChildID {};
	ReentrantGroupScenario(CScenarioGroupManager* pManager, bool SpawnChild, bool StartChild = false)
		: m_pManager(pManager), m_SpawnChild(SpawnChild), m_StartChild(StartChild)
	{
		SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"only","components":[{"type":"wait","duration":100}]}]})"));
	}
	int GetSceneKind() const override { return SCENEKIND_DUNGEON; }
	void OnScenarioStart() override
	{
		if(m_StartChild)
			m_ChildID = m_pManager->RegisterScenario<ReentrantGroupScenario>({}, m_pManager, false);
	}
	bool OnStopConditions() override
	{
		if(m_SpawnChild)
		{
			m_SpawnChild = false;
			assert(m_pManager->RegisterScenario<ReentrantGroupScenario>({}, m_pManager, false) > 0);
		}
		return true;
	}
};

class TestClockServer final : public CServer
{
	CWorldDetail m_World {"dungeon", DBSet("no_prepare_map"), 0, 0, 0};

public:
	bool m_MapClients {};
	IGameServer* m_pRemoteWorld {};
	CWorldDetail* GetWorldDetail(int) override { return &m_World; }
	bool ClientIngame(int ClientID) const override { return m_MapClients && (ClientID == 0 || (ClientID == 9 && m_pRemoteWorld) || ClientID >= MAX_PLAYERS); }
	void Advance(int Seconds) { AdvanceTicks(Seconds * TickSpeed()); }
	void AdvanceTicks(int Ticks) { m_CurrentGameTick += Ticks; }
	int GetClientWorldID(int ClientID) const override { return ClientID == 9 ? 1 : 0; }
	IGameServer* m_pGameServer {};
	IGameServer* GameServerPlayer(int ClientID) const override
	{
		return ClientID == 9 && m_pRemoteWorld ? m_pRemoteWorld : m_pGameServer;
	}
	int SendMsg(CMsgPacker*, int, int, int64_t, int) override { return 0; }
	void InitClientBot(int) override { }
};

class TestArenaMap final : public IMap
{
	CMapItemGroup m_Group {};
	CMapItemLayerTilemap m_Layer {};
	CMapItemLayerTilemap m_SwitchLayer {};
	std::vector<CTile> m_Tiles;
	std::vector<CSwitchTileExtra> m_Switch;

public:
	explicit TestArenaMap(bool Pond)
	{
		m_Group.m_NumLayers = 1;
		m_Layer.m_Layer.m_Type = LAYERTYPE_TILES;
		m_Layer.m_Flags = TILESLAYERFLAG_GAME;
		m_Layer.m_Width = Pond ? 20 : 1;
		m_Layer.m_Height = Pond ? 8 : 1;
		m_Tiles.resize(m_Layer.m_Width * m_Layer.m_Height);
		if(Pond)
		{
			m_Group.m_NumLayers = 2;
			m_SwitchLayer = m_Layer;
			m_SwitchLayer.m_Version = 3;
			m_SwitchLayer.m_Flags = TILESLAYERFLAG_SWITCH;
			m_SwitchLayer.m_Switch = 1;
			m_Switch.resize(m_Tiles.size());
			m_Tiles[3 * 20 + 2].m_Index = TILE_FISHING_MODE;
			m_Tiles[4 * 20 + 2].m_Index = TILE_SOLID;
			m_Tiles[5 * 20 + 10].m_Index = TILE_WATER;
			m_Switch[5 * 20 + 10].m_Number = 7;
		}
	}
	int GetDataSize(int Index) const override { return Index == 0 ? m_Tiles.size() * sizeof(CTile) : m_Switch.size() * sizeof(CSwitchTileExtra); }
	void* GetData(int Index) override { return Index == 0 ? static_cast<void*>(m_Tiles.data()) : static_cast<void*>(m_Switch.data()); }
	void* GetDataSwapped(int Index) override { return GetData(Index); }
	const char* GetDataString(int) override { return nullptr; }
	void UnloadData(int) override { }
	int NumData() const override { return m_Group.m_NumLayers; }
	int GetItemSize(int Index) override { return Index == 0 ? sizeof(m_Group) : sizeof(m_Layer); }
	void* GetItem(int Index, int*, int*) override
	{
		if(Index == 0)
			return &m_Group;
		return Index == 1 ? &m_Layer : &m_SwitchLayer;
	}
	void GetType(int Type, int* pStart, int* pNum) override
	{
		*pStart = Type == MAPITEMTYPE_LAYER ? 1 : 0;
		*pNum = Type == MAPITEMTYPE_LAYER ? m_Group.m_NumLayers : Type == MAPITEMTYPE_GROUP ? 1 : 0;
	}
	int FindItemIndex(int, int) override { return -1; }
	void* FindItem(int, int) override { return nullptr; }
	int NumItems() const override { return 1 + m_Group.m_NumLayers; }
};

class TestCharacterHealth : public CCharacter
{
public:
	static void Set(CCharacter& Character, int Health) { Character.*(&TestCharacterHealth::m_Health) = Health; }
	static int ReloadTimer(const CCharacter& Character) { return Character.*(&TestCharacterHealth::m_ReloadTimer); }
	static int AttackTick(const CCharacter& Character) { return Character.*(&TestCharacterHealth::m_AttackTick); }
	static void TickWeapons(CCharacter& Character) { (Character.*(&TestCharacterHealth::HandleWeapons))(); }
};

class TestPlayerCharacter : public CPlayer
{
public:
	static void Attach(CPlayer& Player, CCharacter* pCharacter) { Player.*(&TestPlayerCharacter::m_pCharacter) = pCharacter; }
};

class TestArenaController final : public IGameController
{
public:
	explicit TestArenaController(CGS* pGame) : IGameController(pGame) {}

	bool OnCharacterSpawn(CCharacter*) override { return false; }

	bool OnCharacterBotSpawn(CCharacterBotAI* pCharacter) override
	{
		auto* pBot = static_cast<CPlayerBot*>(pCharacter->GetPlayer());
		pBot->InitBasicStats(100, 0, 100, 0);
		pCharacter->IncreaseHealth(100);
		return true;
	}

	void OnCharacterDeath(CPlayer* pVictim, CPlayer* pKiller, int Weapon) override
	{
		g_EventListenerManager.Notify<IEventListener::CharacterDeath>(pVictim, pKiller, Weapon);
	}
};

struct TestArena
{
	std::unique_ptr<IKernel> m_pKernel {IKernel::Create()};
	std::unique_ptr<TestClockServer> m_pServer {std::make_unique<TestClockServer>()};
	std::unique_ptr<IConsole> m_pConsole {CreateConsole(CFGFLAG_SERVER)};
	TestArenaMap m_Map;
	CGS m_Game;

	explicit TestArena(bool Pond = false) : m_Map(Pond)
	{
		assert(m_pKernel->RegisterInterface<IServer>(m_pServer.get(), false));
		assert(m_pKernel->RegisterInterface(m_pConsole.get(), false));
		assert(m_pKernel->RegisterInterface<IMap>(&m_Map, false));
		assert(m_pKernel->RegisterInterface<IGameServer>(&m_Game, false));
		Instance::Data::g_pServer = m_pServer.get();
		m_pServer->m_pGameServer = &m_Game;
		m_Game.OnConsoleInit();
		m_Game.m_World.SetGameServer(&m_Game);
		m_Game.m_Events.SetGameServer(&m_Game);
		m_Game.Collision()->Init(m_pKernel.get(), 0);
		m_Game.m_pController = new TestArenaController(&m_Game);
		Balance::Init();
		CItemDescription::Data().try_emplace(itBreathingReed, itBreathingReed);
		DataBotInfo::ms_aDataBot.try_emplace(51);
		DataBotInfo::ms_aDataBot.try_emplace(52);
	}

	void DestroyMarkedBots()
	{
		for(int ClientID = MAX_PLAYERS; ClientID < MAX_CLIENTS; ++ClientID)
		{
			if(auto* pPlayer = m_Game.GetPlayer(ClientID); pPlayer && pPlayer->IsMarkedForDestroy())
				m_Game.DestroyPlayer(ClientID);
		}
	}

	void SpawnPending()
	{
		for(int ClientID = MAX_PLAYERS; ClientID < MAX_CLIENTS; ++ClientID)
		{
			if(auto* pBot = m_Game.GetPlayer(ClientID); pBot && !pBot->IsMarkedForDestroy() && !pBot->GetCharacter())
				pBot->Tick();
		}
	}

	void AttackBoss(CPlayerBot& Boss, bool ExpectedInvulnerable)
	{
		auto* pCharacter = Boss.GetCharacter();
		assert(pCharacter);
		auto* pAttacker = m_Game.GetPlayer(0);
		if(!pAttacker)
		{
			m_Game.OnClientConnected(0);
			pAttacker = m_Game.GetPlayer(0);
			auto* pAttackerCharacter = new(0) CCharacter(&m_Game.m_World);
			// The mock controller aborts account setup after the character enters the world.
			pAttackerCharacter->Spawn(pAttacker, pCharacter->GetPos() + vec2(16, 0));
			TestPlayerCharacter::Attach(*pAttacker, pAttackerCharacter);
		}
		pAttacker->m_ViewPos = pCharacter->GetPos();
		std::fill_n(m_pServer->GetIdMap(0), VANILLA_MAX_CLIENTS, -1);
		const int PreviousUpdateRate = std::exchange(g_Config.m_SvMapUpdateRate, 1);
		m_pServer->m_MapClients = true;
		m_Game.m_World.UpdatePlayerMaps();
		m_pServer->m_MapClients = false;
		g_Config.m_SvMapUpdateRate = PreviousUpdateRate;

		assert(Boss.IsActive() && pCharacter->IsAllowedPVP(0));
		const int Before = pCharacter->Health();
		pCharacter->TakeDamage({}, 1, 0, WEAPON_WORLD);
		assert(pCharacter->Health() == Before - (ExpectedInvulnerable ? 0 : 1));
	}

	void KillTag(TestScenario& Run, const char* pTag)
	{
		std::vector<int> vClients;
		Run.ForEachTagged(pTag, [&](CPlayerBot& Bot) { vClients.push_back(Bot.GetCID()); });
		for(int ClientID : vClients)
			m_Game.GetPlayer(ClientID)->KillCharacter(WEAPON_WORLD);
	}
};

static void TestEidolonSearch()
{
	using namespace EidolonWork;
	static_assert(GatherDamage(9) == 1 && GatherDamage(79) == 7 && GatherDamage(250) == 25);
	static_assert(BlocksPoint(800.f * 800.f) && !BlocksPoint(801.f * 801.f));

	SearchTimer Timer;
	for(int i = 0; i < 100; ++i)
	{
		Timer.Miss(500, 50);
		assert(Timer.m_Waiting && Timer.m_Next >= 1000 && Timer.m_Next <= 1500);
		assert(!Timer.Due(Timer.m_Next - 1) && Timer.Due(Timer.m_Next));
		Timer.Miss(1500, 50);
		assert(Timer.m_Waiting && Timer.m_Next == 1550);
		Timer.Found(1550, 50);
		assert(!Timer.m_Waiting && Timer.m_Next == 1575);
	}

	ApproachProgress Approach;
	const WorkTarget Node {vec2(1000, 0)};
	assert(!Approach.Stalled(Node, 1000.f, 0, 0, 50));
	assert(!Approach.Stalled(Node, 990.f, 0, 150, 50));
	assert(Approach.Stalled(Node, 1005.f, 0, 300, 50));
	assert(!Approach.Stalled(Node, 950.f, 0, 300, 50));
	assert(!Approach.Stalled(WorkTarget{vec2(1010, 0)}, 960.f, 0, 600, 50));

	const WorkTarget Mob {vec2(1100, 0), 100};
	assert(!Approach.Stalled(Mob, 1000.f, 10, 650, 50));
	assert(!Approach.Stalled(WorkTarget{vec2(1140, 0), 100}, 1040.f, 9, 950, 50));
	assert(Approach.Stalled(WorkTarget{vec2(1200, 0), 100}, 1100.f, 9, 1250, 50));

	TestArena Arena;
	auto* pGS = &Arena.m_Game;
	GatheringNode Ore;
	Ore.m_ID = 42;
	Ore.Health = 10;
	Ore.m_vItems.addElement(51, 100);
	const CEidolonSite Site {EEidolonTask::Mining, 0, Ore.m_ID, 1, "Ore", {51}};
	const CEidolonSite Advanced {EEidolonTask::Fishing, 1, 100, 50, "Lake", {51}, 10};
	assert(!Advanced.Unlocked(49, 10) && !Advanced.Unlocked(50, 9));
	assert(Advanced.Unlocked(50, 10) && Advanced.Unlocked(70, 20));
	const vec2 Origin(16, 16);
	CEntityGatheringNode Near(&pGS->m_World, &Ore, Origin + vec2(1200, 0), CEntityGatheringNode::GATHERING_NODE_ORE);
	CEntityGatheringNode Far(&pGS->m_World, &Ore, Origin + vec2(3000, 0), CEntityGatheringNode::GATHERING_NODE_ORE);
	auto Local = FindPoint(pGS, Site, Origin, false);
	assert(Local && Local->m_pNode == &Near);
	assert(!FindPoint(pGS, Site, Origin - vec2(1, 0), false));

	const auto Preferred = FindPoint(pGS, Site, Far.GetPos(), true, Local->m_Target);
	assert(Preferred && Preferred->m_pNode == &Near);

	pGS->OnClientConnected(0);
	auto* pPlayer = pGS->GetPlayer(0);
	auto* pChar = new(0) CCharacter(&pGS->m_World);
	pChar->Spawn(pPlayer, Near.GetPos() - vec2(800, 0));
	TestPlayerCharacter::Attach(*pPlayer, pChar);
	assert(!FindPoint(pGS, Site, Origin, false));
	assert(Occupied(pGS, Near.GetPos()) && Occupied(pGS, Near.GetPos(), 1) && !Occupied(pGS, Near.GetPos(), 0));
	const auto Owned = FindPoint(pGS, Site, Origin, false, std::nullopt, 0);
	assert(Owned && Owned->m_pNode == &Near);
	auto Remote = FindPoint(pGS, Site, Origin, true);
	assert(Remote && Remote->m_pNode == &Far && !Occupied(pGS, Remote->m_Destination));
	const auto Unoccupied = FindPoint(pGS, Site, Origin, true, Local->m_Target);
	assert(Unoccupied && Unoccupied->m_pNode == &Far);
	int ID, Amount;
	assert(Far.Harvest(10, ID, Amount));
	assert(!FindPoint(pGS, Site, Origin, true));
	Arena.m_pServer->Advance(21);
	Far.Tick();
	assert(FindPoint(pGS, Site, Origin, true));
}

static void TestEidolonFishing()
{
	using namespace EidolonWork;
	TestArena Arena(true);
	auto* pGS = &Arena.m_Game;
	GatheringNode Fish;
	Fish.m_ID = 123;
	Fish.Health = 5;
	Fish.m_vItems.addElement(51, 100);
	assert(pGS->Collision()->AddCollectingNode("fish", 7, Fish));
	auto* pManager = pGS->Core()->EidolonManager();
	pManager->InitFishing(pGS);
	const CEidolonSite Site {EEidolonTask::Fishing, 0, Fish.m_ID, 1, "Pond", {51}};
	const vec2 Bank(80, 112);
	const vec2 Water(336, 176);
	auto Point = FindPoint(pGS, Site, Bank, false);
	assert(Point && Point->m_Destination == Bank && Point->m_Target.m_Pos == Water);
	assert(!CanCast(pGS, Bank + vec2(32, 0), Water));
	assert(!FindPoint(pGS, Site, Bank + vec2(1201, 0), false));
	assert(FindPoint(pGS, Site, Bank + vec2(1201, 0), true));
	auto WrongSite = Site;
	WrongSite.m_Source++;
	assert(!FindPoint(pGS, WrongSite, Bank, true));

	pGS->OnClientConnected(0);
	auto* pPlayer = pGS->GetPlayer(0);
	auto* pChar = new(0) CCharacter(&pGS->m_World);
	pChar->Spawn(pPlayer, Water + vec2(800, 0));
	TestPlayerCharacter::Attach(*pPlayer, pChar);
	assert(!FindPoint(pGS, Site, Bank, true));
	pChar->ChangePosition(Bank - vec2(800, 0));
	assert(!FindPoint(pGS, Site, Bank, true));
	assert(Occupied(pGS, Bank, 1) && !Occupied(pGS, Bank, 0));
	assert(FindPoint(pGS, Site, Bank, true, std::nullopt, 0));
	pChar->ChangePosition(Bank - vec2(801, 0));
	assert(FindPoint(pGS, Site, Bank, true));
	pManager->ClearFishing();
	assert(!FindPoint(pGS, Site, Bank, true));

	auto* pOldRod = new CEntityFishingRod(&pGS->m_World, 0, Bank, vec2(0, 0), true, Water);
	pChar->m_pFishingRod = new CEntityFishingRod(&pGS->m_World, 0, Bank, vec2(0, 0), true);
	pOldRod->Tick();
	assert(pOldRod->IsMarkedForDestroy());
	delete pOldRod;
	assert(pChar->m_pFishingRod);
	delete pChar->m_pFishingRod;
	assert(!pChar->m_pFishingRod);
}

static void TestEidolonAndCombat()
{
	TestEidolonSearch();
	TestEidolonFishing();
	TestArena Arena;
	for(int Total = 0; Total <= 100; ++Total)
	{
		EidolonInventory::Items Bag {{1, Total / 3}, {2, Total / 3}, {3, Total - 2 * (Total / 3)}};
		const auto Before = Bag;
		auto Share = EidolonInventory::TakeShare(Bag);
		assert(Share[1] + Share[2] + Share[3] == Total / 5);
		for(const auto& [ID, Count] : Before)
			assert(Bag[ID] >= 0 && Bag[ID] + Share[ID] == Count);
	}
	GatheringNode Ore;
	Ore.Health = 6;
	Ore.m_vItems.addElement(51, 100);
	Ore.m_vItemAmounts[51] = 2;
	CEntityGatheringNode Node(&Arena.m_Game.m_World, &Ore, vec2(16, 16), CEntityGatheringNode::GATHERING_NODE_ORE);
	int ID = 0, Amount = 0;
	assert(!Node.Harvest(3, ID, Amount));
	assert(Node.Harvest(3, ID, Amount) && ID == 51 && Amount >= 2 && Amount <= 3);
	assert(!Node.AvailableNode() && !Node.Harvest(6, ID, Amount));
	Arena.m_pServer->Advance(21);
	Node.Tick();
	assert(Node.AvailableNode() == &Ore);
	CEidolonInfoData Info;
	assert(!Info.Load("invalid"));
	assert(!Info.Load(R"({"eidolon":{"bot_id":-1}})"));
	assert(!Info.Load(R"({"eidolon":{"bot_id":1.5}})"));
	assert(Info.Load(R"({"eidolon":{"bot_id":2147483647}})"));
	assert(!Info.Bot());
	std::string Story;
	for(int i = 0; i < 600; ++i)
		Story += "猫";
	nlohmann::json Data = {{"eidolon", {{"bot_id", 51}, {"story", Story}}}};
	assert(Info.Load(Data.dump()) && Info.Bot() && Info.m_BotID == 51);
	std::string Joined;
	for(const auto& Line : Info.m_Story)
	{
		assert(Line.size() <= 56 && str_utf8_check(Line.c_str()));
		Joined += Line;
	}
	assert(Joined == Story);
	constexpr int ItemID = 81001;
	CItemDescription Item(ItemID);
	Item.Init("Companion", "", DBSet("Equipment"), DBSet("Equip eidolon"), DBSet(), 1, {}, Data.dump(), "", "universal");
	const auto& Description = CItemDescription::Data().at(ItemID);
	assert(Description.Eidolon() && Description.Eidolon()->m_BotID == 51);
	DataBotInfo::ms_aDataBot.erase(51);
	assert(!Description.Eidolon());
	DataBotInfo::ms_aDataBot.try_emplace(51);
	assert(Description.Eidolon());
	CItemDescription::Data().erase(ItemID);
	Data["eidolon"]["story"] = Story + "x";
	assert(!Info.Load(Data.dump()) && Info.m_Story.empty());

	auto& World = Arena.m_Game.m_World;
	constexpr int Type = CGameWorld::ENTTYPE_PROJECTILE;
	CEntity First(&World, Type, vec2(0, 0));
	CEntity Second(&World, Type, vec2(12, 0), 4);
	CEntity Far(&World, Type, vec2(50, 0));
	World.InsertEntity(&First);
	World.InsertEntity(&Second);
	World.InsertEntity(&Far);
	const vec2 Center(0, 0);
	assert(World.FindEntities(Center, 10, 0, Type).empty());
	const auto Hits = World.FindEntities(Center, 10, 8, Type);
	assert(Hits.size() == 2 && Hits[0] && Hits[1]);
	assert(World.FindEntities(Center, 10, 1, Type).size() == 1);
	for(int i = 0; i < 10000; ++i)
	{
		CEntity* Buffer[2] {};
		assert(World.FindEntities(Center, 10, Buffer, 1, Type) == 1 && Buffer[1] == nullptr);
		assert(World.FindEntities(Center, 10, Buffer, 2, Type) == 2);
		assert(Buffer[0] == Hits[0] && Buffer[1] == Hits[1]);
	}
}

static void TestWorldPlayerList()
{
	TestArena Arena;
	CGS Remote;
	assert(Arena.m_pKernel->RegisterInterface<IGameServer>(&Remote, false, 1));
	Remote.OnConsoleInit();
	auto& Server = *Arena.m_pServer;
	Server.m_MapClients = true;
	Server.m_pRemoteWorld = &Remote;
	Arena.m_Game.OnClientConnected(0);
	Arena.m_Game.OnClientConnected(1); // Not yet in game.
	Remote.OnClientConnected(9);

	auto& Builder = Server.m_SnapshotBuilder;
	alignas(CSnapshot) char aData[CSnapshot::MAX_SIZE];
	const auto Snapshot = [&] {
		Builder.Init();
		Arena.m_Game.OnSnap(0);
		assert(Builder.Finish(aData) > 0);
		return reinterpret_cast<const CSnapshot*>(aData);
	};
	const auto* pSnap = Snapshot();
	const auto* pLocal = static_cast<const CNetObj_PlayerInfo*>(pSnap->FindItem(NETOBJTYPE_PLAYERINFO, 0));
	const auto* pRemote = static_cast<const CNetObj_PlayerInfo*>(pSnap->FindItem(NETOBJTYPE_PLAYERINFO, 9));
	assert(pLocal && pLocal->m_Local);
	assert(pRemote && !pRemote->m_Local && pRemote->m_ClientId == 9);
	assert(pSnap->FindItem(NETOBJTYPE_CLIENTINFO, 9));
	assert(!pSnap->FindItem(NETOBJTYPE_SPECTATORINFO, 9));
	assert(!pSnap->FindItem(NETOBJTYPE_PLAYERINFO, 1));
	assert(!Arena.m_Game.GetPlayer(9));

	Remote.DestroyPlayer(9);
	assert(!Snapshot()->FindItem(NETOBJTYPE_PLAYERINFO, 9));
	Server.m_pRemoteWorld = nullptr;
	Arena.m_Game.DestroyPlayer(0);
	Arena.m_Game.DestroyPlayer(1);
}

static void TestPlayerAttributes()
{
	using P = ProfessionIdentifier;
	static_assert(ProfessionBonuses::IncomingMobDamage(100, P::Tank) == 90);
	static_assert(ProfessionBonuses::IncomingMobDamage(1, P::Tank) == 1);
	static_assert(ProfessionBonuses::IncomingMobDamage(100, P::Dps) == 100);
	static_assert(ProfessionBonuses::WeaponDamageToMob(100, P::Dps) == 110);
	static_assert(ProfessionBonuses::WeaponDamageToMob(100, P::Healer) == 100);
	static_assert(ProfessionBonuses::Healing(100, P::Healer) == 110);
	static_assert(ProfessionBonuses::Healing(100, P::Tank) == 100);
	static_assert(ProfessionBonuses::Points(9) == 0 && ProfessionBonuses::Points(10) == 1);
	static_assert(ProfessionBonuses::Points(1000) == 10);

	TestArena Arena;
	Arena.m_Game.OnClientConnected(0);
	auto* pPlayer = Arena.m_Game.GetPlayer(0);
	auto& Attributes = pPlayer->Attributes();
	assert(Attributes.MaxAmmo() == 10);
	assert(!Attributes.Chance(AttributeIdentifier::HP));

	auto* pAccount = pPlayer->Account();
	auto& Professions = pAccount->GetProfessions();
	Professions = {CTankProfession(), CFarmerProfession()};
	const auto Key = [](AttributeIdentifier ID) { return std::to_string(static_cast<int>(ID)); };
	nlohmann::json Tank, Farmer;
	Tank["attributes"][Key(AttributeIdentifier::HP)] = 100;
	Tank["attributes"][Key(AttributeIdentifier::Ammo)] = 4;
	Tank["attributes"][Key(AttributeIdentifier::GunDMG)] = 9;
	Farmer["attributes"][Key(AttributeIdentifier::HP)] = 20;
	Professions[0].Init(0, Tank.dump());
	Professions[1].Init(0, Farmer.dump());
	pAccount->SetProfessionRaw(ProfessionIdentifier::Tank);
	Attributes.Invalidate();
	assert(Attributes.Refresh(AttributeIdentifier::HP) == 135);
	assert(pPlayer->GetMaxHealth() == Balance::Get().GetAttributeBase(AttributeIdentifier::HP) + 135);
	Attributes.Refresh(AttributeIdentifier::Ammo);
	Attributes.Refresh(AttributeIdentifier::GunDMG);
	assert(Attributes.MaxAmmo() == 14);
	assert(Attributes.WeaponDamage(WEAPON_GUN) == 9);
	assert(Attributes.WeaponDamage(WEAPON_GAME) == 0);

	pAccount->SetProfessionRaw(ProfessionIdentifier::None);
	Attributes.Invalidate();
	assert(Attributes.Refresh(AttributeIdentifier::HP) == 20);
	assert(Attributes.Refresh(AttributeIdentifier::Ammo) == 0);
	assert(Attributes.MaxAmmo() == 10);
	assert(Attributes.Refresh(AttributeIdentifier::GunDMG) == 0);

	CAttributeDescription::CreateElement(AttributeIdentifier::HP)->Init("HP", 0, {});
	Professions[1].ResetUpgrades();
	assert(Attributes.Value(AttributeIdentifier::HP) == 1);

	assert(!Professions[0].Upgrade(AttributeIdentifier::HP, -1, 1));
	assert(!Professions[0].Upgrade(AttributeIdentifier::HP, std::numeric_limits<int>::max(), 5));
	Professions = {CFarmerProfession(), CMinerProfession(), CFishermanProfession(), CLoaderProfession()};
	for(int i = 0; i < 4; ++i)
		Professions[i].Init(0, nlohmann::json{{"level", 10 * (i + 1)}}.dump());
	Attributes.Invalidate();
	assert(Attributes.Refresh(AttributeIdentifier::Extraction) == 2);
	assert(Attributes.Refresh(AttributeIdentifier::Efficiency) == 3);
	assert(Attributes.Refresh(AttributeIdentifier::Patience) == 4);
	assert(Attributes.Refresh(AttributeIdentifier::ProductCapacity) == 5);

	CPlayerBot Bot(&Arena.m_Game, MAX_PLAYERS, 51, 0, TYPE_BOT_NPC);
	const int BotHealth = Bot.GetTotalRawAttributeValue(AttributeIdentifier::HP);
	assert(BotHealth > 0);
	assert(Bot.Attributes().Refresh(AttributeIdentifier::HP) == BotHealth);
	CAttributeDescription::Data().erase(AttributeIdentifier::HP);
	Arena.m_Game.DestroyPlayer(0);
	CAccountData::ms_aData.erase(0);
}

static void TestDynamics(const char* pBlueprint)
{
	TestArena Arena;
	TestScenario Run(SCENEKIND_DUNGEON);
	Run.Bind(&Arena.m_Game, 72);
	Run.SetParticipants(2);
	CPlayer First(&Arena.m_Game, 0);
	CPlayer Foreign(&Arena.m_Game, 9);
	CPlayerItem Crystal(412, 0);
	CPlayerItem Other(413, 0);
	const auto RunBlueprint = [&](const char* pJson)
	{
		Run.SetBlueprint(nlohmann::json::parse(pJson));
		Run.Start();
	};
	const auto IsAt = [&](std::string_view Step)
	{
		return Run.GetCurrentStep() && Run.GetCurrentStep()->GetID() == Step;
	};


	// any_of is a race: a component that completes on entry prevents later alternatives
	// from starting and producing unrelated side effects.
	RunBlueprint(R"({"steps":[
		{"id":"race","completion_logic":"any_of","components":[
			{"type":"set_variable","variable":"winner","value":1},
			{"type":"set_variable","variable":"loser","value":1}]},
		{"id":"done","components":[{"type":"wait","duration":100}]}
	]})");
	assert(Run.GetVariable("winner") == 1);
	assert(Run.GetVariable("loser") == 0);
	Run.Tick();
	assert(IsAt("done"));
	Run.Stop();

	// Two independent branch-capable components in parallel have no deterministic winner.
	// The runtime rejects this blueprint instead of silently choosing by JSON array order.
	RunBlueprint(R"({"steps":[
		{"id":"race","completion_logic":"all_of","components":[
			{"type":"set_variable","variable":"left","value":1,"next_step_id":"left"},
			{"type":"set_variable","variable":"right","value":1,"next_step_id":"right"}]},
		{"id":"left"},{"id":"right"}
	]})");
	assert(!Run.IsRunning());
	assert(Run.GetVariable("left") == 0 && Run.GetVariable("right") == 0);

	RunBlueprint(R"({"steps":[{"id":"a","completion_logic":"sequential","components":[
		{"type":"set_variable","variable":"a","value":7},
		{"type":"set_variable","variable":"b","value":"${a} * 2"},
		{"type":"spawn_mobs","tag":"boss","keep":"scenario","mobs":[{"bot_id":51,"count":"1 + players"}]},
		{"type":"spawn_mobs","tag":"temporary","mobs":[{"bot_id":52}]}]},
		{"id":"b","msg_info":"Shards ${b}/20","components":[{"type":"wait","duration":100}]}]})");
	for(int i = 0; i < 3; ++i)
		Run.Tick();
	Arena.SpawnPending();
	assert(Run.GetVariable("b") == 14);
	assert(Run.CountTagged("boss") == 3 && Run.CountTagged("temporary") == 1);
	Run.Tick();
	assert(IsAt("b") && Run.CountTagged("boss") == 3 && Run.CountTagged("temporary") == 0);
	assert(Run.ExpandCurrentObjective() == "Shards 14/20");
	Run.SetVariable("b", 15);
	assert(Run.ExpandCurrentObjective() == "Shards 15/20");
	Run.Stop();
	assert(Run.CountTagged("boss") == 0);

	RunBlueprint(R"({"steps":[{"id":"hunt","components":[
		{"type":"defeat_mobs","mobs":[{"bot_id":51}]}]},
		{"id":"done","components":[{"type":"wait","duration":100}]}]})");
	Arena.SpawnPending();
	Run.Tick();
	assert(IsAt("hunt"));
	CPlayer* pUntagged = nullptr;
	for(int CID = MAX_PLAYERS; CID < MAX_CLIENTS; ++CID)
	{
		if(auto* pPlayer = Arena.m_Game.GetPlayer(CID); pPlayer && pPlayer->GetCharacter())
			pUntagged = pPlayer;
	}
	assert(pUntagged);
	pUntagged->KillCharacter(WEAPON_WORLD);
	Run.Tick();
	assert(IsAt("done"));
	Run.Stop();

	RunBlueprint(R"({"steps":[{"id":"a","components":[
		{"type":"check","expr":"players == 2","pass_step_id":"good","fail_step_id":"bad"}]},
		{"id":"good","components":[{"type":"wait","duration":100}]},{"id":"bad"}]})");
	Run.Tick();
	assert(IsAt("good"));
	Run.Stop();

	RunBlueprint(R"({"steps":[{"id":"a","components":[
		{"type":"check","expr":"0","fail_step_id":"bad"}]},
		{"id":"bad","components":[{"type":"wait","duration":100}]}]})");
	Run.Tick();
	assert(IsAt("bad"));
	Run.Stop();

	RunBlueprint(R"({"steps":[{"id":"a","components":[
		{"type":"check","expr":"0","timeout":"players","fail_step_id":"bad"}]},
		{"id":"bad","components":[{"type":"wait","duration":100}]}]})");
	Run.Tick();
	assert(IsAt("a"));
	Arena.m_pServer->Advance(2);
	Run.Tick();
	assert(IsAt("bad"));
	Run.Stop();

	RunBlueprint(R"({"steps":[{"id":"a","timeout":2,"timeout_step_id":"expired","components":[
		{"type":"wait","duration":100}]},{"id":"wrong"},{"id":"expired"}]})");
	Run.Tick();
	assert(IsAt("a"));
	Arena.m_pServer->Advance(2);
	Run.Tick();
	assert(IsAt("expired"));
	Run.Stop();

	RunBlueprint(R"({"steps":[
		{"id":"entry","completion_logic":"sequential","timeout":2,"components":[
			{"type":"wait","duration":"${wait_time}"},
			{"type":"set_variable","variable":"visited","value":1,"next_step_id":"repeat"}]},
		{"id":"fallback"},{"id":"repeat","components":[
			{"type":"set_variable","variable":"wait_time","value":100,"next_step_id":"entry"}]}]})");
	for(int Tick = 0; Tick < 4; ++Tick)
		Run.Tick();
	assert(IsAt("entry") && Run.GetVariable("wait_time") == 100);
	Arena.m_pServer->Advance(2);
	Run.Tick();
	assert(IsAt("fallback"));
	Run.Stop();

	RunBlueprint(R"({"steps":[{"id":"a","components":[{"type":"check","expr":"1","pass_step_id":"b"}]},
		{"id":"b","components":[{"type":"check","expr":"1","pass_step_id":"a"}]}]})");
	Run.Tick();
	assert(!Run.IsRunning());

	RunBlueprint(R"({"triggers":[
		{"event":"CharacterDeath","filter":{"participant":true},"do":{"variable":"deaths","operation":"add","value":1}},
		{"event":"CharacterDeath","filter":{"participant":true},"when":"${deaths} >= 3","once":true,"goto":"hint"},
		{"event":"PlayerGotItem","filter":{"item_id":412},"do":{"variable":"crystals","operation":"add","value":"event_value"}}],
		"steps":[{"id":"a","components":[{"type":"wait","duration":100}]},
		{"id":"hint","components":[{"type":"check","expr":"${crystals} >= 3","timeout":20,"pass_step_id":"done"}]},
		{"id":"done","components":[{"type":"wait","duration":100}]}]})");
	g_EventListenerManager.Notify<IEventListener::CharacterDeath>(&Foreign, nullptr, WEAPON_WORLD);
	for(int i = 0; i < 3; ++i)
		g_EventListenerManager.Notify<IEventListener::CharacterDeath>(&First, nullptr, WEAPON_WORLD);
	assert(Run.GetVariable("deaths") == 3 && IsAt("a"));
	Run.Tick();
	assert(IsAt("hint"));
	g_EventListenerManager.Notify<IEventListener::PlayerGotItem>(&First, &Other, 5);
	g_EventListenerManager.Notify<IEventListener::PlayerGotItem>(&Foreign, &Crystal, 5);
	assert(Run.GetVariable("crystals") == 0);
	for(int i = 0; i < 3; ++i)
		g_EventListenerManager.Notify<IEventListener::PlayerGotItem>(&First, &Crystal, 1);
	Run.Tick();
	assert(IsAt("done"));
	g_EventListenerManager.Notify<IEventListener::CharacterDeath>(&First, nullptr, WEAPON_WORLD);
	Run.Tick();
	assert(IsAt("done") && Run.GetVariable("deaths") == 4);
	Run.Stop();

	RunBlueprint(R"({"steps":[{"id":"a","components":[{"type":"wait","duration":100}]}]})");
	g_EventListenerManager.Notify<IEventListener::CharacterDeath>(&First, nullptr, WEAPON_WORLD);
	assert(Run.GetVariable("deaths") == 0);
	Run.Stop();

	RunBlueprint(R"({"triggers":[
		{"event":"CharacterSpawn","filter":{"participant":true},"do":{"variable":"spawns","operation":"add","value":"event_value"}},
		{"event":"PlayerLostItem","filter":{"participant":true,"item_id":412},"do":{"variable":"lost","operation":"add","value":"event_value"}},
		{"event":"PlayerCraftItem","filter":{"item_id":412},"do":{"variable":"crafted","value":"event_value"}},
		{"event":"PlayerEquipItem","filter":{"item_id":412},"do":{"variable":"equipped","value":"event_value"}},
		{"event":"PlayerUnequipItem","filter":{"item_id":412},"do":{"variable":"unequipped","value":"event_value"}},
		{"event":"PlayerEnchantItem","filter":{"item_id":412},"do":{"variable":"enchant","value":"event_value"}},
		{"event":"PlayerProfessionLevelUp","filter":{"participant":true},"do":{"variable":"level","value":"event_value"}},
		{"event":"PlayerQuestChangeState","filter":{"quest_id":7},"when":"event_value == 2","once":true,"goto":"done"},
		{"event":"PlayerEquipItem","filter":{"quest_id":7},"do":{"variable":"invalid","value":1}}],
		"steps":[{"id":"a","components":[{"type":"wait","duration":100}]},
		         {"id":"done","components":[{"type":"wait","duration":100}]}]})");
	g_EventListenerManager.Notify<IEventListener::CharacterSpawn>(&Foreign);
	g_EventListenerManager.Notify<IEventListener::CharacterSpawn>(&First);
	g_EventListenerManager.Notify<IEventListener::PlayerLostItem>(&Foreign, &Crystal, 9);
	g_EventListenerManager.Notify<IEventListener::PlayerLostItem>(&First, &Other, 9);
	g_EventListenerManager.Notify<IEventListener::PlayerLostItem>(&First, &Crystal, 3);
	CCraftItem Craft;
	Craft.Init({}, CItem(412, 1), 0, 0);
	g_EventListenerManager.Notify<IEventListener::PlayerCraftItem>(&First, &Craft, 2, 1);
	g_EventListenerManager.Notify<IEventListener::PlayerEquipItem>(&First, &Crystal);
	g_EventListenerManager.Notify<IEventListener::PlayerUnequipItem>(&First, &Crystal);
	Crystal.CItem::SetEnchant(4);
	g_EventListenerManager.Notify<IEventListener::PlayerEnchantItem>(&First, &Crystal);
	g_EventListenerManager.Notify<IEventListener::PlayerProfessionLevelUp>(&First, nullptr, 5, 6);
	assert(Run.GetVariable("spawns") == 1 && Run.GetVariable("lost") == 3 && Run.GetVariable("crafted") == 2);
	assert(Run.GetVariable("equipped") == 1 && Run.GetVariable("unequipped") == 1 && Run.GetVariable("enchant") == 4);
	assert(Run.GetVariable("level") == 6 && Run.GetVariable("invalid") == 0);
	CQuestDescription QuestInfo;
	assert(CQuestDescription::Data().try_emplace(7, &QuestInfo).second);
	{
		CPlayerQuest Quest(7, 0);
		g_EventListenerManager.Notify<IEventListener::PlayerQuestChangeState>(&First, &Quest, QuestState::Accepted);
		Run.Tick();
		assert(IsAt("a"));
		g_EventListenerManager.Notify<IEventListener::PlayerQuestChangeState>(&First, &Quest, QuestState::Finished);
		Run.Tick();
		assert(IsAt("done"));
	}
	CQuestDescription::Data().erase(7);
	Run.Stop();

	std::ifstream File(pBlueprint);
	assert(File.good());
	const auto Blueprint = nlohmann::json::parse(File);
	for(int Deaths : {0, 2, 3})
	{
		const int PreviousCompletions = Run.Completions();
		Run.SetBlueprint(Blueprint);
		Run.Start();
		Arena.SpawnPending();
		CPlayerBot* pBoss = nullptr;
		Run.ForEachTagged("boss", [&](CPlayerBot& Bot) { pBoss = &Bot; });
		assert(pBoss && pBoss->GetCharacter());
		TestCharacterHealth::Set(*pBoss->GetCharacter(), 49);
		Run.Tick();
		assert(IsAt("phase2"));
		for(int i = 0; i < 3; ++i)
			Run.Tick();
		assert(pBoss->GetMobInfo().m_Invulnerable && pBoss->GetMobInfo().HasBehaviorFlag(MOBFLAG_BEHAVIOR_POISONOUS));
		if(Deaths == 0)
			Arena.AttackBoss(*pBoss, true);
		Arena.SpawnPending();
		assert(Run.CountTagged("priests") == 3);
		for(int i = 0; i < Deaths; ++i)
			g_EventListenerManager.Notify<IEventListener::CharacterDeath>(&First, nullptr, WEAPON_WORLD);
		if(Deaths == 0)
			Arena.KillTag(Run, "priests");
		else
		{
			Arena.m_pServer->Advance(240);
			Run.Tick();
			assert(IsAt("too_long"));
			Run.Tick();
			assert(IsAt(Deaths == 3 ? "mercy" : "enrage"));
			if(Deaths == 2)
			{
				Run.Tick();
				Arena.SpawnPending();
				assert(Run.CountTagged("reinforcements") == 4);
				Arena.KillTag(Run, "reinforcements");
			}
		}

		for(int i = 0; i < 5 && pBoss->GetMobInfo().m_Invulnerable; ++i)
			Run.Tick();
		assert(!pBoss->GetMobInfo().m_Invulnerable);
		if(Deaths == 0)
		{
			Arena.AttackBoss(*pBoss, false);
			auto* pPlayer = Arena.m_Game.GetPlayerChar(0);
			auto* pTarget = pBoss->GetCharacter();
			TestScenario Restrictions(SCENEKIND_UNIVERSAL);
			Restrictions.Bind(&Arena.m_Game, 73);
			Restrictions.SetParticipants(1);
			const auto Apply = [&](const char* pComponent)
			{
				Restrictions.SetBlueprint({{"steps", {{{"id", "apply"}, {"components", {nlohmann::json::parse(pComponent)}}}}}});
				Restrictions.Start();
				Restrictions.Tick();
			};

			Apply(R"({"type":"moving_disable"})");
			assert(pPlayer->m_Core.m_MovingDisabled);
			Apply(R"({"type":"moving_disable","state":false})");
			assert(!pPlayer->m_Core.m_MovingDisabled);

			Apply(R"({"type":"character_restrictions","movement_disabled":false,"incoming_damage_disabled":true})");
			assert(!pPlayer->m_Core.m_MovingDisabled);
			TestCharacterHealth::Set(*pPlayer, 50);
			assert(!pPlayer->TakeDamage({}, 1, -1, WEAPON_WORLD));
			assert(pPlayer->Health() == 50);
			int TargetHealth = pTarget->Health();
			pTarget->TakeDamage({}, 1, 0, WEAPON_GAME);
			assert(pTarget->Health() == TargetHealth - 1);

			Apply(R"({"type":"character_restrictions","movement_disabled":false,"outgoing_damage_disabled":true})");
			TargetHealth = pTarget->Health();
			pTarget->TakeDamage({}, 1, 0, WEAPON_GAME);
			pTarget->TakeDamage({}, 1, 0, WEAPON_HAMMER);
			assert(pTarget->Health() == TargetHealth);

			Apply(R"({"type":"character_restrictions","movement_disabled":false})");
			pTarget->TakeDamage({}, 1, 0, WEAPON_GAME);
			assert(pTarget->Health() == TargetHealth - 1);

			Apply(R"({"type":"character_restrictions","movement_disabled":false,"fire_disabled":true})");
			pPlayer->m_Input.m_Fire = 1;
			pPlayer->m_LatestInput.m_Fire = 1;
			pPlayer->m_LatestPrevInput.m_Fire = 1;
			TestCharacterHealth::TickWeapons(*pPlayer);
			// the press history must survive the lock: a cleared one is counted as new presses on unlock
			assert(pPlayer->m_LatestInput.m_Fire == 1 && pPlayer->m_LatestPrevInput.m_Fire == 1);
			assert(TestCharacterHealth::AttackTick(*pPlayer) == 0 && TestCharacterHealth::ReloadTimer(*pPlayer) == 0);

			pPlayer->m_LatestInput.m_Fire = 1;
			Apply(R"({"type":"character_restrictions","movement_disabled":false})");
			assert(pPlayer->m_LatestInput.m_Fire == 1);

			TestCharacterHealth::Set(*pPlayer, 40);
			CScenarioTargetExprContext TargetContext(Run, pPlayer->GetPlayer());
			assert(CScenarioExpr::Parse("target_hp == 40", nullptr, false, true)->Eval(TargetContext) == 1);
			assert(CScenarioExpr::Parse("pct(50, target_max_hp)", nullptr, false, true)->Eval(TargetContext) > 0);
			assert(CScenarioExpr::Parse("target_hp_pct > 0 && target_hp_pct <= 100", nullptr, false, true)->Eval(TargetContext) == 1);
		}
		Arena.KillTag(Run, "boss");
		for(int i = 0; i < 5 && Run.IsRunning(); ++i)
			Run.Tick();
		assert(!Run.IsRunning() && Run.GetVariable("deaths") == Deaths);
		assert(Run.Completions() == PreviousCompletions + 1);
		if(Deaths == 0)
			Arena.m_Game.DestroyPlayer(0);
		for(int CID = MAX_PLAYERS; CID < MAX_CLIENTS; ++CID)
		{
			if(auto* pPlayer = Arena.m_Game.GetPlayer(CID); pPlayer && pPlayer->IsMarkedForDestroy())
				Arena.m_Game.DestroyPlayer(CID);
		}
	}
}

static std::vector<CPlayerBot*> TaggedBots(TestArena& Arena, const TestScenario& Run, std::string_view Tag)
{
	std::vector<CPlayerBot*> vBots;
	for(int ClientID = MAX_PLAYERS; ClientID < MAX_CLIENTS; ++ClientID)
	{
		auto* pBot = dynamic_cast<CPlayerBot*>(Arena.m_Game.GetPlayer(ClientID));
		if(pBot && !pBot->IsMarkedForDestroy() && Run.IsTagged(Tag, *pBot))
			vBots.push_back(pBot);
	}
	return vBots;
}

static std::set<std::pair<float, float>> BotPositions(const std::vector<CPlayerBot*>& vBots)
{
	std::set<std::pair<float, float>> Points;
	for(auto* pBot : vBots)
		Points.insert({pBot->GetMobInfo().m_Position.x, pBot->GetMobInfo().m_Position.y});
	return Points;
}

static void TestSpawnOrder(const char* pBlueprint)
{
	TestArena Arena;
	TestScenario Run(SCENEKIND_DUNGEON);
	Run.Bind(&Arena.m_Game, 74);
	Run.SetParticipants(2);
	const auto IsAt = [&](std::string_view Step)
	{
		return Run.GetCurrentStep() && Run.GetCurrentStep()->GetID() == Step;
	};
	const auto Load = [&](const nlohmann::json& Blueprint)
	{
		Run.SetBlueprint(Blueprint);
		Run.Start();
	};

	std::ifstream File(pBlueprint);
	assert(File.good());
	const int PreviousCompletions = Run.Completions();
	Load(nlohmann::json::parse(File));
	Run.Tick();
	// the character of a spawned bot is created on a later tick, so the group is not on the
	// ground yet and `spawned` must keep the step closed
	assert(IsAt("ambush") && Run.CountTagged("guards") == 0 && Run.TagPending("guards") == 4);
	// on_spawn is written into the bot info while the mob still waits for its character
	auto vGuards = TaggedBots(Arena, Run, "guards");
	assert(vGuards.size() == 4);
	for(auto* pBot : vGuards)
	{
		assert(pBot->GetMobInfo().m_Invulnerable);
		assert(pBot->GetMobInfo().HasBehaviorFlag(MOBFLAG_BEHAVIOR_SLEEPY));
	}
	assert(Run.WasTagSpawned("guards") && Run.TagAlive("guards") == 4);
	Arena.SpawnPending();
	assert(Run.TagPending("guards") == 0 && Run.CountTagged("guards") == 4);
	Run.Tick();
	assert(IsAt("shield_down"));
	Run.Tick();
	for(auto* pBot : TaggedBots(Arena, Run, "guards"))
	{
		assert(!pBot->GetMobInfo().m_Invulnerable);
		assert(pBot->GetMobInfo().HasBehaviorFlag(MOBFLAG_BEHAVIOR_SLEEPY));
	}
	// a group that already stood on the ground stays spawned after it is killed
	Arena.KillTag(Run, "guards");
	Run.Tick();
	assert(Run.TagPending("guards") == 0);
	for(int i = 0; i < 5 && Run.IsRunning(); ++i)
		Run.Tick();
	assert(!Run.IsRunning() && Run.Completions() == PreviousCompletions + 1);
	Arena.DestroyMarkedBots();

	Load(nlohmann::json::parse(R"({"steps":[
		{"id":"hold","components":[{"type":"mob_condition","tag":"ghosts","spawned":true,"pass_step_id":"ready"}]},
		{"id":"ready","components":[{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	assert(IsAt("hold") && Run.TagPending("ghosts") == 0);
	Run.Stop();

	// the reading of the old gates: a mob without a character still counts as alive, so
	// `any_alive` opens the step while nothing stands on the ground yet
	Load(nlohmann::json::parse(R"({"steps":[
		{"id":"call","components":[{"type":"spawn_mobs","tag":"wave","mobs":[{"bot_id":52,"count":2}]},
			{"type":"mob_condition","tag":"wave","any_alive":true,"pass_step_id":"wrong"}]},
		{"id":"wrong","components":[{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	assert(IsAt("wrong"));
	Run.Stop();
	Arena.DestroyMarkedBots();

	Load(nlohmann::json::parse(R"({"steps":[
		{"id":"call","components":[{"type":"spawn_mobs","tag":"wave","mobs":[{"bot_id":52,"count":2}]},
			{"type":"mob_condition","tag":"wave","spawned":true,"pass_step_id":"ground"}]},
		{"id":"ground","components":[{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	assert(IsAt("call") && Run.TagPending("wave") == 2);
	Arena.SpawnPending();
	Run.Tick();
	assert(IsAt("ground"));
	Run.Stop();
	Arena.DestroyMarkedBots();

	// a spawn that produced no bot at all keeps the gate closed: only a timeout can leave the step
	Load(nlohmann::json::parse(R"({"steps":[
		{"id":"call","timeout":2,"timeout_step_id":"empty","components":[
			{"type":"spawn_mobs","tag":"void","mobs":[{"bot_id":777}]},
			{"type":"mob_condition","tag":"void","spawned":true,"pass_step_id":"ground"}]},
		{"id":"ground","components":[{"type":"wait","duration":100}]},
		{"id":"empty","components":[{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	assert(IsAt("call") && Run.TagPending("void") == 0);
	Arena.m_pServer->Advance(2);
	Run.Tick();
	assert(IsAt("empty"));
	Run.Stop();

	// all_of plus a wait keeps the step open: its own spawn would end a plain step and despawn
	// the step-kept groups before the checks below can read them
	Load(nlohmann::json::parse(R"({"steps":[{"id":"call","completion_logic":"all_of","components":[
		{"type":"spawn_mobs","tag":"shielded","on_spawn":{"invulnerable":true,"behavior":["slower","neutral"]},
			"mobs":[{"bot_id":52,"count":1}]},
		{"type":"spawn_mobs","tag":"plain","mobs":[{"bot_id":52,"count":1}]},
		{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	const auto vShielded = TaggedBots(Arena, Run, "shielded");
	const auto vPlain = TaggedBots(Arena, Run, "plain");
	assert(vShielded.size() == 1 && vPlain.size() == 1);
	assert(vShielded[0]->GetMobInfo().m_Invulnerable);
	assert(vShielded[0]->GetMobInfo().HasBehaviorFlag(MOBFLAG_BEHAVIOR_SLOWER | MOBFLAG_BEHAVIOR_NEUTRAL));
	assert(!vPlain[0]->GetMobInfo().m_Invulnerable);
	Run.Stop();
	Arena.DestroyMarkedBots();

	// a malformed on_spawn is rejected with the blueprint instead of being ignored
	Load(nlohmann::json::parse(R"({"steps":[{"id":"call","components":[
		{"type":"spawn_mobs","tag":"bad","on_spawn":true,"mobs":[{"bot_id":52}]}]}]})"));
	assert(!Run.IsRunning());
}

static void TestMobPositions(const char* pBlueprint)
{
	TestArena Arena;
	TestScenario Run(SCENEKIND_DUNGEON);
	Run.Bind(&Arena.m_Game, 75);
	Run.SetParticipants(2);
	const auto IsAt = [&](std::string_view Step)
	{
		return Run.GetCurrentStep() && Run.GetCurrentStep()->GetID() == Step;
	};
	const auto Load = [&](const nlohmann::json& Blueprint)
	{
		Run.SetBlueprint(Blueprint);
		Run.Start();
	};

	std::ifstream File(pBlueprint);
	assert(File.good());
	const int PreviousCompletions = Run.Completions();
	Load(nlohmann::json::parse(File));
	Run.Tick();
	assert(IsAt("posts") && Run.TagPending("posts") == 3);
	const std::set<std::pair<float, float>> Posts {{1200.f, 300.f}, {2650.f, 800.f}, {2150.f, 940.f}};
	assert(BotPositions(TaggedBots(Arena, Run, "posts")) == Posts);
	Arena.SpawnPending();
	Run.Tick();
	assert(IsAt("taken"));
	Arena.KillTag(Run, "posts");
	for(int i = 0; i < 5 && Run.IsRunning(); ++i)
		Run.Tick();
	assert(!Run.IsRunning() && Run.Completions() == PreviousCompletions + 1);
	Arena.DestroyMarkedBots();

	// without position and offset the mob keeps the step point; an offset alone moves (0, 0)
	Load(nlohmann::json::parse(R"({"steps":[{"id":"posts","completion_logic":"all_of","components":[
		{"type":"spawn_mobs","tag":"legacy","position":{"x":100,"y":200},"mobs":[{"bot_id":51,"count":2}]},
		{"type":"spawn_mobs","tag":"nomad","mobs":[{"bot_id":52,"offset":{"x":-40,"y":12}}]},
		{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	assert(Run.TagPending("legacy") == 2 && Run.TagPending("nomad") == 1);
	const std::set<std::pair<float, float>> Legacy {{100.f, 200.f}};
	const std::set<std::pair<float, float>> Nomad {{-40.f, 12.f}};
	assert(BotPositions(TaggedBots(Arena, Run, "legacy")) == Legacy);
	assert(BotPositions(TaggedBots(Arena, Run, "nomad")) == Nomad);
	Run.Stop();

	// a coordinate is a vector: a bare number is rejected with the blueprint
	Load(nlohmann::json::parse(R"({"steps":[{"id":"posts","components":[
		{"type":"spawn_mobs","tag":"bad","mobs":[{"bot_id":52,"position":120}]}]}]})"));
	assert(!Run.IsRunning());
}

static void TestPinCounter(const char* pBlueprint)
{
	TestArena Arena;
	TestScenario Run(SCENEKIND_DUNGEON);
	Run.Bind(&Arena.m_Game, 76);
	Run.SetParticipants(2);
	const auto IsAt = [&](std::string_view Step)
	{
		return Run.GetCurrentStep() && Run.GetCurrentStep()->GetID() == Step;
	};
	// a held mob may neither walk away nor drift: the freeze is the hard, pinned kind
	const auto Held = [](CPlayerBot* pBot)
	{
		auto* pChr = pBot->GetCharacter();
		return pChr && pChr->m_Core.m_PositionPinned && pChr->m_Core.m_MovingDisabled;
	};
	const auto Free = [](CPlayerBot* pBot)
	{
		auto* pChr = pBot->GetCharacter();
		return pChr && !pChr->m_Core.m_PositionPinned && !pChr->m_Core.m_MovingDisabled;
	};
	const auto Clean = [&]
	{
		if(Run.IsRunning())
			Run.Stop();
		Arena.DestroyMarkedBots();
	};
	//! One tick of the run, with the mob characters of the current step created before it.
	const auto Step = [&]
	{
		Arena.SpawnPending();
		Arena.m_pServer->Advance(1);
		Run.Tick();
	};
	const auto Pump = [&](int MaxSeconds, std::string_view Want)
	{
		for(int i = 0; i < MaxSeconds && !IsAt(Want); ++i)
			Step();
		return IsAt(Want);
	};

	std::ifstream File(pBlueprint);
	assert(File.good());
	const auto Blueprint = nlohmann::json::parse(File);
	const int PreviousCompletions = Run.Completions();

	// --- the two attacks of the volley step hold the same pack ---
	Run.SetBlueprint(Blueprint);
	Run.Start();
	assert(Pump(20, "volley"));
	auto vWolves = TaggedBots(Arena, Run, "wolves");
	assert(vWolves.size() == 3);
	// every mob is held at the spot where the round that took it started
	std::map<int, vec2> HeldPos;
	for(auto* pBot : vWolves)
		HeldPos[pBot->GetCID()] = pBot->GetCharacter()->GetPos();
	// the two attacks wind up and rest alternately, so every second has to find the pack pinned
	for(int i = 0; i < 4; ++i)
	{
		Step();
		for(auto* pBot : TaggedBots(Arena, Run, "wolves"))
		{
			assert(Held(pBot));
			assert(pBot->GetMobInfo().m_Invulnerable);
		}
	}
	// a mob that dies mid-round leaves its pins behind with it, the others keep theirs
	vWolves[0]->KillCharacter(WEAPON_WORLD);
	Step();
	auto vLeft = TaggedBots(Arena, Run, "wolves");
	assert(vLeft.size() == 2);
	for(auto* pBot : vLeft)
		assert(Held(pBot) && pBot->GetCharacter()->GetPos() == HeldPos[pBot->GetCID()]);
	// the volley closes as soon as both attacks are through: the pack has to be back to normal
	assert(Pump(30, "after"));
	for(auto* pBot : TaggedBots(Arena, Run, "wolves"))
	{
		assert(Free(pBot));
		assert(!pBot->GetMobInfo().m_Invulnerable);
	}
	// the pack is still standing, so the run leaves through the failure of the fixture
	for(int i = 0; i < 60 && Run.IsRunning(); ++i)
		Step();
	assert(!Run.IsRunning() && Run.Completions() == PreviousCompletions);
	Clean();

	// --- the same volley again: a leaked pin would hold the pack past its attacks ---
	Run.SetBlueprint(Blueprint);
	Run.Start();
	assert(Pump(20, "volley"));
	assert(TaggedBots(Arena, Run, "wolves").size() == 3);
	for(int i = 0; i < 4 && IsAt("volley"); ++i)
	{
		Step();
		for(auto* pBot : TaggedBots(Arena, Run, "wolves"))
			assert(Held(pBot));
	}
	assert(Pump(30, "after"));
	for(auto* pBot : TaggedBots(Arena, Run, "wolves"))
	{
		assert(Free(pBot));
		assert(!pBot->GetMobInfo().m_Invulnerable);
	}
	Clean();

	// --- the step leaves while an attack still holds its mobs ---
	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
		{"id":"call","timeout":20,"timeout_step_id":"held","components":[{"type":"spawn_mobs","tag":"pack","keep":"scenario",
				"radius":64,"position":{"x":2440,"y":900},"mobs":[{"bot_id":52,"count":2}]},
			{"type":"mob_condition","tag":"pack","spawned":true,"pass_step_id":"held"}]},
		{"id":"held","completion_logic":"all_of","timeout":3,"timeout_step_id":"done","components":[
			{"type":"mob_attack","tag":"pack","shape":"circle","freeze":true,"anchor":"position",
				"position":{"x":2400,"y":900},"radius":300,"prepare":20,"damage":1},
			{"type":"mob_control","tag":"pack","behavior":["slower"]}]},
		{"id":"done","components":[{"type":"wait","duration":100}]}]})"));
	Run.Start();
	assert(Pump(20, "held"));
	Step();
	auto vPack = TaggedBots(Arena, Run, "pack");
	assert(vPack.size() == 2);
	for(auto* pBot : vPack)
		assert(Held(pBot));
	assert(Pump(30, "done"));
	for(auto* pBot : TaggedBots(Arena, Run, "pack"))
	{
		// the mobs are let go where they stand, they are neither despawned nor healed back
		assert(Free(pBot));
		assert(pBot->GetCharacter()->IsAlive());
		assert(pBot->GetMobInfo().HasBehaviorFlag(MOBFLAG_BEHAVIOR_SLOWER));
	}
	Clean();

	// --- an attack without a freeze only shields, and hands the shield back ---
	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
		{"id":"call","timeout":20,"timeout_step_id":"guard","components":[{"type":"spawn_mobs","tag":"seal","keep":"scenario",
				"radius":32,"on_spawn":{"invulnerable":true},"position":{"x":2400,"y":900},
				"mobs":[{"bot_id":52,"count":1}]},
			{"type":"mob_condition","tag":"seal","spawned":true,"pass_step_id":"guard"}]},
		{"id":"guard","completion_logic":"all_of","timeout":6,"timeout_step_id":"gone","components":[
			{"type":"mob_attack","tag":"seal","shape":"circle","radius":300,"anchor":"position",
				"position":{"x":2400,"y":900},"prepare":3,"damage":1,"invulnerable":"false"},
			{"type":"wait","duration":100}]},
		{"id":"gone","components":[{"type":"wait","duration":100}]}]})"));
	Run.Start();
	assert(Pump(20, "guard"));
	auto vSeal = TaggedBots(Arena, Run, "seal");
	assert(vSeal.size() == 1);
	Step();
	for(int i = 0; i < 2; ++i)
	{
		Step();
		assert(!vSeal[0]->GetMobInfo().m_Invulnerable);
		assert(Free(vSeal[0]));
	}
	assert(IsAt("guard"));
	// once the attack is through, the mob is sealed again: the shield was taken once, given back once
	assert(Pump(20, "gone"));
	assert(vSeal[0]->GetMobInfo().m_Invulnerable);
	Clean();
}

static void TestMobHealth(const char* pBlueprint)
{
	TestArena Arena;
	TestScenario Run(SCENEKIND_DUNGEON);
	Run.Bind(&Arena.m_Game, 77);
	Run.SetParticipants(2);
	const auto IsAt = [&](std::string_view Step)
	{
		return Run.GetCurrentStep() && Run.GetCurrentStep()->GetID() == Step;
	};
	const auto Load = [&](const nlohmann::json& Blueprint)
	{
		Run.SetBlueprint(Blueprint);
		Run.Start();
	};
	const auto Clean = [&]
	{
		if(Run.IsRunning())
			Run.Stop();
		Arena.DestroyMarkedBots();
	};

	std::ifstream File(pBlueprint);
	assert(File.good());
	const int PreviousCompletions = Run.Completions();
	Load(nlohmann::json::parse(File));
	Run.Tick();
	Arena.SpawnPending();
	Run.Tick();
	CPlayerBot* pBoss = nullptr;
	Run.ForEachTagged("boss", [&](CPlayerBot& Bot) { pBoss = &Bot; });
	assert(pBoss && pBoss->GetCharacter());
	assert(pBoss->GetMaxHealth() == 100);
	CCharacter* pBefore = pBoss->GetCharacter();
	TestCharacterHealth::Set(*pBefore, 30);
	Run.Tick();
	assert(IsAt("phase2"));
	Run.Tick();
	// the phase writes the health of the same character: no respawn, so no fresh target either
	assert(pBoss->GetCharacter() == pBefore);
	assert(pBefore->Health() == 50 && pBoss->GetHealth() == 50);
	assert(pBoss->GetMobInfo().HasBehaviorFlag(MOBFLAG_BEHAVIOR_POISONOUS));
	assert(Run.TagHealth("boss") == 50);
	Run.Tick();
	assert(IsAt("phase2"));
	Arena.KillTag(Run, "boss");
	for(int i = 0; i < 5 && Run.IsRunning(); ++i)
		Run.Tick();
	assert(!Run.IsRunning() && Run.Completions() == PreviousCompletions + 1);
	Clean();

	// the same character is healed back to its own maximum
	Load(nlohmann::json::parse(R"({"steps":[
		{"id":"arena","components":[{"type":"spawn_mobs","tag":"boss","keep":"scenario","radius":64,
			"position":{"x":2400,"y":900},"mobs":[{"bot_id":51,"count":1,"boss":true}]},
			{"type":"mob_condition","tag":"boss","spawned":true,"pass_step_id":"wound"}]},
		{"id":"wound","components":[{"type":"mob_condition","tag":"boss","hp_below_percent":50,"pass_step_id":"full"}]},
		{"id":"full","components":[{"type":"mob_control","tag":"boss","hp_percent":100},
			{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	Arena.SpawnPending();
	Run.Tick();
	assert(IsAt("wound"));
	CPlayerBot* pHealed = nullptr;
	Run.ForEachTagged("boss", [&](CPlayerBot& Bot) { pHealed = &Bot; });
	assert(pHealed && pHealed->GetCharacter());
	CCharacter* pWounded = pHealed->GetCharacter();
	TestCharacterHealth::Set(*pWounded, 12);
	assert(Run.TagHealth("boss") == 12);
	Run.Tick();
	assert(IsAt("full"));
	assert(pHealed->GetCharacter() == pWounded);
	assert(pWounded->Health() == 100 && Run.TagHealth("boss") == 100);
	Clean();

	// a percent of a mob with another maximum stays a percent of its own, and may come from a variable
	Load(nlohmann::json::parse(R"({"steps":[
		{"id":"arena","components":[{"type":"spawn_mobs","tag":"big","keep":"scenario","radius":64,
			"position":{"x":2400,"y":900},"mobs":[{"bot_id":51,"count":1}]},
			{"type":"mob_condition","tag":"big","spawned":true,"pass_step_id":"quarter"}]},
		{"id":"quarter","components":[{"type":"set_variable","variable":"wound","value":25},
			{"type":"mob_control","tag":"big","hp_percent":"${wound}"},
			{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	Arena.SpawnPending();
	CPlayerBot* pBig = nullptr;
	Run.ForEachTagged("big", [&](CPlayerBot& Bot) { pBig = &Bot; });
	assert(pBig && pBig->GetCharacter());
	pBig->InitBasicStats(400, 0, 400, 0);
	TestCharacterHealth::Set(*pBig->GetCharacter(), 400);
	Run.Tick();
	assert(IsAt("quarter"));
	assert(pBig->GetCharacter()->Health() == 100 && Run.TagHealth("big") == 25);
	Clean();

	// 0 kills through the normal death, so the death triggers of the run still count it
	Load(nlohmann::json::parse(R"({"triggers":[
		{"event":"CharacterDeath","filter":{"tag":"doomed"},"do":{"variable":"killed","operation":"add","value":1}}],
		"steps":[
		{"id":"arena","components":[{"type":"spawn_mobs","tag":"doomed","keep":"scenario","radius":64,
			"position":{"x":2400,"y":900},"mobs":[{"bot_id":52,"count":2}]},
			{"type":"mob_condition","tag":"doomed","spawned":true,"pass_step_id":"die"}]},
		{"id":"die","components":[{"type":"mob_control","tag":"doomed","hp_percent":0},
			{"type":"mob_condition","tag":"doomed","all_dead":true,"pass_step_id":"gone"}]},
		{"id":"gone","components":[{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	Arena.SpawnPending();
	Run.Tick();
	Run.Tick();
	assert(IsAt("gone"));
	assert(Run.GetVariable("killed") == 2);
	Clean();

	// a group with no character yet keeps its health: `spawned` is the gate that waits for it
	Load(nlohmann::json::parse(R"({"steps":[
		{"id":"early","completion_logic":"all_of","components":[
			{"type":"spawn_mobs","tag":"fresh","keep":"scenario","radius":64,"position":{"x":2400,"y":900},
				"mobs":[{"bot_id":52,"count":1}]},
			{"type":"mob_control","tag":"fresh","hp_percent":50},
			{"type":"wait","duration":100}]}]})"));
	Run.Tick();
	// one-shot components run once, they do not adopt the characters that arrive later
	Arena.SpawnPending();
	Run.Tick();
	auto vFresh = TaggedBots(Arena, Run, "fresh");
	assert(vFresh.size() == 1 && vFresh[0]->GetCharacter());
	assert(vFresh[0]->GetCharacter()->Health() == 100);
	Clean();

	// a percent is a percent: a literal outside 0..100 rejects the blueprint
	Load(nlohmann::json::parse(R"({"steps":[{"id":"a","components":[
		{"type":"mob_control","tag":"boss","hp_percent":150}]}]})"));
	assert(!Run.IsRunning());
	Load(nlohmann::json::parse(R"({"steps":[{"id":"a","components":[
		{"type":"mob_control","tag":"boss","hp_percent":-5}]}]})"));
	assert(!Run.IsRunning());
}

static void TestCutsceneTiming()
{
	TestArena Arena;
	Arena.m_Game.OnClientConnected(0);
	auto* pPlayer = Arena.m_Game.GetPlayer(0);
	auto* pCharacter = new(0) CCharacter(&Arena.m_Game.m_World);
	pCharacter->Spawn(pPlayer, vec2(16, 16));
	TestPlayerCharacter::Attach(*pPlayer, pCharacter);
	TestScenario Run(SCENEKIND_UNIVERSAL);
	Run.Bind(&Arena.m_Game, 74);
	Run.SetParticipants(1);
	Run.SetParticipantActive(0, true);
	Run.SetBlueprint(nlohmann::json::parse(R"({
		"groups": [{"id":"intro","steps":["intro"],"cutscene":true}],
		"steps": [
			{"id":"intro","delay_s":3,"components":[
				{"type":"cinematic","on":true},
				{"type":"cinematic","on":true},
				{"type":"set_variable","variable":"beat","value":1},
				{"type":"cinematic","on":false,"at":1.5},
				{"type":"set_variable","variable":"beat","value":2,"at":1.5},
				{"type":"set_variable","variable":"beat","value":3,"at":3}
			]},
			{"id":"after","components":[{"type":"set_variable","variable":"after","value":1}]}
		]
	})"));
	pCharacter->SetScenarioMovementDisabled(true);
	Run.Start();
	assert(pCharacter->IsCinematic() && Run.GetVariable("beat") == 1);
	assert(pPlayer->HandleCutsceneVote(-1));
	assert(Run.GetCurrentStep()->GetID() == "intro");

	const int Half = Arena.m_pServer->TickSpeed() * 3 / 2;
	Arena.m_pServer->AdvanceTicks(Half - 1);
	Run.Tick();
	assert(Run.GetVariable("beat") == 1);
	Arena.m_pServer->AdvanceTicks(1);
	Run.Tick();
	assert(Run.GetVariable("beat") == 2 && pCharacter->IsCinematic());
	assert(pPlayer->HandleCutsceneVote(1));
	assert(Run.GetCurrentStep()->GetID() == "after" && Run.GetVariable("after") == 1);
	assert(!pCharacter->IsCinematic() && pCharacter->IsScenarioMovementDisabled());
	Run.Stop();

	Run.Start();
	Arena.m_pServer->AdvanceTicks(Half);
	Run.Tick();
	assert(Run.GetVariable("beat") == 2);
	Arena.m_pServer->AdvanceTicks(Half);
	Run.Tick();
	assert(Run.GetVariable("beat") == 3 && Run.GetVariable("after") == 1 && !pCharacter->IsCinematic());
	Run.Stop();
	Arena.m_Game.DestroyPlayer(0);
}

static void TestCutsceneVotesAndCamera()
{
	TestArena Arena;
	TestScenario Run(SCENEKIND_DUNGEON);
	Run.Bind(&Arena.m_Game, 75);
	Run.SetParticipants(4);
	for(int ClientID = 0; ClientID < 4; ++ClientID)
	{
		Arena.m_Game.OnClientConnected(ClientID);
		auto* pPlayer = Arena.m_Game.GetPlayer(ClientID);
		auto* pCharacter = new(ClientID) CCharacter(&Arena.m_Game.m_World);
		pCharacter->Spawn(pPlayer, vec2(16, 16));
		TestPlayerCharacter::Attach(*pPlayer, pCharacter);
		Run.SetParticipantActive(ClientID, true);
	}
	const auto Reply = [&](int ClientID, const char* pAnswer)
	{
		g_EventListenerManager.Notify<IEventListener::PlayerChat>(Arena.m_Game.GetPlayer(ClientID), pAnswer);
	};
	auto Choice = nlohmann::json::parse(R"({"steps":[
		{"id":"choice","components":[{"type":"choice","mode":"vote","timeout":5,"tie_break":"first","fail_step_id":"tie",
			"options":[{"label":"A","variable":"pick","value":1,"step_id":"a"},
				{"label":"B","variable":"pick","value":2,"step_id":"b"}]}]},
		{"id":"a","delay_s":1},{"id":"b","delay_s":1},{"id":"tie","delay_s":1}
	]})");
	Run.SetBlueprint(Choice);
	Run.Start();
	Reply(0, "2");
	Reply(0, "1");
	Reply(1, "1");
	Reply(2, "1");
	Reply(3, "2");
	assert(Run.GetVariable("pick") == 0);
	Arena.m_pServer->Advance(5);
	Run.Tick();
	assert(Run.GetCurrentStep()->GetID() == "a" && Run.GetVariable("pick") == 1);
	Run.Stop();

	Run.SetBlueprint(Choice);
	Run.Start();
	Reply(0, "1");
	Reply(1, "1");
	Reply(2, "2");
	Reply(3, "2");
	Run.SetParticipantActive(0, false);
	Arena.m_pServer->Advance(5);
	Run.Tick();
	assert(Run.GetCurrentStep()->GetID() == "b" && Run.GetVariable("pick") == 2);
	Run.Stop();

	Choice["steps"][0]["components"][0]["tie_break"] = "fail_step";
	Run.SetBlueprint(Choice);
	Run.Start();
	Arena.m_pServer->Advance(5);
	Run.Tick();
	assert(Run.GetCurrentStep()->GetID() == "tie" && Run.GetVariable("pick") == 0);
	Run.Stop();

	Run.SetParticipants(1);
	Run.SetParticipantActive(0, true);
	Run.SetBlueprint(Choice);
	Run.Start();
	Reply(0, "2");
	Run.Tick();
	assert(Run.GetCurrentStep()->GetID() == "b" && Run.GetVariable("pick") == 2);
	Run.Stop();

	Run.SetParticipants(4);
	const auto F3Cutscene = nlohmann::json::parse(R"({
		"groups":[{"id":"intro","steps":["intro","tour"],"cutscene":true}],
		"steps":[{"id":"intro","delay_s":1},{"id":"tour","delay_s":120},{"id":"next","delay_s":1}]
	})");
	Run.SetBlueprint(F3Cutscene);
	Run.Start();
	assert(Arena.m_Game.GetPlayer(0)->HandleCutsceneVote(-1));
	assert(Arena.m_Game.GetPlayer(0)->HandleCutsceneVote(1));
	assert(Arena.m_Game.GetPlayer(0)->HandleCutsceneVote(1));
	Arena.m_pServer->Advance(31);
	Run.Tick();
	Arena.m_pServer->Advance(30);
	Run.Tick();
	assert(Run.GetCurrentStep()->GetID() == "tour");
	assert(Arena.m_Game.GetPlayer(1)->HandleCutsceneVote(1));
	assert(Run.GetCurrentStep()->GetID() == "tour");
	assert(Arena.m_Game.GetPlayer(2)->HandleCutsceneVote(1));
	assert(Run.GetCurrentStep()->GetID() == "next");
	assert(!Arena.m_Game.GetPlayer(0)->HandleCutsceneVote(-1));
	Run.Stop();

	Run.SetParticipants(1);
	Run.SetBlueprint(F3Cutscene);
	Run.Start();
	assert(Arena.m_Game.GetPlayer(0)->HandleCutsceneVote(1));
	assert(Run.GetCurrentStep()->GetID() == "next");
	Run.Stop();

	Run.SetParticipants(1);
	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"camera","components":[
		{"type":"camera","keys":[{"pos":{"x":0,"y":0},"t":0},{"pos":{"x":100,"y":0},"t":1,"ease":"ease_in"},
			{"pos":{"x":200,"y":100},"t":2},{"pos":{"x":300,"y":100},"t":3}],"restore_seconds":1}
	]},{"id":"after","delay_s":1}]})"));
	auto& View = Arena.m_Game.GetPlayer(0)->LockedView();
	Run.Start();
	assert(View.GetCurrentView()->x == 0.f);
	Arena.m_pServer->AdvanceTicks(Arena.m_pServer->TickSpeed() / 2);
	Run.Tick();
	assert(View.GetCurrentView()->x == 25.f && Arena.m_Game.GetPlayer(0)->m_ViewPos.x == 25.f);
	Arena.m_pServer->AdvanceTicks(Arena.m_pServer->TickSpeed() / 2);
	Run.Tick();
	assert(View.GetCurrentView()->x == 100.f);
	Arena.m_pServer->Advance(1);
	Run.Tick();
	assert(View.GetCurrentView() == vec2(200, 100));
	Arena.m_pServer->Advance(1);
	Run.Tick();
	assert(View.GetCurrentView() == vec2(300, 100));
	Arena.m_pServer->AdvanceTicks(2);
	Run.Tick();
	assert(Run.GetCurrentStep()->GetID() == "after" && View.GetCurrentView()->x == 300.f);
	const int Speed = Arena.m_pServer->TickSpeed();
	for(int i = 1; i <= Speed; ++i)
	{
		vec2 PlayerPos(0, 0);
		View.Tick(Speed, PlayerPos);
		if(i == Speed / 2)
			assert(PlayerPos.x == 150.f);
	}
	assert(!View.GetCurrentView());
	Run.Stop();

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
		{"id":"actor","components":[{"type":"actor_create","tag":"guide","bot_id":51,"position":{"x":64,"y":64}}]},
		{"id":"follow","components":[{"type":"camera","follow_tag":"guide","keys":[
			{"pos":{"x":16,"y":-8},"t":0},{"pos":{"x":16,"y":-8},"t":2}]}]}
	]})"));
	Run.Start();
	Arena.SpawnPending();
	Run.Tick();
	auto* pActor = Run.FindActor("guide");
	assert(pActor && pActor->GetCharacter());
	for(const auto& Position : {vec2(80, 80), vec2(160, 112)})
	{
		pActor->GetCharacter()->ChangePosition(Position);
		Arena.m_pServer->AdvanceTicks(1);
		Run.Tick();
		const auto Camera = View.GetCurrentView();
		assert(Camera && Camera->x == Position.x + 16.f && Camera->y == Position.y - 8.f);
	}
	Run.Stop();
	for(int ClientID = 0; ClientID < 4; ++ClientID)
		Arena.m_Game.DestroyPlayer(ClientID);
}

static void TestCameraStability()
{
	TestArena Arena;
	Arena.m_Game.OnClientConnected(0);
	auto* pPlayer = Arena.m_Game.GetPlayer(0);
	auto* pCharacter = new(0) CCharacter(&Arena.m_Game.m_World);
	pCharacter->Spawn(pPlayer, vec2(16, 16));
	TestPlayerCharacter::Attach(*pPlayer, pCharacter);
	TestScenario Run(SCENEKIND_UNIVERSAL);
	Run.Bind(&Arena.m_Game, 98);
	Run.SetParticipants(1);
	Run.SetParticipantActive(0, true);
	auto& View = pPlayer->LockedView();
	const int Speed = Arena.m_pServer->TickSpeed();

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"follow","delay_s":5,"components":[
		{"type":"follow_camera","position":{"x":128,"y":64},"execution_time":250}]}]})"));
	Run.Start();
	Run.Tick();
	vec2 PlayerView(16, 16);
	View.Tick(Speed, PlayerView);
	assert(View.GetCurrentView());
	for(int i = 0; i < 5; ++i)
	{
		View.Reset(); // A legacy camera release must not steal the scenario's view.
		Arena.m_pServer->AdvanceTicks(1);
		Run.Tick();
		PlayerView = vec2(16, 16);
		View.Tick(Speed, PlayerView);
		assert(View.GetCurrentView());
	}
	Run.Stop();
	for(int i = 0; i < Speed; ++i)
	{
		PlayerView = vec2(16, 16);
		View.Tick(Speed, PlayerView);
	}
	assert(!View.GetCurrentView());

	Run.SetBlueprint(nlohmann::json::parse(R"({"groups":[{"id":"intro","steps":["scene"],"cutscene":true}],
		"steps":[{"id":"scene","components":[{"type":"camera","keys":[
			{"pos":{"x":64,"y":32},"t":0},{"pos":{"x":128,"y":32},"t":10}]}]},
			{"id":"after","delay_s":1}]})"));
	Run.Start();
	assert(View.GetCurrentView() && View.GetCurrentView()->x == 64.f);
	assert(pPlayer->HandleCutsceneVote(1));
	assert(Run.GetCurrentStep()->GetID() == "after");
	for(int i = 0; i < Speed; ++i)
	{
		PlayerView = vec2(16, 16);
		View.Tick(Speed, PlayerView);
	}
	assert(!View.GetCurrentView());
	Run.Stop();

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"scene","components":[
		{"type":"camera","follow_tag":"late","keys":[{"pos":{"x":16,"y":0},"t":0},
			{"pos":{"x":116,"y":0},"t":2}]},
		{"type":"actor_create","tag":"late","bot_id":51,"position":{"x":64,"y":64},"at":1}
	]}]})"));
	Run.Start();
	Run.Tick();
	assert(!View.GetCurrentView());
	Arena.m_pServer->AdvanceTicks(Speed);
	Run.Tick();
	assert(!View.GetCurrentView());
	Arena.SpawnPending();
	Arena.m_pServer->AdvanceTicks(1);
	Run.Tick();
	const auto Camera = View.GetCurrentView();
	assert(Camera && Camera->x == 80.f && Camera->y == 64.f);
	Arena.m_pServer->AdvanceTicks(Speed);
	Run.Tick();
	assert(Run.IsRunning() && std::abs(View.GetCurrentView()->x - (80.f + 100.f / 1.5f)) < 0.001f);
	Arena.m_pServer->AdvanceTicks(Speed / 2);
	Run.Tick();
	assert(View.GetCurrentView() == vec2(180, 64));
	Run.Stop();
	for(int i = 0; i < Speed; ++i)
	{
		PlayerView = vec2(16, 16);
		View.Tick(Speed, PlayerView);
	}
	assert(!View.GetCurrentView());

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"scene","components":[
		{"type":"camera","follow_tag":"absent","keys":[{"pos":{"x":16,"y":0},"t":0},
			{"pos":{"x":116,"y":0},"t":1}]}]}]})"));
	Run.Start();
	assert(!View.GetCurrentView());
	Arena.m_pServer->Advance(1);
	Run.Tick();
	assert(!Run.IsRunning() && !View.GetCurrentView());
	Arena.m_Game.DestroyPlayer(0);
}

static void TestCameraRoutes()
{
	TestArena Arena;
	Arena.m_Game.OnClientConnected(0);
	auto* pPlayer = Arena.m_Game.GetPlayer(0);
	const vec2 Home(16, 16);
	auto* pCharacter = new(0) CCharacter(&Arena.m_Game.m_World);
	pCharacter->Spawn(pPlayer, Home);
	TestPlayerCharacter::Attach(*pPlayer, pCharacter);
	pPlayer->m_ViewPos = Home;
	TestScenario Run(SCENEKIND_UNIVERSAL);
	Run.Bind(&Arena.m_Game, 99);
	Run.SetParticipants(1);
	Run.SetParticipantActive(0, true);
	auto& View = pPlayer->LockedView();
	const int Speed = Arena.m_pServer->TickSpeed();
	const int Limit = Speed + Speed / 2;
	const auto Advance = [&](int Ticks)
	{
		for(int i = 0; i < Ticks; ++i)
		{
			Arena.m_pServer->AdvanceTicks(1);
			pPlayer->m_ViewPos = Home;
			View.Tick(Speed, pPlayer->m_ViewPos);
			Run.Tick();
			assert(!View.GetCurrentView() || View.GetCurrentView() == pPlayer->m_ViewPos);
		}
	};

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"scene","completion_logic":"sequential","components":[
		{"type":"follow_camera","position":{"x":20016,"y":16},"smooth":true,"execution_time":10},
		{"type":"follow_camera","position":{"x":-20016,"y":16},"smooth":true,"execution_time_s":0.2},
		{"type":"follow_camera","position":{"x":42,"y":38},"smooth":false,"execution_time":5}
	]}]})"));
	Run.Start();
	assert(View.GetCurrentView() == Home);
	for(float Target : {20016.f, -20016.f})
	{
		const float From = pPlayer->m_ViewPos.x;
		float Previous = From;
		for(int Tick = 1; Tick <= Limit; ++Tick)
		{
			View.ViewLock(vec2(10, 20));
			View.Reset();
			Advance(1);
			const float x = pPlayer->m_ViewPos.x;
			assert(Run.IsRunning() && pPlayer->m_ViewPos.y == Home.y);
			assert(Target > From ? x > Previous && x <= Target : x < Previous && x >= Target);
			Previous = x;
		}
		assert(pPlayer->m_ViewPos.x == Target);
		Advance(9);
		assert(pPlayer->m_ViewPos.x == Target && Run.IsRunning());
		Advance(1);
	}
	assert(View.GetCurrentView() == vec2(42, 38));
	Advance(4);
	assert(Run.IsRunning() && View.GetCurrentView() == vec2(42, 38));
	Advance(1);
	assert(!Run.IsRunning());
	Advance(1);
	assert(!View.GetCurrentView() && pPlayer->m_ViewPos == Home);

	for(const char* pMode : {"track", "legacy"})
	{
		auto Blueprint = nlohmann::json::parse(R"({"steps":[{"id":"scene","components":[
			{"type":"camera","execution_time":12,"restore_seconds":0,"keys":[
				{"pos":{"x":16,"y":16},"t":0},
				{"pos":{"x":116,"y":16},"t":1,"ease":"ease_out"},
				{"pos":{"x":116,"y":116},"t":2,"ease":"ease_in_out"},
				{"pos":{"x":16,"y":116},"t":3,"ease":"linear"}]}
		]}]})");
		Blueprint["steps"][0]["components"][0]["mode"] = pMode;
		Run.SetBlueprint(Blueprint);
		Run.Start();
		Advance(Speed / 2);
		assert(View.GetCurrentView() == vec2(91, 16));
		Advance(Speed / 2);
		assert(View.GetCurrentView() == vec2(116, 16));
		Advance(Speed / 2);
		assert(View.GetCurrentView() == vec2(116, 66));
		Advance(Speed / 2);
		assert(View.GetCurrentView() == vec2(116, 116));
		Advance(Speed / 2);
		assert(View.GetCurrentView() == vec2(66, 116));
		Advance(Speed / 2 + 11);
		assert(Run.IsRunning() && View.GetCurrentView() == vec2(16, 116));
		Advance(1);
		assert(!Run.IsRunning());
		Advance(1);
		assert(!View.GetCurrentView());
	}

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"dense","components":[
		{"type":"camera","keys":[{"pos":{"x":12,"y":0},"t":0},{"pos":{"x":34,"y":0},"t":0.001},
			{"pos":{"x":56,"y":0},"t":0.002},{"pos":{"x":78,"y":0},"t":0.003}]}
	]}]})"));
	Run.Start();
	for(float x : {12.f, 34.f, 56.f, 78.f})
	{
		assert(View.GetCurrentView() == vec2(x, 0));
		Advance(1);
		assert(View.GetCurrentView() == vec2(x, 0));
		Advance(1);
	}
	assert(!Run.IsRunning());
	Advance(Speed);
	assert(!View.GetCurrentView());

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"long","components":[
		{"type":"camera","keys":[{"pos":{"x":16,"y":16},"t":0},{"pos":{"x":-10000,"y":48},"t":5}]}
	]}]})"));
	Run.Start();
	Advance(Limit);
	assert(View.GetCurrentView() == vec2(-10000, 48));
	Advance(5 * Speed - Limit - 1);
	assert(Run.IsRunning() && View.GetCurrentView() == vec2(-10000, 48));
	Advance(1);
	assert(!Run.IsRunning());
	Advance(Speed);
	assert(!View.GetCurrentView() && pPlayer->m_ViewPos == Home);

	Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
		{"id":"spawn","components":[
			{"type":"actor_create","tag":"a","bot_id":51,"position":{"x":64,"y":64}},
			{"type":"actor_create","tag":"b","bot_id":52,"position":{"x":256,"y":64}}]},
		{"id":"talk","components":[{"type":"actor_action","tag":"a","action":"talk","follow_camera":true,
			"interval":1,"lines":[{"text":"First"},{"tag":"b","text":"Second"}]}]}
	]})"));
	Run.Start();
	Arena.SpawnPending();
	Run.Tick();
	assert(Run.GetCurrentStep()->GetID() == "talk");
	for(const vec2 Speaker : {vec2(64, 64), vec2(256, 64)})
	{
		for(int Tick = 0; Tick < Limit && View.GetCurrentView() != Speaker; ++Tick)
			Advance(1);
		assert(View.GetCurrentView() == Speaker);
		Advance(Speed - 1);
		assert(Run.IsRunning() && View.GetCurrentView() == Speaker);
		Advance(1);
	}
	assert(!Run.IsRunning());
	Advance(Speed);
	assert(!View.GetCurrentView());
	Arena.m_Game.DestroyPlayer(0);
}

int main(int argc, const char** argv)
{
	assert(argc == 6);
	log_set_global_logger_default();
	{
		struct TestExprContext final : IScenarioExprContext
		{
			int Name(std::string_view) const override { return 0; }
			int Variable(std::string_view Name) const override { return Name == "power" ? 500 : 0; }
			int Random(int Min, int Max) override { return Min; }
		} Expr;
		assert(CScenarioExpr::Parse("pct(25, 1000)")->Eval(Expr) == 250);
		assert(CScenarioExpr::Parse("pct(10, ${power})")->Eval(Expr) == 50);
		assert(CScenarioExpr::Parse("1000 % 300")->Eval(Expr) == 100);
		assert(!CScenarioExpr::Parse("pct(25)").has_value());
	}
	TestEidolonAndCombat();
	TestWorldPlayerList();
	TestPlayerAttributes();
	TestDynamics(argv[1]);
	TestSpawnOrder(argv[2]);
	TestMobPositions(argv[3]);
	TestPinCounter(argv[4]);
	TestMobHealth(argv[5]);
	TestCutsceneTiming();
	TestCutsceneVotesAndCamera();
	TestCameraStability();
	TestCameraRoutes();
	Instance::Data::g_pServer = nullptr;
	{
		CScenarioPlayerManager Manager(nullptr);
		const int Parent = Manager.RegisterScenario<NestedScenario>(0, &Manager, true);
		assert(Parent > 0 && Manager.IsActive(0, Parent));
		Manager.StopAll(0);
		assert(!Manager.HasActiveScenarios(0));
	}

	{
		CScenarioPlayerManager Manager(nullptr);
		const int Parent = Manager.RegisterScenario<NestedStopScenario>(0, &Manager, true);
		assert(Parent > 0);
		Manager.Stop(0, Parent);
		assert(!Manager.HasActiveScenarios(0) && !Manager.IsActive(0, Parent));
	}
	{
		CScenarioPlayerManager Manager(nullptr);
		const int Parent = Manager.RegisterScenario<NestedStopScenario>(0, &Manager, true, true);
		assert(Parent > 0);
		Manager.UpdateClientScenarios(0);
		assert(!Manager.HasActiveScenarios(0) && !Manager.IsActive(0, Parent));
	}

	for(bool StopExplicitly : {true, false})
	{
		ReentrantEndScenario Run;
		Run.Start();
		if(StopExplicitly)
			Run.Stop();
		else
			Run.Tick();
		assert(!Run.IsRunning() && Run.m_Ends == 1 && Run.m_Completions == 1);
	}

	for(int Count : {1, 2})
	{
		CScenarioPlayerManager Manager(nullptr);
		for(int i = 0; i < Count; ++i)
			assert(Manager.RegisterScenario<NestedScenario>(0, &Manager) > 0);
		Manager.UpdateClientScenarios(0);
		for(int ID = 1; ID <= Count * 33; ++ID)
			assert(Manager.IsActive(0, ID) == (ID > Count));
		Manager.UpdateClientScenarios(0);
		assert(!Manager.HasActiveScenarios(0));
	}

	{
		TestArena GroupArena;
		CScenarioGroupManager Manager(&GroupArena.m_Game);
		const int Parent = Manager.RegisterScenario<ReentrantGroupScenario>({}, &Manager, true);
		assert(Parent > 0);
		Manager.UpdateScenarios();
		assert(!Manager.IsActive(Parent) && Manager.IsActive(Parent + 1));
		Manager.UpdateScenarios();
		assert(!Manager.IsActive(Parent + 1));
	}
	{
		TestArena GroupArena;
		CScenarioGroupManager Manager(&GroupArena.m_Game);
		const int Parent = Manager.RegisterScenario<ReentrantGroupScenario>({}, &Manager, false, true);
		const auto pParent = Manager.GetScenario<ReentrantGroupScenario>(Parent);
		assert(pParent && pParent->m_ChildID > 0 && pParent->m_ChildID != Parent);
		assert(Manager.IsActive(pParent->m_ChildID));
	}

	{
		TestArena VoteArena;
		VoteArena.m_Game.OnClientConnected(0);
		VoteArena.m_pServer->m_MapClients = true;
		CVoteOptional::Data().erase(0);
		{
			CScenarioWorldManager Manager(&VoteArena.m_Game);
			const auto Blueprint = nlohmann::json::parse(R"({"steps":[{"id":"only"}]})");
			assert(Manager.RegisterScenario<CWorldScenario>(0, VoteArena.m_Game.GetWorldID(), false, 60, Blueprint) > 0);
			assert(!CVoteOptional::Data()[0].empty());
		}
		CVoteOptional::HandleVoteOptionals(0);
		assert(CVoteOptional::Data()[0].empty());
		CVoteOptional::Data().erase(0);
		VoteArena.m_Game.DestroyPlayer(0);
	}

	// Phase calls must reject direct and indirect recursion.
	{
		TestArena PhaseArena;
		TestScenario Recursive(SCENEKIND_DUNGEON);
		Recursive.Bind(&PhaseArena.m_Game, 94);
		Recursive.SetBlueprint(nlohmann::json::parse(R"({
			"steps":[
				{"id":"call","call_step_id":"body","components":[{"type":"wait","duration":0}]},
				{"id":"body","call_step_id":"body","components":[{"type":"wait","duration":0}]},
				{"id":"after","components":[{"type":"wait","duration":100}]}
			]
		})"));
		Recursive.Start();
		assert(!Recursive.IsRunning());
	}
	{
		TestArena PhaseArena;
		TestScenario Indirect(SCENEKIND_DUNGEON);
		Indirect.Bind(&PhaseArena.m_Game, 95);
		Indirect.SetBlueprint(nlohmann::json::parse(R"({
			"steps":[
				{"id":"call_a","call_step_id":"body_a","components":[{"type":"wait","duration":0}]},
				{"id":"body_a","call_step_id":"body_b","components":[{"type":"wait","duration":0}]},
				{"id":"body_b","call_step_id":"body_a","components":[{"type":"wait","duration":0}]},
				{"id":"after","components":[{"type":"wait","duration":100}]}
			]
		})"));
		Indirect.Start();
		assert(!Indirect.IsRunning());
	}
	{
		TestArena InvalidArena;
		for(const char* pBlueprint : {
			R"({"steps":[{"id":"only","call_step_id":"missing"}]})",
			R"({"steps":[{"id":"only","call_step_id":"::end"}]})",
			R"({"steps":[{"id":"only","timeout":1,"timeout_step_id":"missing"}]})",
			R"({"steps":[{"id":"only","components":[{"type":"wait","duration":1,"next_step_id":"missing"}]}]})",
			R"({"steps":[{"id":"only","components":[{"type":"rank_ending","ranks":[{"min_score":0,"step_id":"missing"}]}]}]})",
			R"({"steps":[{"id":"only"}],"triggers":{}})",
			R"({"steps":[{"id":"only"}],"triggers":[{"event":"Unknown","goto":"only"}]})",
			R"({"steps":[{"id":"only"}],"triggers":[{"event":"CharacterDeath","goto":"missing"}]})"
		})
		{
			TestScenario Invalid(SCENEKIND_DUNGEON);
			Invalid.Bind(&InvalidArena.m_Game, 96);
			Invalid.SetBlueprint(nlohmann::json::parse(pBlueprint));
			Invalid.Start();
			assert(!Invalid.IsRunning());
		}
		for(const char* pBlueprint : {
			R"({"steps":[{"id":"only","timeout_step_id":"::end"}]})",
			R"({"steps":[{"id":"only","components":[{"type":"wait","duration":1,"next_step_id":"::end"}]}]})"
		})
		{
			TestScenario Valid(SCENEKIND_DUNGEON);
			Valid.Bind(&InvalidArena.m_Game, 97);
			Valid.SetBlueprint(nlohmann::json::parse(pBlueprint));
			Valid.Start();
			assert(Valid.IsRunning());
			Valid.Stop();
		}
	}
	{
		TestArena GroupArena;
		CScenarioGroupManager Manager(&GroupArena.m_Game);
		const auto Valid = nlohmann::json::parse(R"({"steps":[{"id":"only","components":[{"type":"wait","duration":100}]}]})");
		const auto Invalid = nlohmann::json::parse(R"({"steps":[{"id":"only","components":[{"type":"no_such_component"}]}]})");

		// the group is known to the first step, a broken blueprint only refuses the run
		const int ID = Manager.RegisterScenario<TestGroupScenario>({0, 1, 2, 3}, Valid);
		const auto pRun = Manager.GetScenario<TestGroupScenario>(ID);
		assert(pRun && pRun->m_StartedWith == 4);
		assert(Manager.RegisterScenario<TestGroupScenario>({0}, Invalid) == -1);

		// a callback may remove the visited participant (last life spent) or one still ahead
		std::vector<int> vVisited;
		pRun->ForEachClientID([&](int ClientID)
		{
			vVisited.push_back(ClientID);
			assert(pRun->GetLives() > 0 || !pRun->SpendParticipantLife(ClientID));
			if(ClientID == 1)
				pRun->RemoveParticipant(2);
		});
		assert((vVisited == std::vector<int> {0, 1, 3}));
	}
	// The route of a run, one entry per visited step. A phase returns to its caller's
	// successor; an explicit link, step timeout or goto wins and leaves the phase.
	{
		TestArena PhaseArena;
		const auto Route = [&PhaseArena](const char* pSteps)
		{
			TestScenario Run(SCENEKIND_DUNGEON);
			Run.Bind(&PhaseArena.m_Game, 96);
			Run.SetBlueprint(nlohmann::json::parse(pSteps));
			Run.Start();
			assert(Run.IsRunning());
			std::string Result = Run.GetCurrentStep()->GetID();
			for(int i = 0; i < 20 && Run.IsRunning(); ++i)
			{
				PhaseArena.m_pServer->Advance(1);
				Run.Tick();
				Result += " " + (Run.IsRunning() ? Run.GetCurrentStep()->GetID() : "end");
			}
			return Result;
		};
		const auto Expect = [&Route](const char* pSteps, std::string_view Expected)
		{
			const std::string Result = Route(pSteps);
			if(Result != Expected)
				dbg_msg("test", "phase route '%s', expected '%s'", Result.c_str(), std::string(Expected).c_str());
			assert(Result == Expected);
		};

		Expect(R"({"steps":[
			{"id":"call","call_step_id":"phase","components":[{"type":"wait","duration":0}]},
			{"id":"after","components":[{"type":"wait","duration":0,"next_step_id":"::end"}]},
			{"id":"phase","components":[{"type":"wait","duration":0}]}
		]})", "call phase after end");
		// the caller's own link is the return address, a second call reuses the phase
		Expect(R"({"steps":[
			{"id":"call","call_step_id":"phase","components":[{"type":"wait","duration":0,"next_step_id":"again"}]},
			{"id":"phase","components":[{"type":"wait","duration":0}]},
			{"id":"again","call_step_id":"phase","components":[{"type":"wait","duration":0,"next_step_id":"::end"}]}
		]})", "call phase again phase end");
		// nested phases return to the outer caller
		Expect(R"({"steps":[
			{"id":"call","call_step_id":"a","components":[{"type":"wait","duration":0}]},
			{"id":"after","components":[{"type":"wait","duration":0,"next_step_id":"::end"}]},
			{"id":"a","call_step_id":"b","components":[{"type":"wait","duration":0}]},
			{"id":"b","components":[{"type":"wait","duration":0}]}
		]})", "call a b after end");
		// a link of the phase wins over the return, and the run goes on in order from there
		Expect(R"({"steps":[
			{"id":"call","call_step_id":"phase","components":[{"type":"wait","duration":0}]},
			{"id":"after","components":[{"type":"wait","duration":0,"next_step_id":"::end"}]},
			{"id":"phase","components":[{"type":"wait","duration":0,"next_step_id":"win"}]},
			{"id":"win","components":[{"type":"wait","duration":0}]},
			{"id":"tail","components":[{"type":"wait","duration":0}]}
		]})", "call phase win tail end");
		// so does its timeout
		Expect(R"({"steps":[
			{"id":"call","call_step_id":"phase","components":[{"type":"wait","duration":0}]},
			{"id":"after","components":[{"type":"wait","duration":0,"next_step_id":"::end"}]},
			{"id":"phase","timeout":1,"timeout_step_id":"late","components":[{"type":"wait","duration":100}]},
			{"id":"late","components":[{"type":"wait","duration":0}]}
		]})", "call phase late end");
		// a caller that timed out to another step did not complete: no call
		Expect(R"({"steps":[
			{"id":"call","call_step_id":"phase","timeout":1,"timeout_step_id":"late","components":[{"type":"wait","duration":100}]},
			{"id":"phase","components":[{"type":"wait","duration":0}]},
			{"id":"late","components":[{"type":"wait","duration":0}]}
		]})", "call late end");
		Instance::Data::g_pServer = nullptr;
	}

	// Group policy is scenario-scoped, strict before the deadline and quorum-based afterwards.
	{
		TestArena PolicyArena;
		TestScenario PolicyRun(SCENEKIND_DUNGEON);
		PolicyRun.Bind(&PolicyArena.m_Game, 90);
		PolicyRun.SetParticipants(4);
		for(int CID = 0; CID < 4; ++CID)
			PolicyRun.SetParticipantActive(CID, true);
		PolicyRun.SetBlueprint(nlohmann::json::parse(R"({
			"group_policy":{"resolve_after":2,"min_participants":2,"min_ratio":0.5},
			"steps":[{"id":"gate","components":[{"type":"wait","duration":100}]}]
		})"));
		PolicyRun.Start();
		assert(PolicyRun.IsRunning());
		assert(!PolicyRun.IsGroupQuorumActive());
		assert(PolicyRun.GetEntireGroupRequired(4) == 2);
		assert(!PolicyRun.IsEntireGroupSatisfied(4, 4, 3));
		PolicyArena.m_pServer->Advance(2);
		assert(PolicyRun.IsGroupQuorumActive());
		assert(PolicyRun.IsEntireGroupSatisfied(4, 3, 2));
		assert(!PolicyRun.IsEntireGroupSatisfied(4, 3, 1));
		assert(!PolicyRun.IsEntireGroupSatisfied(4, 1, 1));
		assert(!PolicyRun.IsEntireGroupSatisfied(2, 1, 0));
		assert(!PolicyRun.IsEntireGroupSatisfied(2, 1, 1));
		assert(PolicyRun.IsEntireGroupSatisfied(2, 2, 2));
		assert(!PolicyRun.IsEntireGroupSatisfied(0, 0, 0));
		PolicyRun.Stop();

		// Fewer participants than the configured minimum: the requirement clamps to the
		// roster, so two players in a scenario written for three still finish together.
		// min_ratio also accepts percent form (50 == 0.5).
		TestScenario SmallRun(SCENEKIND_DUNGEON);
		SmallRun.Bind(&PolicyArena.m_Game, 93);
		SmallRun.SetParticipants(2);
		SmallRun.SetBlueprint(nlohmann::json::parse(R"({
			"group_policy":{"resolve_after":1,"min_participants":3,"min_ratio":50},
			"steps":[{"id":"gate","components":[{"type":"wait","duration":100}]}]
		})"));
		SmallRun.Start();
		assert(SmallRun.IsRunning());
		PolicyArena.m_pServer->Advance(1);
		assert(SmallRun.IsGroupQuorumActive());
		assert(SmallRun.GetEntireGroupRequired(2) == 2);
		assert(!SmallRun.IsEntireGroupSatisfied(2, 2, 1));
		assert(SmallRun.IsEntireGroupSatisfied(2, 2, 2));
		SmallRun.Stop();

		TestScenario SingleRun(SCENEKIND_UNIVERSAL);
		SingleRun.Bind(&PolicyArena.m_Game, 91);
		SingleRun.SetBlueprint(nlohmann::json::parse(R"({
			"group_policy":{"resolve_after":2,"min_participants":1,"min_ratio":0},
			"steps":[{"id":"gate"}]
		})"));
		SingleRun.Start();
		assert(!SingleRun.IsRunning());

		TestScenario InvalidRun(SCENEKIND_DUNGEON);
		InvalidRun.Bind(&PolicyArena.m_Game, 92);
		InvalidRun.SetBlueprint(nlohmann::json::parse(R"({
			"group_policy":{"resolve_after":0,"min_participants":1,"min_ratio":0},
			"steps":[{"id":"gate"}]
		})"));
		InvalidRun.Start();
		assert(!InvalidRun.IsRunning());
	}
	// The temporary arena is gone; do not leave the global server pointer dangling.
	Instance::Data::g_pServer = nullptr;

	for(int Kind : {SCENEKIND_UNIVERSAL, SCENEKIND_WORLD, SCENEKIND_DUNGEON})
	{
		TestScenario Run(Kind);
		auto& Registry = ComponentRegistry::GetInstance();
		auto Created = [&](std::string_view Type, const nlohmann::json& Json)
		{ return Registry.Create(Type, Json, &Run).m_Status == ComponentCreateStatus::Created; };
		for(const char* pType : {"message", "emote", "follow_camera", "teleport", "moving_disable", "restore_resources",
			"quest_action", "door_control", "group_set_flags", "group_set_lives", "group_set_spawn", "scenario_complete",
			"dungeon_complete", "wait", "dynamic_condition", "condition_movement", "branch_random", "use_chat_code",
			"item_condition", "shootmarkers", "pick_item_task", "defeat_mobs", "activate_point", "set_variable", "branch_variable", "random_variable"})
		{
			assert(Created(pType, {{"type", pType}, {"variable", "x"}, {"route_variable", "x"}}));
		}

		// actors refuse a blueprint without a tag (and actor_create one without a bot)
		for(const char* pType : {"actor_create", "actor_action", "actor_remove"})
		{
			assert(Created(pType, {{"type", pType}, {"tag", "guide"}, {"bot_id", 1}}));
			assert(!Created(pType, {{"type", pType}, {"bot_id", 1}}));
		}
		assert(!Created("actor_create", {{"type", "actor_create"}, {"tag", "guide"}}));
		assert(!Created("actor_action", {{"type", "actor_action"}, {"tag", "guide"}, {"action", "dialog"}}));
		// every action, target and behaviour of a blueprint is understood…
		for(const nlohmann::json& Actor : {
			nlohmann::json {{"type", "actor_create"}, {"tag", "a"}, {"bot_id", 1}, {"behavior", "patrol"},
				{"points", {{{"position", {{"x", 1}, {"y", 2}}}, {"wait", 2}}}}, {"loop", false}},
			nlohmann::json {{"type", "actor_create"}, {"tag", "a"}, {"bot_id", 1}, {"behavior", "fight"}, {"fight_tag", "wolves"}, {"power", "2 + players"}},
			nlohmann::json {{"type", "actor_create"}, {"tag", "a"}, {"bot_id", 1}, {"behavior", "follow"}, {"target", "actor"}, {"target_tag", "b"}},
			// an escort: follows the group and fights the scenario mobs on the way
			nlohmann::json {{"type", "actor_create"}, {"tag", "a"}, {"bot_id", 1}, {"behavior", "follow"}, {"target", "group"},
				{"catch_up", 0}, {"fight", true}, {"radius", 500}, {"power", 3}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "move_to"}, {"target", "group"}, {"distance", 120}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "behavior"}, {"behavior", "patrol"},
				{"points", {{{"position", {{"x", 1}, {"y", 2}}}}}}, {"fight", true}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "move_to"}, {"target", "actor"}, {"target_tag", "b"}, {"wait", false}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "look_at"}, {"target", "player"}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "talk"}, {"lines", {{{"tag", "b"}, {"text", "Hi"}, {"emoticon", 2}}}}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "behavior"}, {"behavior", "idle"}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "wait_move"}}})
			assert(Created(Actor.value("type", ""), Actor));
		// …and the broken ones are refused
		for(const nlohmann::json& Broken : {
			nlohmann::json {{"type", "actor_create"}, {"tag", "a"}, {"bot_id", 1}, {"behavior", "dance"}},
			nlohmann::json {{"type", "actor_create"}, {"tag", "a"}, {"bot_id", 1}, {"behavior", "patrol"}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "move_to"}, {"target", "actor"}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "talk"}},
			nlohmann::json {{"type", "actor_action"}, {"tag", "a"}, {"action", "behavior"}}})
			assert(!Created(Broken.value("type", ""), Broken));

		// mob attacks: ring/blast are understood, unknown shape/effect refuse the blueprint
		assert(Created("mob_attack", {{"type", "mob_attack"}, {"tag", "wolves"}, {"shape", "ring"}, {"radius", 200},
			{"inner_radius", 80}, {"effect", "blast"}, {"trigger_range", 300}}));
		assert(Created("mob_attack", {{"type", "mob_attack"}, {"tag", "wolves"}, {"shape", "cone"}, {"anchor", "player"}}));
		assert(!Created("mob_attack", {{"type", "mob_attack"}, {"tag", "wolves"}, {"shape", "star"}}));
		assert(!Created("mob_attack", {{"type", "mob_attack"}, {"tag", "wolves"}, {"effect", "fireball"}}));
		assert(!Created("mob_attack", {{"type", "mob_attack"}, {"shape", "circle"}}));

		// strict enums: an unknown value refuses the blueprint instead of silently
		// changing meaning (a typo must not turn accept into reset, wave into annihilation)
		assert(!Created("message", {{"type", "message"}, {"mode", "pigeon"}}));
		assert(!Created("quest_action", {{"type", "quest_action"}, {"quest_id", 1}, {"action", "dance"}}));
		assert(!Created("door_control", {{"type", "door_control"}, {"key", "d"}, {"action", "explode"}}));
		assert(!Created("group_set_lives", {{"type", "group_set_lives"}, {"action", "multiply"}}));
		assert(!Created("defeat_mobs", {{"type", "defeat_mobs"}, {"mode", "dance"}}));
		assert(!Created("dynamic_condition", {{"type", "dynamic_condition"}, {"condition_type", "dance"}}));
		assert(!Created("dynamic_condition", {{"type", "dynamic_condition"}, {"compare", "~="}}));

		// rank_ending picks the highest met threshold, not the last matching entry
		const auto RankBlueprint = [](int ScoreValue) {
			auto Blueprint = nlohmann::json::parse(R"({"steps":[
				{"id":"prep","components":[{"type":"set_variable","variable":"score","value":0}]},
				{"id":"pick","components":[{"type":"rank_ending","score_variable":"score","result_variable":"rank",
					"ranks":[{"min_score":100,"step_id":"gold"},{"min_score":0,"step_id":"basic"}]}]},
				{"id":"gold"},{"id":"basic"}]})");
			Blueprint["steps"][0]["components"][0]["value"] = ScoreValue;
			return Blueprint;
		};
		Run.SetBlueprint(RankBlueprint(150));
		Run.Start();
		Run.Tick();
		Run.Tick();
		assert(Run.GetCurrentStep() && Run.GetCurrentStep()->GetID() == "gold");
		assert(Run.GetVariable("rank") == 0);
		Run.Stop();
		Run.SetBlueprint(RankBlueprint(50));
		Run.Start();
		Run.Tick();
		Run.Tick();
		assert(Run.GetCurrentStep() && Run.GetCurrentStep()->GetID() == "basic");
		assert(Run.GetVariable("rank") == 1);
		Run.Stop();

		for(const char* pLogic : {"all_of", "any_of", "sequential"})
		{
			for(int Choice = 0; Choice < 3; ++Choice)
			{
				auto Data = nlohmann::json::parse(R"({"steps":[
					{"id":"check","delay":100,"components":[
						{"type":"branch_random","true_step_id":"yes","false_step_id":"no","execution_time":100},
						{"type":"dynamic_condition","condition_type":"players_count","value":0,"pass_step_id":"wrong"}]},
					{"id":"wrong"},{"id":"yes"},{"id":"no"}]})");
				Data["steps"][0]["completion_logic"] = pLogic;
				// an all_of step allows only one component with a branch target
				if(std::string(pLogic) == "all_of")
					Data["steps"][0]["components"][1].erase("pass_step_id");
				auto& Branch = Data["steps"][0]["components"][0];
				if(Choice == 2)
					Branch = {{"type","branch_variable"}, {"route_variable","score"}, {"equal_step_id","yes"}};
				else
					Branch["chance_percent"] = Choice * 100;
				Run.SetBlueprint(Data);
				Run.Start();
				Run.Tick();
				assert(Run.GetCurrentStep()->GetID() == (Choice ? "yes" : "no"));
				Run.Stop();
			}
		}

		for(const bool Passed : {false, true})
		{
			for(int Links = 0; Links < 4; ++Links)
			{
				auto Data = nlohmann::json::parse(R"({"steps":[
					{"id":"check","completion_logic":"sequential","components":[
						{"type":"dynamic_condition","condition_type":"players_count","compare":"=="},
						{"type":"set_variable","variable":"continued","value":1}]},
					{"id":"normal"},{"id":"yes"},{"id":"no"}]})");
				auto& Gate = Data["steps"][0]["components"][0];
				Gate["value"] = Passed ? 0 : 1;
				if(Links & 1)
					Gate["pass_step_id"] = "yes";
				if(Links & 2)
					Gate["fail_step_id"] = "no";
				Run.SetBlueprint(Data);
				Run.Start();
				Run.Tick();
				const bool Jump = Links & (Passed ? 1 : 2);
				assert(Run.GetCurrentStep()->GetID() == (Jump ? (Passed ? "yes" : "no") : "check"));
				assert(Run.GetVariable("continued") == int(!Jump && Passed));
				if(!Jump)
				{
					Run.Tick();
					assert(Run.GetCurrentStep()->GetID() == (Passed ? "normal" : "check"));
				}
				Run.Stop();
			}
		}

		Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
			{"id":"roll","components":[{"type":"random_variable","variable":"die","minimum":1,"maximum":6,"next_step_id":"roll"}]}
		]})"));
		Run.Start();
		for(int i = 0; i < 100; ++i)
		{
			assert(Run.GetVariable("die") >= 1 && Run.GetVariable("die") <= 6);
			Run.Tick();
		}
		Run.Stop();

		Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
			{"id":"loop","components":[{"type":"set_variable","variable":"n","operation":"add","value":1,
				"route_variable":"n","route_value":3,"less_step_id":"loop","equal_step_id":"copy","greater_step_id":"::end"}]},
			{"id":"wrong"},
			{"id":"copy","completion_logic":"sequential","components":[
				{"type":"set_variable","variable":"limit","source_variable":"n"},
				{"type":"set_variable","variable":"n","operation":"add","value":2147483647},
				{"type":"branch_variable","route_variable":"n","route_source":"limit","greater_step_id":"last"}]},
			{"id":"wrong2"},
			{"id":"last","components":[{"type":"group_set_lives","value":2,"execution_time_variable":"limit"}]}
		]})"));
		Run.Start();
		assert(Run.GetVariable("n") == 1);
		TestScenario Other(Kind);
		assert(Other.GetVariable("n") == 0);
		Run.Tick();
		Run.Tick();
		assert(Run.GetVariable("n") == 3);
		Run.Tick();
		assert(Run.GetCurrentStep()->GetID() == "copy");
		Run.Tick();
		Run.Tick();
		Run.Tick();
		assert(Run.GetCurrentStep()->GetID() == "last");
		assert(Run.GetLives() == 2 && Run.GetVariable("n") == INT32_MAX);
		assert(Run.ExpandVariables("${limit}/${n}") == "3/2147483647");
		Run.Tick();
		Run.Tick();
		assert(Run.IsRunning());
		Run.Tick();
		assert(!Run.IsRunning());
		Run.Start();
		assert(Run.GetVariable("n") == 1 && Run.GetVariable("limit") == 0);
		Run.Stop();

		Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
			{"id":"first","components":[
				{"type":"set_variable","variable":"x","value":-2147483648},
				{"type":"set_variable","variable":"x","operation":"sub","value":1},
				{"type":"set_variable","variable":"high","operation":"max","value":8},
				{"type":"set_variable","variable":"low","operation":"min","value":-2},
				{"type":"branch_variable","route_variable":"high","route_value":3,"next_step_id":"done","less_step_id":"wrong"}]},
			{"id":"wrong"},
			{"id":"done","components":[{"type":"dungeon_complete"}]}
		]})"));
		Run.Start();
		assert(Run.GetVariable("x") == INT32_MIN);
		assert(Run.GetVariable("high") == 8 && Run.GetVariable("low") == -2);
		Run.Tick();
		assert(Run.GetCurrentStep()->GetID() == "done");
		Run.Tick();
		assert(!Run.IsRunning());
	}
}
