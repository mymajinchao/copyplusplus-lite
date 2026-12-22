/* Text cleanup logic for Copy++ Lite.
   Portable: operates on wchar_t, no platform headers, so it can be
   unit-tested on Linux and compiled into the Windows exe unchanged.
   All characters handled are in the BMP. */
#ifndef CLEAN_H
#define CLEAN_H

#include <wchar.h>
#include <stdlib.h>
#include <string.h>

static int cl_is_space(wchar_t c) {
    return c == L' ' || c == L'\t' || c == 0x3000 /* full-width space */
        || c == 0x00A0 /* NBSP */ || c == 0x200B /* zero-width space */;
}
static int cl_is_cjk(wchar_t c) {
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF)
        || (c >= 0xF900 && c <= 0xFAFF);
}
static int cl_is_cjk_punct(wchar_t c) {
    return (c >= 0x3001 && c <= 0x303F) || (c >= 0xFF01 && c <= 0xFF65);
}
static int cl_is_alnum(wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z')
        || (c >= L'A' && c <= L'Z') || (c >= 0x00C0 && c <= 0x024F);
}
/* punctuation that should never have a space before it */
static int cl_no_space_before(wchar_t c) {
    if (cl_is_cjk_punct(c)) return 1;
    switch (c) {
        case L'.': case L',': case L';': case L':': case L'!': case L'?':
        case L')': case L']': case L'}': case L'%':
            return 1;
        default: return 0;
    }
}
/* opening punctuation that should never have a space after it */
static int cl_no_space_after(wchar_t c) {
    if (cl_is_cjk_punct(c)) return 1;
    switch (c) {
        case L'(': case L'[': case L'{':
            return 1;
        default: return 0;
    }
}

/* Clean one line in place-ish: collapse spaces, drop spaces around CJK
   characters and before punctuation. Writes into dst (capacity >= len+1),
   returns new length. Line must not contain '\n'. */
static size_t cl_clean_line(const wchar_t *src, size_t len, wchar_t *dst) {
    size_t i = 0, o = 0;
    while (i < len && cl_is_space(src[i])) i++;          /* trim left */
    size_t end = len;
    while (end > i && cl_is_space(src[end - 1])) end--;  /* trim right */
    int pending_space = 0;
    for (; i < end; i++) {
        wchar_t c = src[i];
        if (cl_is_space(c)) { pending_space = 1; continue; }
        if (pending_space && o > 0) {
            wchar_t prev = dst[o - 1];
            int keep = 1;
            if (cl_is_cjk(prev) || cl_is_cjk(c)) keep = 0;
            if (cl_no_space_before(c) || cl_no_space_after(prev)) keep = 0;
            if (keep) dst[o++] = L' ';
        }
        pending_space = 0;
        dst[o++] = c;
    }
    dst[o] = 0;
    return o;
}

/* Decide whether joining two wrapped lines needs a space between them. */
static int cl_join_needs_space(wchar_t prev, wchar_t next) {
    if (cl_is_alnum(prev) && cl_is_alnum(next)) return 1;
    if ((prev == L'.' || prev == L',' || prev == L';' || prev == L':'
         || prev == L'!' || prev == L'?') && cl_is_alnum(next)) return 1;
    return 0;
}

/* Clean a whole clipboard text. Returns malloc'd string (caller frees),
   or NULL on allocation failure. Paragraphs are joined with "\r\n"
   on Windows-style output; pass newline = L"\n" for tests if desired. */
static wchar_t *cl_clean_text(const wchar_t *src, const wchar_t *newline) {
    size_t len = wcslen(src);
    size_t nl_len = wcslen(newline);
    /* output can only shrink except paragraph newlines already existed */
    wchar_t *out = (wchar_t *)malloc((len + 2) * sizeof(wchar_t));
    wchar_t *line = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
    if (!out || !line) { free(out); free(line); return NULL; }
    size_t o = 0;
    int have_paragraph = 0;   /* already wrote some paragraph content */
    int para_open = 0;        /* currently inside a paragraph */
    size_t i = 0;
    while (i <= len) {
        size_t start = i;
        while (i < len && src[i] != L'\n') i++;
        size_t llen = i - start;
        if (llen > 0 && src[start + llen - 1] == L'\r') llen--;
        /* copy raw line to scratch, then clean into place */
        memcpy(line, src + start, llen * sizeof(wchar_t));
        size_t clen = cl_clean_line(line, llen, line);
        if (clen == 0) {
            para_open = 0;    /* blank line: paragraph break */
        } else {
            if (!para_open) {
                if (have_paragraph) {
                    memcpy(out + o, newline, nl_len * sizeof(wchar_t));
                    o += nl_len;
                }
                para_open = 1;
                have_paragraph = 1;
            } else {
                /* wrapped line inside a paragraph: merge */
                wchar_t prev = out[o - 1];
                wchar_t next = line[0];
                if (prev == L'-' && next >= L'a' && next <= L'z') {
                    o--;      /* hyphenated English word: drop the hyphen */
                } else if (cl_join_needs_space(prev, next)) {
                    out[o++] = L' ';
                }
            }
            memcpy(out + o, line, clen * sizeof(wchar_t));
            o += clen;
        }
        if (i >= len) break;
        i++; /* skip '\n' */
    }
    out[o] = 0;
    free(line);
    return out;
}

#endif /* CLEAN_H */
