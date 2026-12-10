#include "user_api.h"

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

int u_cria(int prog, int arg)
{
    return chamada_sistema(SO_CRIA_PROC, prog, arg);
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

void gasta_cpu(int n)
{
    int i;
    int j;
    for (i = 0; i < n; i++) {
        for (j = 0; j < 50; j++) { }
    }
}
