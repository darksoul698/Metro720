// The launcher (stub.c), built first and carried in the dashboard as its bytes, from stub_xex up to stub_xex_end.
// CMakeLists.txt gives STUB_XEX_PATH and builds this again when the launcher changes.

__asm__(
	"	.section .rodata\n"
	"	.balign 8\n"
	"	.globl stub_xex\n"
	"stub_xex:\n"
	"	.incbin \"" STUB_XEX_PATH "\"\n"
	"	.globl stub_xex_end\n"
	"stub_xex_end:\n"
	"	.previous\n");
