/*--------------------------------------------------------------------------------
	** Linker script for Wii homebrew with PRIVATE (per-process) data **

	This is devkitPPC's rvl.ld + libogc_common.ld (tuxedo libogc) with one addition:
	the sections .pydata (initialised) and .pybss (zero-initialised) are LINKED at
	0x10000000 (segment 1, translated through our own page table, see dlfcn/wii_mmu.c)
	but STORED in the .dol right behind .sdata.  The program must copy the image from
	__pydata_load into its private address space before the first access
	(wii_mmu_boot), exactly like a ROM image copies .data to RAM.

	  VMA (what the code uses)   0x10000000 ..
	  LMA (where the .dol has it) __pydata_load  (elf2dol uses the physical address)

	Input sections:   .pydata / .pydata.*      initialised private data
	                  .bss.priv / .bss.priv.*  zero-initialised private data
--------------------------------------------------------------------------------*/
OUTPUT_ARCH(powerpc:common)
ENTRY(__app_start)

PHDRS {
	stub PT_LOAD FLAGS(5);
	text PT_LOAD FLAGS(5);
	data PT_LOAD FLAGS(6);
	pydata PT_LOAD FLAGS(6);
	bss  PT_LOAD;
}

SECTIONS {
	. = 0x00003400;
	.stub : {
		KEEP(*(.stub))
	} :stub = 0
	. = 0x80003f00;
}

PROVIDE_HIDDEN( __Arena2Lo    = 0x90002000 );
PROVIDE_HIDDEN( __Arena2Hi    = 0x933e0000 );
PROVIDE_HIDDEN( __ipcbufferLo = 0x933e0000 );
PROVIDE_HIDDEN( __ipcbufferHi = 0x93400000 );

PROVIDE_HIDDEN( __isIPL = 0 );
PROVIDE_HIDDEN( __ppc_excpt_buf   = 0x800000d0 );
PROVIDE_HIDDEN( __ppc_excpt_table = 0x80003000 );

SECTIONS {
	.init : {
		*(.crt0 .crt0.*)
	} :text = 0

	.text : ALIGN_WITH_INPUT {
		KEEP( *(SORT_NONE(.init)) )
		*(.text.unlikely .text.*_unlikely .text.unlikely.*)
		*(.text.exit .text.exit.*)
		*(.text.startup .text.startup.*)
		*(.text.hot .text.hot.*)
		*(SORT(.text.sorted.*))
		*(.text .iplt .stub .text.* .gnu.linkonce.t.*)
		KEEP( *(SORT_NONE(.fini)) )
		. = ALIGN(32);
	} :text = 0

	.rodata : {
		KEEP( *(.rodata.__sys_versioninfo) )
		*(.rodata .rodata.* .gnu.linkonce.r.*)
		*(.rodata1)
		*(.fixup)
		*(.got1)
		*(.got2)
		*(.branch_lt)
		*(.got)
		*(.plt)
	} :data = 0

	.sdata2 : ALIGN_WITH_INPUT {
		*(.sdata2 .sdata2.* .gnu.linkonce.s2.*)
		*(.sbss2 .sbss2.* .gnu.linkonce.sb2.*)
	} :data = 0

	.eh_frame_hdr : ALIGN_WITH_INPUT {
		*(.eh_frame_hdr)
		*(.eh_frame_entry .eh_frame_entry.*)
	} :data = 0

	.eh_frame : ALIGN_WITH_INPUT {
		KEEP( *(.eh_frame) )
		*(.eh_frame.*)
	} :data = 0

	.gcc_except_table : ALIGN_WITH_INPUT {
		*(.gcc_except_table .gcc_except_table.*)
	} :data = 0

	.gnu_extab : ALIGN_WITH_INPUT {
		*(.gnu_extab*)
	} :data = 0

	.ctors : ALIGN_WITH_INPUT {
		KEEP( *ecrti.o(.ctors) )
		KEEP( *crtbegin.o(.ctors) )
		KEEP( *crtbegin?.o(.ctors) )
		KEEP( *(EXCLUDE_FILE(*ecrtn.o *crtend.o *crtend?.o) .ctors) )
		KEEP( *(SORT_BY_NAME(.ctors.*)) )
		KEEP( *(SORT_NONE(.ctors)) )
	} :data = 0

	.dtors : ALIGN_WITH_INPUT {
		KEEP( *ecrti.o(.dtors) )
		KEEP( *crtbegin.o(.dtors) )
		KEEP( *crtbegin?.o(.dtors) )
		KEEP( *(EXCLUDE_FILE(*ecrtn.o *crtend.o *crtend?.o) .dtors) )
		KEEP( *(SORT_BY_NAME(.dtors.*)) )
		KEEP( *(SORT_NONE(.dtors)) )
	} :data = 0

	.data : ALIGN_WITH_INPUT {
		*(.data .data.* .gnu.linkonce.d.*)
		*(.data1)
		SORT(CONSTRUCTORS)
	} :data = 0

	.sdata : ALIGN_WITH_INPUT {
		*(.sdata .sdata.* .gnu.linkonce.s.*)
		*(.lit8)
		*(.lit4)
		. = ALIGN(32);
	} :data = 0

	/* ---- private data: linked in segment 1, stored behind .sdata ---------------- */
	.pydata 0x10000000 : AT(ALIGN(ADDR(.sdata) + SIZEOF(.sdata), 32)) {
		__pydata_start = .;
		*(.pydata .pydata.*)
		. = ALIGN(32);
		__pydata_end = .;
	} :pydata = 0
	PROVIDE_HIDDEN( __pydata_load = LOADADDR(.pydata) );

	/* Not in any program header: nothing to load, the space hands out zero pages. */
	.pybss . (NOLOAD) : {
		__pybss_start = .;
		*(.bss.priv .bss.priv.*)
		. = ALIGN(32);
		__pybss_end = .;
	} :NONE

	/* the shared bss continues behind the stored image, not behind segment 1 */
	. = LOADADDR(.pydata) + SIZEOF(.pydata);

	/* AT(ADDR(..)): otherwise ld carries the VMA/LMA offset of .pydata over to the bss */
	.sbss . (NOLOAD) : AT(ADDR(.sbss)) {
		*(.dynsbss)
		*(.sbss .sbss.* .gnu.linkonce.sb.*)
		*(.scommon)
	} :bss
	PROVIDE_HIDDEN( __sbss_start = ADDR(.sbss)                 );
	PROVIDE_HIDDEN( __sbss_end   = ADDR(.sbss) + SIZEOF(.sbss) );

	.bss . (NOLOAD) : AT(ADDR(.bss)) {
		*(.dynbss)
		*(.bss .bss.* .gnu.linkonce.b.*)
		*(COMMON)
		. = ALIGN(32);
	} :bss
	PROVIDE_HIDDEN( __bss_start = ADDR(.bss)                );
	PROVIDE_HIDDEN( __bss_end   = ADDR(.bss) + SIZEOF(.bss) );

	. = .;
	PROVIDE_HIDDEN( __Arena1Lo = (. + 0x1f) &~ 0x1f );
	PROVIDE_HIDDEN( __Arena1Hi = 0x81800000         );

	.stab           0 : { *(.stab) }
	.stabstr        0 : { *(.stabstr) }
	.comment 0 (INFO) : { *(.comment); LINKER_VERSION; }
	.debug          0 : { *(.debug) }
	.line           0 : { *(.line) }
	.debug_aranges  0 : { *(.debug_aranges) }
	.debug_pubnames 0 : { *(.debug_pubnames) }
	.debug_info     0 : { *(.debug_info .gnu.linkonce.wi.*) }
	.debug_abbrev   0 : { *(.debug_abbrev) }
	.debug_line     0 : { *(.debug_line .debug_line.* .debug_line_end) }
	.debug_frame    0 : { *(.debug_frame) }
	.debug_str      0 : { *(.debug_str) }
	.debug_loc      0 : { *(.debug_loc) }
	.debug_macinfo  0 : { *(.debug_macinfo) }
	.debug_pubtypes 0 : { *(.debug_pubtypes) }
	.debug_ranges   0 : { *(.debug_ranges) }
	.debug_macro    0 : { *(.debug_macro) }
	.debug_addr     0 : { *(.debug_addr) }
	.debug_line_str 0 : { *(.debug_line_str) }
	.debug_loclists 0 : { *(.debug_loclists) }
	.debug_names    0 : { *(.debug_names) }
	.debug_rnglists 0 : { *(.debug_rnglists) }
	.debug_str_offsets 0 : { *(.debug_str_offsets) }
	.debug_sup      0 : { *(.debug_sup) }
	/DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }
}
