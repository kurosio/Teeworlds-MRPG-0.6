#include "vote_optional.h"
#include <game/server/gamecontext.h>

CGS* CVoteOptional::GS() const
{
    return (CGS*)Instance::GameServerPlayer(m_ClientID);
}

CPlayer* CVoteOptional::GetPlayer() const
{
    return GS()->GetPlayer(m_ClientID);
}

bool CVoteOptional::ExecuteVote(bool voteState)
{
    if(m_Callback)
    {
        if(CPlayer* pPlayer = GetPlayer())
            m_Callback(pPlayer, voteState);

        CNetMsg_Sv_VoteStatus voteStatusMsg;
        voteStatusMsg.m_Total = 1;
        voteStatusMsg.m_Yes = voteState;
        voteStatusMsg.m_No = !voteState;
        voteStatusMsg.m_Pass = 0;
        GS()->CreatePlayerSound(m_ClientID, voteState ? SOUND_CTF_CAPTURE : SOUND_CTF_DROP);
        Server()->SendPackMsg(&voteStatusMsg, MSGFLAG_VITAL, m_ClientID);

        m_CloseTime = time_get() + (time_freq() / 2);
        return true;
    }

    return false;
}

void CVoteOptional::HandleVoteOptionals(int clientID, bool suspended)
{
    const auto It = Data().find(clientID);
    if(It == Data().end() || It->second.empty())
        return;

    auto& Queue = It->second;
    if(suspended)
    {
        Queue.front().m_Active = false;
        return;
    }

    auto& Option = Queue.front();
    const auto Remaining = Option.m_CloseTime - time_get();
    if(Remaining <= 0 || (Option.m_CloseCondition && Option.m_CloseCondition(Option.GetPlayer())))
    {
        if(Option.m_Active)
        {
            CNetMsg_Sv_VoteSet Msg;
            Msg.m_Timeout = 0;
            Msg.m_pDescription = "";
            Msg.m_pReason = "";
            Instance::Server()->SendPackMsg(&Msg, MSGFLAG_VITAL, clientID);
        }
        Queue.pop();
        return;
    }

    if(!Option.m_Active)
    {
        CNetMsg_Sv_VoteSet Msg;
        Msg.m_Timeout = 1 + (Remaining - 1) / time_freq();
        Msg.m_pDescription = Option.m_Description.c_str();
        Msg.m_pReason = "";
        Instance::Server()->SendPackMsg(&Msg, MSGFLAG_VITAL, clientID);
        Option.m_Active = true;
    }
}
