-- Shared database only. Skip customized scenarios and already upgraded installations.
-- The digest is the compact JSON of the original Resonance scenario in mrpg_shared.sql.
UPDATE tw_dungeons AS d
JOIN tw_worlds AS w ON w.ID = d.WorldID
SET d.Scenario = JSON_SET(d.Scenario,
    '$.steps[0].components[2].kill_target', 18,
    '$.steps[0].components[2].mobs[0].power', 55,
    '$.steps[0].components[2].mobs[0].count', 6,
    '$.steps[0].components[2].mobs[0].drops[0].chance', 4,
    '$.steps[1].components[2].mobs[0].power', 65,
    '$.steps[1].components[2].mobs[0].drops[0].chance', 6,
    '$.steps[2].components[2].mobs[0].power', 75,
    '$.steps[2].components[2].mobs[0].count', 8,
    '$.steps[2].components[2].mobs[0].drops[0].chance', 7,
    '$.steps[3].components[1].mobs[0].power', 110,
    '$.steps[4].components[1].mobs[0].power', 85,
    '$.steps[4].components[1].mobs[0].count', 8,
    '$.steps[4].components[1].mobs[0].drops[0].chance', 8,
    '$.steps[5].components[1].mobs[0].power', 95,
    '$.steps[5].components[1].mobs[0].count', 10,
    '$.steps[5].components[1].mobs[0].drops[0].chance', 9,
    '$.steps[6].components[1].mobs[0].power', 160
)
WHERE d.ID = 1 AND d.WorldID = 2 AND w.Path = 'dungeons/resonance.map'
  AND JSON_VALID(d.Scenario)
  AND SHA2(JSON_COMPACT(d.Scenario), 256) = '762f6a0ce1650cc04b6393ac2628f7c40139a4e9a81dd58616e164fed1635c48';
