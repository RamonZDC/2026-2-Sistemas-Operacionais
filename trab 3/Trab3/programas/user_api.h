#ifndef USER_API_H
#define USER_API_H

#define SO_LE 0
#define SO_ESCREVE 1
#define SO_CRIA_PROC 2
#define SO_MATA_PROC 3
#define SO_ESPERA_PROC 4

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

#define NL 10

int chamada_sistema(int num, int a1, int a2);
void u_putc(int c);
void u_puts(char *s);
void u_putn(int v);
int u_cria(int prog, int arg);
int u_espera(int pid);
int u_mata(int pid);
int u_le(void);
void gasta_cpu(int n);

#endif
