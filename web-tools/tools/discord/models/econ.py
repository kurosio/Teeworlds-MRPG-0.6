# models/econ.py
"""Events parsed from the Econ output of a game server."""
from dataclasses import dataclass, field
from typing import Any, Dict, Union

SYSTEM_NICKNAME = "***"


@dataclass(frozen=True)
class EconChatMessage:
    """A public chat line: a player message or a server ('***') message."""
    nickname: str
    message: str
    is_system: bool = False


@dataclass(frozen=True)
class EconBridgeToggle:
    """A player switched the relay of his own messages on/off (/bridge_enable, /bridge_disable)."""
    nickname: str
    enabled: bool


@dataclass(frozen=True)
class EconAnnounce:
    """A game announcement of the console system 'announce' (one JSON object per line)."""
    kind: str
    data: Dict[str, Any] = field(default_factory=dict)
    version: int = 1


EconEvent = Union[EconChatMessage, EconBridgeToggle, EconAnnounce]
