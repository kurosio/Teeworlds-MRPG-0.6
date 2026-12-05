# discord_bot/cogs/announce.py
"""
Game announcements: boss spawned, mini-event started, dungeon cleared, level milestone.

The game server only prints facts to its console (system 'announce', one JSON
object per line); they reach the bridge over the same Econ links as the chat.
This cog turns them into coloured embeds in the announcement channel of that
server, pings the subscriber role on the loud ones and adds a 'Join' button. It
shares the bot login, the Econ links and the config with the chat bridge, but
every server has its own queue: a chat flood can never push an announcement
out, and a slow channel cannot hold up the others.
"""
import asyncio
import logging
import time
from collections import Counter
from typing import Dict, NamedTuple, Optional, Tuple

import discord
from discord import app_commands
from discord.ext import commands

from config import ServerConfig
from discord_bot.bot import DiscordBridgeBot
from models.econ import EconAnnounce, EconEvent
from utils.announce_format import connect_url, render_announcement

logger = logging.getLogger("TeeworldsBridge.AnnounceCog")

LINK_WATCH_INTERVAL = 5.0
SERVER_ONLINE_MIN_OFFLINE = 10.0

OutboxItem = Tuple[float, EconAnnounce]


class LinkState(NamedTuple):
    """What the bridge knows about the Econ link of one server."""
    connected: bool
    since: float    # time of the last change
    seen_up: bool   # the link has been up at least once since the bridge started


class AnnounceCog(commands.Cog, name="AnnounceCog"):
    """Posts the 'announce' events of every game server to the announcement channel of that server."""

    def __init__(self, bot: DiscordBridgeBot):
        self.bot = bot
        self.hub = bot.server_hub
        self.channels: Dict[str, discord.TextChannel] = {}   # server key -> its announcement channel
        self.stats: Counter = Counter()   # posted, dropped, stale, filtered, invalid, failed, no_channel

        self._outboxes: Dict[str, "asyncio.Queue[OutboxItem]"] = {}   # server key -> its own queue
        self._senders: Dict[str, asyncio.Task] = {}
        self._watch_task: Optional[asyncio.Task] = None
        self._links: Dict[str, LinkState] = {}   # server key -> state of its Econ link

    # --- lifecycle ---------------------------------------------------------------------

    @commands.Cog.listener()
    async def on_ready(self):
        """Resolves the channel of every server, subscribes to the Econ events, starts the loops (once)."""
        channels: Dict[str, discord.TextChannel] = {}
        for server in self.hub.servers:
            channel_id = server.announce.channel_id
            if channel_id is None:
                logger.warning(f"No announce_channel_id for {server.label}: its announcements are not posted.")
                continue
            channel = await self.bot.resolve_text_channel(channel_id, "announcement")
            if channel is not None:
                channels[server.key] = channel
                logger.info(f"Announcements of {server.label} ({server.region}) go to #{channel.name} ({channel.id}).")
            elif server.key in self.channels:
                channels[server.key] = self.channels[server.key]   # a transient error: keep the known channel
            else:
                logger.critical(f"Announcement channel {channel_id} of {server.label} not found or not text! "
                                f"Its announcements are disabled.")
        self.channels = channels
        if not channels:
            logger.critical("No usable announcement channel! Announcements disabled.")
            return

        for server in self.hub.servers:
            if server.key in channels and server.key not in self._outboxes:
                queue: "asyncio.Queue[OutboxItem]" = asyncio.Queue(maxsize=server.announce.queue_size)
                self._outboxes[server.key] = queue
                self._senders[server.key] = asyncio.create_task(self._sender_loop(server, queue),
                                                                 name=f"AnnounceSender[{server.tag}]")

        self.hub.subscribe(self._on_server_event)
        self.hub.start()   # no-op for links the bridge cog has already started
        if self._watch_task is None or self._watch_task.done():
            self._watch_task = asyncio.create_task(self._watch_links_loop(), name="AnnounceLinkWatch")

    async def cog_unload(self):
        # the Econ links belong to the bot (stopped in bot.close()), only our side is undone
        self.hub.unsubscribe(self._on_server_event)
        for task in (*self._senders.values(), self._watch_task):
            if task and not task.done():
                task.cancel()

    # --- intake ------------------------------------------------------------------------

    async def _on_server_event(self, server: ServerConfig, event: EconEvent):
        if isinstance(event, EconAnnounce):
            self.enqueue(server, event)

    def enqueue(self, server: ServerConfig, event: EconAnnounce):
        """Queues an announcement; when Discord cannot keep up the oldest one of that server is dropped."""
        if event.kind not in server.announce.events:
            self.stats["filtered"] += 1
            return
        queue = self._outboxes.get(server.key)
        if queue is None:
            self.stats["no_channel"] += 1
            return
        if queue.full():
            try:
                queue.get_nowait()
            except asyncio.QueueEmpty:
                pass
            self.stats["dropped"] += 1
            logger.warning(f"Announcement queue of {server.label} is full, the oldest one was dropped "
                           f"({self.stats['dropped']} so far).")
        queue.put_nowait((time.monotonic(), event))

    # --- posting -----------------------------------------------------------------------

    async def _sender_loop(self, server: ServerConfig, queue: "asyncio.Queue[OutboxItem]"):
        while True:
            received, event = await queue.get()
            if time.monotonic() - received > server.announce.max_age_seconds:
                self.stats["stale"] += 1   # the boss is long dead: an old 'boss appeared' only misleads
                continue
            try:
                await self.post(server, event)
            except asyncio.CancelledError:
                raise
            except Exception as e:
                self.stats["failed"] += 1
                logger.exception(f"Failed to post a '{event.kind}' announcement of {server.label}: {e}")

    def build_message(self, server: ServerConfig, event: EconAnnounce) -> Optional[dict]:
        """The channel.send() arguments of an announcement, or None when it cannot be rendered."""
        settings = server.announce
        text = render_announcement(event.kind, event.data, server.region)
        if text is None:
            return None

        embed = discord.Embed(title=text.title, description=text.description, colour=discord.Colour(text.color))
        embed.set_footer(text=f"{server.label} {server.name}"[:256])
        embed.timestamp = discord.utils.utcnow()

        silent = event.kind in settings.silent_events
        ping = event.kind in settings.ping_events and settings.role_id is not None
        message = {
            "embed": embed,
            "silent": silent,
            # the bot default is AllowedMentions.none(); only the subscriber role may be pinged
            "allowed_mentions": discord.AllowedMentions.none(),
        }
        if ping:
            message["content"] = f"<@&{settings.role_id}>"
            message["allowed_mentions"] = discord.AllowedMentions(
                everyone=False, users=False, replied_user=False, roles=[discord.Object(id=settings.role_id)])
        if settings.show_join_button and server.game_address and not silent:
            view = discord.ui.View(timeout=None)
            view.add_item(discord.ui.Button(label=f"Join {server.tag}"[:80], emoji="🎮",
                                            style=discord.ButtonStyle.url, url=connect_url(server.game_address)))
            message["view"] = view
        return message

    async def post(self, server: ServerConfig, event: EconAnnounce):
        message = self.build_message(server, event)
        if message is None:
            self.stats["invalid"] += 1
            logger.warning(f"Ignored an announcement of {server.label}: unknown type or invalid fields "
                           f"('{event.kind}', {len(event.data)} field(s)).")
            return
        channel = self.channels.get(server.key)
        if channel is None:   # lost between queueing and posting (a reconnect without that channel)
            self.stats["no_channel"] += 1
            return
        await channel.send(**message)
        self.stats["posted"] += 1

    # --- server_online -----------------------------------------------------------------

    async def _watch_links_loop(self):
        while True:
            self.check_links()
            await asyncio.sleep(LINK_WATCH_INTERVAL)

    def check_links(self):
        """
        Announces a game server that came back after a real outage. A link that has never been
        up since the bridge started is not news: starting the bridge is not an outage of the
        game server, however long the first connection takes.
        """
        now = time.monotonic()
        for server in self.hub.servers:
            connected = self.hub.is_connected(server.tag)
            previous = self._links.get(server.key)
            if previous is None:
                self._links[server.key] = LinkState(connected, now, connected)
            elif previous.connected != connected:
                self._links[server.key] = LinkState(connected, now, previous.seen_up or connected)
                if connected and previous.seen_up and now - previous.since >= SERVER_ONLINE_MIN_OFFLINE:
                    self.enqueue(server, EconAnnounce(kind="server_online"))


class AnnounceRoleCog(commands.Cog, name="AnnounceRoleCog"):
    """/events: members add or remove the ping role of the announcement channel they are in."""

    def __init__(self, bot: DiscordBridgeBot):
        self.roles: Dict[int, int] = {}   # announcement channel id -> role pinged there
        for server in bot.config.servers:
            settings = server.announce
            if settings.self_assign_role and settings.channel_id and settings.channel_id not in self.roles:
                self.roles[settings.channel_id] = settings.role_id

    @app_commands.command(name="events", description="Turn game event pings (bosses, events) on or off for you")
    @app_commands.guild_only()
    async def toggle_events_role(self, interaction: discord.Interaction):
        member, guild = interaction.user, interaction.guild
        role_id = self.roles.get(interaction.channel_id)
        role = guild.get_role(role_id) if guild and role_id else None
        if role is None or not isinstance(member, discord.Member):
            await interaction.response.send_message("Event pings are not set up on this server.", ephemeral=True)
            return
        try:
            if role in member.roles:
                await member.remove_roles(role, reason="/events: unsubscribed")
                reply = f"🔕 You will no longer be pinged as {role.mention}."
            else:
                await member.add_roles(role, reason="/events: subscribed")
                reply = f"🔔 You will be pinged as {role.mention} when a boss or an event starts."
        except discord.Forbidden:
            logger.error(f"Cannot manage role {role_id}: the bot needs Manage Roles and a higher role.")
            reply = "I am not allowed to manage this role, please tell an admin."
        except discord.HTTPException as e:
            logger.error(f"Failed to toggle role {role_id} for {member}: {e}")
            reply = "Discord did not accept the change, try again later."
        await interaction.response.send_message(reply, ephemeral=True)


async def setup(bot: commands.Bot):
    if not isinstance(bot, DiscordBridgeBot):
        logger.critical("Announce Cog setup failed: Bot instance is not DiscordBridgeBot type.")
        return
    if not bot.config.announce_enabled:
        logger.info("Announcements are off (no server has announce_channel_id).")
        return
    await bot.add_cog(AnnounceCog(bot))
    if any(server.announce.self_assign_role and server.announce.channel_id for server in bot.config.servers):
        await bot.add_cog(AnnounceRoleCog(bot))
