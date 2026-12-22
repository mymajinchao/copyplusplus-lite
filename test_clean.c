/* Unit tests for clean.h, runnable on Linux: gcc test_clean.c -o test_clean */
#include <stdio.h>
#include <locale.h>
#include "clean.h"

static int passed = 0, failed = 0;

static void check(const char *name, const wchar_t *input, const wchar_t *expected) {
    wchar_t *got = cl_clean_text(input, L"\n");
    if (got && wcscmp(got, expected) == 0) {
        passed++;
        printf("PASS %s\n", name);
    } else {
        failed++;
        printf("FAIL %s\n  expected: [%ls]\n  got:      [%ls]\n",
               name, expected, got ? got : L"(null)");
    }
    free(got);
}

int main(void) {
    setlocale(LC_ALL, "");
    /* Chinese paragraph hard-wrapped by PDF: lines merge, no spaces added */
    check("zh-wrap",
        L"这是一个段落，\n被硬换行打断了，\n应该合并成一行。",
        L"这是一个段落，被硬换行打断了，应该合并成一行。");

    /* blank line = paragraph break, kept as one newline */
    check("paragraph",
        L"第一段第一行\n第一段第二行\n\n第二段内容",
        L"第一段第一行第一段第二行\n第二段内容");

    /* many blank lines collapse to one paragraph break */
    check("many-blanks",
        L"甲\n\n\n\n乙",
        L"甲\n乙");

    /* spaces between Chinese characters removed */
    check("zh-spaces",
        L"中 文 之 间 的 空 格",
        L"中文之间的空格");

    /* full-width spaces and line-edge spaces removed */
    check("fullwidth",
        L"　　行首全角空格　\n　行尾也有　",
        L"行首全角空格行尾也有");

    /* English words must not stick together across wrapped lines */
    check("en-wrap",
        L"The quick brown\nfox jumps over\nthe lazy dog.",
        L"The quick brown fox jumps over the lazy dog.");

    /* multiple spaces between English words collapse to one */
    check("en-spaces",
        L"hello    world   again",
        L"hello world again");

    /* space before punctuation removed */
    check("punct-space",
        L"hello , world . 你好 ， 世界 。",
        L"hello, world.你好，世界。");

    /* hyphenated English word across lines rejoins without hyphen */
    check("hyphen",
        L"This is an exam-\nple of hyphenation.",
        L"This is an example of hyphenation.");

    /* mixed Chinese/English: space between CJK and English dropped,
       English internal spaces kept */
    check("mixed",
        L"使用 Python 语言\n编写程序 code review",
        L"使用Python语言编写程序code review");

    /* numbers and decimals preserved */
    check("numbers",
        L"总价 1,234.56 元，\n增长 12.5 % 。",
        L"总价1,234.56元，增长12.5%。");

    /* CRLF input */
    check("crlf",
        L"第一行\r\n第二行\r\n\r\n新段落",
        L"第一行第二行\n新段落");

    /* leading/trailing blank lines and spaces trimmed */
    check("trim",
        L"\n\n  内容  \n\n",
        L"内容");

    /* empty / whitespace-only input */
    check("empty", L"", L"");
    check("only-space", L"  \n　\n ", L"");

    /* sentence break across lines keeps a space in English */
    check("en-sentence",
        L"First sentence.\nSecond sentence.",
        L"First sentence. Second sentence.");

    printf("\n%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
