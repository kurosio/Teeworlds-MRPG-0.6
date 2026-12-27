#include <game/server/core/balance/tuning_store.h>
/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "quest_manager.h"
#include "quest_db.h"

#include <game/server/core/tools/db_async_context.h>
#include <game/server/gamecontext.h>

void CQuestManager::OnPreInit()
{
	// Load quests
	std::unordered_map<int, DBSet> vTempQuestFlags {};
	auto Quests = QuestDb::ListQuestDescriptions();
	while(Quests.Next())
	{
		// initialize variables
		const auto ID = Quests.GetInt("ID");
		const auto nextQuestID = Quests.GetInt("NextQuestID");
		const auto Name = Quests.GetString("Name");
		const auto Gold = Quests.GetInt("Money");
		const auto Exp = Quests.GetInt("Exp");
		DBSet flagSet(Quests.GetString("Flags"));

		// create new element
		auto optionalNextQuestID = nextQuestID > 0 ? std::optional(nextQuestID) : std::nullopt;
		CQuestDescription::CreateElement(ID)->Init(Name, Gold, Exp, optionalNextQuestID);
		vTempQuestFlags[ID] = flagSet;
	}

	// Initialize flags, previous quests ids for chain by nextQuestID
	for(const auto& [ID, pQuest] : CQuestDescription::Data())
	{
		if(auto* pNextQuest = pQuest->GetNextQuest())
			pNextQuest->InitPrevousQuestID(ID);

		pQuest->InitFlags(vTempQuestFlags[ID]);
	}

	// Load boards
	auto Boards = QuestDb::ListBoards();
	while(Boards.Next())
	{
		// initialize variables
		const auto ID = Boards.GetInt("ID");
		const auto Name = Boards.GetString("Name");
		const auto Pos = vec2((float)Boards.GetInt("PosX"), (float)Boards.GetInt("PosY"));
		const auto WorldID = Boards.GetInt("WorldID");

		// create new element
		CQuestsBoard::CreateElement(ID)->Init(Name, Pos, WorldID);
	}

	// Load board quests
	auto BoardQuests = QuestDb::ListBoardQuests();
	while(BoardQuests.Next())
	{
		// initialize variables
		const auto QuestID = BoardQuests.GetInt("QuestID");
		const auto BoardID = BoardQuests.GetInt("DailyBoardID");

		// Add the quest only when both referenced records exist. Keep startup safe
		// when an administrator interrupted a database edit or imported legacy data
		// containing an orphaned board assignment.
		const auto QuestIt = CQuestDescription::Data().find(QuestID);
		const auto BoardIt = CQuestsBoard::Data().find(BoardID);
		if(QuestIt == CQuestDescription::Data().end() || BoardIt == CQuestsBoard::Data().end())
		{
			dbg_msg(PRINT_QUEST_PREFIX, "ignored invalid board assignment: quest=%d board=%d", QuestID, BoardID);
			continue;
		}

		auto* pQuest = QuestIt->second;
		auto* pBoard = BoardIt->second;
		pQuest->AddFlag(QUEST_FLAG_GRANTED_FROM_BOARD);
		pBoard->GetQuestList().push_back(pQuest);
	}

	// initialize by chain flags for all next quests
	for(const auto& [ID, pQuest] : CQuestDescription::Data())
	{
		auto* pPrevQuest = pQuest->GetPreviousQuest();
		if(pPrevQuest != nullptr)
			continue;

		auto* pNextQuest = pQuest->GetNextQuest();
		while(pNextQuest != nullptr)
			pNextQuest = pNextQuest->GetNextQuest();
	}
}

void CQuestManager::OnRegisterAccountLoadStages(CPlayer* pPlayer)
{
	auto* pAccount = pPlayer->Account();
	const int ClientID = pPlayer->GetCID();
	const int AccountID = pAccount->GetID();
	pAccount->AddLoadStage("quests", [ClientID, AccountID](CAccountData::CLoadDone Done)
	{
		auto pContext = DbAsync::MakeContext(ClientID);
		QuestDb::LoadAccountQuests(AccountID).Then([pContext, AccountID, Done = std::move(Done)](Db::CResultSet&& Rows) mutable
		{
			auto* pPlayer = pContext->GetPlayer();
			if(!pPlayer || !Rows.Ok())
			{
				Done(false);
				return;
			}

			while(Rows.Next())
			{
				QuestIdentifier ID = Rows.GetInt("QuestID");
				QuestState State = (QuestState)Rows.GetInt("Type");
				if(CQuestDescription::Data().find(ID) == CQuestDescription::Data().end())
				{
					dbg_msg(PRINT_QUEST_PREFIX, "removing orphaned quest %d for account %d (quest not found in game data)", ID, AccountID);
					QuestDb::DeleteAccountQuest(ID, AccountID);
					continue;
				}
				CPlayerQuest::CreateElement(ID, pPlayer->GetCID())->Init(State);
			}
			Done(true);
		});
	});
}

void CQuestManager::OnClientReset(int ClientID)
{
	mystd::freeContainer(CPlayerQuest::Data()[ClientID]);
}

void CQuestManager::OnCharacterTile(CCharacter* pChr)
{
	CPlayer* pPlayer = pChr->GetPlayer();

	HANDLE_TILE_VOTE_MENU(pPlayer, pChr, TILE_QUEST_BOARD, MENU_BOARD, {}, {});
}

bool CQuestManager::OnSendMenuVotes(CPlayer* pPlayer, int Menulist)
{
	// initialize variables
	CCharacter* pChr = pPlayer->GetCharacter();
	const int ClientID = pPlayer->GetCID();

	// quest board
	if(Menulist == MENU_BOARD)
	{
		// show quest board
		CQuestsBoard* pBoard = GetBoardByPos(pChr->m_Core.m_Pos);
		ShowQuestsBoardList(pChr->GetPlayer(), pBoard);
		return true;
	}

	// quest board selected
	if(Menulist == MENU_BOARD_QUEST_SELECT)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_BOARD);

		if(const auto QuestID = pPlayer->m_VotesData.GetExtraID())
		{
			auto* pQuestInfo = GS()->GetQuestInfo(QuestID.value());
			ShowQuestInfo(pPlayer, pQuestInfo, true);
			VoteWrapper::AddEmptyline(ClientID);
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// quest journal
	if(Menulist == MENU_JOURNAL_MAIN)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_MAIN);

		// show quest journal
		ShowQuestList(pPlayer);
		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	// quest journal information
	if(Menulist == MENU_JOURNAL_QUEST_DETAILS)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_JOURNAL_MAIN);

		if(const auto QuestID = pPlayer->m_VotesData.GetExtraID())
		{
			auto* pQuestInfo = GS()->GetQuestInfo(QuestID.value());
			ShowQuestInfo(pPlayer, pQuestInfo, false);
			VoteWrapper::AddEmptyline(ClientID);
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	return false;
}

bool CQuestManager::OnPlayerVoteCommand(CPlayer* pPlayer, const char* pCmd, const std::vector<std::any> &Extras, int ReasonNumber, const char* pReason)
{
	// change quest state refuse or accept
	if(PPSTR(pCmd, "QUEST_STATE") == 0)
	{
		// check valid quest
        const int QuestID = GetIfExists<int>(Extras, 0, NOPE);
		CPlayerQuest* pQuest = pPlayer->GetQuest(QuestID);
		if(!pQuest || pQuest->IsCompleted())
			return true;

		// toggle quest state
		if(pQuest->IsAccepted())
			pQuest->Refuse();
		else
			pQuest->Accept();

		// update current votes
		pPlayer->m_VotesData.UpdateCurrentVotes();
		return true;
	}

	return false;
}

// This function is called when a player's time period changes in the quest manager
void CQuestManager::OnPlayerTimePeriod(CPlayer* pPlayer, ETimePeriod Period)
{
	// reset period quests
	ResetPeriodQuests(pPlayer, Period);
	pPlayer->m_VotesData.UpdateCurrentVotes();
}

void CQuestManager::ShowQuestList(CPlayer* pPlayer) const
{
	// Initialize variables
	int ClientID = pPlayer->GetCID();
	const int TotalQuests = static_cast<int>(CQuestDescription::Data().size());
	const int TotalCompletedQuests = GetCountCompletedQuests(ClientID);
	const int TotalIncompleteQuests = TotalQuests - TotalCompletedQuests;
	const float CompletionPercentage = translate_to_percent(TotalQuests, TotalCompletedQuests);

	// Information
	VoteWrapper VInfo(ClientID, VWF_STYLE_SIMPLE | VWF_ALIGN_TITLE | VWF_SEPARATE, "Quest Statistics");
	VInfo.Add("Total quests: {}", TotalQuests);
	VInfo.Add("Completed quests: {} ({~.2}%)", TotalCompletedQuests, CompletionPercentage);
	VInfo.Add("Incomplete quests: {} ({~.2}%)", TotalIncompleteQuests, 100 - CompletionPercentage);
	VoteWrapper::AddEmptyline(ClientID);

	// Tabs with quests
	ShowQuestsTabList("\u2833 Accepted", pPlayer, QuestState::Accepted);
	ShowQuestsTabList("\u2634 Completed", pPlayer, QuestState::Finished);
}


void CQuestManager::ShowQuestsTabList(const char* pTabname, CPlayer* pPlayer, QuestState State) const
{
	const int ClientID = pPlayer->GetCID();

	VoteWrapper VTab(ClientID, VWF_STYLE_SIMPLE | VWF_ALIGN_TITLE, "{} quests", pTabname);
	for(const auto& [ID, pQuestInfo] : CQuestDescription::Data())
	{
		auto pPlayerQuest = pPlayer->GetQuest(ID);
		if(pPlayerQuest->GetState() == State)
			VTab.AddMenu(MENU_JOURNAL_QUEST_DETAILS, ID, "{}", pQuestInfo->GetName());
	}

	VoteWrapper::AddEmptyline(ClientID);
}

void CQuestManager::PrepareRequiredBuffer(CPlayer* pPlayer, QuestBotInfo& pBot, char* aBufQuestTask, int Size)
{
	const int QuestID = pBot.m_QuestID;
	CPlayerQuest* pQuest = pPlayer->GetQuest(QuestID);
	CQuestStep* pStep = pQuest->GetStepByMob(pBot.m_ID);
	pStep->FormatStringTasks(aBufQuestTask, Size);
}

void CQuestManager::TryAppendDefeatProgress(CPlayer* pPlayer, int DefeatedBotID)
{
	// TODO Optimize algoritm check complected steps
	const int ClientID = pPlayer->GetCID();
	for(auto& [ID, pQuest] : CPlayerQuest::Data()[ClientID])
	{
		// only for accepted quests
		if(pQuest->GetState() != QuestState::Accepted)
			continue;

		// check current steps and append
		for(auto& pStepBot : pQuest->m_vObjectives)
			pStepBot->AppendDefeatProgress(DefeatedBotID);
	}
}

void CQuestManager::ShowQuestsBoardList(CPlayer* pPlayer, CQuestsBoard* pBoard) const
{
	// initialize variables
	const int ClientID = pPlayer->GetCID();

	// check board valid
	if(!pBoard)
	{
		VoteWrapper(ClientID).Add("Quest board don't work");
		return;
	}

	// lambda function to show quest board by group list
	auto ShowQuestBoardByGroupList = [this](CPlayer* pPlayer, CQuestsBoard* pBoard, const char* pTitle, int QuestFlag)
	{
		const auto& vQuestsData = pBoard->GetQuestList();
		if(vQuestsData.empty())
			return;

		VoteWrapper VGroup(pPlayer->GetCID(), VWF_STYLE_SIMPLE, pTitle);
		for(const auto& pQuestInfo : vQuestsData)
		{
			if(!pQuestInfo || !pQuestInfo->HasFlag(QuestFlag))
				continue;

			auto* pCurrentQuest = pQuestInfo;
			while(pCurrentQuest && pPlayer->GetQuest(pCurrentQuest->GetID())->IsCompleted())
				pCurrentQuest = pCurrentQuest->GetNextQuest();

			if(pCurrentQuest)
			{
				const auto* pPlayerQuest = pPlayer->GetQuest(pCurrentQuest->GetID());
				const char* pStateIndicator = (pPlayerQuest->IsAccepted() ? "✔" : "✖");
				const char* pQuestName = pCurrentQuest->GetName();
				const auto chainLength = pCurrentQuest->GetChainLength();

				if(chainLength > 1)
				{
					const auto currentChainPos = pCurrentQuest->GetCurrentChainPos();
					VGroup.AddMenu(MENU_BOARD_QUEST_SELECT, pPlayerQuest->GetID(), "({}) {} ({} of {})", pStateIndicator, pQuestName, currentChainPos, chainLength);
				}
				else
				{
					VGroup.AddMenu(MENU_BOARD_QUEST_SELECT, pPlayerQuest->GetID(), "({}) {}", pStateIndicator, pQuestName);
				}
			}
		}
		VoteWrapper::AddEmptyline(pPlayer->GetCID());
	};

	// information
	VoteWrapper VBoard(ClientID, VWF_STYLE_STRICT_BOLD|VWF_SEPARATE|VWF_ALIGN_TITLE, "Board: {}", pBoard->GetName());
	VBoard.AddItemValue(itActivityCoin);
	VoteWrapper::AddEmptyline(ClientID);

	// add groups
	ShowQuestBoardByGroupList(pPlayer, pBoard, "\u2696 Available daily", QUEST_FLAG_TYPE_DAILY);
	ShowQuestBoardByGroupList(pPlayer, pBoard, "\u2696 Available weekly", QUEST_FLAG_TYPE_WEEKLY);
	ShowQuestBoardByGroupList(pPlayer, pBoard, "\u2696 Available repeatable", QUEST_FLAG_TYPE_REPEATABLE);
	ShowQuestBoardByGroupList(pPlayer, pBoard, "\u2696 Available side", QUEST_FLAG_TYPE_SIDE);

	// wanted players
	VoteWrapper VWanted(ClientID, VWF_SEPARATE | VWF_STYLE_SIMPLE, "Wanted players list");
	for(int i = 0; i < MAX_PLAYERS; i++)
	{
		CPlayer* pPl = GS()->GetPlayer(i, true);
		if(!pPl || !pPl->Account()->IsCrimeMaxedOut())
			continue;

		const int Reward = minimum(translate_to_percent_rest(pPlayer->Account()->GetGold(), (float)TuningStore::Int("economy.arrest_gold")), pPlayer->Account()->GetGold());
		VWanted.Add("{~} (Reward: {} gold)", Server()->ClientName(i), Reward);
		{
			VWanted.BeginDepth();
			VWanted.Add("Last seen in: {~}", Server()->GetWorldName(pPl->GetCurrentWorldID()));
			VWanted.EndDepth();
		}
	}
}

void CQuestManager::ShowQuestInfo(CPlayer* pPlayer, CQuestDescription* pQuest, bool fromBoard) const
{
	// initialize variables
	const int ClientID = pPlayer->GetCID();
	auto* pPlayerQuest = pPlayer->GetQuest(pQuest->GetID());

	// Use the same reward calculation as quest completion.
	const auto Reward = pQuest->CalculateReward(pPlayer);
	VoteWrapper VInfo(ClientID, VWF_STYLE_STRICT_BOLD, "\u2690 Quest Details");
	VInfo.Add("Name: {}", pQuest->GetName());
	VInfo.Add("Experience: {}", Reward.GetExperience());
	VInfo.Add("Gold: {$}", Reward.GetGold());
	VInfo.Add("Total Steps: {}", pQuest->m_vObjectives.size());
	VInfo.Add("Status: {}", (pPlayerQuest->IsAccepted() ? "Accepted" : "Not Accepted"));
	VoteWrapper::AddEmptyline(ClientID);

	// add buttons
	VoteWrapper VButtons(ClientID, VWF_STYLE_DOUBLE | VWF_SEPARATE | VWF_ALIGN_TITLE, "Action's");
	const auto* pNextQuest = pQuest->GetNextQuest();
	const auto* pPrevQuest = pQuest->GetPreviousQuest();
	const int Menulist = fromBoard ? MENU_BOARD_QUEST_SELECT : MENU_JOURNAL_QUEST_DETAILS;

	// next quest button
	if(pNextQuest)
		VButtons.AddMenu(Menulist, pNextQuest->GetID(), "Next: \u27A1 {}", pNextQuest->GetName());

	// current quest
	if(pPlayerQuest->IsCompleted())
		VButtons.Add("\u2714 Quest completed!");
	else if(pPrevQuest && !pPlayer->GetQuest(pPrevQuest->GetID())->IsCompleted())
		VButtons.Add("\u26A0 Prev quest incomplete!");
	else if(!pQuest->CanBeAcceptOrRefuse())
		VButtons.Add("\u26A0 Auto-activated!");
	else
		VButtons.AddOption("QUEST_STATE", pPlayerQuest->GetID(), (pPlayerQuest->IsAccepted() ? "Refuse" : "Accept"));

	// prev quest button
	if(pPrevQuest)
		VButtons.AddMenu(Menulist, pPrevQuest->GetID(), "Previous: \u2B05 {}", pPrevQuest->GetName());
	VoteWrapper::AddEmptyline(ClientID);

	// step information
	for(const auto& [stepNumber, subSteps] : pQuest->m_vObjectives)
	{
		VoteWrapper VStep(ClientID, VWF_ALIGN_TITLE | VWF_STYLE_SIMPLE | VWF_SEPARATE, "\u270E Step {}", stepNumber);

		// check if the step is locked
		const bool isStepLocked = !pPlayerQuest->IsCompleted() &&
			((pPlayerQuest->IsAccepted() && stepNumber > pPlayerQuest->GetStepPos()) ||
				(!pPlayerQuest->IsAccepted() && stepNumber != 1));

		if(isStepLocked)
		{
			VStep.Add("Locked for now.");
			VoteWrapper::AddEmptyline(ClientID);
			continue;
		}

		// show the step required
		for(const auto& subStep : subSteps)
		{
			const auto& questBotInfo = subStep.m_Bot;
			bool hasTask = false;

			VStep.MarkList().Add("\u2659 From {}:", questBotInfo.GetName());
			VStep.BeginDepth();

			// required defeats
			for(const auto& requiredDefeat : questBotInfo.m_vRequiredDefeats)
			{
				const auto& botInfo = DataBotInfo::ms_aDataBot[requiredDefeat.m_BotID];
				const auto pPlayerStep = pPlayerQuest->GetStepByMob(questBotInfo.m_ID);

				if(!pPlayerQuest->IsAccepted() || !pPlayerStep)
				{
					VStep.MarkList().Add("Defeat {} x{}", botInfo.m_aNameBot, requiredDefeat.m_RequiredCount);
				}
				else
				{
					int currentCount = pPlayerStep->m_aMobProgress[requiredDefeat.m_BotID].m_Count;
					int requiredCount = requiredDefeat.m_RequiredCount;
					VStep.MarkList().Add("Defeat {} [{}/{}]", botInfo.m_aNameBot, currentCount, requiredCount);
				}
				hasTask = true;
			}

			// required items
			for(const auto& requiredItem : questBotInfo.m_vRequiredItems)
			{
				if(!pPlayerQuest->IsAccepted())
				{
					VStep.MarkList().Add("Collect {} x{}", requiredItem.m_Item.Info()->GetName(), requiredItem.m_Item.GetValue());
				}
				else
				{
					auto pPlayerItem = pPlayer->GetItem(requiredItem.m_Item);
					int clampedValue = clamp(pPlayerItem->GetValue(), 0, requiredItem.m_Item.GetValue());
					VStep.MarkList().Add("Collect {} [{}/{}]", requiredItem.m_Item.Info()->GetName(), clampedValue, requiredItem.m_Item.GetValue());
				}
				hasTask = true;
			}

			// required actions
			for(size_t i = 0; i < questBotInfo.m_vRequiredMoveAction.size(); ++i)
			{
				const auto& requiredAction = questBotInfo.m_vRequiredMoveAction[i];
				const auto pPlayerStep = pPlayerQuest->GetStepByMob(questBotInfo.m_ID);

				if(!pPlayerQuest->IsAccepted() || !pPlayerStep)
				{
					VStep.MarkList().Add("{}", requiredAction.m_TaskName);
				}
				else
				{
					bool isCompleted = pPlayerStep->m_aMoveActionProgress[i];
					VStep.MarkList().Add("{} [{}]", requiredAction.m_TaskName, isCompleted ? "\u2714" : "\u2718");
				}
				hasTask = true;
			}

			if(!hasTask)
			{
				VStep.Add("Only required talking.");
			}

			VStep.EndDepth();
		}

		VoteWrapper::AddEmptyline(ClientID);
	}
}

CQuestsBoard* CQuestManager::GetBoardByPos(vec2 Pos) const
{
	for(auto& [key, board] : CQuestsBoard::Data())
	{
		if(distance(board->GetPos(), Pos) < 200)
			return board;
	}
	return nullptr;
}

void CQuestManager::ResetPeriodQuests(CPlayer* pPlayer, ETimePeriod Period) const
{
	// initialize variables
	const auto ClientID = pPlayer->GetCID();
	const auto AccountID = pPlayer->Account()->GetID();
	std::vector<int> vQuestIDsToReset;

	// reset period quests
	for(auto& [QuestID, pQuest] : CPlayerQuest::Data()[ClientID])
	{
		if((Period == WEEK_STAMP && pQuest->Info()->HasFlag(QUEST_FLAG_TYPE_WEEKLY)) ||
			(Period == DAILY_STAMP && pQuest->Info()->HasFlag(QUEST_FLAG_TYPE_DAILY)))
		{
			// only in one direction forward only (skip quests what has previous quest)
			if(pQuest->Info()->GetPreviousQuest() != nullptr)
				continue;

			// reset full next quest line
			auto* pCurrentQuestInfo = pQuest->Info();
			while(pCurrentQuestInfo != nullptr)
			{
				auto* pCurrentQuest = pPlayer->GetQuest(pCurrentQuestInfo->GetID());
				if(pCurrentQuest->IsAccepted() || pCurrentQuest->IsCompleted())
				{
					vQuestIDsToReset.push_back(pCurrentQuest->GetID());
					pCurrentQuest->Reset();
				}

				pCurrentQuestInfo = pCurrentQuestInfo->GetNextQuest();
			}
		}
	}

	// is not empty try remove from database
	if(!vQuestIDsToReset.empty())
	{
		QuestDb::DeleteAccountQuests(vQuestIDsToReset, AccountID);
		GS()->Chat(ClientID, "The daily quests have been updated.");
	}
}

void CQuestManager::Update(CPlayer* pPlayer)
{
	// initialize variables
	const auto ClientID = pPlayer->GetCID();
	const auto& vPlayerQuests = CPlayerQuest::Data()[ClientID];

	// try update quests
	for(auto& [ID, pQuest] : vPlayerQuests)
	{
		if(pQuest->GetState() == QuestState::Accepted)
			pQuest->Update();
	}
}

void CQuestManager::TryAcceptNextQuestChain(CPlayer* pPlayer, int BaseQuestID) const
{
	// check valid quest data
	CQuestDescription* pVerifyQuestInfo = GS()->GetQuestInfo(BaseQuestID);
	if(!pVerifyQuestInfo)
		return;

	// try to accept next quest
	if(const auto* pNextQuest = pVerifyQuestInfo->GetNextQuest())
	{
		auto* pPlayerNextQuest = pPlayer->GetQuest(pNextQuest->GetID());
		if(pPlayerNextQuest && pPlayerNextQuest->GetState() == QuestState::NoAccepted)
			pPlayerNextQuest->Accept();
	}
}

void CQuestManager::TryAcceptNextQuestChainAll(CPlayer* pPlayer) const
{
	// initialize variables
	int ClientID = pPlayer->GetCID();
	const auto& vPlayerQuests = CPlayerQuest::Data()[ClientID];

	// try to accept next quest
	std::ranges::for_each(vPlayerQuests, [this, pPlayer](const auto& pair)
	{
		if(pair.second->GetState() == QuestState::Finished)
			TryAcceptNextQuestChain(pPlayer, pair.first);
	});
}

void CQuestManager::SkipTutorialQuests(CPlayer* pPlayer) const
{
	for(const auto& [QuestID, pQuestInfo] : CQuestDescription::Data())
	{
		if(!pQuestInfo->HasFlag(QUEST_FLAG_TUTORIAL))
			continue;

		auto* pQuest = pPlayer->GetQuest(QuestID);
		if(!pQuest || pQuest->IsCompleted())
			continue;

		if(!pQuest->IsAccepted())
			pQuest->Accept();

		pQuest->SkipObjectivesAndFinish();
	}
}

int CQuestManager::GetUnfrozenItemValue(CPlayer* pPlayer, int ItemID) const
{
	const int ClientID = pPlayer->GetCID();
	int AvailableValue = pPlayer->GetItem(ItemID)->GetValue();
	for(const auto& [ID, pQuest] : CPlayerQuest::Data()[ClientID])
	{
		if(pQuest->GetState() != QuestState::Accepted)
			continue;

		/*for(auto& pStepBot : pQuest->m_vObjectives)
		{
			if(!pStepBot.second.m_StepComplete)
				AvailableValue -= pStepBot.second.GetNumberBlockedItem(ItemID);
		}*/
	}
	return maximum(AvailableValue, 0);
}

int CQuestManager::GetCountCompletedQuests(int ClientID) const
{
	auto& playerQuests = CPlayerQuest::Data()[ClientID];
	return (int)std::ranges::count_if(playerQuests, [](const auto& pair) { return pair.second->IsCompleted(); });;
}
