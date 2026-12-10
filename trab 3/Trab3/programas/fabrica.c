#include "user_api.h"

void main(int arg)
{
    int a;
    int b;
    u_putc('F');
    a = u_cria(P_OPERARIO, 0);
    b = u_cria(P_OPERARIO, 0);
    u_espera(a);
    u_espera(b);
    u_putc('f');
}
