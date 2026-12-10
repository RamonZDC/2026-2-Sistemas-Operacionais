#include "user_api.h"

void main(int pid_alvo)
{
    gasta_cpu(40);
    u_putc('X');
    u_mata(pid_alvo);
}
