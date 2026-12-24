// Takes the place of PSYQo's printf, which is 2 KB larger on the memory card. The linker picks this one, also for PSYQo's own messages.
// Knows %s, %% and whole numbers with leading zeros like %02d; anything else is printed as a whole number too.
#include <string.h>

#include "psyqo/xprintf.h"

extern "C" int vxprintf(void (*out)(const char*, int, void*), void* to, const char* f, va_list ap) {
    int total = 0;
    while (*f) {
        char digits[12];                            // enough for -2147483648
        const char* s = f;
        int n = 0;
        if (*f != '%') {
            while (f[n] && f[n] != '%') n++;
            f += n;
        } else {
            int width = 0;
            while (*++f >= '0' && *f <= '9') width = width * 10 + *f - '0';
            if (*f == '%') s = f, n = 1;
            else if (*f == 's') {
                s = va_arg(ap, const char*);
                n = s ? strlen(s) : 0;
            } else {
                const int v = va_arg(ap, int);
                unsigned u = v < 0 ? -unsigned(v) : v;
                char* const end = digits + sizeof digits;
                char* p = end;
                do *--p = '0' + u % 10; while (u /= 10);
                while (end - p < width && p > digits + 1) *--p = '0';
                if (v < 0) *--p = '-';
                s = p, n = end - p;
            }
            if (*f) f++;
        }
        out(s, n, to);
        total += n;
    }
    return total;
}

extern "C" int vsnprintf(char* to, size_t size, const char* f, va_list ap) {
    struct Room { char* p; size_t left; } room = {to, size - 1};
    const int n = vxprintf([](const char* s, int n, void* r) {
        auto& room = *static_cast<Room*>(r);
        for (; n-- && room.left; room.left--) *room.p++ = *s++;
    }, &room, f, ap);
    *room.p = 0;
    return n;
}
