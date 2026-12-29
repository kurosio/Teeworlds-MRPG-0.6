/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_ENTITIES_CHARACTER_H
#define GAME_SERVER_ENTITIES_CHARACTER_H

#include <game/server/core/balance/mob_scaling.h>
#include <map>

#include <game/server/entity.h>

#include <tools/tiles_handler.h>

enum
{
	SAFEFLAG_HAMMER_HIT_DISABLED = 1 << 0,
	SAFEFLAG_COLLISION_DISABLED = 1 << 1,
	SAFEFLAG_HOOK_HIT_DISABLED = 1 << 2,
	SAFEFLAG_DAMAGE_DISABLED = 1 << 3
};

enum
{
	FORCE_FLAG_CANT_SELF = 1 << 0,
	FORCE_FLAG_CANT_ALL = 1 << 1,
	DAMAGE_FLAG_MOB_EFFECT = 1 << 2,
};

class CPlayerBot;
class CMultipleOrbit;
class CEntityFishingRod;

class CCharacter : public CEntity
{
	MACRO_ALLOC_POOL_ID()

	class CPlayer* m_pPlayer {};

	int m_LastWeapon {};
	int m_QueuedWeapon {};
	bool m_ScenarioIncomingDamageDisabled {};
	bool m_ScenarioOutgoingDamageDisabled {};
	bool m_ScenarioFireDisabled {};

	// ninja
	struct
	{
		vec2 m_ActivationDir;
		int m_CurrentMoveTime;
		int m_OldVelAmount;
	} m_Ninja {};

	// info for dead reckoning
	CCharacterCore m_SendCore {}; // core that we should send
	CCharacterCore m_ReckoningCore {}; // the dead reckoning core

	int GetMaxWaterAir() const;
	void HandleWater(CTuningParams* TuningParams);

	void HandleReload();
	void HandleWeaponSwitch();
	void FireWeapon();
	void DoWeaponSwitch();

	void HandleHookActions();
	bool HandleHammerActions(vec2 Direction, vec2 ProjStartPos);
	void HandleBuff(CTuningParams* TuningParams);
	void HandlePlayer();
	bool CanAccessWorld() const;

	bool FireHammer(vec2 Direction, vec2 ProjStartPos, int Damage);
	bool FireGun(vec2 Direction, vec2 ProjStartPos, int Damage);
	bool FireShotgun(vec2 Direction, vec2 ProjStartPos, int Damage);
	bool FireGrenade(vec2 Direction, vec2 ProjStartPos, int Damage);
	bool FireRifle(vec2 Direction, vec2 ProjStartPos, int Damage);

	void HandleTilesImpl(int Index);

protected:
	CTileHandler* m_pTilesHandler {};
	int m_LastDamageByClient {};
	MobScaling::DamageBudget m_MobDamageBudget;
	bool m_Alive {};
	int m_Health {};
	int m_Mana {};
	int m_ReckoningTick {};
	int m_LastNoAmmoSound {};
	int m_NumInputs {};
	int m_TriggeredEvents {};
	int m_LastAction {};
	int m_ReloadTimer {};
	int m_AttackTick {};
	int m_EmoteType {};
	int m_EmoteStop {};
	int m_SafeTickFlags {};
	int m_WaterAir {};
	std::string m_Zonename {};
	CMultipleOrbit* m_pMultipleOrbit {};

	// misc modules or skills variables
	int m_LastRingChainLightningAttack {};

	void HandleWeapons();
	void HandleNinja();
	bool HandleTiles();
	void HandleIndependentTuning();

	void HandleSafeFlags();
	bool StartConversation(CPlayerBot* pTarget) const;
	void HandleEventsDeath(int Killer, vec2 Force) const;

	void AutoUseHealingPotionIfNeeded() const;
	void AutoUseManaPotionIfNeeded() const;
	void TryUsePotion(std::optional<int> optItemID) const;

public:
	// these are non-heldback inputs
	CNetObj_PlayerInput m_Input {};
	CNetObj_PlayerInput m_LatestPrevInput {};
	CNetObj_PlayerInput m_LatestInput {};
	bool m_AutoFishingEnabled {};
	CEntityFishingRod* m_pFishingRod {};

	static constexpr int ms_PhysSize = 28;
	CCharacterCore m_Core {};

	int m_TuneZoneOverride {};
	int m_MoveRestrictions {};
	std::map<const void*, unsigned> m_CinematicOwners;
	bool m_ScenarioMovementDisabled {};
	vec2 m_RespawnedPos{};
	vec2 m_PrevPos {};

	// constructors
	CCharacter(CGameWorld *pWorld);
	~CCharacter() override;

	CPlayer *GetPlayer() const { return m_pPlayer; }
	CTileHandler *GetTiles() const { return m_pTilesHandler; }

	void Tick() override;
	void TickDeferred() override;
	void Snap(int SnappingClient) override;
	void PostSnap() override;

	virtual bool Spawn(class CPlayer* pPlayer, vec2 Pos);
	virtual void GiveRandomEffects(int To);
	virtual bool TakeDamage(vec2 Force, int Damage, int FromCID, int Weapon, int ForceFlag = 0);
	virtual void Die(int Killer, int Weapon);
	virtual void HandleTuning();

	vec2 GetVelocity() const override { return m_Core.m_Vel; }
	void SetVelocity(vec2 NewVelocity) override;
	void AddVelocity(vec2 Addition);
	void ApplyMoveRestrictions();
	//! Soft freeze: blocks input/control/jump/hook but keeps gravity, so the
	//! character falls to the ground instead of hanging in the air.
	bool IsScenarioMovementDisabled() const { return m_ScenarioMovementDisabled; }
	void SetScenarioMovementDisabled(bool MovementDisabled);
	//! Holds the character exactly at Pos: entity, core and previous positions, no velocity.
	//! Asserts the hard (pinned) freeze; use SetScenarioPositionPinned to release it.
	void PinPosition(vec2 Pos);
	//! Hard freeze for mobs casting a skill: pins the character at Pos in the air
	//! (gravity suspended) and blocks movement; releases the pin when Pinned is false.
	void SetScenarioPositionPinned(bool Pinned, vec2 Pos);
	bool IsCinematic() const { return !m_CinematicOwners.empty(); }
	void PushCinematic(const void* pOwner);
	void PopCinematic(const void* pOwner);
	void ClearCinematic(const void* pOwner);
	void SetScenarioRestrictions(bool MovementDisabled, bool IncomingDamageDisabled, bool OutgoingDamageDisabled, bool FireDisabled = false);
	void SetAttackSpeedReloadTimer(int Weapon, float WeaponDelayFactor = 1.0f);

	void OnPredictedInput(CNetObj_PlayerInput *pNewInput);
	void OnDirectInput(CNetObj_PlayerInput *pNewInput);
	void ResetHook();
	void ResetInput();
	bool IsGrounded() const;
	bool IsCollisionFlag(int Flag) const;
	CPlayer* GetHookedPlayer() const;
	void SetDoorHit(int ID = TEAM_ALL);

	const char* GetZonename() const { return m_Zonename.c_str(); }
	void SetSafeFlags(int Flags = SAFEFLAG_DAMAGE_DISABLED | SAFEFLAG_HAMMER_HIT_DISABLED | SAFEFLAG_COLLISION_DISABLED | SAFEFLAG_HOOK_HIT_DISABLED) { m_SafeTickFlags = Flags; }
	virtual bool IsAllowedPVP(int FromID) const;
	bool IsAlive() const { return m_Alive; }
	void SetEmoticonDDNet(int Emoticon, int Sec, bool SendEmoticon);
	void SetEmote(int Emote, int Sec, bool SendEmoticon);
	void SetWeapon(int Weapon);
	bool IncreaseHealth(int Amount);
	//! Writes the health of a live character to a percent of its own maximum (0..100): 100 heals
	//! fully, 0 kills it through the normal death. It never changes who the character is targeting.
	void SetHealthPercent(int Percent);
	bool IncreaseMana(int Amount);
	bool TryUseMana(int Mana);
	int Mana() const { return m_Mana; }
	int Health() const { return m_Health; }
	void AddMultipleOrbit(bool Projectile, int Amount, int PickupType, int Subtype, int OrbitType);
	void RemoveMultipleOrbit(bool Projectile, int Amount, int PickupType, int Subtype, int OrbitType) const;
	virtual bool GiveWeapon(int Weapon, int Ammo);
	bool RemoveWeapon(int Weapon);
	void ChangePosition(vec2 NewPos);
	void UpdateEquippedStats(std::optional<int> UpdatedItemID = std::nullopt);
	vec2 GetMousePos() const;
	CPlayer* GetLastPlayerAttacker(int Timeout) const;
	int GetTotalDamageByWeapon(int Weapon) const;

private:
	void TryActivateChainLightning(int EquippedItemId, std::optional<int> DamageOpt);
	int CalculateChainLightningCooldown() const;
};

#endif
