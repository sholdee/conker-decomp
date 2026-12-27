/* The US EEPROM buffers begin at 0x800BE2F0 and 0x800BE358. */
SECTIONS
{
  .port_mode_settings (NOLOAD) : { KEEP(*(port_mode_settings)) }
  .port_eeprom_buffer (NOLOAD) : { KEEP(*(port_eeprom_buffer)) }
  ASSERT(ADDR(.port_eeprom_buffer) == ADDR(.port_mode_settings) + 0x68,
         "the retail mode-settings transfer must overlap the first EEPROM buffer block")
}
INSERT AFTER .bss;
