import asyncio
import logging
from typing import Dict, Optional

import discord

logger = logging.getLogger("TeeworldsBridge.WebhookManager")


class WebhookManager:
    """Posts the game chat to Discord through one webhook per chat channel."""

    def __init__(self, bot: discord.Client, webhook_name: str):
        self.bot = bot
        self.webhook_name = webhook_name
        self._channels: Dict[int, discord.TextChannel] = {}
        self._webhooks: Dict[int, discord.Webhook] = {}
        self._lock = asyncio.Lock()

    async def initialize(self, channel: discord.TextChannel) -> bool:
        """Finds or creates the webhook of a channel; a channel with a webhook is not looked at twice."""
        async with self._lock:
            if channel.id in self._webhooks:
                return True
            self._channels[channel.id] = channel
            webhook = await self._find_or_create(channel)
            if webhook is not None:
                self._webhooks[channel.id] = webhook
                logger.info(f"Webhook '{webhook.name}' ({webhook.id}) ready for #{channel.name} ({channel.id}).")
            return webhook is not None

    async def _find_or_create(self, channel: discord.TextChannel) -> Optional[discord.Webhook]:
        try:
            if not channel.permissions_for(channel.guild.me).manage_webhooks:
                logger.error(f"Missing 'Manage Webhooks' permission in #{channel.name} ({channel.id}).")
                return None
            for webhook in await channel.webhooks():
                if webhook.name == self.webhook_name and webhook.user == self.bot.user:
                    return webhook
            return await channel.create_webhook(name=self.webhook_name, reason="Teeworlds Bridge Webhook")
        except discord.Forbidden as e:
            logger.error(f"Permission error while finding/creating the webhook of #{channel.name}: {e.text}")
        except discord.HTTPException as e:
            logger.error(f"HTTP error while finding/creating the webhook of #{channel.name} ({e.status}): {e.text}")
        except Exception as e:
            logger.exception(f"Unexpected error while finding/creating the webhook of #{channel.name}: {e}")
        return None

    async def send(self, channel_id: int, username: str, content: str, avatar_url: Optional[str] = None):
        """Sends one chat message to a channel; without a usable webhook the bot account posts it."""
        webhook = self._webhooks.get(channel_id)
        if webhook is None:
            channel = self._channels.get(channel_id)
            if channel is None or not await self.initialize(channel):
                await self._send_fallback(channel_id, username, content)
                return
            webhook = self._webhooks[channel_id]

        for attempt in range(2):
            try:
                await webhook.send(
                    content=content[:2000],
                    username=username[:80],
                    avatar_url=avatar_url or discord.utils.MISSING,
                    allowed_mentions=discord.AllowedMentions.none(),
                )
                return
            except discord.NotFound:
                logger.error(f"Webhook {webhook.id} of channel {channel_id} was deleted; it is recreated "
                             f"with the next message.")
                self._webhooks.pop(channel_id, None)
                break
            except discord.HTTPException as e:
                if attempt == 0 and e.status in (500, 502, 503, 504):
                    await asyncio.sleep(1.0)   # a hiccup of Discord: one more try (429 is retried by discord.py)
                    continue
                logger.error(f"Webhook send to channel {channel_id} failed (HTTP {e.status}): {e.text}")
                break
        await self._send_fallback(channel_id, username, content)

    async def _send_fallback(self, channel_id: int, username: str, content: str):
        """Sends the message with the bot account when the webhook cannot be used."""
        channel = self._channels.get(channel_id)
        if channel is None:
            logger.error(f"Cannot send to channel {channel_id}: it is unknown to the webhook manager.")
            return
        try:
            if not channel.permissions_for(channel.guild.me).send_messages:
                logger.error(f"Missing 'Send Messages' permission in #{channel.name} ({channel_id}).")
                return
            message = (f"**[TW Fallback]** `{discord.utils.escape_markdown(username)}`: "
                       f"{discord.utils.escape_markdown(content)}")
            await channel.send(message[:2000])
        except discord.HTTPException as e:
            logger.error(f"Fallback send to channel {channel_id} failed: {e}")
