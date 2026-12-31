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
	bool m_Requested = false;
	bool m_Active = false;
	bool m_Failed = false;

public:
	bool Active() const { return m_Active; }
	bool Requested() const { return m_Requested; }

	EWorldStatus Request()
	{
		if(m_Failed)
			return EWorldStatus::Failed;
		m_Requested = true;
		return m_Active ? EWorldStatus::Ready : EWorldStatus::Preparing;
	}

	void Complete(bool Success)
	{
		m_Active = Success;
		m_Failed = !Success;
	}

	bool EndTick(bool Pinned, bool Occupied)
	{
		const bool Release = m_Active && !Pinned && !Occupied && !m_Requested;
		m_Requested = false;
		m_Failed = false;
		if(Release)
			m_Active = false;
		return Release;
	}
};

#endif
