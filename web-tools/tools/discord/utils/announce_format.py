# utils/announce_format.py
"""
Text of the game announcements (console system 'announce', see README.md).

Pure functions without discord.py: the game server sends facts as JSON, this
module turns them into an embed title/description. Every field is untrusted
(player names come from the game), so values are type-checked, flattened to one
line, length-capped and markdown-escaped; an announcement whose required fields
are missing or broken is not rendered at all.
"""
from dataclasses import dataclass
from typing import Any, Callable, Dict, List, Mapping, Optional

MAX_NAME_CHARS = 64
MAX_TEST_TEXT_CHARS = 512
MAX_LISTED_NAMES = 8
MAX_DESCRIPTION_CHARS = 2000

_MARKDOWN_SPECIAL = set("\\*_~`|>[]()#-<:")


@dataclass(frozen=True)
class AnnounceText:
    title: str
    description: str
    color: int


COLORS: Dict[str, int] = {
    "server_online": 0x2ECC71,
    "mini_event": 0xF1C40F,
    "boss_spawn": 0xE74C3C,
    "boss_kill": 0x9B59B6,
    "dungeon": 0x3498DB,
    "level": 0x1ABC9C,
    "test": 0x95A5A6,
}


def escape_markdown(text: str) -> str:
    """Backslash-escapes Discord markdown so that '**x**' or '[a](b)' in a nickname renders literally."""
    return "".join("\\" + ch if ch in _MARKDOWN_SPECIAL else ch for ch in text)


def plain(value: Any, limit: int = MAX_NAME_CHARS) -> Optional[str]:
    """A string field as one escaped line, or None when it is not a non-empty string."""
    if not isinstance(value, str):
        return None
    text = " ".join("".join(ch if ch.isprintable() else " " for ch in value).split())[:limit]
    return escape_markdown(text) if text else None


def integer(value: Any, minimum: int = 0, maximum: int = 10 ** 9) -> Optional[int]:
    """An int field within [minimum, maximum], or None (bool and float are rejected)."""
    if type(value) is not int or not minimum <= value <= maximum:
        return None
    return value


def format_duration(seconds: int) -> str:
    """'7:05' for 425 s, '1:02:03' from one hour (the same as the server's dungeon records)."""
    hours, rest = divmod(max(0, seconds), 3600)
    minutes, secs = divmod(rest, 60)
    return f"{hours}:{minutes:02d}:{secs:02d}" if hours else f"{minutes}:{secs:02d}"


def connect_url(game_address: str) -> str:
    """The same 'Join' link as the status embed: opens the DDNet client on that server."""
    return f"https://ddnet.org/connect-to/?addr={game_address}"


def _online_suffix(data: Mapping[str, Any]) -> str:
    online = integer(data.get("online"), 0, 1024)
    return f" Players online: {online}" if online is not None else ""


def _names(values: Any, more: Any) -> Optional[str]:
    if not isinstance(values, list):
        return None
    names: List[str] = [name for name in (plain(value) for value in values[:MAX_LISTED_NAMES]) if name]
    if not names:
        return None
    hidden = len(values) - len(names) + (integer(more) or 0)   # not listed: beyond the limit, unreadable or "more"
    return ", ".join(names) + (f" +{hidden}" if hidden else "")


def _server_online(data: Mapping[str, Any], server_name: str) -> Optional[str]:
    return f"{plain(server_name) or 'The server'} is back online. Come in!"


def _mini_event(data: Mapping[str, Any], server_name: str) -> Optional[str]:
    event, world = plain(data.get("event")), plain(data.get("world"))
    if not event or not world:
        return None
    text = event
    bonus = integer(data.get("bonus"), 1, 100000)
    if bonus is not None:
        text += f" +{bonus}%"
    text += f" in {world}"
    minutes = integer(data.get("minutes"), 1, 10000)
    if minutes is not None:
        text += f" for {minutes} min"
    chain = integer(data.get("chain"), 1, 1000)
    if chain is not None:
        text += f" (chain Lv.{chain})"
    return text + "." + _online_suffix(data)


def _boss_spawn(data: Mapping[str, Any], server_name: str) -> Optional[str]:
    boss, world = plain(data.get("boss")), plain(data.get("world"))
    if not boss or not world:
        return None
    level = integer(data.get("level"), 1, 100000)
    level_text = f" (Lv.{level})" if level is not None else ""
    return f"{boss}{level_text} has appeared in {world}!" + _online_suffix(data)


def _boss_kill(data: Mapping[str, Any], server_name: str) -> Optional[str]:
    boss, world = plain(data.get("boss")), plain(data.get("world"))
    players = integer(data.get("players"), 1, 1024)
    if not boss or not world or players is None:
        return None
    text = f"{boss} was defeated in {world} by {players} player{'' if players == 1 else 's'}."
    top = []
    entries = data.get("top")
    for entry in (entries[:3] if isinstance(entries, list) else []):
        if not isinstance(entry, dict):
            continue
        name, percent = plain(entry.get("name")), integer(entry.get("pct"), 0, 100)
        if name and percent is not None:
            top.append(f"{name} {percent}%")
    if top:
        text += " Top damage: " + ", ".join(top)
    return text


def _dungeon(data: Mapping[str, Any], server_name: str) -> Optional[str]:
    dungeon, names = plain(data.get("dungeon")), _names(data.get("names"), data.get("more"))
    if not dungeon or not names:
        return None
    seconds = integer(data.get("seconds"), 1, 7 * 24 * 3600)
    time_text = f" in {format_duration(seconds)}" if seconds is not None else ""
    return f"{names} cleared {dungeon}{time_text}."


def _level(data: Mapping[str, Any], server_name: str) -> Optional[str]:
    name, profession = plain(data.get("name")), plain(data.get("profession"))
    level = integer(data.get("level"), 1, 100000)
    if not name or not profession or level is None:
        return None
    return f"{name} reached {profession} level {level}!"


def _test(data: Mapping[str, Any], server_name: str) -> Optional[str]:
    return plain(data.get("text"), MAX_TEST_TEXT_CHARS) or "Announcement test"


_RENDERERS: Dict[str, Callable[[Mapping[str, Any], str], Optional[str]]] = {
    "server_online": _server_online,
    "mini_event": _mini_event,
    "boss_spawn": _boss_spawn,
    "boss_kill": _boss_kill,
    "dungeon": _dungeon,
    "level": _level,
    "test": _test,
}

TITLES: Dict[str, str] = {
    "server_online": "🟢 Server online",
    "mini_event": "🎉 Event started",
    "boss_spawn": "👹 Boss appeared",
    "boss_kill": "⚔️ Boss defeated",
    "dungeon": "🏰 Dungeon cleared",
    "level": "⭐ Level up",
    "test": "🔧 Test",
}

KNOWN_KINDS = frozenset(_RENDERERS)


def render_announcement(kind: str, data: Mapping[str, Any], server_name: str = "") -> Optional[AnnounceText]:
    """Title/description/colour of an announcement, or None for an unknown type or invalid fields."""
    renderer = _RENDERERS.get(kind)
    if renderer is None:
        return None
    description = renderer(data, server_name)
    if not description:
        return None
    return AnnounceText(title=TITLES[kind], description=description[:MAX_DESCRIPTION_CHARS], color=COLORS[kind])
