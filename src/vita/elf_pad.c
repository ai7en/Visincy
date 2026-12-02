/* Workaround for vita-elf-create: "Cannot allocate N bytes for SCE data at end
 * of segment 0; segment 1 overlaps". The SCE import/module data is appended
 * after the text segment, and when the text segment happens to end right
 * before a page boundary there is not enough room. Padding moves the end of
 * the segment past the boundary. If the same error returns after big code
 * changes, adjust VS_ELF_PAD (try +-1500). */
#ifndef VS_ELF_PAD
#define VS_ELF_PAD 3000
#endif
__attribute__((used, section(".rodata"))) const char vs_elf_pad[VS_ELF_PAD] = {1};
