-- Shared database. One independent bag per account and companion item type.
CREATE TABLE IF NOT EXISTS `tw_eidolon_inventory` (
  `UserID` INT NOT NULL,
  `EidolonID` INT NOT NULL,
  `ItemID` INT NOT NULL,
  `Quantity` INT NOT NULL,
  PRIMARY KEY (`UserID`, `EidolonID`, `ItemID`),
  CONSTRAINT `fk_eidolon_inventory_account`
    FOREIGN KEY (`UserID`) REFERENCES `tw_accounts_data` (`ID`)
    ON DELETE CASCADE ON UPDATE CASCADE
) ENGINE=InnoDB;
