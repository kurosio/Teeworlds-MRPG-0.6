#include "mob_scaling.h"
#include "tuning_store.h"

#include <algorithm>
#include <cmath>

#include <generated/server_data.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

MobScaling::Fight MobScaling::Calculate(Player Stats, const std::string &Context, const std::string &Profile,
	int Scale, int Party, int Tier, int Depth, bool Boss, int MobPower)
{
	return Model(Stats, Context, Profile, Scale, Party, Tier, Depth, TuningStore::Number, TuningStore::Curve, Boss, MobPower);
}

void MobScaling::Roster::Add(CPlayer *pPlayer)
{
	if(!pPlayer || pPlayer->IsBot() || pPlayer->GetTeam() == TEAM_SPECTATORS || !pPlayer->IsAuthed() || !pPlayer->Account()->IsReadyToPlay())
		return;
	using A = AttributeIdentifier;
	const auto Chance = [&](A ID, double Default = 0.) { return pPlayer->GetTotalAttributeChance(ID).value_or(Default) / 100.; };
	const double BaseHit = std::max(1, pPlayer->GetTotalAttributeValue(A::DMG)) +
		Chance(A::Crit) * std::max(1, pPlayer->GetTotalAttributeValue(A::CritDMG));
	constexpr A aWeaponDamage[] = {A::HammerDMG, A::GunDMG, A::ShotgunDMG, A::GrenadeDMG, A::RifleDMG};
	double BestDps = BaseHit;
	for(int Weapon = WEAPON_HAMMER; Weapon <= WEAPON_LASER; ++Weapon)
	{
		const auto Item = pPlayer->GetEquippedSlotItemID(GetEquipByWeapon(Weapon));
		if(!Item || pPlayer->GetItem(*Item)->GetDurability() <= 0)
			continue;
		const double Delay = std::max(1, g_pData->m_Weapons.m_aId[Weapon].m_Firedelay);
		const double Hit = BaseHit + std::max(0, pPlayer->GetTotalAttributeValue(aWeaponDamage[Weapon - WEAPON_HAMMER]));
		constexpr double CombatUptime = .35;
		BestDps = std::max(BestDps, Hit * std::max(1., Chance(A::AttackSPD, 100.)) * CombatUptime * 1000. / Delay);
	}
	const double Health = std::max(1, pPlayer->GetMaxHealth());
	const double Expected = std::max(1., TuningStore::Curve("targets.player_power_curve", pPlayer->Account()->GetLevel(),
		10. * std::max(1, pPlayer->Account()->GetLevel())));
	TotalDps += BestDps;
	TotalEhp += Health;
	TotalReadiness += std::sqrt(BestDps * Health) / Expected;
	++Count;
}
