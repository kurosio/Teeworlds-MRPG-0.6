#ifndef ENGINE_SERVER_WORLD_STATE_H
#define ENGINE_SERVER_WORLD_STATE_H

enum class EWorldStatus
{
	Preparing,
	Ready,
	Failed
};

class CWorldState
{
	enum class EPhase { Inactive, Active, Failed };
	EPhase m_Phase = EPhase::Inactive;
	bool m_Requested = false;

public:
	enum class EAction { None, Prepare, Release };

	bool Active() const { return m_Phase == EPhase::Active; }

	EWorldStatus Request()
	{
		if(m_Phase == EPhase::Failed)
			return EWorldStatus::Failed;
		m_Requested = true;
		return Active() ? EWorldStatus::Ready : EWorldStatus::Preparing;
	}

	void Complete(bool Success)
	{
		m_Phase = Success ? EPhase::Active : EPhase::Failed;
	}

	EAction EndTick(bool Pinned, bool Occupied)
	{
		const bool Requested = m_Requested;
		m_Requested = false;
		// All waiters observe the same failure for one tick before retrying.
		if(m_Phase == EPhase::Failed)
			m_Phase = EPhase::Inactive;
		if(!Active())
			return Requested ? EAction::Prepare : EAction::None;
		if(Pinned || Occupied || Requested)
			return EAction::None;
		m_Phase = EPhase::Inactive;
		return EAction::Release;
	}
};

#endif
