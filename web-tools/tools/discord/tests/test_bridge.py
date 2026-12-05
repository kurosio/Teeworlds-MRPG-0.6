"""
Tests for the Teeworlds <-> Discord bridge (standard library unittest).

    cd web-tools/tools/discord && python3 -m unittest discover -s tests -v

Config, Econ parsing/escaping, the Econ client and the multi-server hub are
tested against a fake Econ server (tests/fake_econ.py) and need nothing but the
standard library. The Discord side (bridge and status cogs) is tested with a
real, never logged in bot object and mocked Discord objects; those tests are
skipped when discord.py is not installed.
"""
import asyncio
import configparser
import contextlib
import dataclasses
import io
import logging
import os
import socket
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

logging.basicConfig(level=os.environ.get("TEST_LOG", "CRITICAL"))

import config as cfg  # noqa: E402
from fake_econ import FakeEconServer, TIMESTAMP, parse_command, split_commands  # noqa: E402
from models.econ import EconAnnounce, EconBridgeToggle, EconChatMessage  # noqa: E402
from services.econ_client import EconClient, escape_console_string, parse_econ_line  # noqa: E402
from services.server_hub import ServerHub  # noqa: E402
from utils.announce_format import COLORS, KNOWN_KINDS, format_duration, render_announcement  # noqa: E402
from utils.helpers import format_discord_username, format_game_lines, split_message  # noqa: E402

try:
    import discord  # noqa: E402
except ImportError:  # pragma: no cover
    discord = None

BASE_CONFIG = """
[discord]
token = test-token
channel_id = 100

[status]
channel_id = 200

[logging]
status_level = CRITICAL

[econ]
password = secret
"""

# The same lines are asserted by the C++ tests (src/test/announce.cpp, AnnounceProtocol.Golden*):
# if the format changes, both sides change together.
GOLDEN_BOSS_SPAWN = '{"v":1,"type":"boss_spawn","world":"Frozen Peaks","boss":"Yeti","level":42,"online":7}'
GOLDEN_DUNGEON = (r'{"v":1,"type":"dungeon","dungeon":"Abandoned Mine","names":["Ann","Bob \"B\""],'
                  r'"more":0,"seconds":462}')
ANNOUNCE_CHANNEL_ID = 300
ANNOUNCE_ROLE_ID = 400


def make_config(servers_ini: str, base: str = BASE_CONFIG, env=None) -> cfg.BridgeConfig:
    parser = configparser.ConfigParser(interpolation=None)
    parser.read_string(base + servers_ini)
    return cfg.parse_config(parser, env or {})


def config_for(servers, server_options=None, **econ) -> cfg.BridgeConfig:
    """Config for fake servers: {tag: FakeEconServer or port}; server_options = {tag: {option: value}}."""
    econ_options = {"connect_timeout": 2, "auth_timeout": 2, "read_timeout": 30, "reconnect_delay": 1}
    econ_options.update(econ)
    base = BASE_CONFIG + "".join(f"{key} = {value}\n" for key, value in econ_options.items())
    ini = ""
    for index, (tag, server) in enumerate(servers.items()):
        port = server if isinstance(server, int) else server.port
        ini += f"\n[server:{tag}]\necon_port = {port}\ngame_address = 10.0.0.{index + 1}:8303\n"
        for option, value in (server_options or {}).get(tag, {}).items():
            ini += f"{option} = {'' if value is None else value}\n"   # None = the option is empty
    return make_config(ini, base)


async def wait_until(predicate, timeout: float = 3.0):
    deadline = asyncio.get_running_loop().time() + timeout
    while not predicate():
        if asyncio.get_running_loop().time() > deadline:
            raise AssertionError("condition not met in time")
        await asyncio.sleep(0.01)


# --- config ----------------------------------------------------------------------------
class ConfigTests(unittest.TestCase):
    def problems(self, servers_ini, base=BASE_CONFIG, env=None):
        with self.assertRaises(cfg.ConfigError) as caught:
            make_config(servers_ini, base, env)
        return caught.exception.problems

    def test_many_servers(self):
        config = make_config("""
[server:EU]
name = Europe
econ_port = 7310
game_address = 1.2.3.4:8310

[server:RU]
econ_host = 10.0.0.2
econ_port = 7310
econ_password = other

[server:CN]
econ_port = 7311
enabled = false
""")
        self.assertEqual([server.tag for server in config.servers], ["EU", "RU"])
        eu, ru = config.servers
        self.assertEqual((eu.name, eu.econ_host, eu.econ_port, eu.econ_password, eu.game_address),
                         ("Europe", "127.0.0.1", 7310, "secret", "1.2.3.4:8310"))
        self.assertEqual((ru.name, ru.econ_host, ru.econ_password, ru.game_address),
                         ("RU", "10.0.0.2", "other", None))
        self.assertEqual(eu.label, "[EU]")
        self.assertIs(config.get_server("eu"), eu)
        self.assertEqual(config.discord.channel_id, 100)
        self.assertEqual(config.status.channel_id, 200)
        self.assertEqual(config.bridge.discord_tag, "[DS]")

    def test_chat_channel_of_every_server(self):
        config = make_config("""
[server:EU]
econ_port = 7310

[server:CN]
econ_port = 7311
channel_id = 500
""")
        self.assertEqual([server.channel_id for server in config.servers], [100, 500])

    def test_chat_channel_is_required_somewhere(self):
        base = BASE_CONFIG.replace("channel_id = 100\n", "")
        config = make_config("[server:EU]\necon_port = 7310\nchannel_id = 500\n"
                             "[server:CN]\necon_port = 7311\nchannel_id = 500\n", base)
        self.assertIsNone(config.discord.channel_id)
        self.assertEqual([server.channel_id for server in config.servers], [500, 500])

        problems = self.problems("[server:EU]\necon_port = 7310\nchannel_id = 500\n"
                                 "[server:CN]\necon_port = 7311\n", base)
        self.assertIn("[server:CN] channel_id is required (or set channel_id in [discord])", problems)

    def test_region_defaults_to_the_name(self):
        config = make_config("[server:EU]\nname = MRPG Europe\necon_port = 7310\n"
                             "[server:CN]\nname = MRPG China\necon_port = 7311\nregion = China\n")
        self.assertEqual([(server.name, server.region) for server in config.servers],
                         [("MRPG Europe", "MRPG Europe"), ("MRPG China", "China")])

    def test_region_is_limited(self):
        problems = self.problems("[server:EU]\necon_port = 7310\nregion = " + "x" * 65 + "\n")
        self.assertTrue(any("region must be at most 64 characters" in problem for problem in problems))
        # the name is the default region: it is cut the same way (and is not an error)
        config = make_config("[server:EU]\necon_port = 7310\nname = " + "y" * 100 + "\n")
        self.assertEqual((config.servers[0].name, config.servers[0].region), ("y" * 100, "y" * 64))

    def test_announce_section_was_removed(self):
        problems = self.problems("[server:EU]\necon_port = 7310\n[announce]\nchannel_id = 300\n")
        self.assertTrue(any("[announce] was removed" in problem for problem in problems))

    def test_passwords_are_not_in_repr(self):
        config = make_config("[server:EU]\necon_port = 7310\n")
        self.assertNotIn("secret", repr(config))
        self.assertNotIn("test-token", repr(config))

    def test_environment_overrides(self):
        base = BASE_CONFIG.replace("token = test-token", "token = YOUR_DISCORD_BOT_TOKEN")
        config = make_config("[server:EU]\necon_port = 7310\n", base,
                             env={"DISCORD_BOT_TOKEN": "from-env", "ECON_PASSWORD": "env-pass"})
        self.assertEqual(config.discord.token, "from-env")
        self.assertEqual(config.servers[0].econ_password, "env-pass")

    def test_password_may_contain_comment_characters(self):
        config = make_config("[server:EU]\necon_port = 7310\necon_password = a#b;c%d\n")
        self.assertEqual(config.servers[0].econ_password, "a#b;c%d")

    def test_placeholder_token_rejected(self):
        base = BASE_CONFIG.replace("token = test-token", "token = YOUR_DISCORD_BOT_TOKEN")
        self.assertTrue(any("token" in p for p in self.problems("[server:EU]\\necon_port = 1\\n", base)))

    def test_no_servers(self):
        self.assertTrue(any("no game servers" in p for p in self.problems("")))

    def test_all_servers_disabled(self):
        problems = self.problems("[server:EU]\necon_port = 7310\nenabled = no\n")
        self.assertTrue(any("disabled" in p for p in problems))

    def test_duplicate_tag_is_case_insensitive(self):
        problems = self.problems("[server:EU]\necon_port = 1\n[server:eu]\necon_port = 2\n")
        self.assertTrue(any("duplicate tag" in p for p in problems))

    def test_duplicate_econ_endpoint(self):
        problems = self.problems("[server:EU]\necon_port = 7310\n[server:RU]\necon_port = 7310\n")
        self.assertTrue(any("already used by [server:EU]" in p for p in problems))

    def test_invalid_values_are_all_reported(self):
        problems = self.problems("""
[server:has space]
econ_port = 1

[server:EU]
econ_port = 70000
game_address = not-an-address
econ_prot = 5

[server:RU]
""")
        text = "\n".join(problems)
        self.assertIn("invalid tag 'has space'", text)
        self.assertIn("econ_port must be <= 65535", text)
        self.assertIn("game_address must look like", text)
        self.assertIn("unknown option 'econ_prot'", text)
        self.assertIn("[server:RU] econ_port is required", text)

    def test_missing_password(self):
        base = BASE_CONFIG.replace("password = secret", "password = CHANGE_ME")
        problems = self.problems("[server:EU]\necon_port = 7310\n", base)
        self.assertTrue(any("econ_password is not set" in p for p in problems))

    def test_unknown_section(self):
        problems = self.problems("[server:EU]\necon_port = 1\n[servers]\nx = 1\n")
        self.assertTrue(any("unknown section" in p for p in problems))

    def test_example_config_is_valid(self):
        example = os.path.join(os.path.dirname(HERE), "bridge.cfg.example")
        config = cfg.load_config(example, env={"DISCORD_BOT_TOKEN": "t", "ECON_PASSWORD": "p"})
        self.assertEqual([server.tag for server in config.servers], ["EU"])
        # as shipped the example must be refused: it has no token and no password
        with self.assertRaises(cfg.ConfigError) as caught:
            cfg.load_config(example, env={})
        self.assertEqual(len(caught.exception.problems), 2)

    def test_missing_file_and_relative_log_path(self):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "bridge.cfg")
            with self.assertRaises(cfg.ConfigError):
                cfg.load_config(path, env={})
            with open(path, "w", encoding="utf-8") as config_file:
                config_file.write(BASE_CONFIG.replace("[logging]", "[logging]\nfile = logs.txt")
                                  + "[server:EU]\necon_port = 7310\n")
            config = cfg.load_config(path, env={})
            self.assertEqual(config.logging.file, os.path.join(directory, "logs.txt"))


# --- announcements: config ---------------------------------------------------------------
class TokenAndIdleTests(unittest.TestCase):
    """token_is_set() and main.py --idle-if-unconfigured (the Docker image waits for a token)."""

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.path = os.path.join(self.directory.name, "bridge.cfg")

    def write(self, text):
        with open(self.path, "w", encoding="utf-8") as config_file:
            config_file.write(text)

    def test_token_is_set(self):
        example = os.path.join(os.path.dirname(HERE), "bridge.cfg.example")
        self.assertFalse(cfg.token_is_set(example, env={}))
        self.assertTrue(cfg.token_is_set(example, env={"DISCORD_BOT_TOKEN": "from-env"}))
        self.assertFalse(cfg.token_is_set(self.path, env={}))  # missing file
        self.write("[discord]\ntoken = ....\n")
        self.assertFalse(cfg.token_is_set(self.path, env={}))
        self.write("[discord]\ntoken = real\n")
        self.assertTrue(cfg.token_is_set(self.path, env={}))
        self.write("not an ini file\n")
        self.assertFalse(cfg.token_is_set(self.path, env={}))
        self.write("[econ]\npassword = x\n")  # no [discord] section
        self.assertFalse(cfg.token_is_set(self.path, env={}))

    def test_idle_without_token(self):
        import main
        self.write(BASE_CONFIG.replace("token = test-token", "token = YOUR_DISCORD_BOT_TOKEN"))
        with mock.patch.object(main, "idle", return_value=0) as idle:
            self.assertEqual(main.run([self.path, "--idle-if-unconfigured"]), 0)
        idle.assert_called_once_with(self.path)

    def test_configured_bridge_is_not_idle(self):
        import main
        self.write(BASE_CONFIG + "[server:EU]\necon_port = 7310\n")
        output = io.StringIO()
        with mock.patch.object(main, "idle") as idle:
            with contextlib.redirect_stdout(output):
                self.assertEqual(main.run([self.path, "--idle-if-unconfigured", "--check-config"]), 0)
        idle.assert_not_called()
        self.assertIn("Config OK", output.getvalue())

    def test_broken_config_still_fails(self):
        import main
        self.write("[discord]\ntoken = real\n")  # a token, but no game server
        errors = io.StringIO()
        with mock.patch.object(main, "idle") as idle:
            with contextlib.redirect_stderr(errors):
                self.assertEqual(main.run([self.path, "--idle-if-unconfigured"]), 2)
        idle.assert_not_called()
        self.assertIn("no game servers", errors.getvalue())

    def test_idle_waits_and_explains(self):
        import main
        errors = io.StringIO()
        handlers = {}
        real_signal = main.signal.signal

        def remember(signum, handler):
            handlers[signum] = handler
            return real_signal(signum, handler)

        previous = {sig: main.signal.getsignal(sig) for sig in (main.signal.SIGTERM, main.signal.SIGINT)}
        self.addCleanup(lambda: [real_signal(sig, handler) for sig, handler in previous.items()])
        with mock.patch.object(main.signal, "signal", side_effect=remember):
            with mock.patch.object(main.threading, "Event") as event:
                event.return_value.wait.side_effect = KeyboardInterrupt
                with contextlib.redirect_stderr(errors):
                    self.assertEqual(main.idle("/x/bridge.cfg"), 0)
        self.assertIn("idle", errors.getvalue())
        self.assertIn("/x/bridge.cfg", errors.getvalue())
        # Docker stops the container with SIGTERM: the idle process must react to it
        self.assertEqual(set(handlers), {main.signal.SIGTERM, main.signal.SIGINT})
        handlers[main.signal.SIGTERM](main.signal.SIGTERM, None)
        event.return_value.set.assert_called_once()

    def test_idle_stops_on_sigterm(self):
        import main
        if not hasattr(main.signal, "SIGTERM"):
            self.skipTest("no SIGTERM on this platform")
        previous = {sig: main.signal.getsignal(sig) for sig in (main.signal.SIGTERM, main.signal.SIGINT)}
        self.addCleanup(lambda: [main.signal.signal(sig, handler) for sig, handler in previous.items()])
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            threading.Timer(0.2, lambda: os.kill(os.getpid(), main.signal.SIGTERM)).start()
            self.assertEqual(main.idle("/x/bridge.cfg"), 0)
        self.assertIn("SIGTERM", errors.getvalue())

    def test_check_connections(self):
        import main
        template = BASE_CONFIG + "[server:EU]\necon_port = {open}\n[server:RU]\necon_port = {closed}\n"
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        self.addCleanup(listener.close)
        open_port = listener.getsockname()[1]
        closed = socket.socket()
        closed.bind(("127.0.0.1", 0))
        closed_port = closed.getsockname()[1]
        closed.close()
        self.write(template.format(open=open_port, closed=closed_port))

        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(main.run([self.path, "--check-connections"]), 1)
        lines = output.getvalue()
        self.assertIn(f"[EU] EU: econ 127.0.0.1:{open_port} is reachable", lines)
        self.assertIn(f"[RU] RU: econ 127.0.0.1:{closed_port} is NOT reachable", lines)
        # the check only opens the connection: nothing is sent to the game server
        connection, _ = listener.accept()
        self.addCleanup(connection.close)
        connection.settimeout(0.5)
        self.assertEqual(connection.recv(16), b"")

        # every endpoint reachable
        self.write(BASE_CONFIG + f"[server:EU]\necon_port = {open_port}\n")
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(main.run([self.path, "--check-connections"]), 0)

    def test_check_connections_needs_a_valid_config(self):
        import main
        self.write("[discord]\ntoken = real\n")
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            self.assertEqual(main.run([self.path, "--check-connections"]), 2)
        self.assertIn("no game servers", errors.getvalue())

    def test_skin_api_url_from_the_environment(self):
        self.write(BASE_CONFIG + "[server:EU]\necon_port = 7310\n")
        self.assertEqual(cfg.load_config(self.path, env={}).bridge.skin_api_url, "http://127.0.0.1:8000/render")
        self.write(BASE_CONFIG + "[bridge]\nskin_api_url = http://cfg:8000/render\n[server:EU]\necon_port = 7310\n")
        self.assertEqual(cfg.load_config(self.path, env={}).bridge.skin_api_url, "http://cfg:8000/render")
        config = cfg.load_config(self.path, env={"DISCORD_SKIN_API_URL": " http://public:8000/render "})
        self.assertEqual(config.bridge.skin_api_url, "http://public:8000/render")
        self.assertEqual(cfg.load_config(self.path, env={"DISCORD_SKIN_API_URL": "  "}).bridge.skin_api_url,
                         "http://cfg:8000/render")


class AnnounceConfigTests(unittest.TestCase):
    def test_disabled_by_default(self):
        config = make_config("[server:EU]\necon_port = 7310\n")
        announce = config.servers[0].announce
        self.assertFalse(config.announce_enabled)
        self.assertIsNone(announce.channel_id)
        self.assertIsNone(announce.role_id)
        self.assertEqual(announce.events, KNOWN_KINDS)
        self.assertEqual(announce.ping_events, {"mini_event", "boss_spawn"})
        self.assertEqual(announce.silent_events, {"boss_kill", "dungeon", "level", "test"})
        self.assertEqual((announce.queue_size, announce.max_age_seconds, announce.show_join_button), (50, 300.0, True))
        self.assertFalse(announce.self_assign_role)

    def test_every_option_of_a_server(self):
        config = make_config("""
[server:EU]
econ_port = 7310
announce_channel_id = 300
announce_role_id = 400
announce_self_assign_role = true
announce_events = boss_spawn, level
announce_ping_events =
announce_silent_events = level
announce_show_join_button = false
announce_queue_size = 5
announce_max_age_seconds = 30
""")
        announce = config.servers[0].announce
        self.assertTrue(config.announce_enabled)
        self.assertEqual((announce.channel_id, announce.role_id), (300, 400))
        self.assertTrue(announce.self_assign_role)
        self.assertEqual(announce.events, {"boss_spawn", "level"})
        self.assertEqual(announce.ping_events, frozenset())
        self.assertEqual(announce.silent_events, {"level"})
        self.assertFalse(announce.show_join_button)
        self.assertEqual((announce.queue_size, announce.max_age_seconds), (5, 30.0))

    def test_invalid_options(self):
        with self.assertRaises(cfg.ConfigError) as caught:
            make_config("""
[server:EU]
econ_port = 7310
announce_channel_id = 0
announce_events = boss_spawn, boss_spwan
announce_ping_events = boss_spawn, level
announce_silent_events = level
announce_self_assign_role = true
annonce_channel_id = 1
announce_queue_size = 0
""")
        text = "\n".join(caught.exception.problems)
        self.assertIn("[server:EU] announce_channel_id must be >= 1", text)
        self.assertIn("unknown event 'boss_spwan'", text)
        self.assertIn("announce_ping_events and announce_silent_events", text)
        self.assertIn("announce_self_assign_role needs announce_role_id", text)
        self.assertIn("unknown option 'annonce_channel_id'", text)
        self.assertIn("announce_queue_size must be >= 1", text)

    def test_every_server_has_its_own_settings(self):
        config = make_config("""
[server:EU]
econ_port = 7310
announce_channel_id = 300
announce_role_id = 400

[server:CN]
econ_port = 7311
announce_channel_id = 500
announce_events = boss_spawn

[server:RU]
econ_port = 7312
""")
        eu, cn, ru = config.servers
        self.assertEqual([server.announce.channel_id for server in (eu, cn, ru)], [300, 500, None])
        self.assertEqual([server.announce.role_id for server in (eu, cn, ru)], [400, None, None])
        self.assertEqual(cn.announce.events, {"boss_spawn"})
        self.assertEqual(eu.announce.events, KNOWN_KINDS)
        self.assertTrue(config.announce_enabled)


# --- econ output parsing ---------------------------------------------------------------
class ParseTests(unittest.TestCase):
    def parse(self, system, text):
        return parse_econ_line(f"{TIMESTAMP} I {system}: {text}", "[DS]")

    def test_player_chat(self):
        self.assertEqual(self.parse("chat", "3:0:Kurosio: hello world"),
                         EconChatMessage(nickname="Kurosio", message="hello world"))

    def test_nickname_with_colon(self):
        self.assertEqual(self.parse("chat", "3:0:a:b: hi: there"),
                         EconChatMessage(nickname="a:b", message="hi: there"))

    def test_system_chat(self):
        self.assertEqual(self.parse("chat", "*** 'Kurosio' entered the game"),
                         EconChatMessage(nickname="***", message="'Kurosio' entered the game", is_system=True))

    def test_own_messages_are_ignored(self):
        self.assertIsNone(self.parse("chat", "*** [DS] Someone: hi from discord"))

    def test_team_chat_and_other_systems_are_ignored(self):
        self.assertIsNone(self.parse("teamchat", "3:1:Kurosio: guild secret"))
        self.assertIsNone(self.parse("server", "player has entered the game. ClientID=3"))
        self.assertIsNone(parse_econ_line("Enter password:", "[DS]"))
        self.assertIsNone(parse_econ_line("", "[DS]"))

    def test_bridge_toggle(self):
        self.assertEqual(self.parse("bridge", "[BRIDGE_DISABLE] Kurosio"), EconBridgeToggle("Kurosio", False))
        self.assertEqual(self.parse("bridge", "[BRIDGE_ENABLE] Kurosio"), EconBridgeToggle("Kurosio", True))

    def test_old_log_format(self):
        self.assertEqual(parse_econ_line("[26-01-01 12:00:00][chat]: 3:0:Kurosio: hi", "[DS]"),
                         EconChatMessage(nickname="Kurosio", message="hi"))

    def test_player_text_cannot_fake_console_lines(self):
        # the text of a chat message is player controlled, it must stay a chat message
        fake_toggle = self.parse("chat", "3:0:Evil: bridge: [BRIDGE_DISABLE] Victim")
        self.assertEqual(fake_toggle, EconChatMessage(nickname="Evil", message="bridge: [BRIDGE_DISABLE] Victim"))
        fake_system = self.parse("chat", "3:0:Evil: chat: *** Server restarts now")
        self.assertEqual(fake_system, EconChatMessage(nickname="Evil", message="chat: *** Server restarts now"))
        self.assertFalse(fake_system.is_system)


# --- announcements: parsing --------------------------------------------------------------
class AnnounceParseTests(unittest.TestCase):
    def parse(self, payload):
        return parse_econ_line(f"{TIMESTAMP} I announce: {payload}", "[DS]")

    def test_golden_server_lines(self):
        self.assertEqual(self.parse(GOLDEN_BOSS_SPAWN), EconAnnounce(
            kind="boss_spawn", data={"world": "Frozen Peaks", "boss": "Yeti", "level": 42, "online": 7}, version=1))
        self.assertEqual(self.parse(GOLDEN_DUNGEON), EconAnnounce(
            kind="dungeon", data={"dungeon": "Abandoned Mine", "names": ["Ann", 'Bob "B"'], "more": 0, "seconds": 462},
            version=1))
        level = '{"v":1,"type":"level","name":"Женя","profession":"Tank","level":50}'
        self.assertEqual(self.parse(level), EconAnnounce(
            kind="level", data={"name": "Женя", "profession": "Tank", "level": 50}, version=1))
        self.assertEqual(parse_econ_line(f"[26-01-01 12:00:00][announce]: {GOLDEN_BOSS_SPAWN}", "[DS]"),
                         self.parse(GOLDEN_BOSS_SPAWN))

    def test_malformed_payloads_are_ignored(self):
        cases = {
            "cut line": GOLDEN_BOSS_SPAWN[:-10],
            "array": '[{"v":1,"type":"test"}]',
            "newer major version": '{"v":2,"type":"test","text":"x"}',
            "bool version": '{"v":true,"type":"test","text":"x"}',
            "no version": '{"type":"test","text":"x"}',
            "no type": '{"v":1,"text":"x"}',
            "bad type name": '{"v":1,"type":"Boss Spawn"}',
            "too long": '{"v":1,"type":"test","text":"' + "x" * 1100 + '"}',
            "not json": "boss appeared",
            "empty": "",
        }
        for name, payload in cases.items():
            with self.subTest(name):
                self.assertIsNone(self.parse(payload))

    def test_player_text_cannot_fake_announcements(self):
        fake = f"announce: {GOLDEN_BOSS_SPAWN}"
        # the text of a chat message is player controlled, it stays a chat message
        self.assertEqual(parse_econ_line(f"{TIMESTAMP} I chat: 3:0:Evil: {fake}", "[DS]"),
                         EconChatMessage(nickname="Evil", message=fake))
        self.assertEqual(parse_econ_line(f"{TIMESTAMP} I chat: *** {fake}", "[DS]"),
                         EconChatMessage(nickname="***", message=fake, is_system=True))


# --- message formatting and console escaping -------------------------------------------
class FormatTests(unittest.TestCase):
    def test_split_message(self):
        self.assertEqual(split_message("one two three", 100), ["one two three"])
        self.assertEqual(split_message("aaaa bbbb cccc", 9), ["aaaa bbbb", "cccc"])
        self.assertEqual(split_message("x" * 25, 10), ["x" * 10, "x" * 10, "x" * 5])
        self.assertEqual(split_message("   ", 10), [])

    def test_every_game_line_carries_the_tag(self):
        text = " ".join(f"word{i}" for i in range(80))
        lines = format_game_lines("[DS]", "Author", text, 128)
        self.assertGreater(len(lines), 1)
        for line in lines:
            self.assertTrue(line.startswith("[DS] Author: "))
            self.assertLessEqual(len(line), 128)
        self.assertEqual(" ".join(line[len("[DS] Author: "):] for line in lines), text)

    def test_author_is_sanitized(self):
        self.assertEqual(format_game_lines("[DS]", "a:b\nc", "hi", 128), ["[DS] a b c: hi"])
        self.assertEqual(format_game_lines("[DS]", "\n", "hi", 128), ["[DS] DiscordUser: hi"])
        long_author = format_game_lines("[DS]", "A" * 200, "hi", 128)[0]
        self.assertLessEqual(len(long_author), 128)
        self.assertTrue(long_author.endswith(": hi"))
        self.assertEqual(format_game_lines("[DS]", "Author", "   ", 128), [])

    def test_discord_username(self):
        self.assertEqual(format_discord_username("[EU]", "Kurosio", "🇷🇺"), "[EU] Kurosio (🇷🇺)")
        self.assertEqual(format_discord_username("[EU]", "Server"), "[EU] Server")
        long_name = format_discord_username("[EU]", "N" * 200, "🌐")
        self.assertEqual(len(long_name), 80)
        self.assertTrue(long_name.startswith("[EU] NNN") and long_name.endswith("… (🌐)"))

    def test_escaping_survives_the_console_parser(self):
        cases = [
            'plain text',
            'quote " inside',
            'x"; shutdown; say "pwned',
            'ends with backslash \\',
            'escaped quote \\" ; shutdown',
            '\\\\"; shutdown #',
            'new\nline; shutdown\r\nsay hi',
            '# not a comment',
            'tab\there \x00 nul',
        ]
        for text in cases:
            with self.subTest(text=text):
                line = f'say "{escape_console_string(text)}"'
                self.assertNotIn("\n", line)
                commands = split_commands(line)
                self.assertEqual(len(commands), 1, commands)
                name, argument = parse_command(commands[0])
                self.assertEqual(name, "say")
                self.assertIsNotNone(argument)
                self.assertNotIn('"', argument)
                # nothing but the quote replacement and whitespace cleanup changes the text
                expected = " ".join(text.replace("\x00", "").replace('"', "'").split())
                self.assertEqual(" ".join(argument.split()), expected)


# --- announcements: text -----------------------------------------------------------------
class AnnounceFormatTests(unittest.TestCase):
    def test_text_of_every_type(self):
        cases = {
            "server_online": ({}, "Europe is back online. Come in!", "🟢 Server online"),
            "mini_event": ({"event": "Exp Gain", "world": "Gridania", "bonus": 300, "minutes": 4, "chain": 1, "online": 7},
                           "Exp Gain +300% in Gridania for 4 min (chain Lv.1). Players online: 7", "🎉 Event started"),
            "boss_spawn": ({"world": "Frozen Peaks", "boss": "Yeti", "level": 42, "online": 7},
                           "Yeti (Lv.42) has appeared in Frozen Peaks! Players online: 7", "👹 Boss appeared"),
            "boss_kill": ({"world": "Frozen Peaks", "boss": "Yeti", "players": 3,
                           "top": [{"name": "Ann", "pct": 52}, {"name": "Bob", "pct": 30}, {"name": "Kit", "pct": 18}]},
                          "Yeti was defeated in Frozen Peaks by 3 players. Top damage: Ann 52%, Bob 30%, Kit 18%",
                          "⚔️ Boss defeated"),
            "dungeon": ({"dungeon": "Abandoned Mine", "names": ["Ann", "Bob", "Kit"], "more": 0, "seconds": 462},
                        "Ann, Bob, Kit cleared Abandoned Mine in 7:42.", "🏰 Dungeon cleared"),
            "level": ({"name": "Ann", "profession": "Tank", "level": 50},
                      "Ann reached Tank level 50!", "⭐ Level up"),
            "test": ({"text": "hello"}, "hello", "🔧 Test"),
        }
        self.assertEqual(set(cases), set(KNOWN_KINDS))
        for kind, (data, description, title) in cases.items():
            with self.subTest(kind):
                text = render_announcement(kind, data, "Europe")
                self.assertEqual((text.title, text.description, text.color), (title, description, COLORS[kind]))
        self.assertEqual(render_announcement("boss_kill", {"world": "W", "boss": "B", "players": 1}).description,
                         "B was defeated in W by 1 player.")

    def test_markdown_and_newlines_are_escaped(self):
        text = render_announcement("level", {"name": "**x**\n[a](b) @everyone", "profession": "Tank", "level": 10})
        self.assertEqual(text.description, r"\*\*x\*\* \[a\]\(b\) @everyone reached Tank level 10!")
        self.assertEqual(render_announcement("boss_kill", {"world": "W", "boss": "B", "players": 2, "top": [
            {"name": "`code`", "pct": 50}, {"name": "x", "pct": "50"}, "junk"]}).description,
            "B was defeated in W by 2 players. Top damage: \\`code\\` 50%")

    def test_invalid_or_missing_fields(self):
        invalid = [
            ("boss_spawn", {"boss": "Yeti"}),
            ("boss_spawn", {"world": "W", "boss": 5}),
            ("boss_spawn", {"world": "   ", "boss": "Yeti"}),
            ("boss_kill", {"world": "W", "boss": "B"}),
            ("boss_kill", {"world": "W", "boss": "B", "players": 0}),
            ("boss_kill", {"world": "W", "boss": "B", "players": True}),
            ("dungeon", {"dungeon": "D", "names": []}),
            ("dungeon", {"dungeon": "D", "names": "Ann"}),
            ("level", {"name": "Ann", "profession": "Tank"}),
            ("level", {"name": "Ann", "profession": "Tank", "level": 0}),
            ("mini_event", {"world": "W"}),
            ("something_new", {"text": "x"}),
        ]
        for kind, data in invalid:
            with self.subTest(kind=kind, data=data):
                self.assertIsNone(render_announcement(kind, data, "Europe"))
        # broken optional fields are left out, the card is still rendered
        self.assertEqual(render_announcement("boss_spawn", {"world": "W", "boss": "Yeti", "level": "42", "online": 1.5}),
                         render_announcement("boss_spawn", {"world": "W", "boss": "Yeti"}))
        self.assertEqual(render_announcement("boss_kill", {"world": "W", "boss": "B", "players": 2, "top": "nope"}).description,
                         "B was defeated in W by 2 players.")
        self.assertEqual(render_announcement("test", {}).description, "Announcement test")

    def test_long_lists_and_duration(self):
        names = [f"P{i}" for i in range(10)]
        text = render_announcement("dungeon", {"dungeon": "D", "names": names, "more": 3, "seconds": 3725})
        self.assertEqual(text.description, "P0, P1, P2, P3, P4, P5, P6, P7 +5 cleared D in 1:02:05.")
        self.assertEqual([format_duration(seconds) for seconds in (0, 425, 3725)], ["0:00", "7:05", "1:02:05"])
        # names that cannot be shown count as hidden
        self.assertEqual(render_announcement("dungeon", {"dungeon": "D", "names": ["Ann", 5, "  ", "Bob"]}).description,
                         "Ann, Bob +2 cleared D.")
        self.assertEqual(len(render_announcement("test", {"text": "x" * 5000}).description), 512)
        self.assertTrue(render_announcement("level", {"name": "N" * 100, "profession": "Tank", "level": 1})
                        .description.startswith("N" * 64 + " reached"))


# --- econ client -----------------------------------------------------------------------
class EconTestCase(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self._servers = []
        self._cleanup = []

    async def asyncTearDown(self):
        for cleanup in reversed(self._cleanup):
            await cleanup()
        for server in self._servers:
            await server.stop()

    async def fake_server(self, **kwargs) -> FakeEconServer:
        server = await FakeEconServer(**kwargs).start()
        self._servers.append(server)
        return server

    def run_client(self, client: EconClient, events: list) -> asyncio.Task:
        async def handler(event):
            events.append(event)

        self._cleanup.append(client.stop)
        return client.start(handler)


class EconClientTests(EconTestCase):
    def client_for(self, server, **econ) -> EconClient:
        config = config_for({"EU": server}, **econ)
        return EconClient(config.servers[0], config.econ, config.bridge.discord_tag)

    async def test_connect_and_receive_chat(self):
        server = await self.fake_server()
        client = self.client_for(server)
        events = []
        self.run_client(client, events)
        await server.wait_for(lambda: server.authed_clients == 1)
        await wait_until(lambda: client.is_connected)

        server.player_chat("Kurosio", "hello")
        server.emit("server", "noise the bridge ignores")
        server.system_chat("'Kurosio' entered the game")
        await wait_until(lambda: len(events) == 2)
        self.assertEqual(events[0], EconChatMessage("Kurosio", "hello"))
        self.assertEqual(events[1], EconChatMessage("***", "'Kurosio' entered the game", is_system=True))
        self.assertIsNone(client.last_error)
        self.assertIsNotNone(client.uptime)

    async def test_say_reaches_the_server_and_its_echo_is_ignored(self):
        server = await self.fake_server()
        client = self.client_for(server)
        events = []
        self.run_client(client, events)
        await wait_until(lambda: client.is_connected)

        self.assertTrue(await client.say(['[DS] Author: hi "there"; shutdown', "[DS] Author: second line"]))
        await server.wait_for(lambda: len(server.executed) == 2)
        self.assertEqual(server.executed, [("say", "[DS] Author: hi 'there'; shutdown"),
                                           ("say", "[DS] Author: second line")])

        # the server echoes `say` as a "***" chat line: it must not come back as an event
        server.player_chat("Kurosio", "after")
        await wait_until(lambda: len(events) >= 1)
        self.assertEqual(events, [EconChatMessage("Kurosio", "after")])

    async def test_wrong_password(self):
        server = await self.fake_server(password="other")
        client = self.client_for(server)
        self.assertFalse(await client.connect())
        self.assertFalse(client.is_connected)
        self.assertIn("wrong econ password", client.last_error)
        self.assertFalse(await client.say(["[DS] a: b"]))
        self.assertEqual(server.raw_lines, [])

    async def test_wrong_password_backs_off_but_a_down_server_does_not(self):
        delays = []
        real_sleep = asyncio.sleep

        async def fake_sleep(delay):
            if delay < 1:           # the polling of this test
                return await real_sleep(delay)
            delays.append(delay)    # a reconnect delay of the client: do not really wait
            await real_sleep(0)

        rejecting = await self.fake_server(password="other")
        down = await self.fake_server()
        down_port = down.port
        await down.stop()

        for target, expected in ((rejecting, [2, 4, 8, 10]), (down_port, [1, 1, 1, 1])):
            client = self.client_for(target, reconnect_delay=1, reconnect_delay_max=10)
            delays.clear()
            with mock.patch("services.econ_client.asyncio.sleep", fake_sleep):
                client.start(lambda event: None)
                await wait_until(lambda: len(delays) >= 4)
                await client.stop()
            self.assertEqual(delays[:4], expected)

    async def test_server_down(self):
        server = await self.fake_server()
        port = server.port
        await server.stop()
        client = self.client_for(port)
        self.assertFalse(await client.connect())
        self.assertIn("connection failed", client.last_error)

    async def test_silent_server_times_out_during_auth(self):
        async def silent(reader, writer):
            await reader.read()
            writer.close()

        listener = await asyncio.start_server(silent, "127.0.0.1", 0)
        self.addAsyncCleanup(listener.wait_closed)
        self.addCleanup(listener.close)
        client = self.client_for(listener.sockets[0].getsockname()[1], auth_timeout=0.5)
        self.assertFalse(await client.connect())
        self.assertIn("timed out", client.last_error)

    async def test_reconnects_after_the_server_drops_the_connection(self):
        server = await self.fake_server()
        client = self.client_for(server)
        events = []
        self.run_client(client, events)
        await wait_until(lambda: client.is_connected)

        await server.drop_clients()
        await wait_until(lambda: not client.is_connected)
        self.assertFalse(await client.say(["[DS] a: lost"]))

        await server.wait_for(lambda: server.authed_clients == 1, timeout=5)
        await wait_until(lambda: client.is_connected)
        server.player_chat("Kurosio", "back")
        await wait_until(lambda: events == [EconChatMessage("Kurosio", "back")])

    async def test_a_newline_in_a_chat_message_cannot_start_a_console_line(self):
        server = await self.fake_server()
        client = self.client_for(server)
        events = []
        self.run_client(client, events)
        await wait_until(lambda: client.is_connected)

        # the game server does not strip a newline from a chat message: the forged console
        # lines behind it are text of that message, not lines of the server
        server.emit_raw(f"{TIMESTAMP} I chat: 3:0:Evil: hi\n{TIMESTAMP} I announce: {GOLDEN_BOSS_SPAWN}\n"
                        f"{TIMESTAMP} I bridge: [BRIDGE_DISABLE] Victim")
        await wait_until(lambda: len(events) == 1)
        await asyncio.sleep(0.1)
        self.assertEqual(len(events), 1)
        self.assertIsInstance(events[0], EconChatMessage)
        self.assertEqual(events[0].nickname, "Evil")
        self.assertIn("announce", events[0].message)

    async def test_an_oversized_line_drops_the_link(self):
        server = await self.fake_server()
        client = self.client_for(server, reconnect_delay=30)
        events = []
        self.run_client(client, events)
        await wait_until(lambda: client.is_connected)

        # more than the stream limit without a frame end: the stream cannot be resynchronised
        server.write_raw(b"x" * (70 * 1024))
        await wait_until(lambda: not client.is_connected)
        self.assertEqual(client.last_error, "oversized Econ line")
        self.assertEqual(events, [])

    async def test_idle_connection_is_probed(self):
        server = await self.fake_server()
        client = self.client_for(server, read_timeout=1)
        events = []
        self.run_client(client, events)
        await wait_until(lambda: client.is_connected)
        await asyncio.sleep(1.3)
        # the probe is an empty line: the console ignores it and the link stays up
        self.assertTrue(client.is_connected)
        self.assertEqual(server.raw_lines, [])
        self.assertEqual(server.connections, 1)

    async def test_handler_errors_do_not_kill_the_link(self):
        server = await self.fake_server()
        client = self.client_for(server)
        seen = []

        async def handler(event):
            seen.append(event)
            if len(seen) == 1:
                raise RuntimeError("boom")

        client.start(handler)
        self._cleanup.append(client.stop)
        await wait_until(lambda: client.is_connected)
        server.player_chat("A", "first")
        server.player_chat("B", "second")
        await wait_until(lambda: len(seen) == 2)
        self.assertTrue(client.is_connected)


# --- hub: many servers -----------------------------------------------------------------
class ServerHubTests(EconTestCase):
    async def start_hub(self, servers, **econ):
        hub = ServerHub(config_for(servers, **econ))
        events = []

        async def handler(server, event):
            events.append((server.tag, event))

        hub.start(handler)
        self._cleanup.append(hub.stop)
        return hub, events

    async def test_events_are_tagged_with_their_server(self):
        eu, ru = await self.fake_server(), await self.fake_server()
        hub, events = await self.start_hub({"EU": eu, "RU": ru})
        await wait_until(lambda: hub.connected_count() == 2)

        eu.player_chat("Anna", "hi from eu")
        await wait_until(lambda: len(events) == 1)
        ru.player_chat("Boris", "hi from ru")
        await wait_until(lambda: len(events) == 2)
        self.assertEqual(events, [("EU", EconChatMessage("Anna", "hi from eu")),
                                  ("RU", EconChatMessage("Boris", "hi from ru"))])

    async def test_broadcast_reaches_every_server(self):
        servers = {tag: await self.fake_server() for tag in ("EU", "RU", "CN")}
        hub, events = await self.start_hub(servers)
        await wait_until(lambda: hub.connected_count() == 3)

        results = await hub.broadcast(["[DS] Author: hello all"])
        self.assertEqual(results, {"EU": True, "RU": True, "CN": True})
        for server in servers.values():
            await server.wait_for(lambda s=server: s.said == ["[DS] Author: hello all"])

        # every server echoes the line back; none of the echoes may become an event
        await asyncio.sleep(0.1)
        self.assertEqual(events, [])

    async def test_broadcast_with_an_offline_server(self):
        eu, ru = await self.fake_server(), await self.fake_server()
        ru_port = ru.port
        await ru.stop()
        hub, _ = await self.start_hub({"EU": eu, "RU": ru_port})
        await wait_until(lambda: hub.connected_count() == 1)

        self.assertEqual(await hub.broadcast(["[DS] Author: hi"]), {"EU": True, "RU": False})
        await eu.wait_for(lambda: eu.said == ["[DS] Author: hi"])
        states = {state.server.tag: state for state in hub.states()}
        self.assertTrue(states["EU"].connected)
        self.assertFalse(states["RU"].connected)
        self.assertIn("connection failed", states["RU"].last_error)

        self.assertEqual(await hub.broadcast(["[DS] Author: only eu"], tags=["eu"]), {"EU": True})

    async def test_offline_server_joins_later(self):
        eu = await self.fake_server()
        late = FakeEconServer()
        await late.start()
        late_port = late.port
        await late.stop()
        hub, events = await self.start_hub({"EU": eu, "RU": late_port})
        await wait_until(lambda: hub.connected_count() == 1)

        late.port = late_port
        await late.start()
        self._servers.append(late)
        await wait_until(lambda: hub.connected_count() == 2, timeout=6)
        late.player_chat("Boris", "now online")
        await wait_until(lambda: events == [("RU", EconChatMessage("Boris", "now online"))])

    async def test_stop_closes_all_links(self):
        eu, ru = await self.fake_server(), await self.fake_server()
        hub, _ = await self.start_hub({"EU": eu, "RU": ru})
        await wait_until(lambda: hub.connected_count() == 2)
        await hub.stop()
        self.assertFalse(hub.is_running)
        self.assertEqual(hub.connected_count(), 0)
        await eu.wait_for(lambda: eu.authed_clients == 0 and ru.authed_clients == 0)
        self.assertEqual(await hub.broadcast(["[DS] a: b"]), {"EU": False, "RU": False})


# --- announcements: hub ------------------------------------------------------------------
class AnnounceHubTests(EconTestCase):
    async def test_every_subscriber_receives_every_event(self):
        eu, ru = await self.fake_server(), await self.fake_server()
        hub = ServerHub(config_for({"EU": eu, "RU": ru}))
        self._cleanup.append(hub.stop)
        first, second = [], []

        async def handler_one(server, event):
            first.append((server.tag, event))

        async def handler_two(server, event):
            second.append((server.tag, event))

        hub.start(handler_one)
        hub.subscribe(handler_two)
        await wait_until(lambda: hub.connected_count() == 2)
        eu.announce(GOLDEN_BOSS_SPAWN)
        ru.player_chat("Boris", "hi")
        await wait_until(lambda: len(first) == 2 and len(second) == 2)
        self.assertEqual(first, second)
        self.assertEqual(first[0][0], "EU")
        self.assertIsInstance(first[0][1], EconAnnounce)
        self.assertEqual(first[1], ("RU", EconChatMessage("Boris", "hi")))

    async def test_a_failing_subscriber_does_not_break_the_others(self):
        eu = await self.fake_server()
        hub = ServerHub(config_for({"EU": eu}))
        self._cleanup.append(hub.stop)
        seen = []

        async def broken(server, event):
            raise RuntimeError("boom")

        async def good(server, event):
            seen.append(event)

        hub.start(broken)
        hub.subscribe(good)
        await wait_until(lambda: hub.connected_count() == 1)
        eu.announce(GOLDEN_BOSS_SPAWN)
        eu.player_chat("Anna", "after")
        await wait_until(lambda: len(seen) == 2)
        self.assertTrue(hub.is_connected("EU"))

    async def test_start_twice_opens_one_connection_and_unsubscribe_works(self):
        eu = await self.fake_server()
        hub = ServerHub(config_for({"EU": eu}))
        self._cleanup.append(hub.stop)
        first, second = [], []

        async def handler_one(server, event):
            first.append(event)

        async def handler_two(server, event):
            second.append(event)

        hub.start(handler_one)     # the old call still works
        hub.start(handler_one)     # and does not subscribe twice
        hub.start()                # the announce cog starts the links without a handler
        hub.subscribe(handler_two)
        await wait_until(lambda: hub.connected_count() == 1)
        eu.player_chat("Anna", "one")
        await wait_until(lambda: len(first) == 1 and len(second) == 1)
        self.assertEqual(eu.connections, 1)

        hub.unsubscribe(handler_two)
        eu.player_chat("Anna", "two")
        await wait_until(lambda: len(first) == 2)
        self.assertEqual(len(second), 1)


# --- discord side ----------------------------------------------------------------------
def text_channel(channel_id):
    channel = mock.MagicMock(spec=discord.TextChannel)
    channel.id = channel_id
    channel.name = f"channel-{channel_id}"
    channel.send = mock.AsyncMock()
    return channel


def unknown_channel(_channel_id):
    return discord.NotFound(mock.MagicMock(status=404, reason="Not Found"), "unknown channel")


def fake_discord_message(content, channel_id=100, author="Author", bot=False, attachments=()):
    message = mock.MagicMock()
    message.content = content
    message.clean_content = content
    message.author.bot = bot
    message.author.display_name = author
    message.channel.id = channel_id
    message.attachments = list(attachments)
    message.add_reaction = mock.AsyncMock()
    return message


MASTER_DATA = {"servers": [
    {"addresses": ["tw-0.6+udp://10.0.0.1:8303"],
     "info": {"name": "MRPG Europe", "max_clients": 64, "gametype": "MRPG", "map": {"name": "main"},
              "clients": [{"name": "Anna", "country": 276, "skin": {"name": "pinky", "color_body": 1, "color_feet": 2}},
                          {"name": "[CLAN] Tagged", "country": -1, "skin": {"name": "default"}}]}},
    {"addresses": ["tw-0.6+udp://10.0.0.2:8303", "tw-0.7+udp://10.0.0.2:8303"],
     "info": {"name": "MRPG Russia", "max_clients": 64, "gametype": "MRPG", "map": "main",
              "clients": [{"name": "Anna", "country": 643, "skin": {"name": "bluekitty"}}]}},
    {"addresses": ["tw-0.6+udp://192.0.2.1:8303"], "info": {"name": "someone else", "clients": []}},
]}


@unittest.skipIf(discord is None, "discord.py is not installed")
class DiscordTestCase(EconTestCase):
    async def make_bot(self, servers, master_data=MASTER_DATA, overrides=None, server_options=None, **econ):
        """A real bot object that never logs in; `overrides` is {section: {option: value} or ready value}."""
        from discord_bot.bot import DiscordBridgeBot
        from services.server_status import ServerStatusService

        config = config_for(servers, server_options=server_options, **econ)
        for section, values in (overrides or {}).items():
            if isinstance(values, dict):
                values = dataclasses.replace(getattr(config, section), **values)
            config = dataclasses.replace(config, **{section: values})
        bot = DiscordBridgeBot(config)
        bot.status_service = ServerStatusService(session=None, config=config)
        bot.status_service._fetch_master_server_data = mock.AsyncMock(return_value=master_data)
        bot.webhook_manager = mock.MagicMock()
        bot.webhook_manager.initialize = mock.AsyncMock(return_value=True)
        bot.webhook_manager.send = mock.AsyncMock()
        self._cleanup.append(bot.server_hub.stop)
        return bot


class BridgeCogTests(DiscordTestCase):
    async def make_cog(self, servers, server_options=None, **kwargs):
        from discord_bot.cogs.bridge import BridgeCog

        bot = await self.make_bot(servers, server_options=server_options, **kwargs)
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        with mock.patch("discord_bot.cogs.bridge.BASE_DIR", directory.name):
            cog = BridgeCog(bot)
        self.state_dir = directory.name
        self.addCleanup(lambda: cog._sender_task and cog._sender_task.cancel())

        # what on_ready does once the channels and the webhooks are resolved
        channels = {channel_id: text_channel(channel_id)
                    for channel_id in {server.channel_id for server in bot.config.servers}}
        with mock.patch.object(bot, "get_channel", side_effect=channels.get):
            await cog.on_ready()
        await wait_until(lambda: cog.hub.connected_count() == len([s for s in servers.values()
                                                                   if not isinstance(s, int)]))
        return bot, cog

    @staticmethod
    def sent(bot):
        return [(call.kwargs["channel_id"], call.kwargs["username"], call.kwargs["content"])
                for call in bot.webhook_manager.send.call_args_list]

    async def test_game_chat_is_posted_under_the_server_tag(self):
        eu, ru = await self.fake_server(), await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu, "RU": ru})
        await bot.status_service.update_status()

        eu.player_chat("Anna", "hello from europe")
        await wait_until(lambda: len(self.sent(bot)) == 1)
        ru.player_chat("Anna", "привет из россии")
        await wait_until(lambda: len(self.sent(bot)) == 2)
        ru.player_chat("Unknown", "not on the master yet")
        await wait_until(lambda: len(self.sent(bot)) == 3)
        eu.system_chat("'Anna' left the game")
        await wait_until(lambda: len(self.sent(bot)) == 4)

        self.assertEqual(self.sent(bot), [
            (100, "[EU] Anna (🇩🇪)", "hello from europe"),
            (100, "[RU] Anna (🇷🇺)", "привет из россии"),
            (100, "[RU] Unknown (🌐)", "not on the master yet"),
            (100, "[EU] Server", "'Anna' left the game"),
        ])
        # the same nickname on two servers gets the skin of the right server
        avatars = [call.kwargs["avatar_url"] for call in bot.webhook_manager.send.call_args_list]
        self.assertIn("name=pinky", avatars[0])
        self.assertIn("body=1", avatars[0])
        self.assertIn("name=bluekitty", avatars[1])
        self.assertIn("name=default", avatars[2])
        self.assertIn("name=bowlingball", avatars[3])

    async def test_every_server_chats_in_its_own_channel(self):
        eu, cn = await self.fake_server(), await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu, "CN": cn}, server_options={"CN": {"channel_id": 500}})
        self.assertEqual({key: channel.id for key, channel in cog.channels.items()}, {"eu": 100, "cn": 500})

        eu.player_chat("Anna", "hello from europe")
        cn.player_chat("Anna", "hello from china")
        await wait_until(lambda: len(self.sent(bot)) == 2)
        self.assertEqual(self.sent(bot), [(100, "[EU] Anna (🌐)", "hello from europe"),
                                          (500, "[CN] Anna (🌐)", "hello from china")])

        # a message of a channel reaches the servers of that channel only
        await cog.on_message(fake_discord_message("only china hears this", channel_id=500))
        await cn.wait_for(lambda: cn.said == ["[DS] Author: only china hears this"])
        await cog.on_message(fake_discord_message("only europe hears this"))
        await eu.wait_for(lambda: eu.said == ["[DS] Author: only europe hears this"])
        await cog.on_message(fake_discord_message("nobody hears this", channel_id=999))
        await asyncio.sleep(0.1)
        self.assertEqual((eu.said, cn.said), (["[DS] Author: only europe hears this"],
                                              ["[DS] Author: only china hears this"]))

    async def test_discord_message_goes_to_all_servers(self):
        servers = {tag: await self.fake_server() for tag in ("EU", "RU", "CN")}
        bot, cog = await self.make_cog(servers)

        message = fake_discord_message("hello <:pepe:123456> everyone")
        await cog.on_message(message)
        for server in servers.values():
            await server.wait_for(lambda s=server: len(s.said) == 1)
            self.assertEqual(server.said, ["[DS] Author: hello :pepe: everyone"])
        message.add_reaction.assert_not_called()

        # the echoes of the three servers are not posted back to Discord
        await asyncio.sleep(0.1)
        self.assertEqual(self.sent(bot), [])

    async def test_long_discord_message_is_split_and_not_echoed(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu})

        text = " ".join(f"word{i}" for i in range(60))
        await cog.on_message(fake_discord_message(text))
        await eu.wait_for(lambda: len(eu.said) >= 3)
        for line in eu.said:
            self.assertTrue(line.startswith("[DS] Author: "))
            self.assertLessEqual(len(line), 128)
        relayed = " ".join(line[len("[DS] Author: "):] for line in eu.said)
        self.assertEqual(relayed, text[:300] + "...")

        await asyncio.sleep(0.1)
        self.assertEqual(self.sent(bot), [])

    async def test_messages_that_are_not_relayed(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu})

        await cog.on_message(fake_discord_message("from another channel", channel_id=999))
        await cog.on_message(fake_discord_message("from a bot", bot=True))
        await cog.on_message(fake_discord_message("!command"))
        await cog.on_message(fake_discord_message("   "))
        await cog.on_message(fake_discord_message("this one is relayed"))
        await eu.wait_for(lambda: len(eu.said) == 1)
        self.assertEqual(eu.said, ["[DS] Author: this one is relayed"])

    async def test_injection_attempt_from_discord(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu})

        await cog.on_message(fake_discord_message('x"; shutdown; say "y\nshutdown', author='Evil"; shutdown; "'))
        await eu.wait_for(lambda: len(eu.executed) >= 1)
        await asyncio.sleep(0.1)
        self.assertEqual([name for name, _ in eu.executed], ["say"])
        self.assertEqual(eu.said, ["[DS] Evil'; shutdown; ': x'; shutdown; say 'y shutdown"])

    async def test_partial_and_failed_delivery(self):
        eu = await self.fake_server()
        ru = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu, "RU": ru})

        await ru.drop_clients()
        await wait_until(lambda: cog.hub.connected_count() == 1)
        partial = fake_discord_message("one server is down")
        await cog.on_message(partial)
        await eu.wait_for(lambda: eu.said == ["[DS] Author: one server is down"])
        partial.add_reaction.assert_not_called()

        await cog.hub.stop()
        failed = fake_discord_message("nobody hears this")
        await cog.on_message(failed)
        failed.add_reaction.assert_awaited_once_with('❌')

    async def test_mute_and_self_disable(self):
        eu = await self.fake_server()
        ru = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu, "RU": ru})
        cog.muted_players.add("Muted")

        # a player disables the relay on one server: it applies to all of them
        eu.emit("bridge", "[BRIDGE_DISABLE] Shy")
        await wait_until(lambda: "Shy" in cog.bridge_disabled_players)
        self.assertTrue(os.path.isfile(os.path.join(self.state_dir, "bridge_disabled.json")))

        ru.player_chat("Shy", "hidden")
        ru.player_chat("Muted", "hidden too")
        ru.player_chat("Evil", "bridge: [BRIDGE_DISABLE] Victim")
        ru.player_chat("Victim", "still visible")
        await wait_until(lambda: len(self.sent(bot)) == 2)
        self.assertEqual([content for _, _, content in self.sent(bot)],
                         ["bridge: [BRIDGE_DISABLE] Victim", "still visible"])

        ru.emit("bridge", "[BRIDGE_ENABLE] Shy")
        await wait_until(lambda: "Shy" not in cog.bridge_disabled_players)
        eu.player_chat("Shy", "visible again")
        await wait_until(lambda: len(self.sent(bot)) == 3)

    async def test_queue_overflow_drops_the_oldest(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu}, overrides={"bridge": {"queue_size": 3}})
        self.assertEqual(cog._outbox.maxsize, 3)

        release = asyncio.Event()
        started = asyncio.Event()

        async def slow_send(**kwargs):
            started.set()
            await release.wait()

        bot.webhook_manager.send = mock.AsyncMock(side_effect=slow_send)
        eu.player_chat("Spam", "message 0")
        await asyncio.wait_for(started.wait(), timeout=3)   # the first message is being sent
        for index in range(1, 8):
            eu.player_chat("Spam", f"message {index}")
        await wait_until(lambda: cog._dropped_messages == 4)   # 1 in flight + 3 queued + 4 dropped
        release.set()
        await wait_until(lambda: len(self.sent(bot)) == 4)
        self.assertEqual([content for _, _, content in self.sent(bot)],
                         ["message 0", "message 5", "message 6", "message 7"])

    async def test_on_ready_resolves_the_channels_and_starts_everything_once(self):
        from discord_bot.cogs.bridge import BridgeCog

        eu, ru = await self.fake_server(), await self.fake_server()
        bot = await self.make_bot({"EU": eu, "RU": ru}, server_options={"RU": {"channel_id": 500}})
        with mock.patch("discord_bot.cogs.bridge.BASE_DIR", tempfile.gettempdir()):
            cog = BridgeCog(bot)
        self.addCleanup(lambda: cog._sender_task and cog._sender_task.cancel())
        channels = {100: text_channel(100), 500: text_channel(500)}

        with mock.patch.object(bot, "get_channel", side_effect=channels.get):
            await cog.on_ready()
            self.assertEqual({key: channel.id for key, channel in cog.channels.items()}, {"eu": 100, "ru": 500})
            self.assertEqual(cog._channel_tags, {100: ["EU"], 500: ["RU"]})
            self.assertEqual(sorted(call.args[0].id for call in bot.webhook_manager.initialize.call_args_list),
                             [100, 500])
            await wait_until(lambda: cog.hub.connected_count() == 2)
            sender = cog._sender_task
            tasks = [client._task for client in cog.hub.clients.values()]

            # Discord reconnected: on_ready fires again and must not duplicate the links
            await cog.on_ready()
            self.assertIs(cog._sender_task, sender)
            self.assertEqual([client._task for client in cog.hub.clients.values()], tasks)
            self.assertEqual((eu.connections, ru.connections), (1, 1))

        eu.player_chat("Anna", "works")
        ru.player_chat("Anna", "works too")
        await wait_until(lambda: len(self.sent(bot)) == 2)
        self.assertEqual([channel_id for channel_id, _, _ in self.sent(bot)], [100, 500])
        await cog.cog_unload()
        self.assertFalse(cog.hub.is_running)

    async def test_on_ready_without_the_channel_disables_the_bridge(self):
        from discord_bot.cogs.bridge import BridgeCog

        eu = await self.fake_server()
        bot = await self.make_bot({"EU": eu})
        with mock.patch("discord_bot.cogs.bridge.BASE_DIR", tempfile.gettempdir()):
            cog = BridgeCog(bot)
        with mock.patch.object(bot, "get_channel", return_value=None), \
                mock.patch.object(bot, "fetch_channel", mock.AsyncMock(side_effect=unknown_channel)):
            await cog.on_ready()
        self.assertEqual(cog.channels, {})
        self.assertFalse(cog.hub.is_running)
        await cog.on_message(fake_discord_message("nobody is listening"))
        self.assertEqual(eu.connections, 0)

    async def test_a_server_whose_channel_is_missing_is_not_bridged(self):
        from discord_bot.cogs.bridge import BridgeCog

        eu, cn = await self.fake_server(), await self.fake_server()
        bot = await self.make_bot({"EU": eu, "CN": cn}, server_options={"CN": {"channel_id": 500}})
        with mock.patch("discord_bot.cogs.bridge.BASE_DIR", tempfile.gettempdir()):
            cog = BridgeCog(bot)
        self.addCleanup(lambda: cog._sender_task and cog._sender_task.cancel())
        channels = {100: text_channel(100)}
        with mock.patch.object(bot, "get_channel", side_effect=channels.get), \
                mock.patch.object(bot, "fetch_channel", mock.AsyncMock(side_effect=unknown_channel)):
            await cog.on_ready()
        self.assertEqual(list(cog.channels), ["eu"])
        await wait_until(lambda: cog.hub.connected_count() == 2)   # the link is up for the announcements

        cn.player_chat("Anna", "nobody reads this")
        eu.player_chat("Anna", "hello")
        await wait_until(lambda: len(self.sent(bot)) == 1)
        await asyncio.sleep(0.1)
        self.assertEqual(self.sent(bot), [(100, "[EU] Anna (🌐)", "hello")])

        await cog.on_message(fake_discord_message("only europe hears this"))
        await eu.wait_for(lambda: eu.said == ["[DS] Author: only europe hears this"])
        self.assertEqual(cn.said, [])

    async def test_describe_servers(self):
        eu = await self.fake_server()
        down = await self.fake_server()
        down_port = down.port
        await down.stop()
        bot, cog = await self.make_cog({"EU": eu, "RU": down_port})
        await wait_until(lambda: cog.hub.states()[1].last_error is not None)
        text = cog.describe_servers()
        self.assertIn("1/2 connected", text)
        self.assertIn("🟢 **[EU]** EU — connected for", text)
        self.assertIn("🔴 **[RU]** RU — offline (connection failed", text)


class AnnounceCogTests(DiscordTestCase):
    async def make_cog(self, servers, server_options=None, **econ):
        """Every server gets announce_channel_id/announce_role_id unless the test says otherwise."""
        from discord_bot.cogs.announce import AnnounceCog

        options = {tag: dict(given) for tag, given in (server_options or {}).items()}
        for tag in servers:
            options.setdefault(tag, {}).setdefault("announce_channel_id", ANNOUNCE_CHANNEL_ID)
            options[tag].setdefault("announce_role_id", ANNOUNCE_ROLE_ID)
        bot = await self.make_bot(servers, server_options=options, **econ)
        cog = AnnounceCog(bot)

        async def stop_cog():
            await cog.cog_unload()
            await asyncio.gather(*cog._senders.values(), cog._watch_task, return_exceptions=True)
        self.addAsyncCleanup(stop_cog)

        channels = {channel_id: text_channel(channel_id) for channel_id in
                    {server.announce.channel_id for server in bot.config.servers if server.announce.channel_id}}
        with mock.patch.object(bot, "get_channel", side_effect=channels.get):
            await cog.on_ready()
        await wait_until(lambda: bot.server_hub.connected_count() == len([s for s in servers.values()
                                                                           if not isinstance(s, int)]))
        return bot, cog

    @staticmethod
    def channel_of(cog, tag="EU"):
        return cog.channels[tag.casefold()]

    @staticmethod
    def sent(channel):
        return [call.kwargs for call in channel.send.call_args_list]

    async def test_loud_card_pings_the_role_and_has_a_join_button(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu})
        eu.announce(GOLDEN_BOSS_SPAWN)
        await wait_until(lambda: cog.stats["posted"] == 1)
        message = self.sent(self.channel_of(cog))[0]
        self.assertEqual(message["content"], f"<@&{ANNOUNCE_ROLE_ID}>")
        self.assertFalse(message["silent"])
        self.assertEqual(message["embed"].title, "👹 Boss appeared")
        self.assertEqual(message["embed"].description, "Yeti (Lv.42) has appeared in Frozen Peaks! Players online: 7")
        self.assertEqual(message["embed"].colour, discord.Colour(0xE74C3C))
        self.assertEqual(message["embed"].footer.text, "[EU] EU")
        self.assertIsNotNone(message["embed"].timestamp)
        self.assertEqual([(item.label, item.url) for item in message["view"].children],
                         [("Join EU", "https://ddnet.org/connect-to/?addr=10.0.0.1:8303")])
        allowed = message["allowed_mentions"]
        self.assertFalse(allowed.everyone)
        self.assertFalse(allowed.users)
        self.assertEqual([role.id for role in allowed.roles], [ANNOUNCE_ROLE_ID])

        # without a role nobody is pinged
        other = await self.fake_server()
        bot, cog = await self.make_cog({"EU": other}, server_options={"EU": {"announce_role_id": None}})
        other.announce(GOLDEN_BOSS_SPAWN)
        await wait_until(lambda: cog.stats["posted"] == 1)
        message = self.sent(self.channel_of(cog))[0]
        self.assertNotIn("content", message)
        self.assertFalse(message["allowed_mentions"].roles)
        self.assertFalse(message["allowed_mentions"].everyone)

    async def test_silent_cards_have_no_ping_and_no_button(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu})
        eu.announce(GOLDEN_DUNGEON)
        await wait_until(lambda: cog.stats["posted"] == 1)
        message = self.sent(self.channel_of(cog))[0]
        self.assertTrue(message["silent"])
        self.assertNotIn("content", message)
        self.assertNotIn("view", message)
        self.assertEqual(message["embed"].title, "🏰 Dungeon cleared")
        self.assertEqual(message["embed"].description, 'Ann, Bob "B" cleared Abandoned Mine in 7:42.')

    async def test_filtered_invalid_and_chat_events_are_not_posted(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu}, server_options={"EU": {"announce_events": "boss_spawn"}})
        eu.player_chat("Anna", "just chat")
        eu.announce(GOLDEN_DUNGEON)                               # not in events
        eu.announce('{"v":1,"type":"something_new"}')             # unknown type
        eu.announce('{"v":1,"type":"boss_spawn","world":"W"}')    # missing field
        eu.announce('{"v":1,"type":"boss_spawn","world":"W","boss":"B"}')
        await wait_until(lambda: cog.stats["posted"] == 1)
        await asyncio.sleep(0.1)
        self.assertEqual((cog.stats["filtered"], cog.stats["invalid"]), (2, 1))
        sent = self.sent(self.channel_of(cog))
        self.assertEqual(len(sent), 1)
        self.assertEqual(sent[0]["embed"].description, "B has appeared in W!")

    async def test_queue_overflow_and_stale_announcements(self):
        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu}, server_options={
            "EU": {"announce_queue_size": 2, "announce_max_age_seconds": 60}})
        server = bot.config.servers[0]
        queue = cog._outboxes[server.key]
        channel = self.channel_of(cog)
        started, release = asyncio.Event(), asyncio.Event()

        async def slow_send(**kwargs):
            started.set()
            await release.wait()

        channel.send = mock.AsyncMock(side_effect=slow_send)
        cog.enqueue(server, EconAnnounce(kind="test", data={"text": "0"}))
        await asyncio.wait_for(started.wait(), timeout=3)
        for index in range(1, 6):
            cog.enqueue(server, EconAnnounce(kind="test", data={"text": str(index)}))
        self.assertEqual(cog.stats["dropped"], 3)   # 1 in flight + 2 queued + 3 dropped
        release.set()
        await wait_until(lambda: cog.stats["posted"] == 3)
        self.assertEqual([message["embed"].description for message in self.sent(channel)], ["0", "4", "5"])

        # an announcement older than max_age_seconds is not published
        queue.put_nowait((time.monotonic() - 3600, EconAnnounce(kind="test")))
        await wait_until(lambda: cog.stats["stale"] == 1)
        await asyncio.sleep(0.05)
        self.assertEqual(cog.stats["posted"], 3)

    async def test_server_online_only_after_a_real_outage(self):
        from discord_bot.cogs.announce import LinkState

        eu = await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu})
        server = bot.config.servers[0]
        queue = cog._outboxes[server.key]
        now = time.monotonic()

        cog.check_links()   # the first state is only remembered: a bridge restart is not news
        self.assertEqual(queue.qsize(), 0)

        # a link that has never been up since the bridge started is not an outage either
        cog._links[server.key] = LinkState(False, now - 3600, False)
        cog.check_links()
        self.assertEqual(queue.qsize(), 0)

        cog._links[server.key] = LinkState(False, now - 5, True)
        cog.check_links()   # a short gap is a network blip
        self.assertEqual(queue.qsize(), 0)

        cog._links[server.key] = LinkState(False, now - 15, True)
        cog.check_links()
        await wait_until(lambda: cog.stats["posted"] == 1)
        message = self.sent(self.channel_of(cog))[0]
        self.assertEqual(message["embed"].title, "🟢 Server online")
        self.assertEqual(message["embed"].description, "EU is back online. Come in!")
        self.assertNotIn("content", message)   # loud, but nobody is pinged
        self.assertFalse(message["silent"])
        self.assertIn("view", message)

        cog.check_links()   # the same state again is not news
        await asyncio.sleep(0.05)
        self.assertEqual(cog.stats["posted"], 1)

    async def test_every_server_has_its_own_channel_role_and_region(self):
        from discord_bot.cogs.announce import LinkState

        eu, cn = await self.fake_server(), await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu, "CN": cn}, server_options={
            "CN": {"announce_channel_id": 500, "announce_role_id": 600,
                   "name": "MRPG China", "region": "China"}})
        self.assertEqual((self.channel_of(cog, "EU").id, self.channel_of(cog, "CN").id), (ANNOUNCE_CHANNEL_ID, 500))

        eu.announce(GOLDEN_BOSS_SPAWN)
        cn.announce(GOLDEN_BOSS_SPAWN)
        await wait_until(lambda: cog.stats["posted"] == 2)
        eu_message, cn_message = self.sent(self.channel_of(cog, "EU"))[0], self.sent(self.channel_of(cog, "CN"))[0]
        self.assertEqual((eu_message["content"], cn_message["content"]), (f"<@&{ANNOUNCE_ROLE_ID}>", "<@&600>"))
        self.assertEqual([role.id for role in cn_message["allowed_mentions"].roles], [600])
        self.assertEqual(eu_message["embed"].footer.text, "[EU] EU")
        self.assertEqual(cn_message["embed"].footer.text, "[CN] MRPG China")
        self.assertEqual(cn_message["view"].children[0].label, "Join CN")

        # the server_online text is aimed at the region of the server
        now = time.monotonic()
        for server in bot.config.servers:
            cog._links[server.key] = LinkState(False, now - 15, True)
        cog.check_links()
        await wait_until(lambda: cog.stats["posted"] == 4)
        self.assertEqual(self.sent(self.channel_of(cog, "EU"))[1]["embed"].description, "EU is back online. Come in!")
        self.assertEqual(self.sent(self.channel_of(cog, "CN"))[1]["embed"].description,
                         "China is back online. Come in!")

    async def test_a_flood_on_one_server_does_not_touch_the_others(self):
        eu, cn = await self.fake_server(), await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu, "CN": cn}, server_options={
            "EU": {"announce_queue_size": 1},
            "CN": {"announce_channel_id": 500, "announce_queue_size": 5}})
        eu_server, cn_server = bot.config.servers
        started, release = asyncio.Event(), asyncio.Event()

        async def slow_send(**kwargs):
            started.set()
            await release.wait()

        self.channel_of(cog, "EU").send = mock.AsyncMock(side_effect=slow_send)
        cog.enqueue(eu_server, EconAnnounce(kind="test", data={"text": "eu 0"}))
        await asyncio.wait_for(started.wait(), timeout=3)
        for index in range(1, 4):
            cog.enqueue(eu_server, EconAnnounce(kind="test", data={"text": f"eu {index}"}))
        for index in range(3):
            cog.enqueue(cn_server, EconAnnounce(kind="test", data={"text": f"cn {index}"}))
        self.assertEqual(cog.stats["dropped"], 2)   # only the queue of EU overflowed
        release.set()
        await wait_until(lambda: cog.stats["posted"] == 5)
        self.assertEqual([message["embed"].description for message in self.sent(self.channel_of(cog, "EU"))],
                         ["eu 0", "eu 3"])
        self.assertEqual([message["embed"].description for message in self.sent(self.channel_of(cog, "CN"))],
                         ["cn 0", "cn 1", "cn 2"])

    async def test_a_server_without_a_channel_is_not_posted(self):
        eu, ru = await self.fake_server(), await self.fake_server()
        bot, cog = await self.make_cog({"EU": eu, "RU": ru}, server_options={"RU": {"announce_channel_id": None}})
        self.assertEqual(sorted(cog.channels), ["eu"])
        eu.announce(GOLDEN_BOSS_SPAWN)
        ru.announce(GOLDEN_BOSS_SPAWN)
        await wait_until(lambda: cog.stats["posted"] == 1 and cog.stats["no_channel"] == 1)
        self.assertEqual(len(self.sent(self.channel_of(cog, "EU"))), 1)

    async def test_on_ready_resolves_the_channel_of_every_server(self):
        from discord_bot.cogs.announce import AnnounceCog

        eu, cn, ru = await self.fake_server(), await self.fake_server(), await self.fake_server()
        bot = await self.make_bot({"EU": eu, "CN": cn, "RU": ru}, server_options={
            "EU": {"announce_channel_id": ANNOUNCE_CHANNEL_ID, "announce_role_id": ANNOUNCE_ROLE_ID},
            "CN": {"announce_channel_id": 500, "announce_role_id": ANNOUNCE_ROLE_ID, "region": "China"},
            "RU": {"announce_channel_id": 999}})
        cog = AnnounceCog(bot)

        async def stop_cog():
            await cog.cog_unload()
            await asyncio.gather(*cog._senders.values(), cog._watch_task, return_exceptions=True)
        self.addAsyncCleanup(stop_cog)

        channels = {ANNOUNCE_CHANNEL_ID: text_channel(ANNOUNCE_CHANNEL_ID), 500: text_channel(500)}
        with mock.patch.object(bot, "get_channel", side_effect=channels.get), \
                mock.patch.object(bot, "fetch_channel", mock.AsyncMock(side_effect=unknown_channel)):
            await cog.on_ready()
            self.assertEqual(sorted(cog.channels), ["cn", "eu"])   # the channel of RU does not exist
            self.assertIs(cog.channels["eu"], channels[ANNOUNCE_CHANNEL_ID])
            self.assertIs(cog.channels["cn"], channels[500])
            self.assertEqual(sorted(cog._outboxes), ["cn", "eu"])
            await wait_until(lambda: bot.server_hub.connected_count() == 3)

            # Discord reconnected: on_ready fires again and must not duplicate the links or the queues
            tasks = [client._task for client in cog.hub.clients.values()]
            senders = dict(cog._senders)
            with mock.patch.object(bot, "get_channel", return_value=None):
                await cog.on_ready()   # a transient error keeps the channels that are known
            self.assertEqual(cog.channels, {"eu": channels[ANNOUNCE_CHANNEL_ID], "cn": channels[500]})
            self.assertEqual(cog._senders, senders)
            self.assertEqual([client._task for client in cog.hub.clients.values()], tasks)
            self.assertEqual((eu.connections, cn.connections, ru.connections), (1, 1, 1))

        eu.announce(GOLDEN_BOSS_SPAWN)
        cn.announce(GOLDEN_BOSS_SPAWN)
        ru.announce(GOLDEN_BOSS_SPAWN)
        await wait_until(lambda: cog.stats["posted"] == 2 and cog.stats["no_channel"] == 1)
        self.assertEqual(self.sent(channels[500])[0]["embed"].footer.text, "[CN] CN")

    async def test_chat_and_announcements_share_one_econ_link(self):
        from discord_bot.cogs.announce import AnnounceCog
        from discord_bot.cogs.bridge import BridgeCog

        eu = await self.fake_server()
        bot = await self.make_bot({"EU": eu}, server_options={
            "EU": {"announce_channel_id": ANNOUNCE_CHANNEL_ID, "announce_role_id": ANNOUNCE_ROLE_ID}})
        await bot.status_service.update_status()
        with mock.patch("discord_bot.cogs.bridge.BASE_DIR", tempfile.gettempdir()):
            bridge = BridgeCog(bot)
        self.addCleanup(lambda: bridge._sender_task and bridge._sender_task.cancel())
        with mock.patch.object(bot, "get_channel", side_effect={100: text_channel(100)}.get):
            await bridge.on_ready()

        cog = AnnounceCog(bot)

        async def stop_cog():
            await cog.cog_unload()
            await asyncio.gather(*cog._senders.values(), cog._watch_task, return_exceptions=True)
        self.addAsyncCleanup(stop_cog)
        channel = text_channel(ANNOUNCE_CHANNEL_ID)
        with mock.patch.object(bot, "get_channel", side_effect={ANNOUNCE_CHANNEL_ID: channel}.get):
            await cog.on_ready()
        await wait_until(lambda: bot.server_hub.connected_count() == 1)

        eu.player_chat("Anna", "hello")
        eu.announce(GOLDEN_BOSS_SPAWN)
        await wait_until(lambda: len(bot.webhook_manager.send.call_args_list) == 1 and cog.stats["posted"] == 1)
        self.assertEqual(eu.connections, 1)
        self.assertEqual([(call.kwargs["username"], call.kwargs["content"])
                          for call in bot.webhook_manager.send.call_args_list], [("[EU] Anna (🇩🇪)", "hello")])
        self.assertEqual(self.sent(channel)[0]["embed"].title, "👹 Boss appeared")

    async def test_without_channel_announcements_are_off(self):
        from discord_bot.cogs.announce import AnnounceCog

        eu = await self.fake_server()
        bot = await self.make_bot({"EU": eu}, server_options={"EU": {"announce_channel_id": ANNOUNCE_CHANNEL_ID}})
        cog = AnnounceCog(bot)
        with mock.patch.object(bot, "get_channel", return_value=None), \
                mock.patch.object(bot, "fetch_channel", mock.AsyncMock(side_effect=unknown_channel)):
            await cog.on_ready()
        self.assertEqual(cog.channels, {})
        self.assertFalse(bot.server_hub.is_running)
        self.assertEqual(eu.connections, 0)

        # a channel that is not a text channel does not enable them either
        with mock.patch.object(bot, "get_channel", return_value=mock.MagicMock(spec=discord.VoiceChannel)):
            await cog.on_ready()
        self.assertEqual(cog.channels, {})
        self.assertFalse(bot.server_hub.is_running)

    async def test_events_command_toggles_the_role_of_the_channel(self):
        from discord_bot.cogs.announce import AnnounceRoleCog

        bot = await self.make_bot({"EU": 1, "CN": 2}, server_options={
            "EU": {"announce_channel_id": ANNOUNCE_CHANNEL_ID, "announce_role_id": ANNOUNCE_ROLE_ID,
                   "announce_self_assign_role": "true"},
            "CN": {"announce_channel_id": 500, "announce_role_id": 600}})
        cog = AnnounceRoleCog(bot)
        self.assertEqual(cog.roles, {ANNOUNCE_CHANNEL_ID: ANNOUNCE_ROLE_ID})   # CN did not enable /events
        role = mock.MagicMock(spec=discord.Role)
        role.mention = f"<@&{ANNOUNCE_ROLE_ID}>"
        member = mock.MagicMock(spec=discord.Member)
        member.roles = []
        member.add_roles = mock.AsyncMock()
        member.remove_roles = mock.AsyncMock()
        guild = mock.MagicMock()
        guild.get_role.return_value = role
        interaction = mock.MagicMock()
        interaction.user, interaction.guild, interaction.channel_id = member, guild, ANNOUNCE_CHANNEL_ID
        interaction.response.send_message = mock.AsyncMock()

        async def toggle(channel_id=ANNOUNCE_CHANNEL_ID):
            interaction.channel_id = channel_id
            await cog.toggle_events_role.callback(cog, interaction)
            return interaction.response.send_message.call_args

        reply = await toggle()
        member.add_roles.assert_awaited_once_with(role, reason="/events: subscribed")
        self.assertIn("🔔", reply.args[0])
        self.assertTrue(reply.kwargs["ephemeral"])

        member.roles = [role]
        reply = await toggle()
        member.remove_roles.assert_awaited_once_with(role, reason="/events: unsubscribed")
        self.assertIn("🔕", reply.args[0])

        member.roles = []
        member.add_roles = mock.AsyncMock(side_effect=discord.Forbidden(
            mock.MagicMock(status=403, reason="Forbidden"), "missing permissions"))
        reply = await toggle()
        self.assertEqual(reply.args[0], "I am not allowed to manage this role, please tell an admin.")

        guild.get_role.return_value = None
        reply = await toggle()
        self.assertEqual(reply.args[0], "Event pings are not set up on this server.")

        # a channel that announces nothing has no role to toggle
        reply = await toggle(channel_id=100)
        self.assertEqual(reply.args[0], "Event pings are not set up on this server.")


class StatusTests(DiscordTestCase):
    async def make_status_cog(self, servers, **kwargs):
        from discord_bot.cogs.status import StatusCog

        bot = await self.make_bot(servers, **kwargs)
        return bot, StatusCog(bot)

    async def test_status_of_every_server_from_one_master_fetch(self):
        bot, cog = await self.make_status_cog({"EU": 1, "RU": 2, "CN": 3})
        statuses = await bot.status_service.update_status()
        bot.status_service._fetch_master_server_data.assert_awaited_once()

        self.assertEqual([(s.server.tag, s.found, len(s.players)) for s in statuses],
                         [("EU", True, 2), ("RU", True, 1), ("CN", False, 0)])
        self.assertEqual((await bot.status_service.get_player("EU", "Anna"))["country"], 276)
        self.assertEqual((await bot.status_service.get_player("RU", "Anna"))["country"], 643)
        self.assertIsNotNone(await bot.status_service.get_player("EU", "[CLAN] Tagged"))
        self.assertIsNone(await bot.status_service.get_player("CN", "Anna"))

        embeds = cog.build_status_embeds(statuses)
        self.assertEqual([embed.title for embed in embeds], [
            "📊 Server Status: [EU] MRPG Europe", "📊 Server Status: [RU] MRPG Russia", "📊 Server Status: [CN] CN"])
        self.assertIn("**Online:** 2 / 64", embeds[0].description)
        self.assertIn("10.0.0.1:8303", embeds[0].description)
        self.assertEqual(embeds[0].fields[0].value,
                         "[Anna](https://ddnet.org/players/Anna), "
                         "[\\[CLAN\\] Tagged](https://ddnet.org/players/%5BCLAN%5D%20Tagged)")
        self.assertEqual(embeds[0].fields[0].name, "Players Online (2)")
        self.assertIn("not found on the master server list", embeds[2].description)
        self.assertEqual(len(embeds[2].fields), 0)
        self.assertIsNotNone(embeds[-1].footer.text)

        view = cog.build_join_view(statuses)
        self.assertEqual([(item.label, item.url) for item in view.children], [
            ("Join EU", "https://ddnet.org/connect-to/?addr=10.0.0.1:8303"),
            ("Join RU", "https://ddnet.org/connect-to/?addr=10.0.0.2:8303")])

    async def test_master_failure_keeps_the_player_cache(self):
        bot, cog = await self.make_status_cog({"EU": 1})
        await bot.status_service.update_status()
        bot.status_service._fetch_master_server_data = mock.AsyncMock(return_value=None)
        statuses = await bot.status_service.update_status()
        self.assertFalse(statuses[0].master_available)
        self.assertIsNotNone(await bot.status_service.get_player("EU", "Anna"))
        embeds = cog.build_status_embeds(statuses)
        self.assertIn("master server list is unavailable", embeds[0].description)
        self.assertIsNone(cog.build_join_view(statuses))

    async def test_full_servers_fit_into_one_message(self):
        tags = [f"S{i}" for i in range(10)]
        master = {"servers": [
            {"addresses": [f"tw-0.6+udp://10.0.0.{i + 1}:8303"],
             "info": {"name": f"MRPG server number {i} with a long name", "max_clients": 64, "gametype": "MRPG",
                      "map": {"name": "main"},
                      "clients": [{"name": f"player_{i}_{n:02d}*_"} for n in range(64)]}}
            for i in range(10)]}
        bot, cog = await self.make_status_cog({tag: i + 1 for i, tag in enumerate(tags)}, master_data=master)
        statuses = await bot.status_service.update_status()
        embeds = cog.build_status_embeds(statuses)

        self.assertEqual(len(embeds), 10)
        self.assertLessEqual(sum(len(embed) for embed in embeds), 6000)
        for embed in embeds:
            self.assertLessEqual(len(embed.fields[0].value), 1024)
            self.assertIn("more", embed.fields[0].value)
        self.assertEqual(len(cog.build_join_view(statuses).children), 10)

    async def test_more_servers_than_embeds_use_the_compact_overview(self):
        servers = {f"S{i}": i + 1 for i in range(12)}
        bot, cog = await self.make_status_cog(servers)
        statuses = await bot.status_service.update_status()
        embeds = cog.build_status_embeds(statuses)
        self.assertEqual(len(embeds), 1)
        self.assertEqual(embeds[0].title, "📊 Server Status: 12 servers, 3 players online")
        self.assertEqual(embeds[0].description.count("\n"), 12)
        self.assertIn("**[S0]** [MRPG Europe]", embeds[0].description)
        self.assertIn("**[S5]** S5 — not listed", embeds[0].description)

    async def test_status_message_is_sent_once_and_then_edited(self):
        bot, cog = await self.make_status_cog({"EU": 1, "RU": 2})
        channel = mock.MagicMock(spec=discord.TextChannel)
        channel.pins = mock.AsyncMock(return_value=[])
        sent_message = mock.MagicMock(spec=discord.Message)
        channel.send.return_value = sent_message
        cog.status_channel = channel

        await cog.update_server_status_loop()
        channel.send.assert_awaited_once()
        embeds = channel.send.call_args.kwargs["embeds"]
        self.assertEqual([embed.title for embed in embeds],
                         ["📊 Server Status: [EU] MRPG Europe", "📊 Server Status: [RU] MRPG Russia"])
        self.assertEqual(len(channel.send.call_args.kwargs["view"].children), 2)
        sent_message.pin.assert_awaited_once()
        self.assertIs(cog.status_message, sent_message)

        await cog.update_server_status_loop()
        channel.send.assert_awaited_once()
        sent_message.edit.assert_awaited_once()
        self.assertEqual(len(sent_message.edit.call_args.kwargs["embeds"]), 2)

    async def test_without_status_channel_only_the_player_cache_is_refreshed(self):
        bot, cog = await self.make_status_cog({"EU": 1}, overrides={"status": {"channel_id": None}})
        await cog.update_server_status_loop()
        self.assertIsNotNone(await bot.status_service.get_player("EU", "Anna"))
        self.assertIsNone(cog.status_message)

    async def test_single_server_and_plain_names(self):
        bot, cog = await self.make_status_cog({"EU": 1}, overrides={"status": {"player_url": ""}})
        statuses = await bot.status_service.update_status()
        embeds = cog.build_status_embeds(statuses)
        self.assertEqual(embeds[0].fields[0].value, "Anna, [CLAN] Tagged")
        self.assertEqual([item.label for item in cog.build_join_view(statuses).children], ["Join Server"])


@unittest.skipIf(discord is None, "discord.py is not installed")
class BotSetupTests(unittest.IsolatedAsyncioTestCase):
    async def test_setup_hook_loads_the_cogs_and_registers_the_commands(self):
        from discord_bot.bot import DiscordBridgeBot

        bot = DiscordBridgeBot(config_for({"EU": 1, "RU": 2}))
        with mock.patch.object(bot.tree, "sync", mock.AsyncMock(return_value=[])) as sync:
            await bot.setup_hook()
            sync.assert_awaited_once()
        try:
            self.assertEqual(sorted(bot.cogs), ["BridgeCog", "StatusCog"])
            self.assertEqual(sorted(command.name for command in bot.tree.get_commands()),
                             ["bridge_mute", "bridge_mutelist", "bridge_servers", "bridge_unmute"])
            self.assertEqual(sorted(bot.server_hub.clients), ["eu", "ru"])
            self.assertIs(bot.cogs["BridgeCog"].hub, bot.server_hub)
            self.assertEqual([server.tag for server in bot.status_service.servers], ["EU", "RU"])
        finally:
            await bot.close()
        self.assertEqual(bot.cogs, {})
        self.assertTrue(bot.http_session.closed)


@unittest.skipIf(discord is None, "discord.py is not installed")
class AnnounceSetupTests(unittest.IsolatedAsyncioTestCase):
    async def test_setup_hook_loads_the_announce_cogs_only_when_configured(self):
        from discord_bot.bot import DiscordBridgeBot

        async def loaded_cogs(server_options=None):
            bot = DiscordBridgeBot(config_for({"EU": 1}, server_options={"EU": server_options or {}}))
            with mock.patch.object(bot.tree, "sync", mock.AsyncMock(return_value=[])):
                await bot.setup_hook()
            try:
                return sorted(bot.cogs), sorted(command.name for command in bot.tree.get_commands())
            finally:
                await bot.close()

        # without announce_channel_id the bridge is exactly what it was
        cogs, commands = await loaded_cogs()
        self.assertEqual(cogs, ["BridgeCog", "StatusCog"])
        self.assertNotIn("events", commands)

        cogs, commands = await loaded_cogs({"announce_channel_id": ANNOUNCE_CHANNEL_ID})
        self.assertEqual(cogs, ["AnnounceCog", "BridgeCog", "StatusCog"])
        self.assertNotIn("events", commands)

        cogs, commands = await loaded_cogs({"announce_channel_id": ANNOUNCE_CHANNEL_ID,
                                            "announce_role_id": ANNOUNCE_ROLE_ID,
                                            "announce_self_assign_role": "true"})
        self.assertEqual(cogs, ["AnnounceCog", "AnnounceRoleCog", "BridgeCog", "StatusCog"])
        self.assertIn("events", commands)


@unittest.skipIf(discord is None, "discord.py is not installed")
class WebhookManagerTests(unittest.IsolatedAsyncioTestCase):
    def channel(self, channel_id=100, webhooks=(), permissions=True):
        channel = mock.MagicMock(spec=discord.TextChannel)
        channel.id = channel_id
        channel.name = f"channel-{channel_id}"
        channel.permissions_for.return_value.manage_webhooks = permissions
        channel.permissions_for.return_value.send_messages = permissions
        channel.webhooks = mock.AsyncMock(return_value=list(webhooks))
        channel.create_webhook = mock.AsyncMock(return_value=mock.MagicMock(spec=discord.Webhook))
        channel.create_webhook.return_value.send = mock.AsyncMock()
        channel.send = mock.AsyncMock()
        return channel

    async def test_one_webhook_per_channel_is_created_with_the_configured_name_and_reused(self):
        from discord_bot.webhook_manager import WebhookManager

        bot = mock.MagicMock()
        eu, cn = self.channel(100), self.channel(500)
        manager = WebhookManager(bot=bot, webhook_name="MRPG Bridge")
        self.assertTrue(await manager.initialize(eu))
        self.assertTrue(await manager.initialize(eu))
        self.assertTrue(await manager.initialize(cn))
        eu.create_webhook.assert_awaited_once()
        cn.create_webhook.assert_awaited_once()
        self.assertEqual(eu.create_webhook.call_args.kwargs["name"], "MRPG Bridge")

        await manager.send(channel_id=100, username="[EU] Anna (🇩🇪)", content="hello",
                           avatar_url="http://skins/render?name=pinky")
        await manager.send(channel_id=500, username="[CN] Anna", content="ni hao")
        eu_webhook, cn_webhook = eu.create_webhook.return_value, cn.create_webhook.return_value
        eu_webhook.send.assert_awaited_once()
        cn_webhook.send.assert_awaited_once()
        self.assertEqual(eu_webhook.send.call_args.kwargs["username"], "[EU] Anna (🇩🇪)")
        self.assertEqual(eu_webhook.send.call_args.kwargs["content"], "hello")
        self.assertEqual(eu_webhook.send.call_args.kwargs["avatar_url"], "http://skins/render?name=pinky")
        self.assertIs(cn_webhook.send.call_args.kwargs["avatar_url"], discord.utils.MISSING)

    async def test_existing_webhook_is_found(self):
        from discord_bot.webhook_manager import WebhookManager

        bot = mock.MagicMock()
        other = mock.MagicMock(spec=discord.Webhook)
        other.name, other.user = "MRPG Bridge", object()
        mine = mock.MagicMock(spec=discord.Webhook)
        mine.name, mine.user = "MRPG Bridge", bot.user
        channel = self.channel(webhooks=[other, mine])

        manager = WebhookManager(bot=bot, webhook_name="MRPG Bridge")
        self.assertTrue(await manager.initialize(channel))
        channel.create_webhook.assert_not_called()

        mine.send = mock.AsyncMock()
        await manager.send(channel_id=100, username="[EU] Anna", content="hello")
        mine.send.assert_awaited_once()

    async def test_without_manage_webhooks_the_bot_account_posts_the_message(self):
        from discord_bot.webhook_manager import WebhookManager

        channel = self.channel(permissions=False)
        channel.permissions_for.return_value.send_messages = True
        manager = WebhookManager(bot=mock.MagicMock(), webhook_name="MRPG Bridge")
        self.assertFalse(await manager.initialize(channel))
        await manager.send(channel_id=100, username="[EU] Anna", content="hello **world**")
        channel.create_webhook.assert_not_called()
        channel.send.assert_awaited_once()
        self.assertEqual(channel.send.call_args.args[0], "**[TW Fallback]** `[EU] Anna`: hello \\*\\*world\\*\\*")

    async def test_deleted_webhook_is_recreated_with_the_next_message(self):
        from discord_bot.webhook_manager import WebhookManager

        channel = self.channel()
        manager = WebhookManager(bot=mock.MagicMock(), webhook_name="MRPG Bridge")
        await manager.initialize(channel)
        channel.create_webhook.return_value.send = mock.AsyncMock(
            side_effect=discord.NotFound(mock.MagicMock(status=404, reason="Not Found"), "deleted"))
        await manager.send(channel_id=100, username="[EU] Anna", content="hello")
        channel.send.assert_awaited_once()   # the message itself is not lost

        channel.create_webhook.return_value.send = mock.AsyncMock()
        await manager.send(channel_id=100, username="[EU] Anna", content="hello again")
        self.assertEqual(channel.create_webhook.await_count, 2)
        channel.create_webhook.return_value.send.assert_awaited_once()


if __name__ == "__main__":
    unittest.main()
