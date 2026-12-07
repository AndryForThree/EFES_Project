ENTRY(Init)

PHDRS {
    device PT_LOAD FLAGS(4);
    loader PT_LOAD FLAGS(7);
}

MEMORY {
    INFO (r) : ORIGIN = 0, LENGTH = 1K
    RAM (rwx) : ORIGIN = 0x20000004, LENGTH = 32K - 4
}

SECTIONS {
    /* CubeProgrammer reads this segment from the ELF */
    .Dev_Info : { KEEP(*(.Dev_Info)) } > INFO :device

    /* CubeProgrammer uploads the executable segment at 0x20000004 */
    .loader_init : { KEEP(*(.text.Init)) } > RAM :loader

    .text : {
        KEEP(*(.text.Read .text.Write .text.SectorErase))
        *(.text .text.* .rodata .rodata.*)
    } > RAM :loader

    .vectors ALIGN(256) : { *(.loader_vectors) } > RAM :loader
    .data : { *(.data .data.*) } > RAM :loader
    /* Include zeroed state in the loaded image so the SWD buffer starts after it */
    .loader_state : {
        BYTE(0)
        . = ALIGN(4);
        __loader_bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __loader_bss_end = .;
    } > RAM :loader

    /DISCARD/ : { *(.ARM.extab* .ARM.exidx*) }
}
