/* Substitutos dos drivers de hardware (controles e som) para os testes no PC */
#include <stdint.h>
#include "controles.h"
#include "som.h"

/* Os testes mexem nestas variáveis para simular botões e inspecionar o áudio */
uint32_t host_botoes = 0;
int host_som_amostras = 0;
int16_t host_som_ultima_esq = 0;
int16_t host_som_ultima_dir = 0;

void controles_init(void) {}
void controles_atualizar(void) {}
uint8_t botao_pressionado(Botao_t botao) { return (host_botoes & (uint32_t)botao) ? 1 : 0; }
uint8_t botao_pressionado_clique(Botao_t botao) { (void)botao; return 0; }

void som_init(void) {}
void som_adicionar_amostra(uint8_t esq, uint8_t dir) { (void)esq; (void)dir; }
void som_atualizar(void) {}
void som_escrever_amostra_estereo(int16_t esquerda, int16_t direita) {
    host_som_amostras++;
    host_som_ultima_esq = esquerda;
    host_som_ultima_dir = direita;
}
