#ifndef VS_IME_H
#define VS_IME_H

#include <stddef.h>

/* Shows the system on-screen keyboard (SceImeDialog). Returns 1 if the
 * user confirmed (result in out, UTF-8), 0 if cancelled. */
int ime_text(const char *title, const char *initial, char *out, size_t outn, int password);

#endif
