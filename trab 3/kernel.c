/* kernel.c -- Trabalho 2, Parte III: escalonador preemptivo (round-robin e
   prioridade), bloqueio de processos, chamadas de sistema e metricas.

   Escrito no subconjunto de C do mcc: sem static/enum/typedef/switch,
   sem struct por valor, inicializadores globais constantes.
   Comentarios e strings so com ASCII, de proposito.

   Organizacao do arquivo:
     1. configuracao e constantes
     2. interface com o hardware (implementada em ponte.asm)
     3. estruturas e variaveis globais
     4. nucleo: fila, estados, escalonador
     5. chamadas de sistema
     6. tratadores de interrupcao (chamados pela ponte)
     7. relatorio de metricas
     8. processo ocioso */

#include "config.h"
#include "programas/user_api.h"

/* ------------------------------------------------------------------ */
/* 1. configuracao e constantes                                        */
/* ------------------------------------------------------------------ */

#ifndef PERIODO_RELOGIO
#define PERIODO_RELOGIO 10000
#endif
#ifndef QUANTUM
#define QUANTUM 3
#endif
#ifndef POLITICA
#define POLITICA 1
#endif
#ifndef DEBUG_BOOT
#define DEBUG_BOOT 1            /* 1 = marcadores [K0]..[K3] no boot (ponte.asm) */
#endif
#ifndef GANCHO_CONSOLE
#define GANCHO_CONSOLE 0        /* 1 = conta a int. 8 encadeando no vetor da BIOS */
#endif
#ifndef CON_VERIFICA
#define CON_VERIFICA 1          /* 0 = escreve sem olhar o bit de pronto (diagnostico) */
#endif
#ifndef CON_PRONTO
#define CON_PRONTO 1            /* bit "pronto para enviar" da porta 2 (tabela 17) */
#endif

#define MAX_PROC 5          /* entradas da tabela de processos            */
#define MAX_PID 24          /* total de processos criados (pid 1..24)     */
#define NENHUM -1

#define ST_LIVRE 0
#define ST_PRONTO 1
#define ST_BLOQ 2
#define ST_EXEC 3

#define B_NADA 0
#define B_LE 1
#define B_ESCR 2
#define B_ESPERA 3

#define POL_RR 1
#define POL_PRIO 2

#define PORTA_CON_DADOS 1
#define PORTA_CON_ESTADO 2
#define PORTA_REL_CONT_H 32
#define PORTA_REL_CONT_L 33
#define PORTA_REL_LIM_H 34
#define PORTA_REL_LIM_L 35
#define PORTA_INT 48

#define SR_SUPERVISOR (1 << 15)   /* bit S de sr; I=0 e D=0 */
#define SR_P (1 << 14)            /* bit P: paginacao */
#define SR_IO (1 << 13)           /* bit I de sr (so no diagnostico) */
#define ENTRADA(tipo, q) (((tipo) << 14) | (q))

#define N_DADOS 8                /* paginas de dados/pilha por processo */
#define JANELA 0xFE00            /* pagina de dados 127 do kernel       */

/* ------------------------------------------------------------------ */
/* 2. interface com o hardware (ponte.asm)                             */
/* ------------------------------------------------------------------ */

int  porta_in(int porta);
void porta_out(int porta, int valor);
int  hw_con_disponivel(void);
int  hw_con_le(void);
void hw_putc(int c);
void hw_halt(void);
void instala_vetores(int pt);
void ativa_paginacao(int pt);
int *int_para_ptr(int v);
void disco_le(int face, int trilha, int setor, int destino);
int  ptr_para_int(int *p);
int  fp_para_int(void (*f)(void));
void imp(char *s);
void impn(int v);
void nl(void);

void ocioso(void);

/* ------------------------------------------------------------------ */
/* 3. estruturas e variaveis globais                                   */
/* ------------------------------------------------------------------ */

/* Entrada da tabela de processos. O pid NAO e o indice: o indice e
   reaproveitado quando o processo morre, o pid e um numero de serie. */
struct Proc {
    int estado;       /* ST_xxx                                         */
    int pid;
    int motivo;       /* B_xxx, valido se bloqueado                     */
    int alvo;         /* pid esperado, se B_ESPERA                      */
    int dado;         /* caractere pendente, se B_ESCR                  */
    int prio;         /* prioridade em milesimos (menor = melhor)       */
    int seq;          /* ordem de bloqueio (FIFO entre bloqueados)      */
    int quadro[16];   /* contexto salvo: r0-r4,bp,sp,ip,sr,s1,s2,s3,cs,cl,ds,dl */
};

/* Metricas por pid (indice pid-1). Sobrevivem a morte do processo. */
struct Hist {
    int prog;
    int vivo;         /* 0 nunca criado, 1 vivo, 2 terminou             */
    int criado;
    int fim;
    int preempcoes;
    int n[4];         /* vezes que entrou em cada estado (1..3)         */
    int t[4];         /* ticks em cada estado (1..3)                    */
    int t_ini;        /* quando entrou no estado atual                  */
    int t_desb;       /* quando foi desbloqueado (-1 = nao pendente)    */
    int resp_soma;
    int resp_n;
};

struct Proc tab[MAX_PROC];
struct Hist hist[MAX_PID];
int pilha_ocioso[16];

// T3
int pt_kernel[256];          // Guarda onde está a memória que o kernel vê
int mapa[128];               // Guarda quais quadros estão ocupados / 0 = livre / 1 = ocupado
int quadros_livres;          // Guarda a quantidade de quadros livres
int tab_pag[1280];           // MAX_PROC * 256
int buf_disco[256];        /* destino do disco, abaixo de 64 KB */
/* por programa: face, trilha, setor inicial, paginas (preencher) */
int disco[48];               // N_PROGS * 4
//

int fila[MAX_PROC];        /* fila de prontos (indices da tabela)        */
int nfila;
int atual = NENHUM;        /* processo em execucao, ou NENHUM            */
int restante;              /* ticks que faltam do quantum do atual       */
int tempo;                 /* ticks de relogio desde o boot              */
int criados;               /* processos criados (ultimo pid)             */
int seq_bloq;
int ociosa;                /* 1 se o sistema esta ocioso                 */
int ocioso_ini;
int ocioso_total;
int preempcoes_tot;
int conta_int[16];
int *so_q;                 /* quadro da interrupcao em curso (fixo)      */

/* usadas por ponte.asm (rotulos _g_<nome> gerados pelo mcc) */
int contagem_console;      /* interrupcoes 8, contadas pelo gancho       */
int console_original;      /* ip original do vetor 8 (BIOS)              */
int usa_gancho_console = GANCHO_CONSOLE;
int debug_boot = DEBUG_BOOT;
int dbg_n;                 /* contador dos tracos de DEBUG               */
int dbg_w;
int dbg_i;
int con_verifica = CON_VERIFICA;

int politica = POLITICA;
int quantum = QUANTUM;
int periodo = PERIODO_RELOGIO;

/* ------------------------------------------------------------------ */
/* 4. nucleo                                                           */
/* ------------------------------------------------------------------ */

void copia_quadro(int *dst, int *src)
{
    int i;
    for (i = 0; i < 16; i++) {
        dst[i] = src[i];
    }
}

void fila_entra(int i)
{
    fila[nfila] = i;
    nfila++;
}

/* remove e devolve o elemento da posicao k da fila de processos*/
int fila_sai(int k)
{
    int i = fila[k];
    int j;
    for (j = k; j < nfila - 1; j++) {
        fila[j] = fila[j + 1];
    }
    nfila--;
    return i;
}

void remove_da_fila(int i) /* Usado quando mata o processo */
{
    int k;
    for (k = 0; k < nfila; k++) {
        if (fila[k] == i) {
            fila_sai(k);
            return;
        }
    }
}

/* Muda o estado de um processo e atualiza as metricas. */
void muda_estado(int i, int novo)
{
    struct Hist *s; // Struct Hist (provavelmente historico de estado morto)
    int ant = tab[i].estado; // estado anterior do processo
    s = &hist[tab[i].pid - 1]; // s agora referencia o processo com PID, que esta na pos pid-1, e que é retirado da tabela de processos
    if (ant != ST_LIVRE) { // se o estado anterior NÃO era estado livre
        s->t[ant] = s->t[ant] + (tempo - s->t_ini); // o tick do estado anterior é somado com a diferença entre o tempo atual e o tempo de quando iniciou
    }
    s->t_ini = tempo; // Se estava livre, o tempo dele é igual ao de agora
    s->n[novo] = s->n[novo] + 1; // Aumenta em 1 a quantidade de vezes que entrou no estado "novo"
    tab[i].estado = novo; // Muda a indicação do estado para "novo"
    if (novo == ST_PRONTO && ant == ST_BLOQ) {
        s->t_desb = tempo;                      // Momento em que saiu do estado de bloqueio
    }
    if (novo == ST_EXEC && s->t_desb >= 0) {    // Se está em execução e se já foi desbloqueado e não foi executado ainda
        s->resp_soma = s->resp_soma + (tempo - s->t_desb); // Cálculo do tempo de resposta, muito provavelmente
        s->resp_n = s->resp_n + 1;              // Quantas vezes foi executado (possivelmente)
        s->t_desb = -1;                         // Indica que não está esperando ser executado (nesse caso, está em execução)
    }
}

/* O processo i deixa a CPU (bloqueou ou acabou o quantum):
   prio = (prio + t_exec / t_quantum) / 2, em milesimos. */
void perde_cpu(int i)
{
    int texec = quantum - restante; // Tá vendo o tempo de execução (total - o que ainda tem dentro da CPU, possivelmente)
    if (texec < 0) texec = 0;       // Se negativar, ajusta pra 0
    if (texec > quantum) texec = quantum; // se executou mais que o máximo, ajusta pro máximo
    tab[i].prio = (tab[i].prio + (texec * 1000) / quantum) / 2; // Calcula a prioridade dele
}

void entra_ocioso(void)
{
    if (ociosa == 0) { // Se não estava em modo ocioso
        ociosa = 1;    // Agora tá
        ocioso_ini = tempo; // Marca quando entrou
    }
}

void sai_ocioso(void)
{
    if (ociosa != 0) { // Se estava em modo ocioso
        ociosa = 0;    // Agora não mais
        ocioso_total = ocioso_total + (tempo - ocioso_ini); // Adiciona, no tempo de ociosidade total, quanto tempo ficou ocioso
    }
}

/* Quadro do "processo ocioso": codigo supervisor que gira com
   interrupcoes habilitadas, para o relogio continuar a chegar. */
void monta_quadro_ocioso(int *q)
{
    int i;
    for (i = 0; i < 16; i++) {
        q[i] = 0;
    }
    q[6] = ptr_para_int(&pilha_ocioso[15]);
    q[7] = fp_para_int(ocioso);
    q[8] = SR_SUPERVISOR + SR_P; // T3M
    q[12] = ptr_para_int(pt_kernel);
}

/* gerenciador de quadros: 1 bit por quadro; 0-127 sao do kernel */
void quadros_inicia(void)
{
    int i;
    for (i = 0; i < 128; i++) mapa[i] = 0;
    for (i = 0; i < 8; i++) mapa[i] = 0xFFFF;
    quadros_livres = 2048 - 128;
}

int quadro_aloca(void)
{
    int i;
    int b;
    int mascara;
    for (i = 8; i < 128; i++) {
        for (b = 0; b < 16; b++) {
            mascara = 1 << b;
            if ((mapa[i] & mascara) == 0) {
                mapa[i] = mapa[i] | mascara;
                quadros_livres--;
                return i * 16 + b;
            }
        }
    }
    return -1;
}

void quadro_libera(int q)
{
    int i;
    int mascara;
    if (q < 128 || q >= 2048) return;
    i = q / 16;
    mascara = 1 << (q % 16);
    if ((mapa[i] & mascara) != 0) {
        mapa[i] = mapa[i] & (0xFFFF ^ mascara);
        quadros_livres++;
    }
}

int *tabela_do_slot(int slot)
{
    return &tab_pag[slot * 256];
}

void libera_espaco(int slot)
{
    int *tp = tabela_do_slot(slot);
    int i;
    for (i = 0; i < 256; i++) {
        if (tp[i] != 0) {
            quadro_libera(tp[i] & 0x1FFF);
            tp[i] = 0;
        }
    }
}

/* aponta a janela para o quadro q e devolve o endereco virtual dela */
int *mapeia_janela(int q)
{
    pt_kernel[255] = ENTRADA(2, q);
    return int_para_ptr(JANELA);
}

void restaura_janela(void)
{
    pt_kernel[255] = ENTRADA(2, 127);    /* identidade: pagina 127 */
}

void zera_quadro(int q)
{
    int *p = mapeia_janela(q);
    int i;
    for (i = 0; i < 256; i++) p[i] = 0;  /* 512 bytes */
    restaura_janela();
}

/* o disco recebe endereco fisico de 16 bits: le em buf_disco e copia */
void carrega_pagina(int prog, int pag, int q)
{
    int base = prog * 4;
    int *p;
    int i;
    disco_le(disco[base], disco[base + 1], disco[base + 2] + pag, ptr_para_int(buf_disco));
    p = mapeia_janela(q);
    for (i = 0; i < 256; i++) p[i] = buf_disco[i];
    restaura_janela();
}

/* 0 = ok; -1 = programa sem entrada no disco ou faltam quadros */
int cria_espaco(int slot, int prog)
{
    int *tp = tabela_do_slot(slot);
    int n_codigo = disco[prog * 4 + 3];
    int i;
    int q;
    if (n_codigo <= 0 || quadros_livres < n_codigo + N_DADOS) return -1;
    for (i = 0; i < 256; i++) tp[i] = 0;
    for (i = 0; i < n_codigo; i++) {
        q = quadro_aloca();
        tp[i] = ENTRADA(1, q);
        carrega_pagina(prog, i, q);
    }
    for (i = 0; i < N_DADOS; i++) {
        q = quadro_aloca();
        tp[128 + i] = ENTRADA(3, q);
        /* strings e globais ficam na imagem, no mesmo endereco virtual:
           as primeiras paginas de dados recebem uma copia dela */
        if (i < n_codigo) {
            carrega_pagina(prog, i, q);
        } else {
            zera_quadro(q);
        }
    }
    return 0;
}

/* Quadro inicial de um processo de usuario (S=0, I=0, P=1). */
void monta_quadro_proc(int slot, int arg)
{
    int *q = tab[slot].quadro;
    int i;
    for (i = 0; i < 16; i++) {
        q[i] = 0;
    }
    q[0] = arg;
    q[6] = N_DADOS * 512;
    q[7] = 0;
    q[12] = ptr_para_int(tabela_do_slot(slot));
#ifdef PROC_SUPERVISOR
    q[8] = SR_SUPERVISOR + SR_IO + SR_P;
#else
    q[8] = SR_P;
#endif
}

int acha_pid(int pid)
{
    int i;
    if (pid <= 0) return -1; // Se o pid não faz sentido (não existe como um processo válido)
    for (i = 0; i < MAX_PROC; i++) { // Vai passando pelos processos
        if (tab[i].estado != ST_LIVRE && tab[i].pid == pid) return i; // Até encontrar o pid de um processo (presente em tab) que não esteja livre e que corresponde ao pid inserido
    }
    return -1; // Se não, não existe
}

int acha_livre(void)
{
    int i;
    for (i = 0; i < MAX_PROC; i++) { // Vai passando pelos processos
        if (tab[i].estado == ST_LIVRE) return i; // Até encontrar um processo livre
    }
    return -1; // Se não, retorna
}

/* bloqueado ha mais tempo com esse motivo (e alvo, se alvo >= 0) */
int acha_bloq(int motivo, int alvo)
{
    int i;
    int melhor = -1;
    for (i = 0; i < MAX_PROC; i++) { // Vai passando pelos processos
        if (tab[i].estado == ST_BLOQ && tab[i].motivo == motivo) { // Se encontrar um processo bloqueado com o mesmo motivo inserido
            if (alvo < 0 || tab[i].alvo == alvo) { // Se tem ou não um alvo em especifico (incerto)
                if (melhor < 0) { // Se esse foi o melhor processo encontrado ate agora
                    melhor = i;
                } else if (tab[i].seq - tab[melhor].seq < 0) { // Se o processo encontrado vem antes que o melhor processo ate então
                    melhor = i;
                }
            }
        }
    }
    return melhor;
}

/* A console aceita um caractere agora? */
int con_pronta(void)
{
    if (con_verifica == 0) return 1;
    return (porta_in(PORTA_CON_ESTADO) & CON_PRONTO) != 0;
}

/* Desbloqueia j: valor vira o retorno da chamada de sistema que o
   bloqueou (r0 do quadro salvo); vai para o fim da fila de prontos. */
void acorda(int j, int valor)
{
    tab[j].quadro[0] = valor;
    tab[j].motivo = B_NADA;
    muda_estado(j, ST_PRONTO);
    fila_entra(j);
}

/* Escolhe a posicao na fila: RR = primeiro; prioridade = menor prio
   (empate: o que esta ha mais tempo na fila). */
int escolhe(void)
{
    int k;
    int melhor = 0;
    if (politica != POL_PRIO) return 0;
    for (k = 1; k < nfila; k++) {
        if (tab[fila[k]].prio < tab[fila[melhor]].prio) melhor = k; // Se a prioridade do processo k é menor que a prioridade do processo melhor, melhor vira k. Ambos estao na fila de processos prontos (vetor fila)
    }
    return melhor;
}

// [ESTUDAR]
/* Escalonador. Pre-condicao: atual == NENHUM (Não pode ter processo na CPU). Escolhe o proximo e
   escreve o seu contexto no quadro fixo da interrupcao (so_q); o rete
   da ponte o restaura. Devolve o r0 do processo escolhido: as chamadas
   de sistema devolvem isso, pois a BIOS grava o retorno no r0 do quadro. */
int escalona(void)
{
    int i;
    if (nfila == 0) { // Se não tem processo na fila
#ifdef DEBUG
        if (dbg_i == 0) {
            dbg_i = 1;
            imp("[ocioso: nenhum processo pronto]");
        }
#endif 
        entra_ocioso();// Fica ocioso
        monta_quadro_ocioso(so_q);
        return 0;
    }
    sai_ocioso(); // Processador sai do estado ocioso
    i = fila_sai(escolhe()); // Um processo sai da fila e o PID (não sei se é o PID nesse caso, mas é a posição dele na fila de processos) dele retorna
    atual = i;               // Define o processo que vai entrar
    restante = quantum;      // Define o tempo max
    muda_estado(i, ST_EXEC); // Muda o estado pra falar que ta executando
    copia_quadro(so_q, tab[i].quadro); // Puxa o quadro anterior pro quadro que ta sendo mexido
    return so_q[0];          // Retorna o primeiro registrador do quadro de interrupção
}

/* O processo atual vai bloquear: salva contexto, atualiza prioridade. */
void bloqueia_atual(int motivo)
{
    copia_quadro(tab[atual].quadro, so_q); // Salva o contexto
    perde_cpu(atual);                      // Tira da CPU
    tab[atual].motivo = motivo;            // Define o motivo
    seq_bloq++;                            // Aumenta a ordem de bloqueio
    tab[atual].seq = seq_bloq;             // Ajusta no atributo do processo
    muda_estado(atual, ST_BLOQ);           // Muda o estado pra bloqueado
    atual = NENHUM;                        // Define que não tem nenhum processo na CPU
}

/* Cria o processo do programa prog. Devolve o pid ou -1. */
int cria_processo(int prog, int arg)
{
    int i;
    struct Hist *s;
    if (prog < 0 || prog >= N_PROGS) return -1; // Programa não existe
    if (criados >= MAX_PID) return -1;          // Retorna.Se passou do pid máximo, não da pra criar
    i = acha_livre();                           // procura por um processo livre
    if (i < 0) return -1;                       // Retorna. Se não achou, não cria
    if (cria_espaco(i, prog) < 0) return -1;
    criados++;                                  // Se achou, define o pid (é sequencial)
    tab[i].pid = criados;                       // atribui o pid
    tab[i].estado = ST_LIVRE;                   // diz que o processo tá livre
    tab[i].motivo = B_NADA;                     // diz que não tá fazendo nada com I/O ou esperando(acho)
    tab[i].prio = 500;                          // tem a mais baixa prioridade (creio)
    s = &hist[criados - 1];                     // Vai atualizando as coisas do historico do processo (creio)
    s->prog = prog;
    s->vivo = 1;
    s->criado = tempo;
    s->t_ini = tempo;
    s->t_desb = -1;
    monta_quadro_proc(i, arg);                  // Monta o quadro dele
    muda_estado(i, ST_PRONTO);                  // Muda estado do processo pra pronto
    fila_entra(i);                              // Põe na fila de processos
    return criados;                             // retorna o pid
}

void monta_tabela_kernel(void)
{
    int i;
    for (i = 0; i < 128; i++) {
        pt_kernel[i] = ENTRADA(1, i);  /* pagina de codigo -> quadro i */
        pt_kernel[128+i] = ENTRADA(2, i);  /* pagina de dados -> quadro i */
    }
}

/* Fecha as metricas, libera a entrada e acorda quem esperava. */
void termina(int i)
{
    struct Hist *s;
    int pid = tab[i].pid;
    int j;
    s = &hist[pid - 1];
    s->t[tab[i].estado] = s->t[tab[i].estado] + (tempo - s->t_ini);
    s->fim = tempo;
    s->vivo = 2;
    tab[i].estado = ST_LIVRE;
    libera_espaco(i);
    for (;;) {
        j = acha_bloq(B_ESPERA, pid);
        if (j < 0) break;
        acorda(j, 0);
    }
}

void relatorio(void);

void fim_do_sistema(void)
{
    int i;
    struct Hist *s;
    for (i = 0; i < MAX_PROC; i++) {
        if (tab[i].estado != ST_LIVRE) {
            s = &hist[tab[i].pid - 1];
            s->t[tab[i].estado] = s->t[tab[i].estado] + (tempo - s->t_ini);
        }
    }
    sai_ocioso();
    conta_int[8] = contagem_console;
    relatorio();
    hw_halt();
}

/* Trata o que os dispositivos tem pendente: reativa leitores quando ha
   caractere e escritores quando a console aceita. Ordem FIFO. */
void trata_pendencias(void)
{
    int i;
    for (;;) {
        i = acha_bloq(B_LE, -1);
        if (i < 0) break;
        if (hw_con_disponivel() == 0) break;
        acorda(i, hw_con_le());
    }
    for (;;) {
        i = acha_bloq(B_ESCR, -1);
        if (i < 0) break;
        if (con_pronta() == 0) break;
        porta_out(PORTA_CON_DADOS, tab[i].dado & 255);
        acorda(i, 0);
    }
}

/* ------------------------------------------------------------------ */
/* 5. chamadas de sistema (r1 = a1, r2 = a2; retorno em r0)            */
/* ------------------------------------------------------------------ */

int sys_le(int a1, int a2)
{
    if (acha_bloq(B_LE, -1) < 0 && hw_con_disponivel() != 0) {
        return hw_con_le();
    }
    bloqueia_atual(B_LE);
    return escalona();
}

int sys_escreve(int c, int a2)
{
#ifdef DEBUG
    if (dbg_w < 3) {
        dbg_w++;
        imp("[estado console=");
        impn(porta_in(PORTA_CON_ESTADO));
        imp("]");
    }
#endif
    if (acha_bloq(B_ESCR, -1) < 0 && con_pronta() != 0) {
        porta_out(PORTA_CON_DADOS, c & 255);
        return 0;
    }
    tab[atual].dado = c;
#ifdef DEBUG
    imp("[escrita bloqueou]");
#endif
    bloqueia_atual(B_ESCR);
    return escalona();
}

int sys_cria(int prog, int arg)
{
    return cria_processo(prog, arg);
}

/* pid 0 = o proprio processo. -1 se o pid nao existe. */
int sys_mata(int pid, int a2)
{
    int i;
    int era_init;
    if (pid == 0) {
        i = atual;
    } else {
        i = acha_pid(pid);
    }
    if (i < 0) return -1;
    era_init = (tab[i].pid == 1);
    if (i == atual) {
        termina(i);
        atual = NENHUM;
        if (era_init) fim_do_sistema();
        return escalona();
    }
    if (tab[i].estado == ST_PRONTO) remove_da_fila(i);
    termina(i);
    if (era_init) fim_do_sistema();
    return 0;
}

/* -1 se o pid nao existe (ou e o proprio); senao bloqueia ate ele morrer */
int sys_espera(int pid, int a2)
{
    int i = acha_pid(pid);
    if (i < 0 || i == atual) return -1;
    tab[atual].alvo = pid;
    bloqueia_atual(B_ESPERA);
    return escalona();
}

int (*tabela_sys[5])(int, int) = { sys_le, sys_escreve, sys_cria, sys_mata,
    sys_espera };

/* ------------------------------------------------------------------ */
/* 6. tratadores de interrupcao (chamados por ponte.asm)               */
/* ------------------------------------------------------------------ */

/* Chamada de sistema: trap 7. num veio em r0, a1/a2 em r1/r2. */
int so_chamada(int *q, int num, int a1, int a2)
{
    so_q = q;
    conta_int[7] = conta_int[7] + 1;
#ifdef DEBUG
    if (dbg_n < 12) {
        dbg_n++;
        imp("<sys ");
        impn(num);
        imp(">");
    }
#endif
    if (num < 0 || num > 4) return -1;
    return tabela_sys[num](a1, a2);
}

/* Interrupcao do relogio (10): conta tempo, trata pendencias, aplica
   a preempcao por quantum e escolhe quem roda. */
void so_relogio(int *q)
{
    so_q = q;
    tempo++;
    conta_int[10] = conta_int[10] + 1;
#ifdef DEBUG
    if (tempo <= 3) {
        imp("[tick ");
        impn(tempo);
        imp("]");
    }
#endif
    trata_pendencias();
    if (atual != NENHUM) {
        restante--;
        if (restante <= 0) {
            if (nfila > 0) {
                /* preempcao: vai para o fim da fila */
                copia_quadro(tab[atual].quadro, q);
                perde_cpu(atual);
                muda_estado(atual, ST_PRONTO);
                hist[tab[atual].pid - 1].preempcoes =
                    hist[tab[atual].pid - 1].preempcoes + 1;
                preempcoes_tot++;
                fila_entra(atual);
                atual = NENHUM;
            } else {
                restante = quantum;   /* ninguem esperando: segue */
            }
        }
    }
    if (atual == NENHUM) {
        escalona();
    }
}

/* Excecoes 1-5: mata o processo culpado; no kernel, para tudo.
   Em falta de dados, ip e o da instrucao seguinte. */
void so_excecao(int *q, int num)
{
    so_q = q;
    conta_int[num] = conta_int[num] + 1;
    imp("[excecao ");
    impn(num);
    imp(" ip=");
    impn(q[7]);
    if ((q[8] & SR_SUPERVISOR) != 0) {
        imp(" no kernel]");
        nl();
        hw_halt();
    }
    imp(" pid=");
    impn(tab[atual].pid);
    imp("]");
    nl();
    sys_mata(0, 0);   /* chamada direta: trap aqui destruiria o quadro */
}

/* Chamado uma vez por _kernel_inicio; q = quadro fixo da interrupcao.
   Deixa em q o contexto do init; a ponte faz o primeiro rete. */
void so_inicia(int *q)
{
    int i;
    so_q = q;
    monta_tabela_kernel();
    instala_vetores(ptr_para_int(pt_kernel));  /* antes de ligar P */
    ativa_paginacao(ptr_para_int(pt_kernel));
    quadros_inicia();
    if (quantum < 1) quantum = 1;
    if (quantum > 30) quantum = 30;     /* texec*1000 precisa caber em 16 bits */
    for (i = 0; i < MAX_PROC; i++) {
        tab[i].estado = ST_LIVRE;
    }
    nfila = 0;
    atual = NENHUM;
    /* relogio: contador = 0, limite = periodo; habilita int. 8 e 10 */
    porta_out(PORTA_REL_CONT_H, 0);
    porta_out(PORTA_REL_CONT_L, 0);
    porta_out(PORTA_REL_LIM_H, periodo >> 8);
    porta_out(PORTA_REL_LIM_L, periodo & 255);
    porta_out(PORTA_INT, porta_in(PORTA_INT) | 5);
    disco[4 * P_TARTARUGA] = 0;      /* face */
    disco[4 * P_TARTARUGA + 1] = 0;  /* trilha */
    disco[4 * P_TARTARUGA + 2] = 0;  /* setor inicial */
    disco[4 * P_TARTARUGA + 3] = 2;  /* páginas */
    cria_processo(P_TARTARUGA, 0);
    escalona();
#ifdef DEBUG
    imp("[so_inicia ok: init pronto, ip=");
    impn(so_q[7]);
    imp("]");
    nl();
#endif
}

/* ------------------------------------------------------------------ */
/* 7. relatorio                                                        */
/* ------------------------------------------------------------------ */

void imp(char *s)
{
    while (*s != 0) {
        hw_putc(*s);
        s++;
    }
}

void impn(int v)
{
    if (v < 0) {
        hw_putc('-');
        v = 0 - v;
    }
    if (v >= 10) impn(v / 10);
    hw_putc('0' + v % 10);
}

void imp_dec1(int x10)
{
    impn(x10 / 10);
    hw_putc('.');
    hw_putc('0' + x10 % 10);
}

void nl(void)
{
    hw_putc(NL);
}

char *nome_prog(int p)
{
    if (p == P_INIT) return "init";
    if (p == P_TARTARUGA) return "tartaruga";
    if (p == P_LEBRE) return "lebre";
    if (p == P_CONTADOR) return "contador";
    if (p == P_FABRICA) return "fabrica";
    if (p == P_OPERARIO) return "operario";
    if (p == P_FORMIGA) return "formiga";
    if (p == P_IMORTAL) return "imortal";
    if (p == P_CARRASCO) return "carrasco";
    if (p == P_SUICIDA) return "suicida";
    if (p == P_ECO) return "eco";
    return "intruso";
}

void relatorio(void)
{
    int p;
    int k;
    struct Hist *s;
    nl();
    imp("=== METRICAS DO SO ===");
    nl();
    imp("politica: ");
    if (politica == POL_PRIO) {
        imp("prioridade");
    } else {
        imp("round-robin");
    }
    imp("  quantum: ");
    impn(quantum);
    imp(" ticks  tick: ");
    impn(periodo);
    imp(" instr");
    nl();
    imp("processos criados: ");
    impn(criados);
    nl();
    imp("tempo total (ticks): ");
    impn(tempo);
    imp("  ocioso: ");
    impn(ocioso_total);
    nl();
    imp("preempcoes: ");
    impn(preempcoes_tot);
    nl();
    imp("interrupcoes por tipo:");
    for (k = 0; k < 16; k++) {
        if (conta_int[k] != 0) {
            imp(" [");
            impn(k);
            imp("]=");
            impn(conta_int[k]);
        }
    }
    nl();
    imp("(tempos em ticks; P=pronto B=bloqueado E=executando)");
    nl();
    for (p = 0; p < criados; p++) {
        s = &hist[p];
        imp("pid ");
        impn(p + 1);
        imp(" ");
        imp(nome_prog(s->prog));
        if (s->vivo == 2) {
            imp(" retorno=");
            impn(s->fim - s->criado);
        } else {
            imp(" retorno=(vivo)");
        }
        imp(" preempcoes=");
        impn(s->preempcoes);
        imp(" resposta_media=");
        if (s->resp_n > 0) {
            imp_dec1((s->resp_soma * 10) / s->resp_n);
        } else {
            imp("-");
        }
        nl();
        imp("    entradas P/B/E: ");
        impn(s->n[ST_PRONTO]);
        imp("/");
        impn(s->n[ST_BLOQ]);
        imp("/");
        impn(s->n[ST_EXEC]);
        imp("   ticks P/B/E: ");
        impn(s->t[ST_PRONTO]);
        imp("/");
        impn(s->t[ST_BLOQ]);
        imp("/");
        impn(s->t[ST_EXEC]);
        nl();
    }
}

void ocioso(void)
{
    for (;;) { }
}