/* Minimal portable printf over setu_console_putc (no libc on bare metal). */
#include <stdarg.h>
#include <stdint.h>
#include "pariksha.h"

static void put_str(const char *s)
{
    if (!s)
        s = "(null)";
    while (*s)
        setu_console_putc(*s++);
}

static void put_unsigned(uint64_t v, unsigned base, int width, char pad)
{
    char buf[24];
    int n = 0;
    do {
        unsigned digit = (unsigned)(v % base);
        buf[n++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
        v /= base;
    } while (v);
    while (n < width && n < (int)sizeof(buf))
        buf[n++] = pad;
    while (n)
        setu_console_putc(buf[--n]);
}

void pk_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            setu_console_putc(*fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0, longs = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l') {
            longs++;
            fmt++;
        }
        switch (*fmt) {
        case 's':
            put_str(va_arg(ap, const char *));
            break;
        case 'c':
            setu_console_putc((char)va_arg(ap, int));
            break;
        case 'd': {
            int64_t v = longs >= 2 ? va_arg(ap, long long)
                      : longs == 1 ? va_arg(ap, long) : va_arg(ap, int);
            if (v < 0) {
                setu_console_putc('-');
                v = -v;
            }
            put_unsigned((uint64_t)v, 10, width, pad);
            break;
        }
        case 'u':
        case 'x': {
            uint64_t v = longs >= 2 ? va_arg(ap, unsigned long long)
                       : longs == 1 ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            put_unsigned(v, *fmt == 'x' ? 16 : 10, width, pad);
            break;
        }
        case 'p':
            put_str("0x");
            put_unsigned((uint64_t)(uintptr_t)va_arg(ap, void *), 16, 0, ' ');
            break;
        case '%':
            setu_console_putc('%');
            break;
        default:   /* unknown conversion: print it verbatim so it's visible */
            setu_console_putc('%');
            setu_console_putc(*fmt);
            break;
        case '\0':
            fmt--;
            break;
        }
    }
    va_end(ap);
}
