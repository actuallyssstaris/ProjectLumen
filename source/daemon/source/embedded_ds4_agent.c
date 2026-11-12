/* The DualShock 4 agent the daemon injects into PS5 games:
   extern const uint8_t ds4_agent_elf_start[]; extern const int ds4_agent_elf_size; */
#ifndef ONIONHEN_DS4_AGENT_ELF
#define ONIONHEN_DS4_AGENT_ELF "../../bin/ds4_agent.elf"
#endif

__asm__(
	".pushsection .rodata\n"
	".global ds4_agent_elf_start\n"
	".type   ds4_agent_elf_start, @object\n"
	".align  16\n"
	"ds4_agent_elf_start:\n"
		".incbin \"" ONIONHEN_DS4_AGENT_ELF "\"\n"
	"ds4_agent_elf_end:\n"
	".global ds4_agent_elf_size\n"
	".type   ds4_agent_elf_size, @object\n"
	".align  4\n"
	"ds4_agent_elf_size:\n"
		".int    ds4_agent_elf_end - ds4_agent_elf_start\n"
	".popsection\n"
);
