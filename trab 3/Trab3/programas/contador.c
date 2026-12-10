#include "user_api.h"

void main(int arg)
{
    int i;
    for (i = 0; i < 10; i++) {
        gasta_cpu(10);
        u_putn(i);
    }
}
