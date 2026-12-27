/* The N64 layout of the bank loader's five variables (port/include/port/banklayout.h): one block,
   with gBankListsReady at 0, gLoadedBanks at 4, gFreeBanks at 8, gDmaBanks at 0xC and gReleaseBanks at 0x10.
   The link passes it with -T, and INSERT adds it to the default script, which it does not replace. */
SECTIONS
{
  .port_banks : {
    KEEP(*(port_bank0))
    KEEP(*(port_bank1))
    KEEP(*(port_bank2))
    KEEP(*(port_bank3))
    KEEP(*(port_bank4))
  }
}
INSERT AFTER .data;
