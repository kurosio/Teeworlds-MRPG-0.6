-- Run on the shared database before upgrading the server. Existing custom definitions are preserved.

UPDATE tw_items_list
SET Data = JSON_SET(COALESCE(Data, JSON_OBJECT()), '$.eidolon', JSON_OBJECT('bot_id', 2, 'story', 'The shadow of the ocean. After discovering the land by accident, she follows you to explore a world that is completely new to her.'))
WHERE ID = 57 AND `Group` = 'Equipment' AND Type = 'Equip eidolon'
  AND JSON_EXTRACT(Data, '$.eidolon') IS NULL;

UPDATE tw_items_list
SET Data = JSON_SET(COALESCE(Data, JSON_OBJECT()), '$.eidolon', JSON_OBJECT('bot_id', 5, 'story', 'A sociable spirit, she loves to protect people. While it''s a bit vain, she takes great pride in her beautiful hair, and uses a small amount of magic to keep it perfectly styled.'))
WHERE ID = 59 AND `Group` = 'Equipment' AND Type = 'Equip eidolon'
  AND JSON_EXTRACT(Data, '$.eidolon') IS NULL;

UPDATE tw_items_list
SET Data = JSON_SET(COALESCE(Data, JSON_OBJECT()), '$.eidolon', JSON_OBJECT('bot_id', 3, 'story', 'Dryads are green dryads with sea-green vines. They have violet-colored flowers for hands and beady eyes. Trained by scaffolding, to use some weapons, and boosts.'))
WHERE ID = 80 AND `Group` = 'Equipment' AND Type = 'Equip eidolon'
  AND JSON_EXTRACT(Data, '$.eidolon') IS NULL;

UPDATE tw_items_list
SET Data = JSON_SET(COALESCE(Data, JSON_OBJECT()), '$.eidolon', JSON_OBJECT('bot_id', 4, 'story', 'Perhaps the self-proclaimed queen of pigs. It has a delicate pink color, likes to eat everything green. Has a strong attack, but cannot use anything.'))
WHERE ID = 88 AND `Group` = 'Equipment' AND Type = 'Equip eidolon'
  AND JSON_EXTRACT(Data, '$.eidolon') IS NULL;

UPDATE tw_items_list
SET Data = JSON_SET(COALESCE(Data, JSON_OBJECT()), '$.eidolon', JSON_OBJECT('bot_id', 1086, 'story', 'Sharp-tongued and quick to anger, but don''t be fooled. Behind the attitude is someone who bakes, reads, and cares more than she would ever admit out loud.'))
WHERE ID = 436 AND `Group` = 'Equipment' AND Type = 'Equip eidolon'
  AND JSON_EXTRACT(Data, '$.eidolon') IS NULL;
