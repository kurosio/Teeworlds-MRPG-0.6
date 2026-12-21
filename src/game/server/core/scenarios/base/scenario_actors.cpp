#include "scenario_actors.h"

#include <game/server/gamecontext.h>

CPlayerBot* ScenarioActors::Create(CGS* pGS, const std::string& Tag, CreateParams Params, int64_t ClientMask)
{
	if(!pGS || Tag.empty() || !DataBotInfo::IsDataBotValid(Params.m_BotID))
		return nullptr;

	// a tag names one actor: creating it again replaces the previous one
	m_pGS = pGS;
	Remove(Tag);

	auto pState = std::make_shared<ScenarioActorState>();
	pState->m_BotID = Params.m_BotID;
	pState->m_WorldID = pGS->GetWorldID();
	pState->m_SpawnPos = Params.m_Position;
	pState->m_ClientMask = ClientMask;
	pState->m_Power = maximum(1, Params.m_Power);
	pState->m_pDialog = std::move(Params.m_pDialog);
	pState->SetBehavior(std::move(Params.m_Behavior));

	CPlayerBot* pBot = pGS->CreateBot(TYPE_BOT_ACTOR, Params.m_BotID, NOPE);
	if(!pBot)
		return nullptr;

	pBot->InitActorState(pState);
	m_ActorsByTag.insert_or_assign(Tag, Actor {pBot->GetCID(), std::move(pState)});
	return pBot;
}

CPlayerBot* ScenarioActors::FindBot(const Actor& Entry) const
{
	// the slot can be reused by another bot once ours is gone: the state identifies the actor
	auto* pBot = m_pGS ? dynamic_cast<CPlayerBot*>(m_pGS->GetPlayer(Entry.m_ClientID)) : nullptr;
	if(!pBot || pBot->IsMarkedForDestroy() || pBot->GetActorState() != Entry.m_pState.get())
		return nullptr;
	return pBot;
}

bool ScenarioActors::Remove(std::string_view Tag)
{
	const auto It = m_ActorsByTag.find(Tag);
	if(It == m_ActorsByTag.end())
		return false;

	if(CPlayerBot* pBot = FindBot(It->second))
		pBot->Vanish();
	m_ActorsByTag.erase(It);
	return true;
}

CPlayerBot* ScenarioActors::Find(std::string_view Tag) const
{
	const auto It = m_ActorsByTag.find(Tag);
	return It == m_ActorsByTag.end() ? nullptr : FindBot(It->second);
}

ScenarioActorState* ScenarioActors::State(std::string_view Tag) const
{
	const auto It = m_ActorsByTag.find(Tag);
	return It != m_ActorsByTag.end() && FindBot(It->second) ? It->second.m_pState.get() : nullptr;
}

void ScenarioActors::Clear()
{
	for(const auto& [Tag, Entry] : m_ActorsByTag)
	{
		if(CPlayerBot* pBot = FindBot(Entry))
			pBot->Vanish();
	}
	m_ActorsByTag.clear();
}

void ScenarioActors::SetClientMask(int64_t ClientMask)
{
	for(auto& [Tag, Entry] : m_ActorsByTag)
		Entry.m_pState->m_ClientMask = ClientMask;
}

void ScenarioActors::ForEach(const std::function<void(const std::string& Tag, CPlayerBot& Bot, ScenarioActorState& State)>& Func)
{
	std::erase_if(m_ActorsByTag, [this, &Func](auto& Entry)
	{
		CPlayerBot* pBot = FindBot(Entry.second);
		if(!pBot)
			return true;
		Func(Entry.first, *pBot, *Entry.second.m_pState);
		return false;
	});
}
