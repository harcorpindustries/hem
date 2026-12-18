/* The command line as UTF-8 (src/platform/cmdline_utf8.h): UTF-16 to UTF-8 and back, strict
 * on unpaired surrogates and bytes that are not UTF-8, the path a second launch sends to the
 * running HEM over WM_COPYDATA, and on Windows the split of a command line (CommandLineToArgvW)
 * with non-ASCII paths, checked against the system's own conversion. Equivalence partitioning
 * (ASCII, two-, three- and four-byte characters, unpaired surrogates) and boundary values (the
 * buffer exactly full, one byte short, the longest message). */
#include "hem_test.h"
#include "platform/cmdline_utf8.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <shellapi.h>
#endif

/* "Pr<u-umlaut>fung <two CJK> <test tube emoji>.hem": ASCII, U+00FC (2 bytes), U+8A66 U+9A13 (3
 * bytes), U+1F9EA (4 bytes, a surrogate pair in UTF-16) */
static const uint16_t k_w[] = {'P',    'r', 0x00FC, 'f',    'u', 'n', 'g', ' ', 0x8A66,
                               0x9A13, ' ', 0xD83E, 0xDDEA, '.', 'h', 'e', 'm', 0};
static const char k_u8[] = "Pr\xc3\xbc"
                           "fung \xe8\xa9\xa6\xe9\xa8\x93 \xf0\x9f\xa7\xaa.hem";

static void test_to_utf8(void) {
    char out[64];
    const long n = hem_utf16_to_utf8(k_w, (size_t)-1, out, sizeof out);
    CHECK(n == (long)strlen(k_u8));
    CHECK(strcmp(out, k_u8) == 0);
    CHECK(hem_utf16_utf8_len(k_w, (size_t)-1) == (long)strlen(k_u8));
    /* a count of units instead of the terminating 0 */
    CHECK(hem_utf16_to_utf8(k_w, 2, out, sizeof out) == 2 && strcmp(out, "Pr") == 0);
    /* exactly full (the NUL fits), and one byte short (refused, never cut) */
    const size_t len = strlen(k_u8);
    CHECK(hem_utf16_to_utf8(k_w, (size_t)-1, out, len + 1) == (long)len);
    CHECK(hem_utf16_to_utf8(k_w, (size_t)-1, out, len) == -1 && out[0] == '\0');
    /* the edges of each length: U+007F, U+0080, U+07FF, U+0800, U+FFFF, U+10000, U+10FFFF */
    static const uint16_t edges[] = {0x7F,   0x80,   0x7FF,  0x800,  0xFFFF,
                                     0xD800, 0xDC00, 0xDBFF, 0xDFFF, 0};
    CHECK(hem_utf16_to_utf8(edges, (size_t)-1, out, sizeof out) == 1 + 2 + 2 + 3 + 3 + 4 + 4);
    CHECK(memcmp(out,
                 "\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80\xef\xbf\xbf\xf0\x90\x80\x80\xf4\x8f\xbf\xbf",
                 20) == 0);
    /* empty */
    static const uint16_t empty[] = {0};
    CHECK(hem_utf16_to_utf8(empty, (size_t)-1, out, sizeof out) == 0 && out[0] == '\0');
}

/* an unpaired surrogate has no UTF-8 form: refused, never replaced (a replaced name would
 * name another file) */
static void test_unpaired(void) {
    static const uint16_t lone_high[] = {'a', 0xD83E, 'b', 0};
    static const uint16_t lone_low[] = {'a', 0xDDEA, 0};
    static const uint16_t high_at_end[] = {'a', 0xD83E, 0};
    static const uint16_t two_high[] = {0xD83E, 0xD83E, 0xDDEA, 0};
    const uint16_t *bad[] = {lone_high, lone_low, high_at_end, two_high};
    char out[32];
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        CHECK(hem_utf16_to_utf8(bad[i], (size_t)-1, out, sizeof out) == -1);
        CHECK(out[0] == '\0');
        CHECK(hem_utf16_utf8_len(bad[i], (size_t)-1) == -1);
    }
    /* the high surrogate cut from its pair by the count */
    CHECK(hem_utf16_to_utf8(k_w, 12, out, sizeof out) == -1);
}

static void test_to_utf16(void) {
    uint16_t w[64];
    const long n = hem_utf8_to_utf16(k_u8, w, 64);
    CHECK(n == (long)(sizeof k_w / sizeof k_w[0]) - 1);
    CHECK(memcmp(w, k_w, sizeof k_w) == 0);
    /* exactly full, one unit short */
    CHECK(hem_utf8_to_utf16(k_u8, w, (size_t)n + 1) == n);
    CHECK(hem_utf8_to_utf16(k_u8, w, (size_t)n) == -1 && w[0] == 0);
    /* the pair does not split at the end of the buffer */
    CHECK(hem_utf8_to_utf16("\xf0\x9f\xa7\xaa", w, 2) == -1);
    CHECK(hem_utf8_to_utf16("\xf0\x9f\xa7\xaa", w, 3) == 2);
    /* not UTF-8: Latin-1, a cut character, overlong, a surrogate, above U+10FFFF */
    static const char *const bad[] = {"Gl\xe4s",      "a\xc3",        "\xc0\xaf",
                                      "\xe0\x80\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80",
                                      "\xff",         "\x80"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        CHECK(hem_utf8_to_utf16(bad[i], w, 64) == -1);
    }
    /* there and back */
    char back[64];
    CHECK(hem_utf8_to_utf16(k_u8, w, 64) > 0);
    CHECK(hem_utf16_to_utf8(w, (size_t)-1, back, sizeof back) > 0 && strcmp(back, k_u8) == 0);
}

/* the path a second launch sends to the running HEM: one 0-terminated UTF-16 string */
static void test_message(void) {
    char out[512];
    CHECK(hem_utf16_message_to_utf8(k_w, sizeof k_w, out, sizeof out) == (long)strlen(k_u8));
    CHECK(strcmp(out, k_u8) == 0);
    /* at an odd address (WM_COPYDATA makes no promise about alignment) */
    unsigned char raw[sizeof k_w + 1];
    memcpy(raw + 1, k_w, sizeof k_w);
    CHECK(hem_utf16_message_to_utf8(raw + 1, sizeof k_w, out, sizeof out) > 0);
    CHECK(strcmp(out, k_u8) == 0);
    /* refused: odd size, empty, no terminating 0, a 0 inside, an unpaired surrogate */
    CHECK(hem_utf16_message_to_utf8(k_w, sizeof k_w - 1, out, sizeof out) == -1);
    static const uint16_t only0[] = {0};
    CHECK(hem_utf16_message_to_utf8(only0, sizeof only0, out, sizeof out) == -1);
    CHECK(hem_utf16_message_to_utf8(k_w, sizeof k_w - 2, out, sizeof out) == -1);
    static const uint16_t inner0[] = {'a', 0, 'b', 0};
    CHECK(hem_utf16_message_to_utf8(inner0, sizeof inner0, out, sizeof out) == -1);
    static const uint16_t lone[] = {'a', 0xD800, 0};
    CHECK(hem_utf16_message_to_utf8(lone, sizeof lone, out, sizeof out) == -1);
    CHECK(hem_utf16_message_to_utf8(NULL, 8, out, sizeof out) == -1);
    /* the longest: 511 ASCII units fit 512 bytes; 512 do not; 511 two-byte ones do not */
    uint16_t big[513];
    for (int i = 0; i < 512; ++i) {
        big[i] = 'x';
    }
    big[511] = 0;
    CHECK(hem_utf16_message_to_utf8(big, 512 * 2, out, sizeof out) == 511);
    big[511] = 'x';
    big[512] = 0;
    CHECK(hem_utf16_message_to_utf8(big, 513 * 2, out, sizeof out) == -1);
    for (int i = 0; i < 511; ++i) {
        big[i] = 0x00FC;
    }
    big[511] = 0;
    CHECK(hem_utf16_message_to_utf8(big, 512 * 2, out, sizeof out) == -1 && out[0] == '\0');
}

#ifdef _WIN32
/* Windows: the command line Explorer starts HEM with, split by CommandLineToArgvW and
 * converted; each argument also against the system's WideCharToMultiByte */
static void test_split(void) {
    static const wchar_t cmd[] = L"\"C:\\Program Files\\HEM\\hem.exe\" "
                                 L"\"C:\\Users\\a\\Pr\x00FC"
                                 L"fung \x8A66\x9A13\\\xD83E\xDDEA plate.hem\" --size 1024x640";
    int argc = 0;
    char **argv = hem_cmdline_utf8_split(cmd, &argc);
    CHECK(argv != NULL && argc == 4);
    if (!argv || argc != 4) {
        free(argv);
        return;
    }
    CHECK(strcmp(argv[0], "C:\\Program Files\\HEM\\hem.exe") == 0);
    CHECK(strcmp(argv[1], "C:\\Users\\a\\Pr\xc3\xbc"
                          "fung \xe8\xa9\xa6\xe9\xa8\x93\\\xf0\x9f\xa7\xaa plate.hem") == 0);
    CHECK(strcmp(argv[2], "--size") == 0 && strcmp(argv[3], "1024x640") == 0);
    CHECK(argv[4] == NULL);
    int wc = 0;
    LPWSTR *wv = CommandLineToArgvW(cmd, &wc);
    CHECK(wv && wc == argc);
    for (int i = 0; wv && i < wc && i < argc; ++i) {
        char sys[1024];
        const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wv[i], -1, sys,
                                          (int)sizeof sys, NULL, NULL);
        CHECK(n > 0 && strcmp(sys, argv[i]) == 0);
    }
    LocalFree(wv);
    free(argv);
    /* an unpaired surrogate in an argument: the whole line is left to the C runtime */
    static const wchar_t lone[] = L"hem.exe \"C:\\a\\\xD800.hem\"";
    CHECK(hem_cmdline_utf8_split(lone, &argc) == NULL);
    /* this process's own command line converts (ctest starts it with plain ASCII) */
    int n = 0;
    char **own = hem_cmdline_utf8_split(GetCommandLineW(), &n);
    CHECK(own != NULL && n >= 1);
    free(own);
}
#endif

int main(void) {
    RUN_TEST(test_to_utf8);
    RUN_TEST(test_unpaired);
    RUN_TEST(test_to_utf16);
    RUN_TEST(test_message);
#ifdef _WIN32
    RUN_TEST(test_split);
#endif
    return TEST_EXIT();
}
