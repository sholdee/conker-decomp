/* Retail save_readModeSettings and save_writeModeSettings transfer 0x70 bytes starting at the
 * 0x68-byte settings record. The final EEPROM block occupies the first eight bytes of gEepromBuffer.
 * savelayout.ld places both sections consecutively, with halfword alignment for each checksum. */
static u8 gModeSettingsRecord[0x68] __attribute__((used, section("port_mode_settings"), aligned(2)));
static u8 gEepromBuffer[0x80] __attribute__((used, section("port_eeprom_buffer"), aligned(2)));
