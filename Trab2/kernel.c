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
     8. processos de teste ("ludicos") */

#include "config.h"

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
#define TAM_PILHA 160       /* palavras de pilha por processo             */
#define TAM_PILHAS 800      /* = MAX_PROC * TAM_PILHA                     */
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

#define SO_LE 0
#define SO_ESCREVE 1
#define SO_CRIA_PROC 2
#define SO_MATA_PROC 3
#define SO_ESPERA_PROC 4

#define PORTA_CON_DADOS 1
#define PORTA_CON_ESTADO 2
#define PORTA_REL_CONT_H 32
#define PORTA_REL_CONT_L 33
#define PORTA_REL_LIM_H 34
#define PORTA_REL_LIM_L 35
#define PORTA_INT 48

#define SR_SUPERVISOR (1 << 15)   /* bit S de sr; I=0 e D=0 */
#define SR_IO (1 << 13)           /* bit I de sr (so no diagnostico) */
#define NL 10

/* numeros dos programas (indices em programas[]) */
#define P_INIT 0
#define P_TARTARUGA 1
#define P_LEBRE 2
#define P_CONTADOR 3
#define P_FABRICA 4
#define P_OPERARIO 5
#define P_FORMIGA 6
#define P_IMORTAL 7
#define P_CARRASCO 8
#define P_SUICIDA 9
#define P_ECO 10
#define P_INTRUSO 11
#define N_PROGS 12

/* ------------------------------------------------------------------ */
/* 2. interface com o hardware (ponte.asm)                             */
/* ------------------------------------------------------------------ */

int  porta_in(int porta);
void porta_out(int porta, int valor);
int  hw_con_disponivel(void);
int  hw_con_le(void);
void hw_putc(int c);
void hw_halt(void);
int  ptr_para_int(int *p);
int  fp_para_int(void (*f)(void));
int  chamada_sistema(int num, int a1, int a2);
void imp(char *s);
void impn(int v);
void nl(void);

#ifdef HOST_TESTE
void host_gasta(int n);
#endif

/* programas de teste (definidos no fim do arquivo) */
void p_init(void);
void p_tartaruga(void);
void p_lebre(void);
void p_contador(void);
void p_fabrica(void);
void p_operario(void);
void p_formiga(void);
void p_imortal(void);
void p_carrasco(void);
void p_suicida(void);
void p_eco(void);
void p_intruso(void);
void fim_processo(void);
void ocioso(void);

void (*programas[N_PROGS])(void) = { p_init, p_tartaruga, p_lebre, p_contador,
    p_fabrica, p_operario, p_formiga, p_imortal, p_carrasco, p_suicida,
    p_eco, p_intruso };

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
int pilhas[TAM_PILHAS]; // ****************************************************************************************************
int pilha_ocioso[16];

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
    q[8] = SR_SUPERVISOR;
}

/* Quadro inicial de um processo de usuario: S=0, I=0, D=0, limites de
   segmento 0 (= sem limite). A pilha comeca com o endereco de
   fim_processo, para onde a funcao do processo "retorna". */
void monta_quadro_proc(int slot, int prog)
{
    int *q = tab[slot].quadro;
    int *pil = &pilhas[slot * TAM_PILHA];
    int i;
    for (i = 0; i < 16; i++) {
        q[i] = 0;
    }
    pil[TAM_PILHA - 1] = fp_para_int(fim_processo);
    q[6] = ptr_para_int(&pil[TAM_PILHA - 1]);
    q[7] = fp_para_int(programas[prog]);
#ifdef PROC_SUPERVISOR
    q[8] = SR_SUPERVISOR + SR_IO;     /* diagnostico: S=1, I=1 */
#else
    q[8] = 0;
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
int cria_processo(int prog)
{
    int i;
    struct Hist *s;
    if (prog < 0 || prog >= N_PROGS) return -1; // Programa não existe
    if (criados >= MAX_PID) return -1;          // Retorna.Se passou do pid máximo, não da pra criar
    i = acha_livre();                           // procura por um processo livre
    if (i < 0) return -1;                       // Retorna. Se não achou, não cria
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
    monta_quadro_proc(i, prog);                 // Monta o quadro dele
    muda_estado(i, ST_PRONTO);                  // Muda estado do processo pra pronto
    fila_entra(i);                              // Põe na fila de processos
    return criados;                             // retorna o pid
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

int sys_cria(int prog, int a2)
{
    return cria_processo(prog);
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

/* Chamado uma vez por _kernel_inicio; q = quadro fixo da interrupcao.
   Deixa em q o contexto do init; a ponte faz o primeiro rete. */
void so_inicia(int *q)
{
    int i;
    so_q = q;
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
    cria_processo(P_INIT);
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

/* ------------------------------------------------------------------ */
/* 8. processos de teste                                               */
/*    Rodam em modo usuario (S=0, I=0): so falam com o SO via trap.   */
/* ------------------------------------------------------------------ */

int alvo_global;          /* memoria compartilhada entre processos de teste */

void ocioso(void)
{
    for (;;) { }
}

/* Para onde a funcao de um processo "retorna" */
void fim_processo(void)
{
    chamada_sistema(SO_MATA_PROC, 0, 0);
    for (;;) { }
}

void u_putc(int c)
{
    chamada_sistema(SO_ESCREVE, c, 0);
}

void u_puts(char *s)
{
    while (*s != 0) {
        u_putc(*s);
        s++;
    }
}

void u_putn(int v)
{
    if (v < 0) {
        u_putc('-');
        v = 0 - v;
    }
    if (v >= 10) u_putn(v / 10);
    u_putc('0' + v % 10);
}

int u_cria(int prog)
{
    return chamada_sistema(SO_CRIA_PROC, prog, 0);
}

int u_espera(int pid)
{
    return chamada_sistema(SO_ESPERA_PROC, pid, 0);
}

int u_mata(int pid)
{
    return chamada_sistema(SO_MATA_PROC, pid, 0);
}

int u_le(void)
{
    return chamada_sistema(SO_LE, 0, 0);
}

/* Gasta CPU: cada unidade ~ 1000 instrucoes do Mancha (laco de 50 voltas
   compilado pelo mcc; ajuste o 50 se medir diferente no simulador). */
void gasta_cpu(int n)
{
#ifdef HOST_TESTE
    host_gasta(n);
#else
    int i;
    int j;
    for (i = 0; i < n; i++) {
        for (j = 0; j < 50; j++) { }
    }
#endif
}

/* CPU-bound: poucas voltas, cada uma longa */
void p_tartaruga(void)
{
    int volta;
    for (volta = 0; volta < 4; volta++) {
        gasta_cpu(60);
        u_putc('T');
    }
}

/* I/O-bound: muitas escritas, pouca CPU entre elas */
void p_lebre(void)
{
    int i;
    for (i = 0; i < 12; i++) {
        gasta_cpu(2);
        u_putc('l');
    }
}

void p_contador(void)
{
    int i;
    for (i = 0; i < 10; i++) {
        gasta_cpu(10);
        u_putn(i);
    }
}

void p_operario(void)
{
    gasta_cpu(20);
    u_putc('o');
}

/* cria dois operarios e espera os dois (processo criando processo) */
void p_fabrica(void)
{
    int a;
    int b;
    u_putc('F');
    a = u_cria(P_OPERARIO);
    b = u_cria(P_OPERARIO);
    u_espera(a);
    u_espera(b);
    u_putc('f');
}

void p_formiga(void)
{
    gasta_cpu(3);
    u_putc('.');
}

void p_imortal(void)
{
    for (;;) {
        gasta_cpu(10);
        u_putc('I');
    }
}

void p_carrasco(void)
{
    gasta_cpu(40);
    u_putc('X');
    u_mata(alvo_global);
}

/* mata a si mesmo com pid 0; o '?' nunca deve aparecer */
void p_suicida(void)
{
    gasta_cpu(5);
    u_putc('S');
    u_mata(0);
    u_putc('?');
}

/* le caracteres do teclado ate o fim da linha e ecoa em maiusculas */
void p_eco(void)
{
    int c;
    for (;;) {
        c = u_le();
        if (c == NL) break;
        if (c >= 97 && c <= 122) c = c - 32;
        u_putc(c);
    }
    u_putc(NL);
}

/* Tenta usar a porta da console direto: instrucao privilegiada em
   modo usuario -> interrupcao 2 -> a BIOS mostra a excecao e para. */
void p_intruso(void)
{
    porta_out(PORTA_CON_DADOS, 'X');
}

void p_init(void)
{
    int t;
    int l;
    int c;
    int f;
    int k;
    int w;
    int p;
    int im;
    int ca;
    int su;
    int fs[8];

    /* cena 1: CPU-bound x I/O-bound */
    u_puts("[init] corrida: ");
    t = u_cria(P_TARTARUGA);
    l = u_cria(P_LEBRE);
    c = u_cria(P_CONTADOR);
    u_espera(t);
    u_espera(l);
    u_espera(c);
    u_putc(NL);

    /* cena 2: erros das chamadas (o init e o pid 1) */
    u_puts("[init] erros (esperado -1 -1 -1): ");
    u_putn(u_espera(1));
    u_putc(' ');
    u_putn(u_espera(999));
    u_putc(' ');
    u_putn(u_mata(999));
    u_putc(NL);

    /* cena 3: processo que cria processos */
    u_puts("[init] fabrica: ");
    f = u_cria(P_FABRICA);
    u_espera(f);
    u_putc(NL);

    /* cena 4: mais processos que entradas na tabela (reuso de entradas) */
    u_puts("[init] formigas: ");
    w = 0;
    for (k = 0; k < 8; k++) {
        p = u_cria(P_FORMIGA);
        while (p < 0) {
            u_espera(fs[w]);
            w++;
            p = u_cria(P_FORMIGA);
        }
        fs[k] = p;
    }
    while (w < 8) {
        u_espera(fs[w]);
        w++;
    }
    u_putc(NL);

    /* cena 5: matar outro processo, e o processo que se mata */
    u_puts("[init] carrasco: ");
    im = u_cria(P_IMORTAL);
    alvo_global = im;
    ca = u_cria(P_CARRASCO);
    su = u_cria(P_SUICIDA);
    u_espera(im);
    u_espera(ca);
    u_espera(su);
    u_putc(NL);

#ifdef COM_TECLADO
    /* cena 6: entrada bloqueante (digite E<texto> no simulador) */
    u_puts("[init] digite uma linha: ");
    k = u_cria(P_ECO);
    u_espera(k);
#endif

#ifdef TESTE_PROTECAO
    /* cena 7: o intruso derruba o sistema (excecao 2 na BIOS) */
    k = u_cria(P_INTRUSO);
    u_espera(k);
#endif

    u_puts("[init] fim");
    u_putc(NL);
}
