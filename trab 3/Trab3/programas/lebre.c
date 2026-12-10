#include "user_api.h"

void main(int arg)
{
    int i;
    for (i = 0; i < 12; i++) {
        gasta_cpu(2);
        u_putc('l');
    }
}
