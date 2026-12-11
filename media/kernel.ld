OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY {
    /* QEMU virt with 512 MiB RAM. The lowest 2 MiB are for OpenSBI. */
    RAM (rwx) : ORIGIN = 0x80200000, LENGTH = 510M
}

PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
    tls PT_TLS FLAGS(4);
}

SECTIONS {
    .text : {
        KEEP(*(.text.entry))
        *(.text .text.*)
    } > RAM :code
    .rodata : ALIGN(16) {
        *(.srodata .srodata.* .rodata .rodata.*)
    } > RAM :code
    .data : ALIGN(4096) {
        PROVIDE(__global_pointer$ = . + 0x800);
        *(.sdata .sdata.* .data .data.* .got .got.*)
    } > RAM :data
    .tdata : ALIGN(16) {
        __thread_base = .;
        *(.tdata .tdata.*)
    } > RAM :data :tls
    .tbss (NOLOAD) : ALIGN(16) {
        *(.tbss .tbss.*)
        __thread_end = .;
    } > RAM :data :tls
    .bss ALIGN(MAX(., __thread_end), 4096) (NOLOAD) : ALIGN(16) {
        __bss_start = .;
        *(.sbss .sbss.* .bss .bss.* COMMON)
        . = ALIGN(8);
        __bss_end = .;
    } > RAM :data
    .stack (NOLOAD) : ALIGN(16) {
        . += 2M;
        __stack_top = .;
    } > RAM :data
    __heap_start = ALIGN(., 16);
    __heap_end = ORIGIN(RAM) + LENGTH(RAM);
    /DISCARD/ : { *(.eh_frame .eh_frame_hdr .comment) }
}
ASSERT(_start == ORIGIN(RAM), "OpenSBI payload entry must be first in RAM")
