# Discord bridge

One bridge process connects **any number of game servers** to Discord through
their external consoles (Econ). Every server has its own chat channel, its own
announcement channel and its own region text.

```
game server [EU] --econ--\--> bridge (main.py) <--> #chat-eu     #events-eu
game server [RU] --econ---+--> bridge (main.py) <--> #chat-ru     #events-ru
game server [CN] --econ--/                        #chat-shared  #events-cn
```

- **Game → Discord:** the public chat of a server is posted in the chat channel
  of that server under its tag: `[EU] nickname (🇩🇪)`, with the player's skin as
  the avatar. Server messages are posted as `[EU] Server`.
- **Discord → game:** a message written in the chat channel of a server is said
  on that server as `[DS] Author: text` (a channel shared by several servers
  reaches all of them).
- **Announcements:** boss, event, dungeon and level cards of a server go to the
  announcement channel of that server.
- **Status:** one message in the status channel with an embed and a join button
  per server.

Servers are added in the config only, the code does not change.

**Files:** `main.py` (entry point), `bridge.cfg.example` (config template),
`config.py` (config loader), `services/` (Econ client, server hub, master
server status), `discord_bot/` (bot, cogs, webhook), `tests/`.

## Setup

1. Enable the external console on every game server (autoexec):

   ```
   ec_port 7310
   ec_password "a-long-random-password"
   ec_bindaddr "localhost"
   ```

   The Econ password travels in plain text and gives full console access. For a
   server on another machine keep `ec_bindaddr` on a private address (VPN, SSH
   tunnel) or firewall the port to the bridge host. Never open it to the internet.

2. Create the Discord bot: enable **Message Content Intent**, invite it with the
   `bot` and `applications.commands` scopes, and give it *View Channel*, *Send
   Messages*, *Manage Webhooks* and *Add Reactions* in every chat channel
   (*Embed Links* in every announcement channel, *Embed Links*, *Read Message
   History* and *Manage Messages* in the status channel).

3. Install and configure:

   ```sh
   pip install -r requires.txt
   cp bridge.cfg.example bridge.cfg && chmod 600 bridge.cfg
   python3 main.py --check-config         # validates the file and lists the servers
   python3 main.py --check-connections    # is the Econ endpoint of every server reachable?
   python3 main.py
   ```

   `--check-connections` only opens a TCP connection (no password is sent) and
   exits with 1 when a server does not answer.

   `bridge.cfg` is git-ignored. The path can be given as an argument
   (`python3 main.py /etc/mrpg/bridge.cfg`) or in `DISCORD_BRIDGE_CONFIG`; the
   token and the default Econ password can come from `DISCORD_BOT_TOKEN` and
   `ECON_PASSWORD`. `../run_bridge_stack.bat` (Windows) starts the bridge together with
   skins_api and checks the config first.

## Adding a server

Add a section to `bridge.cfg` and restart the bridge:

```ini
[econ]
host = 127.0.0.1
password = a-long-random-password

[server:EU]
name = Europe
region = Europe
econ_port = 7310
game_address = 103.27.156.253:8310
channel_id = 111111111111111111
announce_channel_id = 222222222222222222

[server:RU]
name = Russia
econ_host = 10.0.0.2
econ_port = 7310
econ_password = another-password
game_address = 203.0.113.10:8310
channel_id = 333333333333333333
```

| Option | Meaning |
| --- | --- |
| `[server:TAG]` | The tag shown on Discord in front of the nickname (`[TAG] nickname`). 1–16 characters, no spaces, unique. |
| `econ_port` | `ec_port` of the server. Required. |
| `econ_host`, `econ_password` | Default to `host` and `password` of `[econ]`. |
| `game_address` | Public `ip:port` as registered on the master server. Gives the status embed and the flags/skins of the players; without it the server is bridged with default avatars. |
| `name` | Name in the status message, in `/bridge_servers` and in the footer of the announcement cards. Defaults to the tag. |
| `region` | Text aimed at the region of this server in the announcement cards, e.g. `China` for `[server:CN]`. Defaults to `name`. |
| `channel_id` | Chat channel of this server: its game chat is posted there and a message written there is said on this server. Defaults to `channel_id` of `[discord]`. |
| `announce_channel_id` | Announcement channel of this server. Without it the announcements of this server are not posted. |
| `announce_*` | The other announcement options of this server, see [Game announcements](#game-announcements). |
| `enabled` | `false` keeps the section but does not connect. |

Every server has its own connection: a server that is down is retried in the
background (`reconnect_delay`) and does not affect the others. All other
options are described in `bridge.cfg.example`; a typo in an option name is
reported at start.

## Behaviour

- A Discord message is delivered to the servers of the channel it was written
  in. It gets a ❌ reaction only when none of them received it; servers that
  are offline are written to the log and shown by `/bridge_servers`.
- Long Discord messages are split into several chat lines; each line starts
  with `discord_tag`, which is also how the bridge ignores its own messages
  coming back from the servers.
- Messages starting with `command_prefix` and messages of bots are not relayed.
- Team (guild) chat is never relayed.
- Game chat is queued for Discord (`queue_size`); if Discord cannot keep up, the
  oldest messages are dropped instead of delaying the newer ones.

Slash commands (role `admin_role_id`, or the Administrator permission):

| Command | Action |
| --- | --- |
| `/bridge_servers` | List the servers and the state of their links. |
| `/bridge_mute name`, `/bridge_unmute name`, `/bridge_mutelist` | Hide the messages of a player from Discord (on all servers). |
| `/events` | Add or remove the announcement ping role for yourself; use it in the announcement channel of a server with `announce_self_assign_role`. |

In game, `/bridge_disable` and `/bridge_enable` let a player hide his own
messages from Discord; the choice applies to all bridged servers. Both lists are
stored next to `main.py` (`muted_players.json`, `bridge_disabled.json`).

## Game announcements

The game server prints what happens right now (a boss appeared, a mini-event
started, a dungeon was cleared, a profession level was reached) as one console
line of the system `announce`; the bridge reads those lines over the same Econ
links as the chat and posts them as coloured cards in the announcement channel
of that server. The game code only notifies events, the anti-spam lives on the
server and the publication policy (`announce_events`, `announce_ping_events`,
`announce_silent_events`) in the bridge.

Enable it on every game server (`sv_announce 1` in its autoexec; 0 by default
prints nothing) and set `announce_channel_id` in the `[server:TAG]` section.
Without it the announcements of that server are not posted, and without any
server having one the cog is not loaded and nothing changes. The bot needs
*View Channel*, *Send Messages* and *Embed Links* in these channels; `/events`
additionally needs *Manage Roles* and a bot role above `announce_role_id`. The
rcon command `announce_test [text]` prints a test card.

```ini
[server:EU]
name = Europe
region = Europe
econ_port = 7310
channel_id = 111111111111111111
announce_channel_id = 222222222222222222
announce_role_id = 333333333333333333
announce_self_assign_role = true

[server:CN]
name = MRPG China
region = China
econ_port = 7311
channel_id = 444444444444444444
announce_channel_id = 555555555555555555
announce_events = boss_spawn, boss_kill, server_online
```

| Option of `[server:TAG]` | Meaning |
| --- | --- |
| `announce_channel_id` | Channel of the cards of this server. Not set = no announcements. |
| `announce_role_id` | Role pinged on the loud cards; it must be mentionable (or the bot needs *Mention All Roles*). Without it nothing is pinged. |
| `announce_self_assign_role` | `/events` in the announcement channel lets members add and remove the role themselves. |
| `announce_events` | Types to publish; an empty value publishes nothing. |
| `announce_ping_events` | Loud types: pinged with the role and shown with a Join button. |
| `announce_silent_events` | Silent types: no push and no Join button. |
| `announce_show_join_button`, `announce_queue_size`, `announce_max_age_seconds` | Join button on the loud cards, size of the queue of this server, age after which a queued card is dropped. |

Every card names its server: the footer shows `[CN] MRPG China` (`name`) and the
*Server online* card says "China is back online. Come in!" (`region`).

The payload of a line is one JSON object, at most 900 bytes:

```
2026-12-03 18:00:00 I announce: {"v":1,"type":"boss_spawn","world":"Frozen Peaks","boss":"Yeti","level":42,"online":7}
```

| `type` | Fields | Sent by |
| --- | --- | --- |
| `mini_event` | `event`, `world`, `bonus`, `minutes`, `chain`?, `online` | server |
| `boss_spawn` | `world`, `boss`, `level`, `online` | server |
| `boss_kill` | `world`, `boss`, `players`, `top` = `[{"name","pct"}]` (≤ 3) | server |
| `dungeon` | `dungeon`, `names` = `[...]` (≤ 8), `more`, `seconds`? | server |
| `level` | `name`, `profession`, `level` | server |
| `test` | `text` | server (rcon) |
| `server_online` | — | bridge (the Econ link came back after an outage of ≥ 10 s; never when the bridge itself starts) |

`v` is the major protocol version: a new optional field does not change it, the
bridge ignores unknown fields and types and skips a line with a newer `v`. Only
the server can write the `announce` system, so a player cannot fake a card from
the chat: a console line only ends where Econ pads it with NUL bytes, a newline
inside a chat message stays text of that message. Loud cards ping
`announce_role_id` and get a *Join* button, silent
ones are posted with `silent=True`; an announcement older than
`announce_max_age_seconds` is dropped. Announcements need the bridge: without a
running bridge nothing is posted.

## Migrating from `config.py`

Settings used to be constants in `config.py`; they are now in `bridge.cfg`.

| Old constant | New option |
| --- | --- |
| `DISCORD_BOT_TOKEN`, `DISCORD_CHANNEL_ID`, `COMMAND_PREFIX`, `WEBHOOK_NAME`, `ADMIN_ROLE_ID` | `[discord]` `token`, `channel_id`, `command_prefix`, `webhook_name`, `admin_role_id` |
| `TEESERVER_IP`, `TEESERVER_ECON_PORT`, `ECON_PASSWORD` | `[server:TAG]` `econ_host`, `econ_port`, `econ_password` (or the `[econ]` defaults) |
| `GAME_SERVER_ADDRESS` | `[server:TAG]` `game_address` |
| `SERVER_TAG_TEEWORLDS`, `MAX_MESSAGE_LENGTH`, `SKIN_API_URL`, `WEBHOOK_SERVER_SKIN`, `WEBHOOK_UNKNOWN_SKIN`, `WEBHOOK_SEND_TIMEOUT`, `PLAYER_CACHE_TIMEOUT` | `[bridge]` `discord_tag`, `max_message_length`, `skin_api_url`, `server_skin`, `unknown_skin`, `webhook_send_timeout`, `player_cache_timeout` |
| `STATUS_CHANNEL_ID`, `STATUS_MESSAGE_ID`, `STATUS_UPDATE_INTERVAL_MINUTES`, `MASTER_SERVER_API_URL`, `SHOW_JOIN_BUTTON` | `[status]` `channel_id`, `message_id`, `update_interval_minutes`, `master_url`, `show_join_button` |
| `ECON_CONNECT_TIMEOUT`, `ECON_AUTH_TIMEOUT`, `ECON_READ_TIMEOUT`, `RECONNECT_DELAY` | `[econ]` `connect_timeout`, `auth_timeout`, `read_timeout`, `reconnect_delay` |
| `LOG_FILE`, `LOG_LEVEL`, `STATUS_UPDATE_LOG_LEVEL` | `[logging]` `file`, `level`, `status_level` |

`POLL_INTERVAL` is gone (the connections are read as data arrives). To keep
using the webhook the old bridge created, set `webhook_name` to its name.

The `[announce]` section was removed: every option now belongs to the server it
applies to, in `[server:TAG]` with an `announce_` prefix (`channel_id` →
`announce_channel_id`, `role_id` → `announce_role_id`, `events` →
`announce_events`, …), and `announce_region` is now `region`. The chat channel
of a server is `channel_id` of its `[server:TAG]` section.

## Tests

```sh
python3 -m unittest discover -s tests -v
```

The tests run the Econ client and the multi-server hub against a fake Econ
server (`tests/fake_econ.py`) that parses commands the way the game console
does. The Discord side is tested with mocked Discord objects and is skipped
when `discord.py` is not installed.

## Docker

The bridge also runs in the Docker stack of the utilities (`../../DOCKER.md`):
`deploy.sh service tools install` installs the systemd service `mmoteeworlds-tools` (Ubuntu),
`run_docker_stack.bat` starts it on Windows. The container is part of the stack like the
other utilities; without a bot token it stays idle until the token is set and the stack is
restarted. Inside a container `127.0.0.1` is the container itself, so in `bridge.cfg`:

- `host = host.docker.internal` in `[econ]` (or `econ_host` of a server) when the game server
  runs on the same machine — and the game server must not bind its console to `localhost`
  only (`ec_bindaddr`);
- the address of skins_api for the avatars must be public (the avatars are fetched by Discord,
  not by the bridge): `SKINS_PUBLIC_URL` in `web-tools/.env`, or `skin_api_url` in `[bridge]`,
  or `DISCORD_SKIN_API_URL` in the environment of the container.

The config is mounted read-only at `/app/bridge.cfg`; `muted_players.json` and
`bridge_disabled.json` are kept in the directory named by `DISCORD_BRIDGE_STATE_DIR`
(`/app/state`, a volume) instead of next to `main.py`.

An invalid config or a rejected token stops the container after three attempts (the reason
is in its log); the other utilities keep running. `deploy.sh service tools doctor` checks
the config and the Econ endpoints from inside the container:

```sh
docker compose exec discord-bridge python main.py --check-config
docker compose exec discord-bridge python main.py --check-connections
```
