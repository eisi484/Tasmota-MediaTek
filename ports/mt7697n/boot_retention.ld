/* Preserve the boot record (16 bytes) and the last Wi-Fi outage (64 bytes)
 * across whole-chip resets. The official SDK bootloader
 * lives below 0x20010000 and only uses 0x20040000 as the app handoff SP.
 * Reset_Handler loads __StackTop before its first stack access.
 */
SECTIONS {
  .outage_retained 0x2003ffb0 (NOLOAD) : {
    KEEP(*(.outage_retained))
  } > SYSRAM
  .boot_retained 0x2003fff0 (NOLOAD) : {
    KEEP(*(.boot_retained))
  } > SYSRAM
}
__StackTop = ADDR(.outage_retained);
__StackLimit = __StackTop - SIZEOF(.stack_dummy);
ASSERT(SIZEOF(.boot_retained) == 16, "Boot record must occupy exactly 16 bytes")
ASSERT(SIZEOF(.outage_retained) == 64, "Outage record must occupy exactly 64 bytes")
ASSERT(__StackLimit >= __bss_end__, "Retained boot record overlaps stack/BSS")
