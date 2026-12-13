# MariaDB for MRPG: installation and configuration

The project uses two MariaDB profiles. They differ on purpose — follow the
guide for the machine you are setting up:

| | Game server (this file) | Central server |
|---|---|---|
| Stores | `mrpg_local` of this game server; in development `mrpg_shared` may sit here too | `mrpg_shared` of every game server; Editor Studio connects here |
| Listens on | `127.0.0.1` | `0.0.0.0`, restricted by the firewall |
| Guide | below | [Teeworlds-MRPG-0.6-Web README, section 3](https://github.com/kurosio/Teeworlds-MRPG-0.6-Web#3-mariadb-for-the-game-database) |

Install in this order — each step assumes the previous one is done:

1. **Install MariaDB** (10.6 or newer, 11.4 LTS recommended) — [§1](#1-install-mariadb-ubuntudebian).
2. **Apply the game-server settings** (`60-mrpg.cnf`) and restart — [§2](#2-recommended-settings-for-the-game-server).
3. **Create the schemas and accounts** — [§3](#3-databases-and-users-for-mrpg).
4. **Import the dumps** (`mrpg_shared.sql`, then `mrpg_local.sql`) — [§3](#3-databases-and-users-for-mrpg).
5. **Point the server at both endpoints** (`sv_sql_*` in `autoexec_server.cfg`) and start it — [§4](#4-shared-and-local-databases).

## 1. Install MariaDB (Ubuntu/Debian)

The version in the distribution repositories is usually older but works; the
official repository is recommended to get 11.4 LTS:

```bash
sudo apt-get update
sudo apt-get install -y curl ca-certificates

curl -LsS https://r.mariadb.com/downloads/mariadb_repo_setup -o /tmp/mariadb_repo_setup
sudo bash /tmp/mariadb_repo_setup --mariadb-server-version=11.4

sudo apt-get update
sudo apt-get install -y mariadb-server mariadb-client mariadb-backup
```

```bash
sudo systemctl enable --now mariadb
mariadb --version                        # 11.4.x
sudo mariadb-secure-installation         # remove anonymous users, test DB, remote root
```

- Answer `Y` to every question of `mariadb-secure-installation`, except *Change
  the root password* if root already has one. Root then stays available through
  the unix socket (`sudo mariadb`), which is what the checks below use.
- Do not create databases yet: the server default collation must be set first
  (§2), so that new schemas match the dumps.

## 2. Recommended settings for the game server

Do not edit the distribution's `50-server.cnf`. Add one dedicated file, so a
package update cannot overwrite your values. This is the **game-server
profile**: the database is reached only from this machine. The central server
(which must accept the game servers and the studio container) uses another
profile — `bind-address = 0.0.0.0` and the studio grants — see section 3 of the
[Teeworlds-MRPG-0.6-Web README](https://github.com/kurosio/Teeworlds-MRPG-0.6-Web#3-mariadb-for-the-game-database).

```bash
sudo tee /etc/mysql/mariadb.conf.d/60-mrpg.cnf >/dev/null <<'CNF'
[mysqld]
# Network: the game server reaches this MariaDB from this machine only
# (sv_sql_local_* = 127.0.0.1).
bind-address            = 127.0.0.1
port                    = 3306
skip-name-resolve       = 1

# Encoding: the dumps' tables are utf8mb4 (two tables of mrpg_local are
# latin1). Keep the server default equal to the dumps and do not convert
# imported tables.
character-set-server    = utf8mb4
collation-server        = utf8mb4_general_ci

# InnoDB: 50–70 % of RAM on a dedicated DB host. The per-server local schema
# is small, so 512M is enough; raise it (1G per ~2 GB of RAM, up to 50–70 %)
# if mrpg_shared also runs on this host. Larger than available RAM prevents
# MariaDB from starting; on a 512 MB VPS use 256M.
innodb_buffer_pool_size = 512M
innodb_log_file_size    = 256M
innodb_flush_log_at_trx_commit = 2
innodb_flush_method     = O_DIRECT
innodb_file_per_table   = 1
innodb_io_capacity      = 400

# Connections: one game server opens sv_sql_pool_size (3) +
# sv_sql_local_pool_size (1–2) connections. 100 covers several game servers
# on one host plus maintenance.
max_connections         = 100
thread_cache_size       = 50
table_open_cache        = 2000

# Temporary tables and sorting
tmp_table_size          = 64M
max_heap_table_size     = 64M
sort_buffer_size        = 2M
join_buffer_size        = 2M

# Room for `mysql < mrpg_shared.sql` on a development host
max_allowed_packet      = 64M

# Diagnostics
slow_query_log          = 1
slow_query_log_file     = /var/log/mysql/mariadb-slow.log
long_query_time         = 1
CNF
```

Apply and verify:

```bash
sudo mariadbd --help >/dev/null            # reads every config file; shows a bad value
sudo systemctl restart mariadb
sudo systemctl status mariadb --no-pager

sudo mariadb -e "SHOW VARIABLES LIKE 'innodb_buffer_pool_size';
                 SHOW VARIABLES LIKE 'max_connections';
                 SHOW VARIABLES LIKE 'character_set_server';
                 SHOW VARIABLES LIKE 'collation_server';
                 SHOW VARIABLES LIKE 'bind_address';
                 SHOW VARIABLES LIKE 'sql_mode';"
```

- `innodb_buffer_pool_size` accepts size suffixes (`1G`, `256M`) since MariaDB 10.2.
- Keep the default `sql_mode` (strict). The game relies on MariaDB rejecting
  truncated values: with a non-strict mode an overlong JSON or nickname is
  silently cut and fails to parse on every read. Do not change
  `NO_ZERO_DATE` / `NO_AUTO_VALUE_ON_ZERO` globally.
- Never enable `lower_case_table_names` on an existing database: MariaDB refuses
  to start if it differs from the value the data directory was created with, and
  the table names of the game are case-sensitive.

## 3. Databases and users for MRPG

### The two endpoints

The server requires exactly two database endpoints, each with an independent connection pool.
Every query is routed by its declared table kind:

- `mrpg_shared` — the remote authoritative database for content, accounts and data shared by
  game servers. The game server connects to MariaDB directly; reads and writes use the same
  endpoint.
- `mrpg_local` — this game server's local state (groups, guild decorations/history/invites,
  house decorations and links). It connects directly to the MariaDB local to this server.

For a development setup both endpoints may be on one MariaDB host, but they remain separate
schemas, endpoint configurations and pools. Production deployments should point the remote
endpoint at the shared database host and the local endpoint at `127.0.0.1`.

### Create the databases

On the central server only `mrpg_shared` is created (section 3 of the
[Web README](https://github.com/kurosio/Teeworlds-MRPG-0.6-Web#3-mariadb-for-the-game-database));
on a game server only `mrpg_local` — except in development, when both schemas
live on this host:

```sql
CREATE DATABASE IF NOT EXISTS mrpg_shared
  CHARACTER SET utf8mb4
  COLLATE utf8mb4_general_ci;

CREATE DATABASE IF NOT EXISTS mrpg_local
  CHARACTER SET utf8mb4
  COLLATE utf8mb4_general_ci;
```

- `utf8mb4_general_ci` is the collation of the dump's tables: keep the schema
  default equal to it and do not "fix" the collation of imported tables. A mix
  of server-wide collations shows up as `Illegal mix of collations`.

### Create the users

```sql
-- Run on the remote MariaDB; restrict the host to the game server's address.
CREATE USER IF NOT EXISTS 'mrpg_user'@'GAME_SERVER_IP' IDENTIFIED BY 'CHANGE_ME_SHARED_PASSWORD';
GRANT SELECT, INSERT, UPDATE, DELETE ON mrpg_shared.* TO 'mrpg_user'@'GAME_SERVER_IP';

-- Run on this game server's local MariaDB.
CREATE USER IF NOT EXISTS 'mrpg_local'@'127.0.0.1' IDENTIFIED BY 'CHANGE_ME_LOCAL_PASSWORD';
GRANT SELECT, INSERT, UPDATE, DELETE ON mrpg_local.* TO 'mrpg_local'@'127.0.0.1';
FLUSH PRIVILEGES;
```

- With `skip-name-resolve = 1` (§2) the game server arrives by IP: keep the
  `@'127.0.0.1'` grant — a `@'localhost'` grant does not apply to it.
- Do not use `root` for the game server; `mariadb-secure-installation` disables
  remote root login anyway.

### Import the dumps

The dumps are in the root of this repository. Import `mrpg_shared.sql` on the
central server (or on this host in development) and `mrpg_local.sql` on each
game server's own MariaDB — one local schema per server (`mrpg_local`,
`mrpg_local_eu`, `mrpg_local_us`, …):

```bash
mysql -u root -p mrpg_shared < mrpg_shared.sql
mysql -u root -p mrpg_local < mrpg_local.sql
```

### Updating an existing shared schema

For an existing installation, do not re-import the dump over live data. Back up the shared
schema, stop game servers that can write to it, then apply any new shared-table columns from the
release. Guild progression requires these columns on `mrpg_shared.tw_guilds`:

```sql
ALTER TABLE tw_guilds
  ADD COLUMN QuestExperienceLevel TINYINT UNSIGNED NOT NULL DEFAULT 0,
  ADD COLUMN QuestGoldLevel TINYINT UNSIGNED NOT NULL DEFAULT 0,
  ADD COLUMN MobDropChanceLevel TINYINT UNSIGNED NOT NULL DEFAULT 0,
  ADD COLUMN FarmGrowthLevel TINYINT UNSIGNED NOT NULL DEFAULT 0,
  ADD COLUMN GuildExperienceLevel TINYINT UNSIGNED NOT NULL DEFAULT 0;
```

Run this once per shared schema, before deploying a build that reads these columns. New
installations get them from `mrpg_shared.sql`. Guild progression level one costs 250,000 gold by
default; costs scale by level (250,000, 500,000, 750,000, then 1,000,000). Servers can change the
base with `sv_guild_progression_upgrade_price`.

## 4. Shared and local databases

### Tables

| Database | Tables |
|---|---|
| `mrpg_local` | `tw_groups`, `tw_guilds_decorations`, `tw_guilds_history`, `tw_guilds_invites`, `tw_houses_decorations`, `tw_links` |
| `mrpg_shared` | every other table |

The six local tables are a fixed list in the database layer (`LOCAL_TABLES` in
`src/engine/server/db/db_types.h`). A module names its endpoint once, at compile time, from the
table it writes:

```cpp
static constexpr Db::EKind KIND = Db::KindOfTable(TW_GUILDS_TABLE); // EKind::Local for the six, EKind::Remote otherwise
Db::Query(KIND, "UPDATE tw_guilds SET Bank = ? WHERE ID = ?", Db::Bind(Bank, ID));
```

A name from that list uses the local pool, every other name uses the remote pool, and routing
never parses the SQL text. Both endpoints and database names are required at startup; a missing
local endpoint is an error, not a fallback to remote.

Notes:

- One statement uses the tables of one database only. A statement that joins a table of each
  database is sent to the shared connection and MariaDB rejects it, because the local table is
  not there.
- The tables of `mrpg_local` have no foreign keys to the tables of `mrpg_shared`. Their rows
  are not removed automatically when the item, account or world they point to is deleted.
- Moving a table to the other database means editing that list and rebuilding the server.
- A query for a table that exists in neither database goes to the shared database, so the error
  names it.

### JSON columns

`tw_bots_info.JsonTeeInfo` holds one tee-info document. The column was `varchar(128)` with a
default that was not valid JSON (`color_feer`, no closing brace), so a row written without an
explicit value, or a value a little longer than the seeded ones, produced a document the parser
rejects. The dump declares `varchar(256)` and a valid default; an installation created earlier
needs the same two changes once, with every game server stopped:

```sql
ALTER TABLE tw_bots_info
    MODIFY `JsonTeeInfo` varchar(256) NOT NULL
    DEFAULT '{\"color_body\":-1,\"color_feet\":-1,\"custom_color\":0,\"skin\":\"default\"}';
-- rows written with the old default, and rows cut by the old width:
UPDATE tw_bots_info SET JsonTeeInfo = '{\"color_body\":-1,\"color_feet\":-1,\"custom_color\":0,\"skin\":\"default\"}'
    WHERE JSON_VALID(JsonTeeInfo) = 0;
```

A column that stores a json document is sized for the largest document the code writes, not for
the seeded ones: MariaDB truncates an overlong value in a non-strict `sql_mode`, and a truncated
document is a parse error every time it is read.

### Server settings

```
# remote: direct connection to the shared authoritative MariaDB
sv_sql_host "127.0.0.1"
sv_sql_port "3306"
sv_sql_login "mrpg_user"
sv_sql_password "CHANGE_ME_SHARED_PASSWORD"
sv_sql_database_shared "mrpg_shared"
sv_sql_pool_size 3
sv_sql_use_tls 0

# local: direct game-server → its own local MariaDB
sv_sql_local_host "127.0.0.1"
sv_sql_local_port "3306"
sv_sql_local_login "mrpg_local"
sv_sql_local_password "CHANGE_ME_LOCAL_PASSWORD"
sv_sql_local_database "mrpg_local"
sv_sql_local_pool_size 2
sv_sql_local_use_tls 0
```

`sv_sql_*` configures the remote connection, and `sv_sql_local_*` configures the local
connection. Each independent pool opens only its endpoint's connections: `sv_sql_pool_size` to
the remote database and `sv_sql_local_pool_size` to the local one. There are no
synchronous/ad-hoc database connections.

For development on one MariaDB host, use that host address for both endpoints but keep the
separate schema names and credentials. In production, configure `sv_sql_host` with the remote
MariaDB address and `sv_sql_local_host` as `127.0.0.1` (or the local MariaDB address). Both
database names and both complete endpoint configurations are mandatory; an empty
`sv_sql_local_database` is invalid. The remote and local logins may differ.

For split-database deployments, every game server needs a local database of its own; give each
of them another name, for example `sv_sql_local_database "mrpg_local_eu"`.

At startup the server opens and checks both databases. It does not start if:

- either required endpoint is incomplete or cannot be opened;
- a local table is missing in the local database (import `mrpg_local.sql`);
- a local table sits in the shared database (a half-finished split would be read from the wrong
  side).

### Moving an existing database to two databases

The current server routes exactly these six tables to the local database: `tw_groups`, `tw_guilds_decorations`, `tw_guilds_history`, `tw_guilds_invites`, `tw_houses_decorations`, and `tw_links`. This list is version-specific; older instructions that move `tw_guilds`, auction,
rank, or war tables describe an earlier schema and must not be followed for this version.
`tw_guilds` and the other unlisted tables stay in the shared database.

Migration is data-sensitive and legacy schemas differ. Follow the steps in this order:

1. Stop every game server that can write to the database.
2. Take a verified backup of the shared database.
3. Create the local schema from the current `mrpg_local.sql` file.
4. Migrate the data of the six listed tables only. Check each table's columns and row counts
   against the source.
5. Do not blindly use `CREATE TABLE … LIKE` against an old schema: the table definitions may no
   longer match the current dump.
6. If the old schema stores house ownership in `tw_houses.UserID` or `tw_guilds_houses.GuildID`
   rather than in `tw_links`, convert those rows to the current `tw_links` format as a
   separate, reviewed step.
7. Make sure that the local database contains all six tables and that none of those six tables
   remains in the shared database. The server checks both conditions at startup and refuses an
   ambiguous split.
8. Grant the local account access to the new local database.
9. Set `sv_sql_database_shared` to the remote shared database and `sv_sql_local_database` to the
   per-server local database.
10. Start the server and inspect its SQL startup log.
11. Keep the source tables and the backup until the new installation has been checked.
12. Keep all game servers stopped until the migration and the endpoint checks are complete.
