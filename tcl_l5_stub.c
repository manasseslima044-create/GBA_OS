#include <stdint.h>

#ifdef GBA_OS_DRIVERS_TCL
#include "som.h"
#include "tela.h"
#endif

/* =========================================================================
   Ponto de integração com o hardware do TCL L5.

   Por padrão (sem DRIVERS_TCL) estas funções não tocam em nenhum registrador:
   os endereços de áudio e tela ainda não foram verificados no hardware real.
   Compile com `make DRIVERS_TCL=1` para ligar os drivers de áudio e tela.
   ========================================================================= */

// Inicialização do hardware TCL L5 (tela e som)
void tcl_l5_inicializar_hardware(void) {
#ifdef GBA_OS_DRIVERS_TCL
    som_init();
    inicializar_tela_tcl();
    limpar_tela_tcl();
#endif
}

// Envio do quadro (RGB888, 240x160) para a tela
void tcl_l5_enviar_buffer_tela(uint8_t* buffer) {
#ifdef GBA_OS_DRIVERS_TCL
    tela_enviar_buffer_rgb888(buffer);
#else
    (void)buffer;
#endif
}
