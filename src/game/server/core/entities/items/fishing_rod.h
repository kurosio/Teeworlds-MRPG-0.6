#ifndef GAME_SERVER_CORE_ENTITIES_TOOLS_FISHING_ROD_H
#define GAME_SERVER_CORE_ENTITIES_TOOLS_FISHING_ROD_H

#include <entities/physics/rope.h>
#include <game/server/entity.h>

class CPlayer;
class CCharacter;
class CProfession;
struct GatheringNode;
class CEntityFishingRod : public CEntity
{
	struct FishingNow
	{
		enum State
		{
			WAITING,
			HOOKING,
			PULLING,
			SUCCESS,
			AWAY,
		};

		std::optional<vec2> m_FromPoint {};
		float m_InterpolatedX{};
		int m_State {};
		int m_Health {};
		int m_HookingTime {};
	};

	enum
	{
		ROD = 0,
		NUM_ROD_POINTS = 3,

		ROPE,
		NUM_ROPE_POINTS = 8,
	};

	std::optional<vec2> m_WorkerTarget;
	int m_CastTicks {};
	bool m_FloatInWater {};
	bool m_AutoMode {};
	int m_LastAutoPullTick {};
	vec2 m_EndRodPoint {};
	RopePhysic m_Rope {};
	FishingNow m_Fishing{};

	vec2 CalculateRodPoint(bool FacingRight, size_t Segment) const;
	void UpdateRodEndPoint(const CCharacter* pChar);

	void FishingTick(CPlayer* pPlayer, CProfession* pFisherman, GatheringNode* pNode, const char* pRodName);
	void TickWorker(CCharacter* pChar);
	bool PullRequested();
	void RewardPlayer(CPlayer* pPlayer, CProfession* pFisherman, GatheringNode* pNode, int ItemID, int Value);

public:
	static constexpr float LineLength = (NUM_ROPE_POINTS - 1) * 64.f;
	static vec2 RodTip(vec2 Pos, bool FacingRight) { return Pos + vec2(FacingRight ? 160.f : -160.f, -40.f); }
	bool Targets(vec2 Water) const { return m_WorkerTarget == Water; }

	CEntityFishingRod(CGameWorld* pGameWorld, int ClientID, vec2 Position, vec2 Force, bool AutoMode, std::optional<vec2> WorkerTarget = std::nullopt);
	~CEntityFishingRod() override;

	bool IsWaitingState() const { return m_Fishing.m_State == FishingNow::WAITING; }

	void Tick() override;
	void Snap(int SnappingClient) override;
};

#endif
