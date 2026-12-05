/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_VARIABLES_H
#define GAME_VARIABLES_H
#undef GAME_VARIABLES_H // this file will be included several times

// client
MACRO_CONFIG_INT(ClPredict, cl_predict, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Use prediction for objects in the game world")
MACRO_CONFIG_INT(ClPredictPlayers, cl_predict_players, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Predict movements of other players")
MACRO_CONFIG_INT(ClPredictProjectiles, cl_predict_projectiles, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Predict position of projectiles")
MACRO_CONFIG_INT(ClNameplates, cl_nameplates, 1, 0, 1, CFGFLAG_CLIENT|CFGFLAG_SAVE, "Show name plates")
MACRO_CONFIG_INT(ClNameplatesAlways, cl_nameplates_always, 1, 0, 1, CFGFLAG_CLIENT|CFGFLAG_SAVE, "Always show name plates disregarding of distance")
MACRO_CONFIG_INT(ClNameplatesTeamcolors, cl_nameplates_teamcolors, 1, 0, 1, CFGFLAG_CLIENT|CFGFLAG_SAVE, "Use team colors for name plates")
MACRO_CONFIG_INT(ClNameplatesSize, cl_nameplates_size, 30, 0, 100, CFGFLAG_CLIENT|CFGFLAG_SAVE, "Size of the name plates from 0 to 100%")
MACRO_CONFIG_INT(ClAutoswitchWeapons, cl_autoswitch_weapons, 0, 0, 1, CFGFLAG_CLIENT|CFGFLAG_SAVE, "Auto switch weapon on pickup")
MACRO_CONFIG_INT(ClShowhud, cl_showhud, 1, 0, 1, CFGFLAG_CLIENT|CFGFLAG_SAVE, "Show ingame HUD")
MACRO_CONFIG_INT(ClShowChat, cl_showchat, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show chat")
MACRO_CONFIG_INT(ClFilterchat, cl_filterchat, 0, 0, 2, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show chat messages from: 0=all, 1=friends only, 2=no one")
MACRO_CONFIG_INT(ClShowsocial, cl_showsocial, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show social data like names, clans, chat etc.")
MACRO_CONFIG_INT(ClShowfps, cl_showfps, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show ingame FPS counter")
MACRO_CONFIG_INT(ClDisableWhisper, cl_disable_whisper, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Disable completely the whisper feature.")
MACRO_CONFIG_INT(ClWarningTeambalance, cl_warning_teambalance, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Warn about team balance")
MACRO_CONFIG_INT(ClDynamicCamera, cl_dynamic_camera, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Switches camera mode. 0=static camera, 1=dynamic camera")
MACRO_CONFIG_INT(ClMouseDeadzone, cl_mouse_deadzone, 300, 0, 0, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Zone that doesn't trigger the dynamic camera")
MACRO_CONFIG_INT(ClMouseFollowfactor, cl_mouse_followfactor, 60, 0, 200, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Trigger amount for the dynamic camera")
MACRO_CONFIG_INT(ClMouseMaxDistanceDynamic, cl_mouse_max_distance_dynamic, 1000, 1, 2000, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Mouse max distance, in dynamic camera mode")
MACRO_CONFIG_INT(ClMouseMaxDistanceStatic, cl_mouse_max_distance_static, 400, 1, 2000, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Mouse max distance, in static camera mode")
MACRO_CONFIG_INT(ClCustomizeSkin, cl_customize_skin, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Use a customized skin")
MACRO_CONFIG_INT(ClShowUserId, cl_show_user_id, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show the ID for every user")
MACRO_CONFIG_INT(ClDialogsSpeedNPC, cl_mmo_dialogs_speeed_npc, 80, 80, 150, CFGFLAG_CLIENT | CFGFLAG_SAVE, "dialoges speed with npc (mrpg)")
MACRO_CONFIG_INT(ClShowMEffects, cl_mmo_effects, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Disable effects (mrpg)")
MACRO_CONFIG_INT(ClShowAuthMenu, cl_mmo_show_auth_menu, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show auth menu (mrpg)")
MACRO_CONFIG_INT(ClShowVoteColor, cl_mmo_show_vote_color, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show colored votes in mmo server")
MACRO_CONFIG_STR(GameTexture, mmo_game_texture, 255, "\0", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Gameskin texture")
MACRO_CONFIG_STR(GameParticles, mmo_particle_texture, 255, "\0", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Particle texture")
MACRO_CONFIG_STR(GameEmoticons, mmo_emoticons_texture, 255, "\0", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Emoticons texture")
MACRO_CONFIG_STR(GameCursor, mmo_cursor_texture, 255, "\0", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Cursor texture")
MACRO_CONFIG_STR(GameEntities, mmo_entities_texture, 255, "\0", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Entities texture")
MACRO_CONFIG_INT(ClGBrowser, cl_gbrowser, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Gamer server browser")
MACRO_CONFIG_INT(HdColorProgress, hud_color_progress, 48127, 0, 16777215, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Color progress bar hud")
MACRO_CONFIG_INT(ClAdaptivePickups, cl_adaptive_pickups, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Make pickups grey when you don't need them")
MACRO_CONFIG_INT(ClHTTPConnectTimeoutMs, cl_http_connect_timeout_ms, 2000, 0, 100000, CFGFLAG_CLIENT | CFGFLAG_SAVE, "HTTP downloads: timeout for the connect phase in milliseconds (0 to disable)")
MACRO_CONFIG_INT(ClHTTPLowSpeedLimit, cl_http_low_speed_limit, 500, 0, 100000, CFGFLAG_CLIENT | CFGFLAG_SAVE, "HTTP downloads: Set low speed limit in bytes per second (0 to disable)")
MACRO_CONFIG_INT(ClHTTPLowSpeedTime, cl_http_low_speed_time, 5, 0, 100000, CFGFLAG_CLIENT | CFGFLAG_SAVE, "HTTP downloads: Set low speed limit time period (0 to disable)")
MACRO_CONFIG_INT(ClShowWelcome, cl_show_welcome, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show initial set-up dialog")
MACRO_CONFIG_INT(ClMotdTime, cl_motd_time, 5, 0, 100, CFGFLAG_CLIENT | CFGFLAG_SAVE, "How long to show the server message of the day")
MACRO_CONFIG_INT(ClShowXmasHats, cl_show_xmas_hats, 1, 0, 2, CFGFLAG_CLIENT | CFGFLAG_SAVE, "0=never, 1=during christmas, 2=always")
MACRO_CONFIG_INT(ClShowEasterEggs, cl_show_easter_eggs, 1, 0, 2, CFGFLAG_CLIENT | CFGFLAG_SAVE, "0=never, 1=during easter, 2=always")
MACRO_CONFIG_STR(ClVersionServer, cl_version_server, 100, "version.teeworlds.com", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Server to use to check for new versions")
MACRO_CONFIG_STR(ClFontfile, cl_fontfile, 255, "DejaVuSans.ttf", CFGFLAG_CLIENT | CFGFLAG_SAVE, "What font file to use")
MACRO_CONFIG_STR(ClLanguagefile, cl_languagefile, 255, "", CFGFLAG_CLIENT | CFGFLAG_SAVE, "What language file to use")
MACRO_CONFIG_INT(UiBrowserPage, ui_browser_page, 5, 5, 9, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Interface serverbrowser page")
MACRO_CONFIG_INT(UiSettingsPage, ui_settings_page, 0, 0, 6, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Interface settings page")
MACRO_CONFIG_STR(UiInternetServerAddress, ui_internet_server_address, 64, "localhost:8303", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Interface server address (Internet page)")
MACRO_CONFIG_STR(UiLanServerAddress, ui_lan_server_address, 64, "localhost:8303", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Interface server address (LAN page)")
MACRO_CONFIG_INT(UiMousesens, ui_mousesens, 100, 1, 100000, CFGFLAG_SAVE | CFGFLAG_CLIENT, "Mouse sensitivity for menus/editor")
MACRO_CONFIG_INT(UiJoystickSens, ui_joystick_sens, 100, 1, 100000, CFGFLAG_SAVE | CFGFLAG_CLIENT, "Joystick sensitivity for menus/editor")
MACRO_CONFIG_INT(UiAutoswitchInfotab, ui_autoswitch_infotab, 1, 0, 1, CFGFLAG_SAVE | CFGFLAG_CLIENT, "Switch to the info tab when clicking on a server")
MACRO_CONFIG_INT(GfxNoclip, gfx_noclip, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Disable clipping")
MACRO_CONFIG_STR(ClMenuMap, cl_menu_map, 64, "mmo", CFGFLAG_CLIENT | CFGFLAG_SAVE, "Background map in the menu, auto = automatic based on season")
MACRO_CONFIG_INT(ClShowMenuMap, cl_show_menu_map, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Display background map in the menu")
MACRO_CONFIG_INT(ClMenuAlpha, cl_menu_alpha, 40, 0, 75, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Transparency of the menu background")
MACRO_CONFIG_INT(ClRotationRadius, cl_rotation_radius, 30, 1, 500, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Menu camera rotation radius")
MACRO_CONFIG_INT(ClRotationSpeed, cl_rotation_speed, 40, 1, 120, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Menu camera rotations in seconds")
MACRO_CONFIG_INT(ClCameraSpeed, cl_camera_speed, 5, 1, 10, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Menu camera speed")
MACRO_CONFIG_INT(ClShowStartMenuImages, cl_show_start_menu_images, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Show start menu images")
MACRO_CONFIG_INT(ClSkipStartMenu, cl_skip_start_menu, 0, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Skip the start menu")
MACRO_CONFIG_INT(ClStatboardInfos, cl_statboard_infos, 1259, 1, 2047, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Mask of info to display on the global statboard")

// -----------------------
// Time and Periodic Events Configuration
// -----------------------
MACRO_CONFIG_INT(SvInfoChangeDelay, sv_info_change_delay, 5, 0, 9999, CFGFLAG_SERVER, "Delay (in seconds) between info changes (skin/color), set high to avoid rapid changes")

// -----------------------
// Message Configuration
// -----------------------
MACRO_CONFIG_STR(SvMotd, sv_motd, 900, "", CFGFLAG_SERVER, "Message of the day to display for the clients")

// -----------------------
// Inactivity and Kick Configuration
// -----------------------
MACRO_CONFIG_INT(SvInactiveKickTime, sv_inactivekick_time, 3, 0, 1000, CFGFLAG_SERVER, "Time in minutes to wait before handling inactive clients")
MACRO_CONFIG_INT(SvInactiveKick, sv_inactivekick, 2, 0, 3, CFGFLAG_SERVER, "How to deal with inactive clients (0=move to spectator, 1=move to spectator and kick, 2=kick or move to free spectator slot, 3=kick directly)")

// -----------------------
// Skill Points Configuration
// -----------------------
MACRO_CONFIG_INT(SvSkillPointsPerLevel, sv_skill_points_per_level, 5, 0, 100, CFGFLAG_SERVER, "Number of Skill Points awarded per level up")
MACRO_CONFIG_INT(SvSkillPointsDropChanceMob, sv_skill_points_drop_chance_mob, 5, 0, 100, CFGFLAG_SERVER, "Chance (in percent) for Skill Points to drop from regular mobs")
MACRO_CONFIG_INT(SvSkillPointsDropChanceRareMob, sv_skill_points_drop_chance_rare_mob, 10, 0, 100, CFGFLAG_SERVER, "Chance (in percent) for Skill Points to drop from rare mobs")

// -----------------------
// Teleportation and Interaction Configuration
// -----------------------
MACRO_CONFIG_INT(SvTeleportFeePerDistance, sv_teleport_fee_per_distance, 12, 0, 10000, CFGFLAG_SERVER, "Teleportation fee per unit of world distance")

// -----------------------
// Inventory and Resource Management Configuration
// -----------------------
MACRO_CONFIG_INT(SvEnchantUpgradeInfluence, sv_enchant_upgrade_influence, 250, 10, 500, CFGFLAG_SERVER, "Enchant upgrade influence")
MACRO_CONFIG_INT(SvEnchantIncreaseInfluence, sv_enchant_increase_influence, 40, 10, 100, CFGFLAG_SERVER, "Enchant increase influence")
MACRO_CONFIG_INT(SvEnchantPriceFactor, sv_enchant_price_factor, 2, 1, 1000, CFGFLAG_SERVER, "Enchant price factor by upgrade cost")

MACRO_CONFIG_INT(SvPercentProductsByPrice, sv_percent_products_by_price, 10, 1, 100, CFGFLAG_SERVER, "Percent from price for products cost")
MACRO_CONFIG_INT(SvWarehouseProductsCanTake, sv_warehouse_products_can_take, 50, 10, 100000, CFGFLAG_SERVER, "Maximum amount of products a player can carry from the warehouse")
MACRO_CONFIG_INT(SvGatheringEntitiesPerTile, sv_gathering_entities_per_tile, 2, 1, 4, CFGFLAG_SERVER, "Number of entities that can be gathering from a single tile")
MACRO_CONFIG_INT(SvUpdateEntityTextNames, sv_update_ent_text_names, 50, 25, 1000, CFGFLAG_SERVER, "Frequency of updating entity text names")

// Quest reward scaling: independent rates, shared level-based formula.
MACRO_CONFIG_INT(SvQuestExperiencePercentPerLevel, sv_quest_experience_percent_per_level, 40, 0, 1000, CFGFLAG_SERVER, "Extra quest experience percent per level after level 1 (0 disables scaling)")
MACRO_CONFIG_INT(SvQuestGoldPercentPerLevel, sv_quest_gold_percent_per_level, 40, 0, 1000, CFGFLAG_SERVER, "Extra quest gold percent per level after level 1 (0 disables scaling)")
MACRO_CONFIG_INT(SvQuestRepeatableRewardMaxLevel, sv_quest_repeatable_reward_max_level, 30, 1, 1000, CFGFLAG_SERVER, "Player level cap for repeatable quest reward scaling")

MACRO_CONFIG_INT(SvActivityCoinMainQuestReward, sv_activity_coin_main_quest, 10, 1, 100000, CFGFLAG_SERVER, "Activity Coin reward for completing a main quest")
MACRO_CONFIG_INT(SvActivityCoinSideQuestReward, sv_activity_coin_side_quest, 10, 1, 100000, CFGFLAG_SERVER, "Activity Coin reward for completing a side quest")
MACRO_CONFIG_INT(SvActivityCoinRepeatableQuestReward, sv_activity_coin_repeat_quest, 5, 1, 100000, CFGFLAG_SERVER, "Activity Coin reward for completing a repeatable quest")
MACRO_CONFIG_INT(SvActivityCoinDailyQuestReward, sv_activity_coin_daily_quest, 10, 1, 100000, CFGFLAG_SERVER, "Activity Coin reward for completing a daily quest")
MACRO_CONFIG_INT(SvActivityCoinWeeklyQuestReward, sv_activity_coin_weekly_quest, 40, 1, 100000, CFGFLAG_SERVER, "Activity Coin reward for completing a weekly quest")
MACRO_CONFIG_INT(SvActivityCoinPeriodicRewardInterval, sv_activity_coin_reward_interval, 10, 1, 1440, CFGFLAG_SERVER, "Interval in minutes between periodic Activity Coin rewards while online")
MACRO_CONFIG_INT(SvActivityCoinPeriodicRewardAmount, sv_activity_coin_reward_amount, 10, 1, 100000, CFGFLAG_SERVER, "Amount of Activity Coins granted periodically while online")

MACRO_CONFIG_INT(SvDroppedItemLifetime, sv_dropped_item_lifetime, 20, 5, 60, CFGFLAG_SERVER, "Lifetime dropped item in seconds")
MACRO_CONFIG_INT(SvDropCurrencyToInventory, sv_drop_currency_to_inventory, 1, 0, 1, CFGFLAG_SERVER, "Drop currency from mobs. 0 - to pickup, 1 - to inventory.")
MACRO_CONFIG_INT(SvDropDirectToInventory, sv_drop_direct_to_inventory, 0, 0, 1, CFGFLAG_SERVER, "Drop items from mobs. 0 - to pickup, 1 - to inventory.")


// -----------------------
// Player stats balance
// -----------------------
MACRO_CONFIG_INT(SvReachValueMaxAttackSpeed, sv_reach_value_max_attack_speed, 3000, 100, 1000000, CFGFLAG_SERVER, "The value at which the attribute will reach its maximum.");
MACRO_CONFIG_INT(SvReachValueMaxAmmoRegen, sv_reach_value_max_ammo_regen, 3000, 100, 1000000, CFGFLAG_SERVER, "The value at which the attribute will reach its maximum.");
MACRO_CONFIG_INT(SvReachValueMaxVampirism, sv_reach_value_max_vampirism, 3000, 100, 1000000, CFGFLAG_SERVER, "The value at which the attribute will reach its maximum.");
MACRO_CONFIG_INT(SvReachValueMaxCritChance, sv_reach_value_max_crit_chance, 3000, 100, 1000000, CFGFLAG_SERVER, "The value at which the attribute will reach its maximum.");
MACRO_CONFIG_INT(SvReachValueMaxLucky, sv_reach_value_max_lucky, 3000, 100, 1000000, CFGFLAG_SERVER, "The value at which the attribute will reach its maximum.");
MACRO_CONFIG_INT(SvReachValueMaxLuckyDrop, sv_reach_value_lucky_drop, 3000, 100, 1000000, CFGFLAG_SERVER, "The value at which the attribute will reach its maximum.");

MACRO_CONFIG_INT(SvNonAttributedModulesSlots, sv_non_attributed_modules_slots, 5, 1, 1000, CFGFLAG_SERVER, "Maximum non attributed modules slots.");
MACRO_CONFIG_INT(SvAttributedModulesSlots, sv_attributed_modules_slots, 5, 1, 1000, CFGFLAG_SERVER, "Maximum attributed modules slots.");

// -----------------------
// Duties System Configuration
// -----------------------
MACRO_CONFIG_INT(SvDutiesWarmup, sv_duties_warmup, 180, 0, 1020, CFGFLAG_SERVER, "Warmup time for duties entry (in seconds)")

// -----------------------
// Dungeon sync balance
// -----------------------
MACRO_CONFIG_INT(SvDungeonExpMultiplier, sv_dungeon_exp_multiplier, 500, 100, 1000, CFGFLAG_SERVER, "Experience multiplier for completing raid dungeons (percent)")
MACRO_CONFIG_INT(SvDungeonGoldMultiplier, sv_dungeon_gold_multiplier, 500, 100, 1000, CFGFLAG_SERVER, "Gold multiplier for completing raid dungeons (percent)")
MACRO_CONFIG_INT(SvDungeonSafeTime, sv_dungeon_safe_time, 20, 10, 100, CFGFLAG_SERVER, "Dungeon safe time in seconds");


// -----------------------
// Auction System Configuration
// -----------------------
MACRO_CONFIG_INT(SvMaxPlayerAuctionSlots, sv_max_player_auction_slots, 5, 1, 1000, CFGFLAG_SERVER, "Maximum number of auction slots available to a player")
MACRO_CONFIG_INT(SvAuctionSlotTaxRate, sv_auction_slot_tax_rate, 10, 0, 100, CFGFLAG_SERVER, "Tax rate (in percent) for adding a new auction slot")
MACRO_CONFIG_INT(SvMaxAuctionSlots, sv_max_auction_slots, 50, 10, 300, CFGFLAG_SERVER, "Maximum number of total auction slots")

// -----------------------
// Guild System Configuration
// -----------------------
MACRO_CONFIG_INT(SvGuildLowUpgradePrice, sv_guild_low_upgrade_price, 10000, 100, 9000000, CFGFLAG_SERVER, "Low upgrade price")
MACRO_CONFIG_INT(SvGuildMediumUpgradePrice, sv_guild_medium_upgrade_price, 25000, 100, 9000000, CFGFLAG_SERVER, "Medium upgrade price")
MACRO_CONFIG_INT(SvGuildHighUpgradePrice, sv_guild_high_upgrade_price, 50000, 100, 9000000, CFGFLAG_SERVER, "High upgrade price")


// -----------------------
// Death Penalty and Financial Configuration
// -----------------------
MACRO_CONFIG_INT(SvGoldLossOnDeath, sv_gold_loss_on_death, 5, 0, 100, CFGFLAG_SERVER, "Percentage of gold lost upon death")
MACRO_CONFIG_INT(SvArrestGoldOnDeath, sv_arrest_gold_on_death, 30, 0, 100, CFGFLAG_SERVER, "Percentage of gold confiscated upon death from kill list")
MACRO_CONFIG_INT(SvBankCommissionRate, sv_bank_commission_rate, 5, 0, 100, CFGFLAG_SERVER, "Commission rate for bank transactions (in percentage)")

// -----------------------
// Mini-events
// -----------------------
MACRO_CONFIG_INT(SvMiniEventsEnabled, sv_mini_events_enabled, 1, 0, 1, CFGFLAG_SERVER, "Enable global mini-events system")
MACRO_CONFIG_INT(SvMiniEventsIntervalMinMinutes, sv_mini_events_interval_min, 30, 1, 1440, CFGFLAG_SERVER, "Minimal minutes before a random mini-event can start")
MACRO_CONFIG_INT(SvMiniEventsIntervalMaxMinutes, sv_mini_events_interval_max, 90, 1, 1440, CFGFLAG_SERVER, "Maximum minutes before a random mini-event can start")
MACRO_CONFIG_INT(SvMiniEventsDurationMinMinutes, sv_mini_events_duration_min, 2, 2, 60, CFGFLAG_SERVER, "Minimal mini-event duration in minutes")
MACRO_CONFIG_INT(SvMiniEventsDurationMaxMinutes, sv_mini_events_duration_max, 5, 2, 60, CFGFLAG_SERVER, "Maximum mini-event duration in minutes")
MACRO_CONFIG_INT(SvMiniEventsBonusMinPercent, sv_mini_events_min_percent, 200, 1, 500, CFGFLAG_SERVER, "Minimal random mini-event bonus percent")
MACRO_CONFIG_INT(SvMiniEventsBonusMaxPercent, sv_mini_events_max_percent, 500, 1, 500, CFGFLAG_SERVER, "Maximum random mini-event bonus percent")
MACRO_CONFIG_INT(SvMiniEventsChainChancePercent, sv_mini_events_chain_chance, 35, 0, 100, CFGFLAG_SERVER, "Chance in percent to trigger a quick chained mini-event")
MACRO_CONFIG_INT(SvMiniEventsChainMax, sv_mini_events_chain_max, 3, 0, 10, CFGFLAG_SERVER, "Maximum sequential chain level for chained mini-events")
MACRO_CONFIG_INT(SvMiniEventsChainBonusStepPercent, sv_mini_events_chain_bonus_step, 50, 0, 500, CFGFLAG_SERVER, "Additional bonus percent added for each chain level")

// -----------------------
// Miscellaneous Configuration
// -----------------------
MACRO_CONFIG_INT(SvPlayerRespawnTime, sv_player_respawn_time, 3, 0, 999, CFGFLAG_SERVER, "Player respawn time in seconds")
MACRO_CONFIG_INT(SvEmotionalTees, sv_emotional_tees, 1, 0, 1, CFGFLAG_SERVER, "Whether eye change of tees is enabled with emoticons = 1, not = 0")
MACRO_CONFIG_INT(SvPlayerEmoticonDelay, sv_player_emoticon_delay, 3, 0, 999999999, CFGFLAG_SERVER, "The time in seconds a player has to wait before allowing the next over-head emoticon")
MACRO_CONFIG_INT(SvPlayerPeriodCheckInterval, sv_player_check_interval, 600, 1, 144000, CFGFLAG_SERVER, "Time interval for checking player status (in seconds)")
MACRO_CONFIG_INT(SvGlobalPeriodCheckInterval, sv_global_check_interval, 900, 1, 144000, CFGFLAG_SERVER, "Time interval for checking global status (in seconds)")
MACRO_CONFIG_INT(SvGenerateMoneyBagPerMinute, sv_generate_money_bag_per_minute, 15, 0, 1020, CFGFLAG_SERVER, "Generate money bag per minute (in minutes)")
MACRO_CONFIG_INT(SvChatMessageInterval, sv_chat_message_interval, 600, 0, 14400, CFGFLAG_SERVER, "Interval for displaying chat messages (in seconds)")
MACRO_CONFIG_INT(SvChatTopMessageInterval, sv_chat_top_message_interval, 900, 0, 14400, CFGFLAG_SERVER, "Interval for displaying chat toplist messages (in seconds)")
MACRO_CONFIG_INT(SvChatRestriction, sv_chat_restriction, 0, 0, 2, CFGFLAG_SERVER, "Global chat restriction: 0 = disabled, 1 = registered players only, 2 = authorized players only")
MACRO_CONFIG_INT(SvHouseLimitDecoration, sv_house_limit_decorations, 10, 5, 20, CFGFLAG_SERVER, "Maximum number of decoration objects allowed")
MACRO_CONFIG_STR(SvContentManagerCredits, sv_content_manager_credits, 32, "nope", CFGFLAG_SERVER, "Information about content manager")
MACRO_CONFIG_STR(SvDiscordInviteLink, sv_discord_invite_link, 32, "nope", CFGFLAG_SERVER, "Link to server invitation")
MACRO_CONFIG_INT(SvAnnounce, sv_announce, 0, 0, 1, CFGFLAG_SERVER, "Print game announcements (boss, events, dungeons, levels) for the Discord bridge")
MACRO_CONFIG_INT(SvAnnounceStartupGrace, sv_announce_startup_grace, 120, 0, 3600, CFGFLAG_SERVER, "Seconds after start without boss spawn announcements")
MACRO_CONFIG_INT(SvAnnounceBossCooldown, sv_announce_boss_cooldown, 30, 0, 1440, CFGFLAG_SERVER, "Minutes between spawn announcements of one boss")
MACRO_CONFIG_INT(SvAnnounceLevelStep, sv_announce_level_step, 10, 1, 1000, CFGFLAG_SERVER, "Announce profession levels that are multiples of this value")
MACRO_CONFIG_STR(SvWebTranslateLink, sv_web_translate_link, 32, "nope", CFGFLAG_SERVER, "Link to web translate")
MACRO_CONFIG_INT(SvIntervalTileTextUpdate, sv_interval_tile_text_update, 1, 1, 60, CFGFLAG_SERVER, "Interval update tile text")
MACRO_CONFIG_INT(SvCrimeIntervalDecrease, sv_crime_interval_decrease, 5, 1, 60, CFGFLAG_SERVER, "Interval decrease crime score")
MACRO_CONFIG_INT(SvRelatedJailQuestId, sv_related_jail_quest_id, 0, 0, 1000000, CFGFLAG_SERVER, "Related jail quest id what will be reset after unjail")

MACRO_CONFIG_INT(SvMinRating, sv_min_rating, 1000, 1000, 5000, CFGFLAG_SERVER, "Minial rating player")
MACRO_CONFIG_INT(SvMaxRating, sv_max_rating, 2500, 2500, 10000, CFGFLAG_SERVER, "Maximal rating player")
MACRO_CONFIG_INT(SvRatingCoefficientBase, sv_rating_coefficient_base, 40, 5, 100, CFGFLAG_SERVER, "Coefficient rating base")
MACRO_CONFIG_INT(SvRageQuitDecreaseRating, sv_rage_quit_decrease_rating, 50, 10, 300, CFGFLAG_SERVER, "Decrease rating by rage quit")
MACRO_CONFIG_INT(SvHighlightExperts, sv_highlight_experts, 1, 0, 1, CFGFLAG_SERVER, "Highlight by aura experts professions.")


// The database layer has exactly two required endpoints and pools: the remote
// shared authority and this server's local database. Neither endpoint is a proxy
// for the other; table ownership selects one of them explicitly.
MACRO_CONFIG_STR(SvMySqlHost, sv_sql_host, 32, "localhost", CFGFLAG_SERVER, "Remote shared MariaDB host")
MACRO_CONFIG_STR(SvMySqlDatabaseShared, sv_sql_database_shared, 32, "mrpg_shared", CFGFLAG_SERVER, "Remote shared database: content, accounts and records")
MACRO_CONFIG_STR(SvMySqlLogin, sv_sql_login, 32, "mrpg_user", CFGFLAG_SERVER | CFGFLAG_SECRET | CFGFLAG_NONTEEHISTORIC, "Remote shared database login")
MACRO_CONFIG_STR(SvMySqlPassword, sv_sql_password, 32, "", CFGFLAG_SERVER | CFGFLAG_SECRET | CFGFLAG_NONTEEHISTORIC, "Remote shared database password")
MACRO_CONFIG_INT(SvMySqlPort, sv_sql_port, 3306, 1, 65000, CFGFLAG_SERVER, "Remote shared MariaDB port")
MACRO_CONFIG_INT(SvMySqlPoolSize, sv_sql_pool_size, 4, 1, 12, CFGFLAG_SERVER, "Maximum remote shared pool connections")
MACRO_CONFIG_INT(SvMySqlUseTls, sv_sql_use_tls, 0, 0, 1, CFGFLAG_SERVER, "Enable TLS/SSL for the remote shared database connection")

// Required direct connection to this server's own MariaDB. Empty host/database
// is rejected at startup; it never falls back to the remote endpoint.
MACRO_CONFIG_STR(SvMySqlLocalHost, sv_sql_local_host, 32, "127.0.0.1", CFGFLAG_SERVER, "Local MariaDB host")
MACRO_CONFIG_STR(SvMySqlLocalDatabase, sv_sql_local_database, 32, "mrpg_local", CFGFLAG_SERVER, "Required local database for this server's state")
MACRO_CONFIG_STR(SvMySqlLocalLogin, sv_sql_local_login, 32, "mrpg_local", CFGFLAG_SERVER | CFGFLAG_SECRET | CFGFLAG_NONTEEHISTORIC, "MySQL local login")
MACRO_CONFIG_STR(SvMySqlLocalPassword, sv_sql_local_password, 32, "", CFGFLAG_SERVER | CFGFLAG_SECRET | CFGFLAG_NONTEEHISTORIC, "MySQL local password")
MACRO_CONFIG_INT(SvMySqlLocalPort, sv_sql_local_port, 3306, 1, 65000, CFGFLAG_SERVER, "Local MariaDB port")
MACRO_CONFIG_INT(SvMySqlLocalPoolSize, sv_sql_local_pool_size, 1, 1, 12, CFGFLAG_SERVER, "MySQL local pool size (direct connections)")
MACRO_CONFIG_INT(SvMySqlLocalUseTls, sv_sql_local_use_tls, 0, 0, 1, CFGFLAG_SERVER, "Enable TLS/SSL for the local connection (0 = off, 1 = on)")

// mysql retry and timeout tuning
MACRO_CONFIG_INT(SvSqlSelectMaxRetries, sv_sql_select_max_retries, 3, 0, 10, CFGFLAG_SERVER, "MySQL max retries for SELECT tasks")
MACRO_CONFIG_INT(SvSqlRetryBaseDelayMs, sv_sql_retry_base_delay_ms, 500, 50, 5000, CFGFLAG_SERVER, "MySQL base delay (ms) for retry backoff")
MACRO_CONFIG_INT(SvSqlRetryMaxDelayMs, sv_sql_retry_max_delay_ms, 8000, 500, 60000, CFGFLAG_SERVER, "MySQL maximum exponential delay (ms) between safe query retries")
MACRO_CONFIG_INT(SvSqlConnectTimeoutMs, sv_sql_connect_timeout_ms, 5000, 250, 60000, CFGFLAG_SERVER, "MySQL maximum time (ms) to open one new connection, capped by the request deadline")
MACRO_CONFIG_INT(SvSqlConnectRetryDelayMs, sv_sql_connect_retry_delay_ms, 500, 50, 5000, CFGFLAG_SERVER, "MySQL initial delay (ms) before retrying connection creation")
MACRO_CONFIG_INT(SvSqlConnectRetryMaxDelayMs, sv_sql_connect_retry_max_delay_ms, 30000, 1000, 300000, CFGFLAG_SERVER, "MySQL maximum exponential delay (ms) between failed connection attempts")
MACRO_CONFIG_INT(SvSqlQueueWaitTimeoutMs, sv_sql_queue_wait_timeout_ms, 5000, 100, 60000, CFGFLAG_SERVER, "MySQL wait for a free pooled connection (ms) before a query gives up")
MACRO_CONFIG_INT(SvSqlQueryTimeoutMs, sv_sql_query_timeout_ms, 30000, 1000, 600000, CFGFLAG_SERVER, "MySQL limit (ms) of one asynchronous query, including retries")
MACRO_CONFIG_INT(SvSqlIdlePingMs, sv_sql_idle_ping_ms, 30000, 0, 600000, CFGFLAG_SERVER, "MySQL ping a pooled connection that was idle this long before reusing it (0 = off)")
MACRO_CONFIG_INT(SvSqlStatementTimeoutMs, sv_sql_statement_timeout_ms, 30000, 0, 600000, CFGFLAG_SERVER, "MariaDB aborts a statement that runs longer than this (0 = off); keep it below sv_sql_socket_timeout_ms")
MACRO_CONFIG_INT(SvSqlSocketTimeoutMs, sv_sql_socket_timeout_ms, 60000, 1000, 600000, CFGFLAG_SERVER, "MySQL socket read/write timeout (ms) of one connection")
MACRO_CONFIG_INT(SvSqlSlowStatementWarnMs, sv_sql_slow_statement_warn_ms, 1000, 0, 600000, CFGFLAG_SERVER, "Log the text of a statement that took longer than this (0 = off)")
MACRO_CONFIG_INT(SvSqlDebug, sv_sql_debug, 0, 0, 1, CFGFLAG_SERVER, "Log detailed SQL queue, connection and transaction diagnostics (bound values are never logged)")

// mysql metrics and logging
MACRO_CONFIG_INT(SvSqlSyncSelectWarnMs, sv_sql_sync_select_warn_ms, 100, 1, 10000, CFGFLAG_SERVER, "MySQL sync SELECT warning threshold in ms")
MACRO_CONFIG_INT(SvSqlQueueWarnSize, sv_sql_queue_warn_size, 50, 1, 10000, CFGFLAG_SERVER, "MySQL queue size warning threshold")
MACRO_CONFIG_INT(SvSqlQueueMaxSize, sv_sql_queue_max_size, 2000, 1, 100000, CFGFLAG_SERVER, "MySQL queue max size (a query is refused when the queue is full; the game thread never waits)")
MACRO_CONFIG_STR(SvSqlFailedLogFile, sv_sql_failed_log_file, 128, "sql_failed_log.txt", CFGFLAG_SERVER, "Filename to log failed SQL queries")


// settings
MACRO_CONFIG_INT(SvMaxSmoothViewCamSpeed, sv_max_smooth_view_cam_speed, 64, 32, 256, CFGFLAG_SERVER, "Max smooth view cam speed'")
MACRO_CONFIG_INT(SvDevInitDefaultWorld, sv_dev_init_def_world, 0, 0, 1, CFGFLAG_SERVER, "Only default world for development")

// ui
MACRO_CONFIG_INT(ClNotifyWindow, cl_notify_window, 1, 0, 1, CFGFLAG_CLIENT | CFGFLAG_SAVE, "Allow client to notify you on chat highlights")
MACRO_CONFIG_INT(ClInactiveRendering, cl_inactive_rendering, 1, 0, 2, CFGFLAG_CLIENT, "0 = Always render, 1 = Stop rendering when minimized, 2 = Stop rendering when window is inactive")
MACRO_CONFIG_INT(SvMapDistanceActveBot, sv_map_distance_active_bot, 1000, 400, 10000, CFGFLAG_SERVER, "max distance for active bot")
MACRO_CONFIG_INT(SvMapUpdateRate, sv_mapupdaterate, 5, 1, 100, CFGFLAG_SERVER, "64 player id <-> vanilla id players map update rate")
MACRO_CONFIG_INT(SvJoinSpamProtection, sv_join_spam_protection, 1, 0, 2, CFGFLAG_SERVER, "Unified join-spam protection: 0 = legacy limits, 1 = balanced, 2 = strict")
MACRO_CONFIG_INT(SvJoinFloodTime, sv_join_flood_time, 8, 0, 60, CFGFLAG_SERVER, "Join-flood window in seconds for joins that reached the game")
MACRO_CONFIG_INT(SvJoinFloodSubnetLimit, sv_join_flood_subnet_limit, 6, 0, 64, CFGFLAG_SERVER, "Join-flood threshold: joins that reached the game per address within the window (a subnet may have four times as many)")

MACRO_CONFIG_INT(SvPrejoinGate, sv_prejoin_gate, 2, 0, 2, CFGFLAG_SERVER, "Pre-join gate: 0 = disabled, 1 = log violations only, 2 = drop clients that violate it")
MACRO_CONFIG_INT(SvPrejoinTimeout, sv_prejoin_timeout, 100, 0, 600, CFGFLAG_SERVER, "Pre-join gate: maximum packet-idle seconds before joining (0 to disable; transport keepalives count as activity)")
MACRO_CONFIG_INT(SvPrejoinAuthTimeout, sv_prejoin_auth_timeout, 100, 0, 600, CFGFLAG_SERVER, "Pre-join gate: maximum seconds a client may stay in the authentication state (0 to disable)")
MACRO_CONFIG_INT(SvPrejoinConnectTimeout, sv_prejoin_connect_timeout, 1800, 0, 7200, CFGFLAG_SERVER, "Pre-join gate: maximum seconds a client may stay connecting, including slow or HTTP map downloads (0 to disable)")
MACRO_CONFIG_INT(SvPrejoinReadyTimeout, sv_prejoin_ready_timeout, 180, 0, 1800, CFGFLAG_SERVER, "Pre-join gate: maximum seconds a client may stay ready without entering the game (0 to disable)")

// debug
#ifdef CONF_DEBUG // this one can crash the server if not used correctly
MACRO_CONFIG_INT(DbgDummies, dbg_dummies, 0, 0, MAX_CLIENTS - 1, CFGFLAG_SERVER, "")
#endif

MACRO_CONFIG_INT(DbgFocus, dbg_focus, 0, 0, 1, CFGFLAG_CLIENT, "")
MACRO_CONFIG_INT(DbgTuning, dbg_tuning, 0, 0, 1, CFGFLAG_CLIENT, "")
#endif
