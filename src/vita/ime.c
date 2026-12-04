/* SceImeDialog wrapper, modelled on the vita2d / VitaShell usage.
 * Check field names against vita-headers (psp2/ime_dialog.h) of your SDK. */
#include "ime.h"
#include "gfx.h"

#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/kernel/processmgr.h>
#include <stdint.h>
#include <string.h>
#include <vita2d.h>

static void utf8_to_utf16(const char *s, uint16_t *d, size_t max)
{
    size_t o = 0;
    while (*s && o + 1 < max) {
        unsigned char c = (unsigned char)*s;
        uint32_t cp;
        if (c < 0x80) {
            cp = c;
            s += 1;
        } else if ((c >> 5) == 6 && s[1]) {
            cp = ((c & 0x1F) << 6) | (s[1] & 0x3F);
            s += 2;
        } else if ((c >> 4) == 14 && s[1] && s[2]) {
            cp = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
            s += 3;
        } else {
            s += 1; /* skip 4-byte / invalid sequences */
            continue;
        }
        d[o++] = (uint16_t)cp;
    }
    d[o] = 0;
}

static void utf16_to_utf8(const uint16_t *s, char *d, size_t max)
{
    size_t o = 0;
    while (*s && o + 4 < max) {
        uint16_t c = *s++;
        if (c < 0x80) {
            d[o++] = (char)c;
        } else if (c < 0x800) {
            d[o++] = (char)(0xC0 | (c >> 6));
            d[o++] = (char)(0x80 | (c & 0x3F));
        } else if (c >= 0xD800 && c < 0xE000) {
            continue; /* surrogates (emoji) dropped */
        } else {
            d[o++] = (char)(0xE0 | (c >> 12));
            d[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            d[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    d[o] = 0;
}

int ime_text(const char *title, const char *initial, char *out, size_t outn, int password)
{
    static uint16_t u_title[SCE_IME_DIALOG_MAX_TITLE_LENGTH];
    static uint16_t u_init[SCE_IME_DIALOG_MAX_TEXT_LENGTH];
    static uint16_t u_buf[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1];
    SceImeDialogParam p;
    SceImeDialogResult res;
    int ok = 0;

    utf8_to_utf16(title, u_title, SCE_IME_DIALOG_MAX_TITLE_LENGTH);
    utf8_to_utf16(initial ? initial : "", u_init, SCE_IME_DIALOG_MAX_TEXT_LENGTH);
    memset(u_buf, 0, sizeof u_buf);

    sceImeDialogParamInit(&p);
    p.supportedLanguages = 0x0001FFFF;
    p.languagesForced = SCE_TRUE;
    p.type = SCE_IME_TYPE_DEFAULT;
    p.option = 0;
    p.textBoxMode = password ? SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD
                             : SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    p.title = u_title;
    p.maxTextLength = SCE_IME_DIALOG_MAX_TEXT_LENGTH;
    p.initialText = u_init;
    p.inputTextBuffer = u_buf;

    if (sceImeDialogInit(&p) < 0)
        return 0;

    while (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        vita2d_start_drawing();
        vita2d_clear_screen();
        gfx_background(sceKernelGetProcessTimeWide() / 1000);
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
    }

    memset(&res, 0, sizeof res);
    sceImeDialogGetResult(&res);
    if (res.button == SCE_IME_DIALOG_BUTTON_ENTER) {
        utf16_to_utf8(u_buf, out, outn);
        ok = 1;
    }
    sceImeDialogTerm();
    return ok;
}
