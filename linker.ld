/* =========================================================================
   GBA_OS - Linker script
   Os endereços abaixo são CONFIGURÁVEIS pelo Makefile (via --defsym):

       make ROM_BASE=0x... RAM_BASE=0x... RAM_SIZE=0x...

   ATENÇÃO: os padrões (0x08000000 / 0x03000000) são os endereços do GBA
   original e NÃO foram verificados no mapa de memória real do MT6739.
   Ajuste-os para o endereço de carga que o bootloader do TCL L5 realmente usa.
   ========================================================================= */

ENTRY(_start)

MEMORY
{
    rom (rx)  : ORIGIN = ROM_BASE, LENGTH = 32M
    ram (rwx) : ORIGIN = RAM_BASE, LENGTH = RAM_SIZE
}

/* Tamanho reservado para a pilha no topo do RAM (sobrescrevível) */
__stack_size__ = DEFINED(STACK_SIZE) ? STACK_SIZE : 0x10000;

SECTIONS
{
    .text : ALIGN(4)
    {
        KEEP(*(.vectors))          /* _start precisa ficar no primeiro byte */
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > rom

    .data : ALIGN(4)
    {
        __data_start__ = .;
        *(.data .data.*)
        . = ALIGN(4);
        __data_end__ = .;
    } > ram AT > rom
    __data_load__ = LOADADDR(.data);

    .bss (NOLOAD) : ALIGN(4)
    {
        __bss_start__ = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end__ = .;
    } > ram

    /* Buffer de 32 MB para a ROM do jogo. Fica fora do .bss de propósito:
       não é zerado no boot (seria lento e inútil, o loader preenche). */
    .rom_buffer (NOLOAD) : ALIGN(16)
    {
        *(.rom_buffer)
    } > ram

    . = ALIGN(8);
    __end__ = .;
    __stack_top__ = ORIGIN(ram) + LENGTH(ram);

    ASSERT(__end__ + __stack_size__ <= __stack_top__,
           "RAM insuficiente: aumente RAM_SIZE ou reduza STACK_SIZE")

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.init)
        *(.fini)
    }
}
