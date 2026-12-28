/**
 ******************************************************************************
 * @file    syscalls.c
 * @brief   Stubs mínimos de newlib-nano (sin CubeMX).
 *          _sbrk verifica colisión heap/stack; el resto son stubs inertes.
 *          La salida de texto del firmware usa GW_Log() (no printf).
 ******************************************************************************
 */
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/stat.h>

extern uint8_t _end;              /* fin de .bss (linker script)      */
extern uint8_t _estack;           /* tope de RAM                      */
extern uint32_t _Min_Stack_Size;  /* reserva de stack (linker script) */

static uint8_t *s_heap_end = NULL;

void *_sbrk(ptrdiff_t incr)
{
    const uint8_t *max_heap = (uint8_t *)((uint32_t)&_estack - (uint32_t)&_Min_Stack_Size);
    if (s_heap_end == NULL) { s_heap_end = &_end; }
    if (s_heap_end + incr > max_heap) {
        errno = ENOMEM;
        return (void *)-1;
    }
    uint8_t *prev = s_heap_end;
    s_heap_end += incr;
    return prev;
}

int _close(int fd)                       { (void)fd; return -1; }
int _fstat(int fd, struct stat *st)      { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _isatty(int fd)                      { (void)fd; return 1; }
int _lseek(int fd, int ptr, int dir)     { (void)fd; (void)ptr; (void)dir; return 0; }
int _read(int fd, char *p, int len)      { (void)fd; (void)p; (void)len; return 0; }
int _write(int fd, char *p, int len)     { (void)fd; (void)p; return len; }
int _getpid(void)                        { return 1; }
int _kill(int pid, int sig)              { (void)pid; (void)sig; errno = EINVAL; return -1; }
void _exit(int status)                   { (void)status; for (;;) { } }
