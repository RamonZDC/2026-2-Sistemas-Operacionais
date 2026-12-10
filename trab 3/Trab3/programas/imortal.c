#include "user_api.h"

void main(int arg)
{
    for (;;) {
        gasta_cpu(10);
        u_putc('I');
    }
}
