#include "mob_scaling.h"
#include "tuning_store.h"

#include <algorithm>
#include <cmath>

MobScaling::Fight MobScaling::Calculate(Player Stats, const std::string &Context, const std::string &Profile,
	int Scale, int Party, int Tier, int Depth)
{
	return Model(Stats, Context, Profile, Scale, Party, Tier, Depth, TuningStore::Number, TuningStore::Curve);
}
