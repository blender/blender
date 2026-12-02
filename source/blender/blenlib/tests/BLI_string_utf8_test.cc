/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "testing/testing.h"

#include <string>

#include "BLI_rand_c.hh"
#include "BLI_string.hh"
#include "BLI_string_cursor_utf8.hh"
#include "BLI_string_utf8.hh"
#include "BLI_utildefines.hh"

namespace blender {

/* Note that 'common' UTF8 variants of string functions (like copy, etc.) are tested in
 * `BLI_string_test.cc` However, tests below are specific UTF8 conformance ones,
 * and since they eat quite their share of lines, they deserved their own file. */

/**
 * Multi byte defies, use when the exact character isn't important,
 * and when proper handling of multi-byte sequences is needed.
 *
 * Define the first text character found in 1-4 bytes.
 * We might want to generate other string tables too.
 *
 * \code{.py}
 * unicode_max = 0x110000
 * bytes_max = 4
 * sample_chars = dict()
 * for i in range(unicode_max):
 *     ch = chr(i)
 *     try:
 *         byte = ch.encode('utf-8')
 *         byte_len = len(byte)
 *     except UnicodeEncodeError:
 *         continue
 *     if byte_len not in sample_chars:
 *         # Not essential but useful if the character is printable.
 *         if ch.isalpha():
 *             sample_chars[byte_len] = byte
 *         if byte_len == bytes_max:
 *             break
 *
 * assert tuple(sorted(sample_chars.keys())) == tuple(range(1, bytes_max + 1))
 * for i in range(1, bytes_max + 1):
 *     byte = sample_chars[i]
 *     print("#define STR_MB_ALPHA_%d \"" % i, end="")
 *     for x in byte:
 *         print("\\x%02x" % x, end="")
 *     print("\"")
 * \endcode
 */

#define STR_MB_ALPHA_1 "\x41"
#define STR_MB_ALPHA_2 "\xc2\xaa"
#define STR_MB_ALPHA_3 "\xe0\xa0\x80"
#define STR_MB_ALPHA_4 "\xf0\x90\x80\x80"

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_utf8_invalid_strip
 * \{ */

/* Breaking strings is confusing here, prefer over-long lines. */
/* clang-format off */

/* Each test is made of a 79 bytes (80 with null char) string to test, expected string result after
 * stripping invalid UTF8 bytes, and a single-byte string encoded with expected number of errors.
 *
 * Based on UTF8 decoder stress-test (https://www.cl.cam.ac.uk/~mgk25/ucs/examples/UTF-8-test.txt)
 *     by Markus Kuhn <http://www.cl.cam.ac.uk/~mgk25/> - 2015-08-28 - CC BY 4.0
 */
static const char *utf8_invalid_tests[][3] = {
/*    1  Some correct UTF-8 text. */
    {"You should see the Greek word 'kosme':       \"\xce\xba\xe1\xbd\xb9\xcf\x83\xce\xbc\xce\xb5\"                    |",
     "You should see the Greek word 'kosme':       \"\xce\xba\xe1\xbd\xb9\xcf\x83\xce\xbc\xce\xb5\"                    |", "\x00"},

/*    2  Boundary condition test cases
 *    Note that those will pass for us, aside from \x00 (only valid as string terminator)
 *    and code-points above U+10FFFF (not allowed by RFC-3629).
 *    2.1  First possible sequence of a certain length */
    {"2.1.1  1 byte  (U-00000000):        \"\x00\"                                       |",
     "2.1.1  1 byte  (U-00000000):        \"\"                                       |", "\x01"},
    {"2.1.2  2 bytes (U-00000080):        \"\xc2\x80\"                                      |",
     "2.1.2  2 bytes (U-00000080):        \"\xc2\x80\"                                      |", "\x00"},
    {"2.1.3  3 bytes (U-00000800):        \"\xe0\xa0\x80\"                                     |",
     "2.1.3  3 bytes (U-00000800):        \"\xe0\xa0\x80\"                                     |", "\x00"},
    {"2.1.4  4 bytes (U-00010000):        \"\xf0\x90\x80\x80\"                                    |",
     "2.1.4  4 bytes (U-00010000):        \"\xf0\x90\x80\x80\"                                    |", "\x00"},
    {"2.1.5  5 bytes (U-00200000):        \"\xf8\x88\x80\x80\x80\"                                   |",
     "2.1.5  5 bytes (U-00200000):        \"\"                                   |", "\x05"},  /* Above U+10FFFF. */
    {"2.1.6  6 bytes (U-04000000):        \"\xfc\x84\x80\x80\x80\x80\"                                  |",
     "2.1.6  6 bytes (U-04000000):        \"\"                                  |", "\x06"},  /* Above U+10FFFF. */
/*    2.2  Last possible sequence of a certain length */
    {"2.2.1  1 byte  (U-0000007F):        \"\x7f\"                                       |",
     "2.2.1  1 byte  (U-0000007F):        \"\x7f\"                                       |", "\x00"},
    {"2.2.2  2 bytes (U-000007FF):        \"\xdf\xbf\"                                      |",
     "2.2.2  2 bytes (U-000007FF):        \"\xdf\xbf\"                                      |", "\x00"},
    {"2.2.3  3 bytes (U-0000FFFF):        \"\xef\xbf\xbf\"                                     |",
     "2.2.3  3 bytes (U-0000FFFF):        \"\xef\xbf\xbf\"                                     |", "\x00"},
    {"2.2.4  4 bytes (U-001FFFFF):        \"\xf7\xbf\xbf\xbf\"                                    |",
     "2.2.4  4 bytes (U-001FFFFF):        \"\"                                    |", "\x04"},  /* Above U+10FFFF. */
    {"2.2.5  5 bytes (U-03FFFFFF):        \"\xfb\xbf\xbf\xbf\xbf\"                                   |",
     "2.2.5  5 bytes (U-03FFFFFF):        \"\"                                   |", "\x05"},  /* Above U+10FFFF. */
    {"2.2.6  6 bytes (U-7FFFFFFF):        \"\xfd\xbf\xbf\xbf\xbf\xbf\"                                  |",
     "2.2.6  6 bytes (U-7FFFFFFF):        \"\"                                  |", "\x06"},  /* Above U+10FFFF. */
/*    2.3  Other boundary conditions */
    {"2.3.1  U-0000D7FF = ed 9f bf = \"\xed\x9f\xbf\"                                          |",
     "2.3.1  U-0000D7FF = ed 9f bf = \"\xed\x9f\xbf\"                                          |", "\x00"},
    {"2.3.2  U-0000E000 = ee 80 80 = \"\xee\x80\x80\"                                          |",
     "2.3.2  U-0000E000 = ee 80 80 = \"\xee\x80\x80\"                                          |", "\x00"},
    {"2.3.3  U-0000FFFD = ef bf bd = \"\xef\xbf\xbd\"                                          |",
     "2.3.3  U-0000FFFD = ef bf bd = \"\xef\xbf\xbd\"                                          |", "\x00"},
    {"2.3.4  U-0010FFFF = f4 8f bf bf = \"\xf4\x8f\xbf\xbf\"                                      |",
     "2.3.4  U-0010FFFF = f4 8f bf bf = \"\xf4\x8f\xbf\xbf\"                                      |", "\x00"},
    {"2.3.5  U-00110000 = f4 90 80 80 = \"\xf4\x90\x80\x80\"                                      |",
     "2.3.5  U-00110000 = f4 90 80 80 = \"\"                                      |", "\x04"},  /* Above U+10FFFF. */

/*    3  Malformed sequences
 *    3.1  Unexpected continuation bytes
 *         Each unexpected continuation byte should be separately signaled as a malformed sequence of its own. */
    {"3.1.1  First continuation byte 0x80: \"\x80\"                                      |",
     "3.1.1  First continuation byte 0x80: \"\"                                      |", "\x01"},
    {"3.1.2  Last  continuation byte 0xbf: \"\xbf\"                                      |",
     "3.1.2  Last  continuation byte 0xbf: \"\"                                      |", "\x01"},
    {"3.1.3  2 continuation bytes: \"\x80\xbf\"                                             |",
     "3.1.3  2 continuation bytes: \"\"                                             |", "\x02"},
    {"3.1.4  3 continuation bytes: \"\x80\xbf\x80\"                                            |",
     "3.1.4  3 continuation bytes: \"\"                                            |", "\x03"},
    {"3.1.5  4 continuation bytes: \"\x80\xbf\x80\xbf\"                                           |",
     "3.1.5  4 continuation bytes: \"\"                                           |", "\x04"},
    {"3.1.6  5 continuation bytes: \"\x80\xbf\x80\xbf\x80\"                                          |",
     "3.1.6  5 continuation bytes: \"\"                                          |", "\x05"},
    {"3.1.7  6 continuation bytes: \"\x80\xbf\x80\xbf\x80\xbf\"                                         |",
     "3.1.7  6 continuation bytes: \"\"                                         |", "\x06"},
    {"3.1.8  7 continuation bytes: \"\x80\xbf\x80\xbf\x80\xbf\x80\"                                        |",
     "3.1.8  7 continuation bytes: \"\"                                        |", "\x07"},
/*    3.1.9  Sequence of all 64 possible continuation bytes (0x80-0xbf):            | */
    {"3.1.9      \"\x80\x81\x82\x83\x84\x85\x86\x87\x88\x89\x8a\x8b\x8c\x8d\x8e\x8f"
                  "\x90\x91\x92\x93\x94\x95\x96\x97\x98\x99\x9a\x9b\x9c\x9d\x9e\x9f"
                  "\xa0\xa1\xa2\xa3\xa4\xa5\xa6\xa7\xa8\xa9\xaa\xab\xac\xad\xae\xaf"
                  "\xb0\xb1\xb2\xb3\xb4\xb5\xb6\xb7\xb8\xb9\xba\xbb\xbc\xbd\xbe\xbf\" |",
     "3.1.9      \"\" |", "\x40"}, /* NOLINT: modernize-raw-string-literal. */
/*    3.2  Lonely start characters
 *    3.2.1  All 32 first bytes of 2-byte sequences (0xc0-0xdf), each followed by a space character: */
    {"3.2.1      \"\xc0 \xc1 \xc2 \xc3 \xc4 \xc5 \xc6 \xc7 \xc8 \xc9 \xca \xcb \xcc \xcd \xce \xcf "
                  "\xd0 \xd1 \xd2 \xd3 \xd4 \xd5 \xd6 \xd7 \xd8 \xd9 \xda \xdb \xdc \xdd \xde \xdf \" |",
     "3.2.1      \"                                \" |", "\x20"}, /* NOLINT: modernize-raw-string-literal. */
/*    3.2.2  All 16 first bytes of 3-byte sequences (0xe0-0xef), each followed by a space character: */
    {"3.2.2      \"\xe0 \xe1 \xe2 \xe3 \xe4 \xe5 \xe6 \xe7 \xe8 \xe9 \xea \xeb \xec \xed \xee \xef \"                                 |",
     "3.2.2      \"                \"                                 |", "\x10"},
/*    3.2.3  All 8 first bytes of 4-byte sequences (0xf0-0xf7), each followed by a space character: */
    {"3.2.3      \"\xf0 \xf1 \xf2 \xf3 \xf4 \xf5 \xf6 \xf7 \"                                                 |",
     "3.2.3      \"        \"                                                 |", "\x08"},
/*    3.2.4  All 4 first bytes of 5-byte sequences (0xf8-0xfb), each followed by a space character: */
    {"3.2.4      \"\xf8 \xf9 \xfa \xfb \"                                                         |",
     "3.2.4      \"    \"                                                         |", "\x04"},
/*    3.2.5  All 2 first bytes of 6-byte sequences (0xfc-0xfd), each followed by a space character: */
    {"3.2.4      \"\xfc \xfd \"                                                             |",
     "3.2.4      \"  \"                                                             |", "\x02"},
/*    3.3  Sequences with last continuation byte missing
 *         All bytes of an incomplete sequence should be signaled as a single malformed sequence,
 *         i.e., you should see only a single replacement character in each of the next 10 tests.
 *         (Characters as in section 2) */
    {"3.3.1  2-byte sequence with last byte missing (U+0000):     \"\xc0\"               |",
     "3.3.1  2-byte sequence with last byte missing (U+0000):     \"\"               |", "\x01"},
    {"3.3.2  3-byte sequence with last byte missing (U+0000):     \"\xe0\x80\"              |",
     "3.3.2  3-byte sequence with last byte missing (U+0000):     \"\"              |", "\x02"},
    {"3.3.3  4-byte sequence with last byte missing (U+0000):     \"\xf0\x80\x80\"             |",
     "3.3.3  4-byte sequence with last byte missing (U+0000):     \"\"             |", "\x03"},
    {"3.3.4  5-byte sequence with last byte missing (U+0000):     \"\xf8\x80\x80\x80\"            |",
     "3.3.4  5-byte sequence with last byte missing (U+0000):     \"\"            |", "\x04"},
    {"3.3.5  6-byte sequence with last byte missing (U+0000):     \"\xfc\x80\x80\x80\x80\"           |",
     "3.3.5  6-byte sequence with last byte missing (U+0000):     \"\"           |", "\x05"},
    {"3.3.6  2-byte sequence with last byte missing (U-000007FF): \"\xdf\"               |",
     "3.3.6  2-byte sequence with last byte missing (U-000007FF): \"\"               |", "\x01"},
    {"3.3.7  3-byte sequence with last byte missing (U-0000FFFF): \"\xef\xbf\"              |",
     "3.3.7  3-byte sequence with last byte missing (U-0000FFFF): \"\"              |", "\x02"},
    {"3.3.8  4-byte sequence with last byte missing (U-001FFFFF): \"\xf7\xbf\xbf\"             |",
     "3.3.8  4-byte sequence with last byte missing (U-001FFFFF): \"\"             |", "\x03"},
    {"3.3.9  5-byte sequence with last byte missing (U-03FFFFFF): \"\xfb\xbf\xbf\xbf\"            |",
     "3.3.9  5-byte sequence with last byte missing (U-03FFFFFF): \"\"            |", "\x04"},
    {"3.3.10 6-byte sequence with last byte missing (U-7FFFFFFF): \"\xfd\xbf\xbf\xbf\xbf\"           |",
     "3.3.10 6-byte sequence with last byte missing (U-7FFFFFFF): \"\"           |", "\x05"},
/*    3.4  Concatenation of incomplete sequences
 *         All the 10 sequences of 3.3 concatenated, you should see 10 malformed sequences being signaled: */
    {"3.4      \"\xc0\xe0\x80\xf0\x80\x80\xf8\x80\x80\x80\xfc\x80\x80\x80\x80"
                "\xdf\xef\xbf\xf7\xbf\xbf\xfb\xbf\xbf\xbf\xfd\xbf\xbf\xbf\xbf\""
                "                                     |",
     "3.4      \"\"                                     |", "\x1e"},
/*    3.5  Impossible bytes
 *         The following two bytes cannot appear in a correct UTF-8 string */
    {"3.5.1  fe = \"\xfe\"                                                               |",
     "3.5.1  fe = \"\"                                                               |", "\x01"},
    {"3.5.2  ff = \"\xff\"                                                               |",
     "3.5.2  ff = \"\"                                                               |", "\x01"},
    {"3.5.3  fe fe ff ff = \"\xfe\xfe\xff\xff\"                                                   |",
     "3.5.3  fe fe ff ff = \"\"                                                   |", "\x04"},

/*    4  Overlong sequences
 *       The following sequences are not malformed according to the letter of the Unicode 2.0 standard.
 *       However, they are longer then necessary and a correct UTF-8 encoder is not allowed to produce them.
 *       A "safe UTF-8 decoder" should reject them just like malformed sequences for two reasons:
 *       (1) It helps to debug applications if overlong sequences are not treated as valid representations
 *       of characters, because this helps to spot problems more quickly. (2) Overlong sequences provide
 *       alternative representations of characters, that could maliciously be used to bypass filters that check
 *       only for ASCII characters. For instance, a 2-byte encoded line feed (LF) would not be caught by a
 *       line counter that counts only 0x0a bytes, but it would still be processed as a line feed by an unsafe
 *       UTF-8 decoder later in the pipeline. From a security point of view, ASCII compatibility of UTF-8
 *       sequences means also, that ASCII characters are *only* allowed to be represented by ASCII bytes
 *       in the range 0x00-0x7f. To ensure this aspect of ASCII compatibility, use only "safe UTF-8 decoders"
 *       that reject overlong UTF-8 sequences for which a shorter encoding exists.
 *
 *    4.1  Examples of an overlong ASCII character
 *         With a safe UTF-8 decoder, all of the following five overlong representations of the ASCII character
 *         slash ("/") should be rejected like a malformed UTF-8 sequence, for instance by substituting it with
 *         a replacement character. If you see a slash below, you do not have a safe UTF-8 decoder! */
    {"4.1.1  U+002F     = c0 af             = \"\xc0\xaf\"                                  |",
     "4.1.1  U+002F     = c0 af             = \"\"                                  |", "\x02"},
    {"4.1.2  U+002F     = e0 80 af          = \"\xe0\x80\xaf\"                                 |",
     "4.1.2  U+002F     = e0 80 af          = \"\"                                 |", "\x03"},
    {"4.1.3  U+002F     = f0 80 80 af       = \"\xf0\x80\x80\xaf\"                                |",
     "4.1.3  U+002F     = f0 80 80 af       = \"\"                                |", "\x04"},
    {"4.1.4  U+002F     = f8 80 80 80 af    = \"\xf8\x80\x80\x80\xaf\"                               |",
     "4.1.4  U+002F     = f8 80 80 80 af    = \"\"                               |", "\x05"},
    {"4.1.5  U+002F     = fc 80 80 80 80 af = \"\xfc\x80\x80\x80\x80\xaf\"                              |",
     "4.1.5  U+002F     = fc 80 80 80 80 af = \"\"                              |", "\x06"},
/*    4.2  Maximum overlong sequences
 *         Below you see the highest Unicode value that is still resulting in an overlong sequence if represented
 *         with the given number of bytes. This is a boundary test for safe UTF-8 decoders. All five characters
 *         should be rejected like malformed UTF-8 sequences. */
    {"4.2.1  U-0000007F = c1 bf             = \"\xc1\xbf\"                                  |",
     "4.2.1  U-0000007F = c1 bf             = \"\"                                  |", "\x02"},
    {"4.2.2  U-000007FF = e0 9f bf          = \"\xe0\x9f\xbf\"                                 |",
     "4.2.2  U-000007FF = e0 9f bf          = \"\"                                 |", "\x03"},
    {"4.2.3  U-0000FFFF = f0 8f bf bf       = \"\xf0\x8f\xbf\xbf\"                                |",
     "4.2.3  U-0000FFFF = f0 8f bf bf       = \"\"                                |", "\x04"},
    {"4.2.4  U-001FFFFF = f8 87 bf bf bf    = \"\xf8\x87\xbf\xbf\xbf\"                               |",
     "4.2.4  U-001FFFFF = f8 87 bf bf bf    = \"\"                               |", "\x05"},
    {"4.2.5  U+0000     = fc 83 bf bf bf bf = \"\xfc\x83\xbf\xbf\xbf\xbf\"                              |",
     "4.2.5  U+0000     = fc 83 bf bf bf bf = \"\"                              |", "\x06"},
/*    4.3  Overlong representation of the NUL character
 *         The following five sequences should also be rejected like malformed UTF-8 sequences and should not be
 *         treated like the ASCII NUL character. */
    {"4.3.1  U+0000     = c0 80             = \"\xc0\x80\"                                  |",
     "4.3.1  U+0000     = c0 80             = \"\"                                  |", "\x02"},
    {"4.3.2  U+0000     = e0 80 80          = \"\xe0\x80\x80\"                                 |",
     "4.3.2  U+0000     = e0 80 80          = \"\"                                 |", "\x03"},
    {"4.3.3  U+0000     = f0 80 80 80       = \"\xf0\x80\x80\x80\"                                |",
     "4.3.3  U+0000     = f0 80 80 80       = \"\"                                |", "\x04"},
    {"4.3.4  U+0000     = f8 80 80 80 80    = \"\xf8\x80\x80\x80\x80\"                               |",
     "4.3.4  U+0000     = f8 80 80 80 80    = \"\"                               |", "\x05"},
    {"4.3.5  U+0000     = fc 80 80 80 80 80 = \"\xfc\x80\x80\x80\x80\x80\"                              |",
     "4.3.5  U+0000     = fc 80 80 80 80 80 = \"\"                              |", "\x06"},

/*    5  Illegal code positions
 *       The following UTF-8 sequences should be rejected like malformed sequences, because they never represent
 *       valid ISO 10646 characters and a UTF-8 decoder that accepts them might introduce security problems
 *       comparable to overlong UTF-8 sequences.
 *    5.1 Single UTF-16 surrogates */
    {"5.1.1  U+D800 = ed a0 80 = \"\xed\xa0\x80\"                                              |",
     "5.1.1  U+D800 = ed a0 80 = \"\"                                              |", "\x03"},
    {"5.1.2  U+DB7F = ed ad bf = \"\xed\xad\xbf\"                                              |",
     "5.1.2  U+DB7F = ed ad bf = \"\"                                              |", "\x03"},
    {"5.1.3  U+DB80 = ed ae 80 = \"\xed\xae\x80\"                                              |",
     "5.1.3  U+DB80 = ed ae 80 = \"\"                                              |", "\x03"},
    {"5.1.4  U+DBFF = ed af bf = \"\xed\xaf\xbf\"                                              |",
     "5.1.4  U+DBFF = ed af bf = \"\"                                              |", "\x03"},
    {"5.1.5  U+DC00 = ed b0 80 = \"\xed\xb0\x80\"                                              |",
     "5.1.5  U+DC00 = ed b0 80 = \"\"                                              |", "\x03"},
    {"5.1.6  U+DF80 = ed be 80 = \"\xed\xbe\x80\"                                              |",
     "5.1.6  U+DF80 = ed be 80 = \"\"                                              |", "\x03"},
    {"5.1.7  U+DFFF = ed bf bf = \"\xed\xbf\xbf\"                                              |",
     "5.1.7  U+DFFF = ed bf bf = \"\"                                              |", "\x03"},
/*    5.2 Paired UTF-16 surrogates */
    {"5.2.1  U+D800 U+DC00 = ed a0 80 ed b0 80 = \"\xed\xa0\x80\xed\xb0\x80\"                           |",
     "5.2.1  U+D800 U+DC00 = ed a0 80 ed b0 80 = \"\"                           |", "\x06"},
    {"5.2.2  U+D800 U+DFFF = ed a0 80 ed bf bf = \"\xed\xa0\x80\xed\xbf\xbf\"                           |",
     "5.2.2  U+D800 U+DFFF = ed a0 80 ed bf bf = \"\"                           |", "\x06"},
    {"5.2.3  U+DB7F U+DC00 = ed ad bf ed b0 80 = \"\xed\xad\xbf\xed\xb0\x80\"                           |",
     "5.2.3  U+DB7F U+DC00 = ed ad bf ed b0 80 = \"\"                           |", "\x06"},
    {"5.2.4  U+DB7F U+DFFF = ed ad bf ed bf bf = \"\xed\xad\xbf\xed\xbf\xbf\"                           |",
     "5.2.4  U+DB7F U+DFFF = ed ad bf ed bf bf = \"\"                           |", "\x06"},
    {"5.2.5  U+DB80 U+DC00 = ed ae 80 ed b0 80 = \"\xed\xae\x80\xed\xb0\x80\"                           |",
     "5.2.5  U+DB80 U+DC00 = ed ae 80 ed b0 80 = \"\"                           |", "\x06"},
    {"5.2.6  U+DB80 U+DFFF = ed ae 80 ed bf bf = \"\xed\xae\x80\xed\xbf\xbf\"                           |",
     "5.2.6  U+DB80 U+DFFF = ed ae 80 ed bf bf = \"\"                           |", "\x06"},
    {"5.2.7  U+DBFF U+DC00 = ed af bf ed b0 80 = \"\xed\xaf\xbf\xed\xb0\x80\"                           |",
     "5.2.7  U+DBFF U+DC00 = ed af bf ed b0 80 = \"\"                           |", "\x06"},
    {"5.2.8  U+DBFF U+DFFF = ed af bf ed bf bf = \"\xed\xaf\xbf\xed\xbf\xbf\"                           |",
     "5.2.8  U+DBFF U+DFFF = ed af bf ed bf bf = \"\"                           |", "\x06"},
/*    5.3 Non-character code positions
 *        The following "non-characters" are "reserved for internal use" by applications, and according to older versions
 *        of the Unicode Standard "should never be interchanged". Unicode Corrigendum #9 dropped the latter restriction.
 *        Nevertheless, their presence in incoming UTF-8 data can remain a potential security risk, depending
 *        on what use is made of these codes subsequently. Examples of such internal use:
 *          - Some file APIs with 16-bit characters may use the integer value -1 = U+FFFF to signal
 *            an end-of-file (EOF) or error condition.
 *          - In some UTF-16 receivers, code point U+FFFE might trigger a byte-swap operation
 *            (to convert between UTF-16LE and UTF-16BE).
 *        With such internal use of non-characters, it may be desirable and safer to block those code points in
 *        UTF-8 decoders, as they should never occur legitimately in incoming UTF-8 data, and could trigger
 *        unsafe behavior in subsequent processing.
 *
 *        Particularly problematic non-characters in 16-bit applications: */
    {"5.3.1  U+FFFE = ef bf be = \"\xef\xbf\xbe\"                                              |",
     "5.3.1  U+FFFE = ef bf be = \"\xef\xbf\xbe\"                                              |", "\x00"},
    {"5.3.2  U+FFFF = ef bf bf = \"\xef\xbf\xbf\"                                              |",
     "5.3.2  U+FFFF = ef bf bf = \"\xef\xbf\xbf\"                                              |", "\x00"},
    /* Non-characters are valid UTF8 (as they are for Python), the following aren't tested. */
/*    5.3.3  U+FDD0 .. U+FDEF
 *    5.3.4  U+nFFFE U+nFFFF (for n = 1..10) */
    {nullptr, nullptr, nullptr},
};
/* clang-format on */

/* BLI_str_utf8_invalid_strip (and indirectly, BLI_str_utf8_invalid_byte). */
TEST(string, Utf8InvalidBytesStrip)
{
  for (int i = 0; utf8_invalid_tests[i][0] != nullptr; i++) {
    const char *tst = utf8_invalid_tests[i][0];
    const char *tst_stripped = utf8_invalid_tests[i][1];
    const int errors_num = int(utf8_invalid_tests[i][2][0]);

    char buff[80];
    memcpy(buff, tst, sizeof(buff));

    const int errors_found_num = BLI_str_utf8_invalid_strip(buff, sizeof(buff) - 1);

    printf("[%02d] -> [%02d] \"%s\"  ->  \"%s\"\n", errors_num, errors_found_num, tst, buff);
    EXPECT_EQ(errors_found_num, errors_num);
    EXPECT_STREQ(buff, tst_stripped);
  }
}

/* BLI_str_utf8_invalid_substitute (and indirectly, BLI_str_utf8_invalid_byte). */
TEST(string, Utf8InvalidBytesSubstitute)
{
  for (int i = 0; utf8_invalid_tests[i][0] != nullptr; i++) {
    const char *tst = utf8_invalid_tests[i][0];
    const int errors_num = int(utf8_invalid_tests[i][2][0]);

    char buff[80];
    memcpy(buff, tst, sizeof(buff));

    const int errors_found_num = BLI_str_utf8_invalid_substitute(buff, sizeof(buff) - 1, '?');

    EXPECT_EQ(errors_found_num, errors_num);
    EXPECT_EQ(BLI_str_utf8_invalid_byte(buff, sizeof(buff) - 1), -1);
    EXPECT_EQ(strlen(buff), sizeof(buff) - 1);
  }
}

TEST(string, Utf8InvalidBytesSubstitutePatterns)
{
#define TEST_SIMPLE(src_chars, expected_error_count, expected_str) \
  { \
    char buff[] = src_chars; \
    EXPECT_EQ(BLI_str_utf8_invalid_substitute(buff, strlen(buff), '?'), expected_error_count); \
    EXPECT_STREQ(buff, expected_str); \
  } \
  ((void)0)

#define ARRAY_ARG(...) __VA_ARGS__

  /* Empty string. */
  TEST_SIMPLE(ARRAY_ARG({0x0}), 0, "");
  /* One good. */
  TEST_SIMPLE(ARRAY_ARG({'A', 0x0}), 0, "A");
  /* One bad. */
  TEST_SIMPLE(ARRAY_ARG({0xff, 0x0}), 1, "?");

  /* Additional patterns. */
  TEST_SIMPLE(ARRAY_ARG({0xe0, 0xef, 0x0}), 2, "??");
  TEST_SIMPLE(ARRAY_ARG({0xe0, 'A', 0x0}), 1, "?A");
  TEST_SIMPLE(ARRAY_ARG({'A', 0xef, 0x0}), 1, "A?");
  TEST_SIMPLE(ARRAY_ARG({0xe0, 'A', 0xed, 0x0}), 2, "?A?");

  /* Above U+10FFFF. */
  TEST_SIMPLE(ARRAY_ARG({0xf5, 0x80, 0x80, 0x80, 0x0}), 4, "????");
  TEST_SIMPLE(ARRAY_ARG({0xf6, 0x80, 0x80, 0x80, 0x0}), 4, "????");

  /* UTF16 surrogates (between the boundary values tested in section 5.1). */
  TEST_SIMPLE(ARRAY_ARG({0xed, 0xa0, 0x81, 0x0}), 3, "???");
  TEST_SIMPLE(ARRAY_ARG({0xed, 0xbf, 0xbe, 0x0}), 3, "???");

#undef ARRAY_ARG
#undef TEST_SIMPLE
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_strnlen_utf8
 * \{ */

/** Characters encoded with 1 to 4 bytes (10 bytes in total). */
static const char str_mb_alpha_1_to_4[] =
    STR_MB_ALPHA_1 STR_MB_ALPHA_2 STR_MB_ALPHA_3 STR_MB_ALPHA_4;

TEST(string, StringNLenUTF8)
{
  EXPECT_EQ(BLI_strnlen_utf8("", 0), 0);
  EXPECT_EQ(BLI_strnlen_utf8("", 1), 0);
  EXPECT_EQ(BLI_strnlen_utf8(STR_MB_ALPHA_4, 4), 1);

  /* Breaking strings is confusing here, keep each on one line. */
  /* clang-format off */

  /* A 4-byte sequence cut short by the nil terminator (not `strc_maxlen`). */
  {
    const char str[] = "A" "\xf0";
    EXPECT_EQ(BLI_strnlen_utf8(str, sizeof(str)), 2);
  }

  /* A valid character cut off by `strc_maxlen` isn't counted (characters are never split). */
  {
    size_t len_bytes = 0;
    EXPECT_EQ(BLI_strnlen_utf8_ex("A" "\xc3\xb1", 2, &len_bytes), 1);
    EXPECT_EQ(len_bytes, 1);
  }

  /* An invalid sequence cut off by `strc_maxlen` is counted (one character per byte)
   * when a byte before `strc_maxlen` isn't a continuation byte. */
  {
    size_t len_bytes = 0;
    EXPECT_EQ(BLI_strnlen_utf8_ex("\xe2" "AB", 2, &len_bytes), 2);
    EXPECT_EQ(len_bytes, 2);
    EXPECT_EQ(BLI_strnlen_utf8_ex("\xf0\x9f" "AB", 3, &len_bytes), 3);
    EXPECT_EQ(len_bytes, 3);
  }

  /* An incomplete sequence ending at `strc_maxlen` isn't counted as the bytes after it
   * may complete it, while #BLI_strlen_utf8 sees the nil terminator & counts each byte. */
  {
    size_t len_bytes = 0;
    EXPECT_EQ(BLI_strnlen_utf8_ex("A" "\xe2\x98", 3, &len_bytes), 1);
    EXPECT_EQ(len_bytes, 1);
    EXPECT_EQ(BLI_strlen_utf8("A" "\xe2\x98"), 3);
  }

  /* clang-format on */
}

TEST(string, StringNLenUTF8_TruncateMaxLen)
{
  /* Truncating by `strc_maxlen` uses the last character boundary in range. */
#define EXPECT_MAXLEN(maxlen, expect_nchars, expect_len_bytes) \
  { \
    size_t len_bytes = 0; \
    EXPECT_EQ(BLI_strnlen_utf8_ex(str_mb_alpha_1_to_4, maxlen, &len_bytes), expect_nchars); \
    EXPECT_EQ(len_bytes, expect_len_bytes); \
  } \
  ((void)0)

  EXPECT_MAXLEN(0, 0, 0);
  EXPECT_MAXLEN(1, 1, 1);

  EXPECT_MAXLEN(2, 1, 1);
  EXPECT_MAXLEN(3, 2, 3);

  EXPECT_MAXLEN(4, 2, 3);
  EXPECT_MAXLEN(5, 2, 3);
  EXPECT_MAXLEN(6, 3, 6);

  EXPECT_MAXLEN(7, 3, 6);
  EXPECT_MAXLEN(8, 3, 6);
  EXPECT_MAXLEN(9, 3, 6);
  EXPECT_MAXLEN(10, 4, 10);

  /* Includes the nil terminator. */
  EXPECT_MAXLEN(11, 4, 10);

#undef EXPECT_MAXLEN
}

TEST(string, StringNLenUTF8_NoNil)
{
  /* Only fails with ASAN, reading past the end doesn't change the result. */
  const char str[] = {'A', 'B', 'C'};
  size_t len_bytes;
  EXPECT_EQ(BLI_strnlen_utf8_ex(str, sizeof(str), &len_bytes), 3);
  EXPECT_EQ(len_bytes, 3);
}

TEST(string, StringNLenUTF8_Incomplete)
{
  char buf[sizeof(str_mb_alpha_1_to_4)];
  const size_t ref_str_len = sizeof(str_mb_alpha_1_to_4) - 1;

  /* Sized to `buf` as each byte may be a character. */
  char32_t buf_utf32[ARRAY_SIZE(buf)];

#define EXPECT_BYTE_OFFSET(truncate_ofs, expect_nchars) \
  { \
    size_t buf_ofs = 0; \
    STRNCPY(buf, str_mb_alpha_1_to_4); \
    buf[truncate_ofs] = '\0'; \
    EXPECT_EQ(BLI_strnlen_utf8_ex(buf, ref_str_len, &buf_ofs), expect_nchars); \
    EXPECT_EQ(buf_ofs, truncate_ofs); \
    /* The length & conversion agree. */ \
    buf_ofs = 0; \
    EXPECT_EQ(BLI_strlen_utf8_ex(buf, &buf_ofs), expect_nchars); \
    EXPECT_EQ(buf_ofs, truncate_ofs); \
    EXPECT_EQ(BLI_str_utf8_as_utf32(buf_utf32, buf, ARRAY_SIZE(buf_utf32)), expect_nchars); \
  } \
  ((void)0)

  /* Each byte of an incomplete sequence counts as one character. */
  EXPECT_BYTE_OFFSET(0, 0);
  EXPECT_BYTE_OFFSET(1, 1);

  EXPECT_BYTE_OFFSET(2, 2);
  EXPECT_BYTE_OFFSET(3, 2);

  EXPECT_BYTE_OFFSET(4, 3);
  EXPECT_BYTE_OFFSET(5, 4);
  EXPECT_BYTE_OFFSET(6, 3);

  EXPECT_BYTE_OFFSET(7, 4);
  EXPECT_BYTE_OFFSET(8, 5);
  EXPECT_BYTE_OFFSET(9, 6);
  EXPECT_BYTE_OFFSET(10, 4);

#undef EXPECT_BYTE_OFFSET
}

TEST(string, StringNLenUTF8_Bounded)
{
  /* A sequence cut off by the length isn't counted,
   * unless the bytes before the cut are invalid. */
  size_t len_bytes;
  /* The start of `U+20AC`, which may be valid. */
  EXPECT_EQ(BLI_strnlen_utf8_ex("\xe2\x82\xac", 2, &len_bytes), 0);
  EXPECT_EQ(len_bytes, 0);
  EXPECT_EQ(BLI_strnlen_utf8_ex("\xe2\x82\xac", 3, &len_bytes), 1);
  EXPECT_EQ(len_bytes, 3);
  /* The second byte isn't a continuation byte. */
  EXPECT_EQ(BLI_strnlen_utf8_ex("\xe2\x41", 2, &len_bytes), 2);
  EXPECT_EQ(len_bytes, 2);
  /* Above U+10FFFF. */
  EXPECT_EQ(BLI_strnlen_utf8_ex("\xf4\x90\x80\x80", 2, &len_bytes), 2);
  EXPECT_EQ(len_bytes, 2);

  /* Copying stops at the same place. */
  for (const char *str : {"\xe2\x82\xac", "\xe2\x41", "\xf4\x90\x80\x80"}) {
    for (size_t limit = 0; limit <= strlen(str); limit++) {
      char dst[8];
      BLI_strnlen_utf8_ex(str, limit, &len_bytes);
      EXPECT_EQ(BLI_strncpy_utf8_rlen(dst, str, limit + 1), len_bytes);
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_strncpy_utf8
 * \{ */

TEST(string, StrCopyUTF8_ASCII)
{
#define STRNCPY_UTF8_ASCII(...) \
  { \
    const char src[] = {__VA_ARGS__, 0}; \
    char dst[sizeof(src)]; \
    memset(dst, 0xff, sizeof(dst)); \
    STRNCPY_UTF8(dst, src); \
    EXPECT_EQ(strlen(dst), sizeof(dst) - 1); \
    EXPECT_STREQ(dst, src); \
  }

  STRNCPY_UTF8_ASCII('a');
  STRNCPY_UTF8_ASCII('a', 'b', 'c');

#undef STRNCPY_UTF8_ASCII
}

TEST(string, StrCopyUTF8_ASCII_Truncate)
{
#define STRNCPY_UTF8_ASCII_TRUNCATE(maxncpy, ...) \
  { \
    char src[] = {__VA_ARGS__}; \
    char dst[sizeof(src)]; \
    memset(dst, 0xff, sizeof(dst)); \
    BLI_strncpy_utf8(dst, src, maxncpy); \
    int len_expect = std::min<int>(sizeof(src), maxncpy) - 1; \
    src[len_expect] = '\0'; /* To be able to use `EXPECT_STREQ`. */ \
    EXPECT_EQ(strlen(dst), len_expect); \
    EXPECT_STREQ(dst, src); \
  }

  STRNCPY_UTF8_ASCII_TRUNCATE(1, '\0');
  STRNCPY_UTF8_ASCII_TRUNCATE(3, 'A', 'A', 'A', 'A');

#undef STRNCPY_UTF8_ASCII_TRUNCATE
}

TEST(string, StrCopyUTF8_TruncateEncoding)
{
  /* Ensure copying one byte less than the code-point results in it being ignored entirely. */
#define STRNCPY_UTF8_TRUNCATE(byte_size, ...) \
  { \
    const char src[] = {__VA_ARGS__, 0}; \
    EXPECT_EQ(BLI_str_utf8_size_or_error(src), byte_size); \
    char dst[sizeof(src)]; \
    memset(dst, 0xff, sizeof(dst)); \
    STRNCPY_UTF8(dst, src); \
    EXPECT_EQ(strlen(dst), sizeof(dst) - 1); \
    EXPECT_STREQ(dst, src); \
    BLI_strncpy_utf8(dst, src, sizeof(dst) - 1); \
    EXPECT_STREQ(dst, ""); \
  }

  STRNCPY_UTF8_TRUNCATE(4, 0xf0, 0x90, 0x80, 0x80);
  STRNCPY_UTF8_TRUNCATE(3, 0xe0, 0xa0, 0x80);
  STRNCPY_UTF8_TRUNCATE(2, 0xc2, 0x80);
  STRNCPY_UTF8_TRUNCATE(1, 96);

#undef STRNCPY_UTF8_TRUNCATE
}

TEST(string, StrCopyUTF8_TruncateEncodingMulti)
{
#define STRNCPY_UTF8_TRUNC_EXPECT(src, dst_expect, dst_maxncpy) \
  { \
    char dst[dst_maxncpy + 1]; \
    dst[dst_maxncpy] = 0xff; \
    size_t len = BLI_strncpy_utf8_rlen(dst, src, dst_maxncpy); \
    EXPECT_EQ(len, strlen(dst)); \
    EXPECT_STREQ(dst, dst_expect); \
    EXPECT_EQ(dst[dst_maxncpy], 0xff); \
  }

  /* Single characters. */
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_1, STR_MB_ALPHA_1, 2);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_1, "", 1);

  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, STR_MB_ALPHA_2, 3);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, "", 2);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, "", 1);

  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, STR_MB_ALPHA_3, 4);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, "", 3);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, "", 2);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, "", 1);

  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, STR_MB_ALPHA_4, 5);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 4);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 3);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 2);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 1);

  /* Multiple characters. */
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2 STR_MB_ALPHA_2, STR_MB_ALPHA_2 STR_MB_ALPHA_2, 5);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2 STR_MB_ALPHA_2, STR_MB_ALPHA_2, 4);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2 STR_MB_ALPHA_2, STR_MB_ALPHA_2, 3);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, "", 2);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, "", 1);

  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3 STR_MB_ALPHA_3, STR_MB_ALPHA_3 STR_MB_ALPHA_3, 7);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3 STR_MB_ALPHA_3, STR_MB_ALPHA_3, 6);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3 STR_MB_ALPHA_3, STR_MB_ALPHA_3, 5);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3 STR_MB_ALPHA_3, STR_MB_ALPHA_3, 4);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3 STR_MB_ALPHA_3, "", 3);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3 STR_MB_ALPHA_3, "", 2);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3 STR_MB_ALPHA_3, "", 1);

  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, STR_MB_ALPHA_4 STR_MB_ALPHA_4, 9);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, STR_MB_ALPHA_4, 8);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, STR_MB_ALPHA_4, 7);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, STR_MB_ALPHA_4, 6);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, STR_MB_ALPHA_4, 5);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, "", 4);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, "", 3);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, "", 2);
  STRNCPY_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4 STR_MB_ALPHA_4, "", 1);

#undef STRNCPY_UTF8_TRUNC_EXPECT
}

TEST(string, StrCopyUTF8_TerminateEncodingEarly)
{
  /* A UTF8 sequence that has a null byte before the sequence ends.
   * Ensure the UTF8 sequence does not step over the null byte. */
#define STRNCPY_UTF8_TERMINATE_EARLY(byte_size, ...) \
  { \
    char src[] = {__VA_ARGS__, 0}; \
    EXPECT_EQ(BLI_str_utf8_size_or_error(src), byte_size); \
    char dst[sizeof(src)]; \
    memset(dst, 0xff, sizeof(dst)); \
    STRNCPY_UTF8(dst, src); \
    EXPECT_EQ(strlen(dst), sizeof(dst) - 1); \
    EXPECT_STREQ(dst, src); \
    for (int i = sizeof(dst) - 1; i > 1; i--) { \
      src[i] = '\0'; \
      memset(dst, 0xff, sizeof(dst)); \
      const int dst_copied = STRNCPY_UTF8_RLEN(dst, src); \
      EXPECT_STREQ(dst, src); \
      EXPECT_EQ(strlen(dst), i); \
      EXPECT_EQ(dst_copied, i); \
    } \
  }

  STRNCPY_UTF8_TERMINATE_EARLY(4, 0xf0, 0x90, 0x80, 0x80);
  STRNCPY_UTF8_TERMINATE_EARLY(3, 0xe0, 0xa0, 0x80);
  STRNCPY_UTF8_TERMINATE_EARLY(2, 0xc2, 0x80);
  STRNCPY_UTF8_TERMINATE_EARLY(1, 96);

#undef STRNCPY_UTF8_TERMINATE_EARLY
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_utf8_as_utf32
 * \{ */

/**
 * Check `str` converts to `expect` and the length functions agree with the converted length.
 */
static void str_utf8_as_utf32_expect(const char *str, const Span<char32_t> expect)
{
  const size_t str_len = strlen(str);
  size_t len_bytes = 0;
  EXPECT_EQ(BLI_strlen_utf8_ex(str, &len_bytes), expect.size());
  EXPECT_EQ(len_bytes, str_len);

  /* Include the nil terminator so a trailing incomplete sequence isn't treated as cut off. */
  len_bytes = 0;
  EXPECT_EQ(BLI_strnlen_utf8_ex(str, str_len + 1, &len_bytes), expect.size());
  EXPECT_EQ(len_bytes, str_len);

  EXPECT_EQ(BLI_str_utf8_offset_to_index(str, str_len, int(str_len)), int(expect.size()));

  /* Convert with room for each byte to be a character (the most possible),
   * so extra characters aren't hidden by the buffer size, with a guard element after it. */
  const char32_t guard = 0xffffffff;
  std::u32string dst(str_len + 2, guard);
  const size_t dst_len = BLI_str_utf8_as_utf32(dst.data(), str, str_len + 1);
  EXPECT_EQ(dst_len, expect.size());
  EXPECT_EQ(dst.substr(0, dst_len), std::u32string(expect.begin(), expect.end()));
  EXPECT_EQ(dst[dst_len], 0);
  EXPECT_EQ(dst.back(), guard);
}

/** Wrap #str_utf8_as_utf32_expect so failures report the caller's line & string. */
#define STR_UTF8_AS_UTF32_EXPECT(str, ...) \
  { \
    SCOPED_TRACE(#str); \
    str_utf8_as_utf32_expect(str, __VA_ARGS__); \
  } \
  ((void)0)

TEST(string, StrUTF8AsUTF32)
{
  /* Each invalid byte is used as a code-point. */

  /* clang-format off */

  /* Empty. */
  STR_UTF8_AS_UTF32_EXPECT("", {});
  /* Valid. */
  STR_UTF8_AS_UTF32_EXPECT("A" "\xc3\xb1", {'A', 0xf1});
  STR_UTF8_AS_UTF32_EXPECT("\xf0\x9f\x98\x80" "A", {0x1f600, 'A'});
  /* Lead byte without a continuation byte. */
  STR_UTF8_AS_UTF32_EXPECT("\xc3" "A", {0xc3, 'A'});
  /* Continuation byte without a lead byte. */
  STR_UTF8_AS_UTF32_EXPECT("\x80" "B", {0x80, 'B'});
  /* Sequence cut short by the end of the string. */
  STR_UTF8_AS_UTF32_EXPECT("A" "\xe2\x98", {'A', 0xe2, 0x98});
  /* Sequence cut short by an invalid byte. */
  STR_UTF8_AS_UTF32_EXPECT("\xf0\x9f" "A", {0xf0, 0x9f, 'A'});
  /* Non-standard 5 & 6 byte lead bytes cut short. */
  STR_UTF8_AS_UTF32_EXPECT("\xf8" "A", {0xf8, 'A'});
  STR_UTF8_AS_UTF32_EXPECT("\xfc\x80" "A", {0xfc, 0x80, 'A'});
  /* Invalid byte followed by a valid sequence. */
  STR_UTF8_AS_UTF32_EXPECT("\xc3" "\xc3\xb1", {0xc3, 0xf1});
  /* Consecutive continuation bytes. */
  STR_UTF8_AS_UTF32_EXPECT("\x80" "\x80" "\x80", {0x80, 0x80, 0x80});
  /* Bytes which never start a sequence. */
  STR_UTF8_AS_UTF32_EXPECT("\xff" "\xfe" "A", {0xff, 0xfe, 'A'});

  /* clang-format on */

  /* Output limited by the buffer size. */
  {
    char32_t dst[3];
    EXPECT_EQ(BLI_str_utf8_as_utf32(dst, "\x80\x80\x80\x80", ARRAY_SIZE(dst)), 2);
    EXPECT_EQ(std::u32string(dst, ARRAY_SIZE(dst)), (std::u32string{0x80, 0x80, 0}));
  }
}

#undef STR_UTF8_AS_UTF32_EXPECT

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_utf32_as_utf8
 * \{ */

TEST(string, StrUTF32AsUTF8_Truncate)
{
#define STR_UTF32_AS_UTF8_TRUNC_EXPECT(src, dst_expect, dst_maxncpy) \
  { \
    char dst[dst_maxncpy + 1]; \
    dst[dst_maxncpy] = 0xff; \
    size_t len = BLI_str_utf32_as_utf8(MutableCStr(dst, dst_maxncpy), src); \
    EXPECT_EQ(len, strlen(dst)); \
    EXPECT_STREQ(dst, dst_expect); \
    EXPECT_EQ(dst[dst_maxncpy], 0xff); \
  }

  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"A", STR_MB_ALPHA_1, 2);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"A", "", 1);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"AA", STR_MB_ALPHA_1, 2);

  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\xaa", STR_MB_ALPHA_2, 3);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\xaa", "", 2);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\xaa", "", 1);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\xaa\xaa", STR_MB_ALPHA_2, 4);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\xaa\xaa", STR_MB_ALPHA_2, 3);

  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x800", STR_MB_ALPHA_3, 4);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x800", "", 3);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x800\x800", STR_MB_ALPHA_3, 6);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x800\x800", STR_MB_ALPHA_3, 4);

  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x10000", STR_MB_ALPHA_4, 5);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x10000", "", 4);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x10000\x10000", STR_MB_ALPHA_4, 8);
  STR_UTF32_AS_UTF8_TRUNC_EXPECT(U"\x10000\x10000", STR_MB_ALPHA_4, 5);

#undef STR_UTF32_AS_UTF8_TRUNC_EXPECT
}

TEST(string, StrUTF32AsUTF8_AboveMax)
{
  /* Code-points above `U+10FFFF` are written as `U+FFFD`. */
  const char32_t src[] = {0x10ffff, 0x110000, 0x7fffffff, 0};
  char dst[16];
  EXPECT_EQ(BLI_str_utf32_as_utf8(dst, src), 10);
  EXPECT_STREQ(dst, "\xf4\x8f\xbf\xbf\xef\xbf\xbd\xef\xbf\xbd");
  EXPECT_EQ(BLI_str_utf32_as_utf8_len(src), 10);
}

TEST(string, StrUTF32AsUTF8_Surrogates)
{
  /* UTF16 surrogates are written as `U+FFFD`. */
  const char32_t src[] = {0xd7ff, 0xd800, 0xdfff, 0xe000, 0};
  char dst[16];
  EXPECT_EQ(BLI_str_utf32_as_utf8(dst, src), 12);
  EXPECT_STREQ(dst, "\xed\x9f\xbf\xef\xbf\xbd\xef\xbf\xbd\xee\x80\x80");
  EXPECT_EQ(BLI_str_utf32_as_utf8_len(src), 12);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_utf32_char_is_valid
 * \{ */

TEST(string, StrUTF32CharIsValid)
{
  EXPECT_TRUE(BLI_str_utf32_char_is_valid(0x0));
  EXPECT_TRUE(BLI_str_utf32_char_is_valid(0xd7ff));
  EXPECT_FALSE(BLI_str_utf32_char_is_valid(0xd800));
  EXPECT_FALSE(BLI_str_utf32_char_is_valid(0xdfff));
  EXPECT_TRUE(BLI_str_utf32_char_is_valid(0xe000));
  EXPECT_TRUE(BLI_str_utf32_char_is_valid(0x10ffff));
  EXPECT_FALSE(BLI_str_utf32_char_is_valid(0x110000));
  EXPECT_FALSE(BLI_str_utf32_char_is_valid(0xffffffff));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_strncpy_wchar_as_utf8
 * \{ */

TEST(string, StrCopyWCharAsUTF8_Truncate)
{
  /* Characters above `U+FFFF` are not tested as `wchar_t` is 16-bit on WIN32. */
#define STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(src, dst_expect, dst_maxncpy) \
  { \
    char dst[dst_maxncpy + 1]; \
    dst[dst_maxncpy] = 0xff; \
    size_t len = BLI_strncpy_wchar_as_utf8(MutableCStr(dst, dst_maxncpy), src); \
    EXPECT_EQ(len, strlen(dst)); \
    EXPECT_STREQ(dst, dst_expect); \
    EXPECT_EQ(dst[dst_maxncpy], 0xff); \
  }

  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"A", STR_MB_ALPHA_1, 2);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"A", "", 1);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"AA", STR_MB_ALPHA_1, 2);

  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\xaa", STR_MB_ALPHA_2, 3);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\xaa", "", 2);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\xaa\xaa", STR_MB_ALPHA_2, 4);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\xaa\xaa", STR_MB_ALPHA_2, 3);

  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\x800", STR_MB_ALPHA_3, 4);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\x800", "", 3);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\x800\x800", STR_MB_ALPHA_3, 6);
  STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT(L"\x800\x800", STR_MB_ALPHA_3, 4);

#undef STRNCPY_WCHAR_AS_UTF8_TRUNC_EXPECT
}

TEST(string, StrCopyWCharAsUTF8_UnpairedSurrogates)
{
  /* Unpaired surrogates are written as `U+FFFD`. */
  const wchar_t src[] = {0xd83d, L'A', 0xde00, 0};
  char dst[8];
  EXPECT_EQ(BLI_strncpy_wchar_as_utf8(dst, src), 7);
  EXPECT_STREQ(dst, "\xef\xbf\xbd\x41\xef\xbf\xbd");
  EXPECT_EQ(BLI_wstrlen_utf8(src), 7);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_snprintf_utf8
 * \{ */

TEST(string, StrPrintfUTF8_ASCII)
{
#define SNPRINTF_UTF8_ASCII(...) \
  { \
    const char src[] = {__VA_ARGS__, 0}; \
    char dst[sizeof(src)]; \
    memset(dst, 0xff, sizeof(dst)); \
    SNPRINTF_UTF8(dst, "%s", src); \
    EXPECT_EQ(strlen(dst), sizeof(dst) - 1); \
    EXPECT_STREQ(dst, src); \
  }

  SNPRINTF_UTF8_ASCII('a');
  SNPRINTF_UTF8_ASCII('a', 'b', 'c');

#undef SNPRINTF_UTF8_ASCII
}

TEST(string, StrPrintfUTF8_TerminateEncodingEarly)
{
  /* A UTF8 sequence that has a null byte before the sequence ends.
   * Ensure the UTF8 sequence does not step over the null byte. */
#define SNPRINTF_UTF8_TERMINATE_EARLY(byte_size, ...) \
  { \
    char src[] = {__VA_ARGS__, 0}; \
    EXPECT_EQ(BLI_str_utf8_size_or_error(src), byte_size); \
    char dst[sizeof(src)]; \
    memset(dst, 0xff, sizeof(dst)); \
    SNPRINTF_UTF8(dst, "%s", src); \
    EXPECT_EQ(strlen(dst), sizeof(dst) - 1); \
    EXPECT_STREQ(dst, src); \
    for (int i = sizeof(dst) - 1; i > 1; i--) { \
      src[i] = '\0'; \
      memset(dst, 0xff, sizeof(dst)); \
      const int dst_copied = SNPRINTF_UTF8_RLEN(dst, "%s", src); \
      EXPECT_STREQ(dst, src); \
      EXPECT_EQ(strlen(dst), i); \
      EXPECT_EQ(dst_copied, i); \
    } \
  }

  SNPRINTF_UTF8_TERMINATE_EARLY(4, 0xf0, 0x90, 0x80, 0x80);
  SNPRINTF_UTF8_TERMINATE_EARLY(3, 0xe0, 0xa0, 0x80);
  SNPRINTF_UTF8_TERMINATE_EARLY(2, 0xc2, 0x80);
  SNPRINTF_UTF8_TERMINATE_EARLY(1, 96);

#undef STRNCPY_UTF8_TERMINATE_EARLY
}

TEST(string, StrPrintfUTF8_TruncateEncodingMulti)
{
#define SNPRINTF_UTF8_TRUNC_EXPECT(src, dst_expect, dst_maxncpy) \
  { \
    char dst[dst_maxncpy + 1]; \
    dst[dst_maxncpy] = 0xff; \
    size_t len = BLI_snprintf_utf8_rlen(dst, dst_maxncpy, "%s", src); \
    EXPECT_EQ(len, strlen(dst)); \
    EXPECT_STREQ(dst, dst_expect); \
    EXPECT_EQ(dst[dst_maxncpy], 0xff); \
  }

  /* Single characters. */
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_1, STR_MB_ALPHA_1, 2);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_1, "", 1);

  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, STR_MB_ALPHA_2, 3);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, "", 2);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_2, "", 1);

  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, STR_MB_ALPHA_3, 4);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, "", 3);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, "", 2);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_3, "", 1);

  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, STR_MB_ALPHA_4, 5);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 4);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 3);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 2);
  SNPRINTF_UTF8_TRUNC_EXPECT(STR_MB_ALPHA_4, "", 1);

#undef STRNCPY_UTF8_TRUNC_EXPECT
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_utf8_offset_from_index
 * \{ */

TEST(string, Utf8OffsetFromIndex_ClampedIndex)
{
  /* Ensure an index that exceeds the number of multi-byte characters in the
   * string has the same behavior as an index which is clamped by the number of code-points. */
  const char *test_strings[] = {
      "",
      "TEST",
      STR_MB_ALPHA_1,
      STR_MB_ALPHA_2,
      STR_MB_ALPHA_3,
      STR_MB_ALPHA_4,
      STR_MB_ALPHA_1 STR_MB_ALPHA_2 STR_MB_ALPHA_3 STR_MB_ALPHA_4,
      STR_MB_ALPHA_4 STR_MB_ALPHA_3 STR_MB_ALPHA_2 STR_MB_ALPHA_1,
  };
  for (int i = 0; i < ARRAY_SIZE(test_strings); i++) {
    const char *str = test_strings[i];
    const size_t str_len = strlen(str);
    const int str_len_utf8 = BLI_strlen_utf8(str);

    const int str_offset = BLI_str_utf8_offset_from_index(str, str_len, str_len_utf8);
    EXPECT_EQ(BLI_str_utf8_offset_from_index(str, str_len, str_len_utf8 + 1), str_offset);
    EXPECT_EQ(BLI_str_utf8_offset_from_index(str, str_len, str_len_utf8 + 10), str_offset);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_find_prev_char_utf8
 * \{ */

TEST(string, StrFindPrevCharUTF8)
{
  const char *str = STR_MB_ALPHA_1 STR_MB_ALPHA_2 STR_MB_ALPHA_3;
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str + 6, str), str + 3);
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str + 5, str), str + 3);
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str + 3, str), str + 1);
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str + 2, str), str + 1);
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str + 1, str), str);
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str, str), str);
}

TEST(string, StrFindPrevCharUTF8_ContinuationOnly)
{
  /* Invalid UTF8, starts with continuation bytes. */
  const char str[] = {char(0x80), char(0x80), 'A', 0};
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str + 2, str), str);
  EXPECT_EQ(BLI_str_find_prev_char_utf8(str + 1, str), str);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_utf8_as_unicode_step_safe
 * \{ */

static size_t utf8_as_char32(const char *str, const char str_len, char32_t *r_result)
{
  size_t i = 0, result_len = 0;
  while ((i < str_len) && (str[i] != '\0')) {
    r_result[result_len++] = BLI_str_utf8_as_unicode_step_safe(str, str_len, &i);
  }
  return i;
}

template<size_t Size, size_t SizeWithPadding>
void utf8_as_char32_test_compare_with_pad_bytes(const char utf8_src[Size])
{
  char utf8_src_with_pad[SizeWithPadding] = {0};

  memcpy(utf8_src_with_pad, utf8_src, Size);

  char32_t unicode_dst_a[Size], unicode_dst_b[Size];

  memset(unicode_dst_a, 0xff, sizeof(unicode_dst_a));
  const size_t index_a = utf8_as_char32(utf8_src, Size, unicode_dst_a);

  /* Test with padded and un-padded size,
   * to ensure that extra available space doesn't yield a different result. */
  for (int pass = 0; pass < 2; pass++) {
    memset(unicode_dst_b, 0xff, sizeof(unicode_dst_b));
    const size_t index_b = utf8_as_char32(
        utf8_src_with_pad, pass ? Size : SizeWithPadding, unicode_dst_b);

    /* Check the resulting content matches. */
    EXPECT_EQ_ARRAY(unicode_dst_a, unicode_dst_b, Size);
    /* Check the index of the source strings match. */
    EXPECT_EQ(index_a, index_b);
  }
}

template<size_t Size> void utf8_as_char32_test_compare(const char utf8_src[Size])
{
  /* Note that 5 is a little arbitrary,
   * chosen since it's the maximum length of multi-byte character + 1
   * to account for any errors that read past null bytes. */
  utf8_as_char32_test_compare_with_pad_bytes<Size, Size + 1>(utf8_src);
  utf8_as_char32_test_compare_with_pad_bytes<Size, Size + 5>(utf8_src);
}

template<size_t Size> void utf8_as_char32_test_at_buffer_size()
{
  char utf8_src[Size];

  /* Test uniform bytes, also with offsets ascending & descending. */
  for (int i = 0; i <= 0xff; i++) {
    memset(utf8_src, i, sizeof(utf8_src));
    utf8_as_char32_test_compare<Size>(utf8_src);

    /* Offset trailing bytes up and down in steps of 1, 2, 4 .. etc. */
    if (Size > 1) {
      for (int mul = 1; mul < 256; mul *= 2) {
        for (int ofs = 1; ofs < int(Size); ofs++) {
          utf8_src[ofs] = char(i + (ofs * mul));
        }
        utf8_as_char32_test_compare<Size>(utf8_src);

        for (int ofs = 1; ofs < int(Size); ofs++) {
          utf8_src[ofs] = char(i - (ofs * mul));
        }
        utf8_as_char32_test_compare<Size>(utf8_src);
      }
    }
  }

  /* Random bytes. */
  RNG *rng = BLI_rng_new(1);
  for (int i = 0; i < 256; i++) {
    BLI_rng_get_char_n(rng, utf8_src, sizeof(utf8_src));
    utf8_as_char32_test_compare<Size>(utf8_src);
  }
  BLI_rng_free(rng);
}

TEST(string, Utf8AsUnicode_5And6Bytes)
{
  /* RFC-3629 limits sequences to 4 bytes. */
  const char *str_5 = "\xf8\x88\x80\x80\x80";
  const char *str_6 = "\xfc\x84\x80\x80\x80\x80";
  EXPECT_EQ(BLI_str_utf8_size_or_error(str_5), -1);
  EXPECT_EQ(BLI_str_utf8_size_or_error(str_6), -1);
  EXPECT_EQ(BLI_str_utf8_size_safe(str_5), 1);
  EXPECT_EQ(BLI_str_utf8_size_safe(str_6), 1);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error(str_5), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error(str_6), BLI_UTF8_ERR);
}

TEST(string, Utf8AsUnicode_RFC3629)
{
  /* Boundaries of each valid range. */
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xc2\x80"), 0x80);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xe0\xa0\x80"), 0x800);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xed\x9f\xbf"), 0xd7ff);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xee\x80\x80"), 0xe000);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xf0\x90\x80\x80"), 0x10000);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xf4\x8f\xbf\xbf"), 0x10ffff);

  /* Overlong forms of `/` & the largest overlong form for each length. */
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xc0\xaf"), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xe0\x80\xaf"), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xf0\x80\x80\xaf"), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xc1\xbf"), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xe0\x9f\xbf"), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xf0\x8f\xbf\xbf"), BLI_UTF8_ERR);

  /* UTF16 surrogates. */
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xed\xa0\x80"), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xed\xbf\xbf"), BLI_UTF8_ERR);

  /* Above U+10FFFF. */
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xf4\x90\x80\x80"), BLI_UTF8_ERR);
  EXPECT_EQ(BLI_str_utf8_as_unicode_or_error("\xf7\xbf\xbf\xbf"), BLI_UTF8_ERR);

  /* Stepping over an error falls back to Latin1, one byte at a time. */
  const char *str = "\xed\xa0\x80";
  size_t index = 0;
  EXPECT_EQ(BLI_str_utf8_as_unicode_step_or_error(str, 3, &index), BLI_UTF8_ERR);
  EXPECT_EQ(index, 0);
  EXPECT_EQ(BLI_str_utf8_as_unicode_step_safe(str, 3, &index), 0xed);
  EXPECT_EQ(index, 1);
}

TEST(string, Utf8DecodeAndSize_MatchesInvalidByte)
{
  /* The decoders & size functions must accept exactly what #BLI_str_utf8_invalid_byte accepts.
   * Test each side of the range limits for the second byte & of the continuation byte range
   * for the bytes after it, for every lead byte. */
  const uchar second[] = {0x00, 0x7f, 0x80, 0x8f, 0x90, 0x9f, 0xa0, 0xbf, 0xc0};
  const uchar trailing[] = {0x00, 0x7f, 0x80, 0xbf, 0xc0};
  for (int a = 1; a < 256; a++) {
    for (const uchar b : second) {
      for (const uchar c : trailing) {
        for (const uchar d : trailing) {
          SCOPED_TRACE(testing::Message()
                       << std::hex << a << " " << int(b) << " " << int(c) << " " << int(d));
          const char str[] = {char(a), char(b), char(c), char(d), '\0'};
          const size_t str_len = strlen(str);
          size_t index = 0;
          const uint result = BLI_str_utf8_as_unicode_step_or_error(str, str_len, &index);
          const bool is_valid = result != BLI_UTF8_ERR;
          ASSERT_EQ(BLI_str_utf8_as_unicode_or_error(str), result);
          ASSERT_EQ(BLI_str_utf8_invalid_byte(str, is_valid ? index : str_len), is_valid ? -1 : 0);
          ASSERT_EQ(BLI_str_utf8_size_or_error(str), is_valid ? int(index) : -1);
          ASSERT_EQ(BLI_str_utf8_size_safe(str), is_valid ? int(index) : 1);
          if (is_valid) {
            /* Re-encoding gives back the same bytes, which wouldn't be the case for
             * overlong forms, UTF16 surrogates or code-points above `U+10FFFF`. */
            char str_encoded[BLI_UTF8_MAX];
            ASSERT_EQ(BLI_str_utf8_from_unicode(result, str_encoded), index);
            ASSERT_EQ(memcmp(str_encoded, str, index), 0);
          }
          /* Counting steps over invalid bytes one at a time, like the decoders. */
          const size_t len = size_t(BLI_str_utf8_offset_to_index(str, str_len, int(str_len)));
          size_t len_bytes;
          ASSERT_EQ(BLI_strlen_utf8_ex(str, &len_bytes), len);
          ASSERT_EQ(len_bytes, str_len);
          ASSERT_EQ(BLI_strnlen_utf8(str, str_len + 1), len);
        }
      }
    }
  }
}

TEST(string, Utf8AsUnicodeStep)
{

  /* Run tests at different buffer sizes. */
  utf8_as_char32_test_at_buffer_size<1>();
  utf8_as_char32_test_at_buffer_size<2>();
  utf8_as_char32_test_at_buffer_size<3>();
  utf8_as_char32_test_at_buffer_size<4>();
  utf8_as_char32_test_at_buffer_size<5>();
  utf8_as_char32_test_at_buffer_size<6>();
  utf8_as_char32_test_at_buffer_size<7>();
  utf8_as_char32_test_at_buffer_size<8>();
  utf8_as_char32_test_at_buffer_size<9>();
  utf8_as_char32_test_at_buffer_size<10>();
  utf8_as_char32_test_at_buffer_size<11>();
  utf8_as_char32_test_at_buffer_size<12>();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf32_empty
 * \{ */

TEST(string, StrCursorStepNextUtf32Empty)
{
  const char32_t empty[] = U"";
  const size_t len = 0;
  int pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(empty, len, &pos));
  pos = 1;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(empty, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf32_single
 * \{ */

TEST(string, StrCursorStepNextUtf32Single)

{
  const char32_t single[] = U"0";
  const size_t len = 1;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(single, len, &pos) && pos == 1);
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(single, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf32_simple
 * \{ */

TEST(string, StrCursorStepNextUtf32Simple)
{
  const char32_t simple[] = U"012";
  const size_t len = 3;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(simple, len, &pos) && pos == 1);
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(simple, len, &pos) && pos == 2);
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(simple, len - 1, &pos));
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(simple, len, &pos) && pos == 3);
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(simple, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf32_allcombining
 * \{ */

TEST(string, StrCursorStepNextUtf32AllCombining)
{
  const char32_t allcombining[] = U"\u0300\u0300\u0300";
  const size_t len = 3;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(allcombining, len, &pos) && pos == 3);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(allcombining, len, &pos) && pos == 3);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(allcombining, len, &pos) && pos == 3);
  pos = 3;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(allcombining, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf32_complex
 * \{ */

TEST(string, StrCursorStepNextUtf32Complex)
{
  /* Combining character, "A", two combining characters, "B". */
  const char32_t complex[] = U"\u0300\u0041\u0300\u0320\u0042";
  const size_t len = 5;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(complex, len, &pos) && pos == 1);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(complex, len, &pos) && pos == 4);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(complex, len, &pos) && pos == 4);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(complex, len, &pos) && pos == 4);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(complex, len, &pos) && pos == 5);
  pos = 5;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(complex, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf32_invalid
 * \{ */

TEST(string, StrCursorStepNextUtf32Invalid)
{
  /* Latin1 "À", tab, carriage return, linefeed, separated by combining characters. */
  const char32_t invalid[] = U"\u00C0\u0300\u0009\u0300\u000D\u0300\u000A\u0300";
  const size_t len = 8;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 2);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 2);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 4);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 4);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 6);
  pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 6);
  pos = 6;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 8);
  pos = 7;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf32(invalid, len, &pos) && pos == 8);
  pos = 8;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf32(invalid, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf32_empty
 * \{ */

TEST(string, StrCursorStepPrevUtf32Empty)
{
  const char32_t empty[] = U"";
  const size_t len = 0;
  int pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf32(empty, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf32_single
 * \{ */

TEST(string, StrCursorStepPrevUtf32Single)
{
  const char32_t single[] = U"0";
  const size_t len = 1;
  int pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(single, len, &pos) && pos == 0);
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf32(single, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf32_simple
 * \{ */

TEST(string, StrCursorStepPrevUtf32Simple)
{
  const char32_t simple[] = U"012";
  const size_t len = 3;
  int pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(simple, len, &pos) && pos == 2);
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(simple, len, &pos) && pos == 1);
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(simple, len, &pos) && pos == 0);
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf32(simple, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf32_allcombining
 * \{ */

TEST(string, StrCursorStepPrevUtf32AllCombining)
{
  const char32_t allcombining[] = U"\u0300\u0300\u0300";
  const size_t len = 3;
  int pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(allcombining, len, &pos) && pos == 0);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(allcombining, len, &pos) && pos == 0);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(allcombining, len, &pos) && pos == 0);
  pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf32(allcombining, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf32_complex
 * \{ */

TEST(string, StrCursorStepPrevUtf32Complex)
{
  /* Combining character, "A", two combining characters, "B". */
  const char32_t complex[] = U"\u0300\u0041\u0300\u0320\u0042";
  const size_t len = 5;
  int pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(complex, len, &pos) && pos == 4);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(complex, len, &pos) && pos == 1);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(complex, len, &pos) && pos == 1);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(complex, len, &pos) && pos == 1);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(complex, len, &pos) && pos == 0);
  pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf32(complex, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf32_invalid
 * \{ */

TEST(string, StrCursorStepPrevUtf32Invalid)
{
  /* Latin1 "À", tab, carriage return, linefeed, separated by combining characters. */
  const char32_t invalid[] = U"\u00C0\u0300\u0009\u0300\u000D\u0300\u000A\u0300";
  const size_t len = 8;
  int pos = 8;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 6);
  pos = 7;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 6);
  pos = 6;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 4);
  pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 4);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 2);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 2);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 0);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos) && pos == 0);
  pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf32(invalid, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf8_empty
 * \{ */
TEST(string, StrCursorStepNextUtf8Empty)
{
  const char empty[] = "";
  const size_t len = 0;
  int pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(empty, len, &pos));
  pos = 1;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(empty, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf8_single
 * \{ */
TEST(string, StrCursorStepNextUtf8Single)
{
  const char single[] = "0";
  const size_t len = 1;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(single, len, &pos) && pos == 1);
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(single, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf8_simple
 * \{ */

TEST(string, StrCursorStepNextUtf8Simple)
{
  const char simple[] = "012";
  const size_t len = 3;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(simple, len, &pos) && pos == 1);
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(simple, len, &pos) && pos == 2);
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(simple, len - 1, &pos));
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(simple, len, &pos) && pos == 3);
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(simple, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf8_allcombining
 * \{ */

TEST(string, StrCursorStepNextUtf8AllCombining)
{
  const char allcombining[] = "\xCC\x80\xCC\x80\xCC\x80";
  const size_t len = 6;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(allcombining, len, &pos) && pos == 6);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(allcombining, len, &pos) && pos == 6);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(allcombining, len, &pos) && pos == 6);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(allcombining, len, &pos) && pos == 6);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(allcombining, len, &pos) && pos == 6);
  pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(allcombining, len, &pos) && pos == 6);
  pos = 6;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(allcombining, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf8_complex
 * \{ */

TEST(string, StrCursorStepNextUtf8AllComplex)
{
  /* Combining character, "A", "©", two combining characters, "B". */
  const char complex[] = "\xCC\x80\x41\xC2\xA9\xCC\x80\xCC\xA0\x42";
  const size_t len = 10;
  int pos = 0;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 2);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 2);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 3);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 9);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 9);
  pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 9);
  pos = 6;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 9);
  pos = 7;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 9);
  pos = 8;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 9);
  pos = 9;
  EXPECT_TRUE(BLI_str_cursor_step_next_utf8(complex, len, &pos) && pos == 10);
  pos = 10;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(complex, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_next_utf8_invalid
 * \{ */

TEST(string, StrCursorStepNextUtf8Invalid)
{
  /* Latin1 "À", combining, tab, carriage return, linefeed, combining. */
  const char invalid[] = "\xC0\xCC\x80\x09\x0D\x0A\xCC\x80";
  const size_t len = 8;
  int pos = 0;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 3);
  pos = 1;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 3);
  pos = 2;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 3);
  pos = 3;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 4);
  pos = 4;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 5);
  pos = 5;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 8);
  pos = 6;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 8);
  pos = 7;
  EXPECT_EQ(BLI_str_cursor_step_next_utf8(invalid, len, &pos) ? pos : -1, 8);
  pos = 8;
  EXPECT_FALSE(BLI_str_cursor_step_next_utf8(invalid, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf8_empty
 * \{ */

TEST(string, StrCursorStepPrevUtf8Empty)
{
  const char empty[] = "";
  const size_t len = 0;
  int pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf8(empty, len, &pos));
  pos = 1;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf8(empty, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf8_single
 * \{ */

TEST(string, StrCursorStepPrevUtf8Single)
{
  const char single[] = "0";
  const size_t len = 1;
  int pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(single, len, &pos) && pos == 0);
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf8(single, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf8_single
 * \{ */

TEST(string, StrCursorStepPrevUtf8Simple)
{
  const char simple[] = "012";
  const size_t len = 3;
  int pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(simple, len, &pos) && pos == 2);
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(simple, len, &pos) && pos == 1);
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(simple, len, &pos) && pos == 0);
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf8(simple, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf8_allcombining
 * \{ */

TEST(string, StrCursorStepPrevUtf8AllCombining)
{
  const char allcombining[] = "\xCC\x80\xCC\x80\xCC\x80";
  const size_t len = 6;
  int pos = 6;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(allcombining, len, &pos) && pos == 0);
  pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(allcombining, len, &pos) && pos == 0);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(allcombining, len, &pos) && pos == 0);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(allcombining, len, &pos) && pos == 0);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(allcombining, len, &pos) && pos == 0);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(allcombining, len, &pos) && pos == 0);
  pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf8(allcombining, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf8_complex
 * \{ */

TEST(string, StrCursorStepPrevUtf8Complex)
{
  /* Combining character, "A", "©", two combining characters, "B". */
  const char complex[] = "\xCC\x80\x41\xC2\xA9\xCC\x80\xCC\xA0\x42";
  const size_t len = 10;
  int pos = 10;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 9);
  pos = 9;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 3);
  pos = 8;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 3);
  pos = 7;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 3);
  pos = 6;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 3);
  pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 3);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 3);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 2);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 0);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(complex, len, &pos) && pos == 0);
  pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf8(complex, len, &pos));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Test #BLI_str_cursor_step_prev_utf8_invalid
 * \{ */

TEST(string, StrCursorStepPrevUtf8Invalid)
{
  /* Latin1 "À", combining, tab, carriage return, linefeed, combining. */
  const char invalid[] = "\xC0\xCC\x80\x09\x0D\x0A\xCC\x80";
  const size_t len = 8;
  int pos = 8;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 5);
  pos = 7;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 5);
  pos = 6;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 5);
  pos = 5;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 4);
  pos = 4;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 3);
  pos = 3;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 0);
  pos = 2;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 0);
  pos = 1;
  EXPECT_TRUE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos) && pos == 0);
  pos = 0;
  EXPECT_FALSE(BLI_str_cursor_step_prev_utf8(invalid, len, &pos));
}

/** \} */

}  // namespace blender
