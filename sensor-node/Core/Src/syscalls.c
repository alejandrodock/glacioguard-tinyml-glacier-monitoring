/**
 ******************************************************************************
 * @file    syscalls.c
 * @brief   Stubs mínimos de newlib-nano (sin sistema de ficheros ni consola).
 *          El nodo no usa printf/malloc; estos stubs solo satisfacen el enlace.
 ******************************************************************************
 */
#include <errno.h>
#include <sys/stat.h>
#include <stdint.h>

extern uint8_t _end;            /* fin de .bss (linker script)      */
extern uint8_t _estack;         /* tope de RAM                      */
extern uint32_t _Min_Stack_Size;

int _close(int fd)                        { (void)fd; return -1; }
int _lseek(int fd, int ptr, int dir)      { (void)fd; (void)ptr; (void)dir; return 0; }
int _read(int fd, char *p, int n)         { (void)fd; (void)p; (void)n; return 0; }
int _write(int fd, char *p, int n)        { (void)fd; (void)p; return n; }
int _fstat(int fd, struct stat *st)       { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _isatty(int fd)                       { (void)fd; return 1; }
int _getpid(void)                         { return 1; }
int _kill(int pid, int sig)               { (void)pid; (void)sig; errno = EINVAL; return -1; }
void _exit(int status)                    { (void)status; for (;;) { } }

void *_sbrk(ptrdiff_t incr)
{
    static uint8_t *heap_end = NULL;
    const uint8_t  *limit    = &_estack - (uint32_t)&_Min_Stack_Size;
    uint8_t        *prev;

    if (heap_end == NULL) {
        heap_end = &_end;
    }
    if ((heap_end + incr) > limit) {
        errno = ENOMEM;
        return (void *)-1;
    }
    prev      = heap_end;
    heap_end += incr;
    return prev;
}
