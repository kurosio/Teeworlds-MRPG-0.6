-- Add the guild progression columns and the guild unique indexes to an
-- existing shared tw_guilds table. Run it against the shared schema, for
-- example:
--   mysql -u root -p mrpg_shared < sql/upgrade_tw_guilds.sql
--
-- The column types and defaults match mrpg_shared.sql. The script is safe to
-- run more than once: IF NOT EXISTS skips columns and indexes that are already
-- present, no existing column is changed or dropped, and existing rows keep
-- their values; only the new columns receive their default (0).
--
-- Remove existing rows with the same Name or LeaderUID before running the
-- script; the unique indexes cannot be created while they exist.
ALTER TABLE `tw_guilds`
  ADD COLUMN IF NOT EXISTS `QuestExperienceLevel` tinyint(3) unsigned NOT NULL DEFAULT 0 AFTER `DecorationSlots`,
  ADD COLUMN IF NOT EXISTS `QuestGoldLevel` tinyint(3) unsigned NOT NULL DEFAULT 0 AFTER `QuestExperienceLevel`,
  ADD COLUMN IF NOT EXISTS `MobDropChanceLevel` tinyint(3) unsigned NOT NULL DEFAULT 0 AFTER `QuestGoldLevel`,
  ADD COLUMN IF NOT EXISTS `FarmGrowthLevel` tinyint(3) unsigned NOT NULL DEFAULT 0 AFTER `MobDropChanceLevel`,
  ADD COLUMN IF NOT EXISTS `GuildExperienceLevel` tinyint(3) unsigned NOT NULL DEFAULT 0 AFTER `FarmGrowthLevel`;

-- The game checks the name and the leader before an insert, but two servers can
-- pass the check at the same time. The indexes are the authority, and the code
-- reads the duplicate-key error to tell a taken name or leader from an id
-- collision.
ALTER TABLE `tw_guilds`
  ADD UNIQUE INDEX IF NOT EXISTS `UQ_GuildName` (`Name`),
  ADD UNIQUE INDEX IF NOT EXISTS `UQ_GuildLeader` (`LeaderUID`);
