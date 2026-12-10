; Inicio de cada imagem de usuario. O kernel inicia em IP=0 e r0=arg.
        .org    0
        .text
_inicio_usuario:
        push    r0
        call    _f_main
        addq    sp, 2
        ldq     r0, 3                  ; SO_MATA_PROC
        ldq     r1, 0                  ; pid 0: processo atual
        ldq     r2, 0
        trap    7
_fim_usuario:
        jmp     _fim_usuario
