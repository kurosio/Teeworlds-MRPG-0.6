# discord_bot/bot.py
import asyncio
import discord
from discord.ext import commands
import logging
import aiohttp
from typing import Optional

# Project imports
from config import BridgeConfig
from services.server_hub import ServerHub
from services.server_status import ServerStatusService
from discord_bot.webhook_manager import WebhookManager

logger = logging.getLogger("TeeworldsBridge.Bot")


class DiscordBridgeBot(commands.Bot):
    """
    Main Discord Bot class orchestrating the bridge of all game servers and status updates.
    Initializes services and loads cogs.
    """

    def __init__(self, config: BridgeConfig):
        intents = discord.Intents.default()
        intents.message_content = True
        intents.guilds = True
        intents.messages = True
        allowed_mentions = discord.AllowedMentions.none()

        super().__init__(
            command_prefix=config.discord.command_prefix,
            intents=intents,
            allowed_mentions=allowed_mentions,
            help_command=None
        )

        self.config = config
        self.http_session: Optional[aiohttp.ClientSession] = None
        self.server_hub = ServerHub(config)
        self.status_service: Optional[ServerStatusService] = None
        self.webhook_manager: Optional[WebhookManager] = None

        self.initial_extensions = [
            'discord_bot.cogs.bridge',
            'discord_bot.cogs.status',
            'discord_bot.cogs.announce',
        ]

    async def setup_hook(self):
        """Asynchronous setup run before login but after __init__."""
        logger.info("Running setup_hook...")

        # create shared aiohttp session
        self.http_session = aiohttp.ClientSession(
            timeout=aiohttp.ClientTimeout(total=20)
        )
        logger.info("aiohttp ClientSession created.")

        # initialize services that depend on the session or bot instance
        self.status_service = ServerStatusService(session=self.http_session, config=self.config)
        self.webhook_manager = WebhookManager(bot=self, webhook_name=self.config.discord.webhook_name)
        logger.info("Dependent services (StatusService, WebhookManager) initialized.")

        # load extensions (Cogs)
        logger.info(f"Loading {len(self.initial_extensions)} extensions...")
        for extension in self.initial_extensions:
            try:
                await self.load_extension(extension)
                logger.info(f"Successfully loaded extension: {extension}")
            except commands.ExtensionNotFound:
                logger.error(f"Extension not found: {extension}")
            except commands.ExtensionAlreadyLoaded:
                logger.warning(f"Extension already loaded: {extension}")
            except commands.NoEntryPointError:
                logger.error(f"Extension has no setup function: {extension}")
            except commands.ExtensionFailed as e:
                logger.error(f"Extension failed to load: {extension}", exc_info=e.original)
            except Exception as e:
                logger.exception(f"Unexpected error loading extension {extension}: {e}")

        # register the slash commands (/bridge_servers, /bridge_mute, ...)
        if self.config.discord.sync_commands:
            try:
                synced = await self.tree.sync()
                logger.info(f"Synced {len(synced)} application command(s).")
            except discord.HTTPException as e:
                logger.error(f"Failed to sync application commands: {e}")

        logger.info("setup_hook finished.")

    async def on_ready(self):
        """Called when the bot is fully connected and ready."""
        logger.info("--- Bot Ready ---")
        logger.info(f"Logged in as: {self.user.name} ({self.user.id})")
        logger.info(f"discord.py Version: {discord.__version__}")
        guild_str = ", ".join([f"'{g.name}' ({g.id})" for g in self.guilds])
        logger.info(f"Connected to {len(self.guilds)} guild(s): {guild_str}")

        # log configured channels and servers for verification
        logger.info(f"Status Channel ID configured: {self.config.status.channel_id}")
        for server in self.config.servers:
            logger.info(f"Server {server.label} '{server.name}' ({server.region}): "
                        f"econ {server.econ_host}:{server.econ_port}, "
                        f"game address {server.game_address or 'not set'}, chat channel {server.channel_id}, "
                        f"announce channel {server.announce.channel_id or 'off'}")

        # set bot presence
        try:
            activity = discord.Activity(type=discord.ActivityType.watching, name="Teeworlds")
            await self.change_presence(activity=activity, status=discord.Status.online)
            logger.info("Bot presence set.")
        except Exception as e:
            logger.warning(f"Could not set presence: {e}")

    async def on_command_error(self, ctx: commands.Context, error: commands.CommandError):
        """The bridge has no text commands: a message with the prefix must not spam the log."""

    async def resolve_text_channel(self, channel_id: int, purpose: str) -> Optional[discord.TextChannel]:
        """
        The text channel with this id: the cache first, then the API.
        None when it does not exist, cannot be read or is not a text channel.
        """
        channel = self.get_channel(channel_id)
        if channel is None:
            try:
                channel = await self.fetch_channel(channel_id)
            except (discord.NotFound, discord.Forbidden, discord.HTTPException) as e:
                logger.error(f"Cannot fetch {purpose} channel {channel_id}: {e}")
                return None
        return channel if isinstance(channel, discord.TextChannel) else None

    async def close(self):
        """Gracefully shuts down the bot and associated resources."""
        logger.info("--- Initiating Bot Shutdown Sequence ---")

        # unload extensions (cogs), allowing them to clean up tasks
        logger.info("Unloading extensions...")
        loaded_extensions = list(self.extensions.keys())
        for extension in loaded_extensions:
            try:
                await self.unload_extension(extension)
                logger.info(f"Unloaded extension: {extension}")
            except Exception as e:
                logger.error(f"Error unloading extension {extension}: {e}")

        # close external connections (Econ of every server)
        logger.info("Closing Teeworlds Econ connections...")
        await self.server_hub.stop()

        # close aiohttp session
        if self.http_session and not self.http_session.closed:
            logger.info("Closing aiohttp ClientSession...")
            await self.http_session.close()
            await asyncio.sleep(0.25)

        # close discord connection via super().close()
        logger.info("Closing Discord connection...")
        await super().close()
        logger.info("--- Bot Shutdown Complete ---")
