#include "user_api.h"

void main(int arg)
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

    u_puts("[init] corrida: ");
    t = u_cria(P_TARTARUGA, 0);
    l = u_cria(P_LEBRE, 0);
    c = u_cria(P_CONTADOR, 0);
    u_espera(t);
    u_espera(l);
    u_espera(c);
    u_putc(NL);

    u_puts("[init] erros (esperado -1 -1 -1): ");
    u_putn(u_espera(1));
    u_putc(' ');
    u_putn(u_espera(999));
    u_putc(' ');
    u_putn(u_mata(999));
    u_putc(NL);

    u_puts("[init] fabrica: ");
    f = u_cria(P_FABRICA, 0);
    u_espera(f);
    u_putc(NL);

    u_puts("[init] formigas: ");
    w = 0;
    for (k = 0; k < 8; k++) {
        p = u_cria(P_FORMIGA, 0);
        while (p < 0) {
            u_espera(fs[w]);
            w++;
            p = u_cria(P_FORMIGA, 0);
        }
        fs[k] = p;
    }
    while (w < 8) {
        u_espera(fs[w]);
        w++;
    }
    u_putc(NL);

    u_puts("[init] carrasco: ");
    im = u_cria(P_IMORTAL, 0);
    ca = u_cria(P_CARRASCO, im);
    su = u_cria(P_SUICIDA, 0);
    u_espera(im);
    u_espera(ca);
    u_espera(su);
    u_putc(NL);

#ifdef COM_TECLADO
    u_puts("[init] digite uma linha: ");
    k = u_cria(P_ECO, 0);
    u_espera(k);
#endif

#ifdef TESTE_PROTECAO
    k = u_cria(P_INTRUSO, 0);
    u_espera(k);
#endif

    u_puts("[init] fim");
    u_putc(NL);
}
