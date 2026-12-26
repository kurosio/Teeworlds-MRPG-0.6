-- Economy MVP: model document, gold-change ledger and daily wealth snapshot.
-- Run it against the shared/remote schema, for example:
--   mysql -u root -p mrpg_shared < sql/upgrade_economy_mvp.sql
--
-- The three tables back the read-only economy model (task 01 S1) and the later
-- recording/dashboard tasks. They live in the shared database because the ledger
-- is keyed by AccountID (shared accounts) and the model/daily tables are global
-- aggregates, so every server reads and writes the same rows.
--
-- The script is safe to run more than once: existing tables and indexes are
-- skipped, no existing column is changed or dropped, and existing rows keep
-- their values.

CREATE TABLE IF NOT EXISTS `tw_economy_model` (
    `ID`        INT UNSIGNED NOT NULL AUTO_INCREMENT,
    `Version`   INT          NOT NULL DEFAULT 1,
    `Name`      VARCHAR(64)  NOT NULL DEFAULT '',
    `Doc`       LONGTEXT     NOT NULL,
    `Note`      VARCHAR(255) NOT NULL DEFAULT '',
    `Active`    TINYINT      NOT NULL DEFAULT 0,
    `UpdatedAt` DATETIME     NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`ID`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- A server selects the single Active=1 row (newest UpdatedAt) as the model of
-- truth; the index keeps that lookup cheap.
CREATE INDEX IF NOT EXISTS `IX_EconomyModel_Active` ON `tw_economy_model` (`Active`);

CREATE TABLE IF NOT EXISTS `tw_economy_ledger` (
    `ID`              BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `CreatedAt`       DATETIME        NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `AccountID`       INT UNSIGNED    NOT NULL DEFAULT 0,
    `Level`           INT UNSIGNED    NOT NULL DEFAULT 0,
    -- Direction: 0 = sink (gold left the player), 1 = faucet (gold arrived).
    `Direction`       TINYINT         NOT NULL DEFAULT 0,
    `Source`          VARCHAR(32)     NOT NULL DEFAULT '',
    `CurrencyItemID`  INT             NOT NULL DEFAULT 0,
    `Amount`          BIGINT          NOT NULL DEFAULT 0,
    `Meta`            TEXT            NOT NULL,
    PRIMARY KEY (`ID`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Time-range scans (retention purge, aggregation windows) and per-account history.
CREATE INDEX IF NOT EXISTS `IX_EconomyLedger_CreatedAt` ON `tw_economy_ledger` (`CreatedAt`);
CREATE INDEX IF NOT EXISTS `IX_EconomyLedger_AccountID_CreatedAt` ON `tw_economy_ledger` (`AccountID`, `CreatedAt`);

CREATE TABLE IF NOT EXISTS `tw_economy_daily` (
    `ID`     INT UNSIGNED NOT NULL AUTO_INCREMENT,
    `Day`    DATE         NOT NULL,
    `Level`  INT UNSIGNED NOT NULL DEFAULT 0,
    `Metric` VARCHAR(32)  NOT NULL DEFAULT '',
    `Value`  DOUBLE       NOT NULL DEFAULT 0,
    PRIMARY KEY (`ID`),
    -- One row per (day, level, metric); the daily snapshot overwrites in place.
    UNIQUE KEY `UQ_EconomyDaily_Day_Level_Metric` (`Day`, `Level`, `Metric`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Dashboard tables group by day and level; a prefix index on the unique key.
CREATE INDEX IF NOT EXISTS `IX_EconomyDaily_Day_Level` ON `tw_economy_daily` (`Day`, `Level`);
