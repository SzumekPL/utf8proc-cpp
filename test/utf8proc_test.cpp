#undef NDEBUG // keep asserts in Release builds
#include <utf8proc.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif

// The wrapper must behave exactly like the C API, above all on bad input. utf8proc does not use errno: the returned
// number and the bytes are all there is to compare.
// Deliberate differences (fixes):
//  1. A NUL byte is a character. utf8proc_NFC and its four sisters stop at the first one; utf8proc_map does not, and
//     is what they are compared with.
//  2. map() takes linear time on a long run of combining marks, where utf8proc_map takes quadratic time.
//  3. encode() refuses surrogates and values above U+10FFFF; utf8proc_encode_char writes invalid UTF-8 for the first
//     and returns 0 for the second.
//  4. With a form, map() and nfkcCasefold() give normalized text, the same one for canonically equivalent texts. C
//     leaves marks in the wrong order around a removed control character, and folds U+0345 (a mark that folds to a
//     letter) before it sorts. They are compared with raw C passes in the right order: cCorrect.
//  5. CodePoints, Graphemes and displayWidth give U+FFFD for each invalid byte and go on; C has only an error.

namespace {

using utf8::errc;
using utf8::Form;
using utf8::Newlines;
using utf8::Options;
using utf8::Unassigned;
using namespace std::string_literals;

int compared = 0, errors = 0;

const utf8proc_uint8_t* raw(std::string_view s) { return reinterpret_cast<const utf8proc_uint8_t*>(s.data()); }
utf8proc_ssize_t length(std::string_view s) { return static_cast<utf8proc_ssize_t>(s.size()); }
utf8proc_int32_t cInt(char32_t c) { return static_cast<utf8proc_int32_t>(c); }

// ---- Raw C ----

struct CResult {
    utf8proc_ssize_t code; // the length or a negative error
    std::string text;
};

CResult take(utf8proc_ssize_t n, utf8proc_uint8_t* p)
{
    CResult r{n, n < 0 ? "" : std::string(reinterpret_cast<const char*>(p), static_cast<std::size_t>(n))};
    utf8proc_free(p);
    return r;
}

CResult cMap(std::string_view s, unsigned options, utf8proc_custom_func f = nullptr)
{
    utf8proc_uint8_t* p = nullptr;
    const utf8proc_ssize_t n =
        utf8proc_map_custom(raw(s), length(s), &p, static_cast<utf8proc_option_t>(options), f, nullptr);
    return take(n, p);
}

int corrected = 0; // texts for which difference 4 matters

CResult cCorrect(std::string_view s, unsigned options)
{
    CResult r = cMap(s, options);
    if (!(options & (UTF8PROC_COMPOSE | UTF8PROC_DECOMPOSE)))
        return r;
    const unsigned form = options & (UTF8PROC_COMPOSE | UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT);
    const unsigned unassigned = options & (UTF8PROC_STRIPNA | UTF8PROC_REJECTNA);
    CResult next{length(s), std::string(s)};
    if (options & UTF8PROC_STRIPCC) // all the cleaning: C joins CR LF after it has removed what stood between them
        next = cMap(s, (options & ~(form | UTF8PROC_CASEFOLD)) | UTF8PROC_DECOMPOSE);
    if (options & UTF8PROC_CASEFOLD && next.code >= 0)
        next = cMap(next.text, unassigned | UTF8PROC_DECOMPOSE);
    if (next.code >= 0)
        next = cMap(next.text, options);
    assert(next.code < 0 ? next.code == r.code : r.code >= 0);
    corrected += next.text != r.text;
    // Without a folded iota subscript it is what C gives in one call, only normalized.
    const std::string nfd = cMap(s, UTF8PROC_DECOMPOSE).text;
    if (r.code >= 0 && !(options & UTF8PROC_CASEFOLD && nfd.find("\xCD\x85") != std::string::npos))
        assert(next.text == cMap(r.text, form).text);
    if (next.text != r.text) // and it differs only where control characters were removed
        assert(options & (UTF8PROC_CASEFOLD | UTF8PROC_STRIPCC));
    return next;
}

// The code points by utf8proc_iterate, U+FFFD for a bad byte (difference 5).
std::u32string cPoints(std::string_view s, std::size_t* firstBad = nullptr)
{
    std::u32string all;
    if (firstBad)
        *firstBad = s.size();
    for (std::size_t i = 0; i < s.size();) {
        utf8proc_int32_t c = 0;
        const utf8proc_ssize_t n = utf8proc_iterate(raw(s) + i, length(s) - static_cast<utf8proc_ssize_t>(i), &c);
        if (n < 0 && firstBad && *firstBad == s.size())
            *firstBad = i;
        all += n < 0 ? U'\xFFFD' : static_cast<char32_t>(c);
        i += n < 0 ? 1 : static_cast<std::size_t>(n);
    }
    return all;
}

std::string cEncode(const std::u32string& s)
{
    std::string all;
    for (const char32_t c : s) {
        utf8proc_uint8_t b[4];
        const auto n = static_cast<std::size_t>(utf8proc_encode_char(cInt(c), b));
        all.append(reinterpret_cast<const char*>(b), n);
    }
    return all;
}

// utf8proc_map with CHARBOUND puts 0xFF before each cluster. `s` must be valid.
std::vector<std::string> cGraphemes(std::string_view s)
{
    const CResult r = cMap(s, UTF8PROC_CHARBOUND);
    assert(r.code >= 0);
    std::vector<std::string> all;
    for (const char c : r.text)
        if (c == '\xFF')
            all.emplace_back();
        else
            all.back() += c;
    return all;
}

// ---- Comparisons ----

void same(const utf8::Result<std::string>& r, const CResult& c)
{
    ++compared;
    assert(r.has_value() == (c.code >= 0));
    if (r) {
        assert(*r == c.text);
        return;
    }
    const utf8::Error& e = r.error();
    assert(e.code.category() == utf8::category() && e.code.value() == c.code);
    assert(e.message == utf8proc_errmsg(c.code) && e.message == e.code.message());
    ++errors;
}

void sameForms(std::string_view s)
{
    constexpr unsigned stable = UTF8PROC_STABLE;
    same(utf8::nfc(s), cMap(s, stable | UTF8PROC_COMPOSE));
    same(utf8::nfd(s), cMap(s, stable | UTF8PROC_DECOMPOSE));
    same(utf8::nfkc(s), cMap(s, stable | UTF8PROC_COMPOSE | UTF8PROC_COMPAT));
    same(utf8::nfkd(s), cMap(s, stable | UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT));
    same(utf8::nfkcCasefold(s),
         cCorrect(s, stable | UTF8PROC_COMPOSE | UTF8PROC_COMPAT | UTF8PROC_CASEFOLD | UTF8PROC_IGNORE));
}

void sameCase(std::string_view s)
{
    same(utf8::toUpper(s), cMap(s, 0, [](utf8proc_int32_t c, void*) { return utf8proc_toupper(c); }));
    same(utf8::toLower(s), cMap(s, 0, [](utf8proc_int32_t c, void*) { return utf8proc_tolower(c); }));
    const auto title = utf8::toTitle(s); // C has no title case of a text: only the error is compared
    const CResult c = cMap(s, 0);
    assert(title.has_value() == (c.code >= 0));
    if (!title)
        same(title, c);
}

void sameParts(std::string_view s)
{
    std::size_t bad = 0;
    const std::u32string points = cPoints(s, &bad);
    assert(utf8::validPrefix(s) == bad);
    assert(utf8::isValid(s) == (bad == s.size()) && utf8::isValid(s) == (cMap(s, 0).code >= 0));

    const utf8::CodePoints range(s);
    assert(std::u32string(range.begin(), range.end()) == points);

    std::string joined, repaired;
    std::vector<std::string> clusters;
    for (const std::string_view g : utf8::Graphemes(s)) {
        assert(g.data() == s.data() + joined.size() && !g.empty()); // a view into the text
        joined += g;
        clusters.push_back(cEncode(cPoints(g)));
    }
    assert(joined == s && clusters == cGraphemes(cEncode(points)));

    std::size_t width = 0;
    for (const char32_t c : points)
        width += static_cast<std::size_t>(utf8proc_charwidth(cInt(c)));
    assert(utf8::displayWidth(s) == width);
    compared += 5;
}

void sameAll(std::string_view s)
{
    sameForms(s);
    sameCase(s);
    sameParts(s);
}

// A new block of exactly the right size, so that ASan sees a read past its end (a std::string has a spare NUL).
void sameExact(std::string_view s)
{
    const std::vector<char> exact(s.begin(), s.end());
    sameAll({exact.data(), exact.size()});
}

const std::vector<std::string>& texts()
{
    static const std::vector<std::string> all = {
        "",
        "plain ASCII",
        "\0"s,
        "a\0b\0\xCC\x81"s,
        "Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 g\xC4\x99\xC5\x9Bl\xC4\x85 ja\xC5\xBA\xC5\x84",
        "a\xCC\xA8\xCC\x81\xCC\xA3 e\xCC\x81\xCC\xA8 \xCC\x81\xCC\xA3",       // marks out of order, also after a space
        "\xEF\xAC\x81 \xC2\xB2 \xE2\x91\xA0 \xEF\xBC\xA1 \xEF\xB7\xBA",      // fi, superscript 2, circled 1, wide A, U+FDFA
        "Stra\xC3\x9F" "e \xE1\xBA\x9E \xC4\xB0 \xC7\x86 \xCE\xA3\xCE\x82",  // sharp s, I with dot, dz, sigmas
        "\xED\x95\x9C\xEA\xB8\x80 \xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB",     // Hangul, composed and not
        "1\r\n2\n3\r4\xC2\x85" "5\t6\x0B" "7\x0C" "8\x7F\x01\xC2\x9F" "9",   // newlines and control characters
        "a\xC2\xA0" "b\xE2\x80\x89" "c \xE2\x80\x94 \xE2\x88\x92 \xE2\x80\x98x\xE2\x80\x99 \xE2\x80\xBF \xE2\x88\x95",
        "a\xE2\x80\xA8" "b\xE2\x80\xA9" "c\xC2\xAD" "d\xE2\x80\x8B" "e\xEF\xBB\xBF" "f",         // LS, PS, ignorable
        "x\xCD\xB8y\xEF\xBF\xBFz\xF4\x8F\xBF\xBF\xEE\x80\x80",               // unassigned, noncharacters, private use
        "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7 \xF0\x9F\x87\xB5\xF0\x9F\x87\xB1\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA",
        "\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xB7\xE0\xA4\xBF",                  // Devanagari conjunct
        "e\xCC\x81\x01\xCC\xA3 a\x7F\xCC\xA8",                                 // marks around control characters
        "\xE1\xBE\xB4 \xCE\xB1\xCD\x85\xCC\x81 \xCE\xB1\xCD\x85\x01\xCC\x81",      // U+1FB4 written in three ways
        "\xCD\xBA\xCC\x81 a\r\xC2\xAD\nb\r\xCC\x81\nc\r\xE2\x80\xA8" "d",           // U+037A; CR LF with something between
    };
    return all;
}

// ---- Tests ----

void testBadBytes()
{
    // Around every limit of the UTF-8 table: ASCII, continuations, overlong, surrogates, above U+10FFFF, never valid.
    const unsigned char edges[] = {0x00, 0x41, 0x7F, 0x80, 0x8F, 0x90, 0x9F, 0xA0, 0xBF, 0xC0, 0xC1, 0xC2, 0xDF,
                                   0xE0, 0xE1, 0xEC, 0xED, 0xEE, 0xEF, 0xF0, 0xF1, 0xF3, 0xF4, 0xF5, 0xFF};
    for (int a = 0; a < 256; ++a) {
        sameExact(std::string(1, static_cast<char>(a)));
        for (int b = 0; b < 256; ++b)
            sameParts(std::string{static_cast<char>(a), static_cast<char>(b)});
    }
    for (const unsigned char a : edges)
        for (const unsigned char b : edges)
            for (const unsigned char c : edges) {
                std::string s{static_cast<char>(a), static_cast<char>(b), static_cast<char>(c)};
                sameParts(s);
                if (a < 0xF0)
                    continue;
                s += ' ';
                for (const char d : {'\x7F', '\x80', '\xBF', '\xC0'}) {
                    s.back() = d;
                    sameParts(s);
                }
            }

    const std::string bad[] = {"\xC0\x80", "\xC1\xBF", "\xE0\x9F\xBF", "\xF0\x8F\xBF\xBF",      // overlong
                               "\xED\xA0\x80", "\xED\xBF\xBF", "\xED\xA0\xBD\xED\xB8\x80",      // surrogates, CESU-8
                               "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xF8\x88\x80\x80\x80",  // above U+10FFFF
                               "\x80", "\xFF", "\xFE", "\xE2\x82", "\xF0\x9F\x91", "\xC3"};     // stray and cut
    for (const std::string& b : bad)
        for (const std::string& t : texts())
            for (const std::string& s : {b, b + t, t + b, t + b + t, t + "\0"s + b}) {
                sameExact(s);
                assert(!utf8::isValid(s) && utf8::nfc(s).error().code == errc::invalid_utf8);
            }
}

// Cut at every byte. In the second case the bytes that would complete the sequence lie right after the view.
void testCut()
{
    for (const std::string& t : texts())
        for (std::size_t n = 0; n <= t.size(); ++n) {
            sameExact(std::string_view(t).substr(0, n));
            sameAll(std::string_view(t).substr(0, n));
            sameAll(std::string_view(t).substr(n));
        }
    const std::string euro = "\xE2\x82\xAC";
    for (const std::size_t n : {1, 2}) {
        const std::string_view cut(euro.data(), n);
        assert(utf8::validPrefix(cut) == 0 && !utf8::nfc(cut) && !utf8::toUpper(cut));
        for (const char32_t c : utf8::CodePoints(cut))
            assert(c == 0xFFFD);
    }
}

// Every combination of options, with the flags put together here a second time.
void testOptions()
{
    const std::pair<Form, unsigned> forms[] = {{Form::Keep, 0},
                                               {Form::NFC, UTF8PROC_COMPOSE},
                                               {Form::NFD, UTF8PROC_DECOMPOSE},
                                               {Form::NFKC, UTF8PROC_COMPOSE | UTF8PROC_COMPAT},
                                               {Form::NFKD, UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT}};
    const std::pair<Newlines, unsigned> newlines[] = {{Newlines::Keep, 0},
                                                      {Newlines::LF, UTF8PROC_NLF2LS | UTF8PROC_NLF2PS},
                                                      {Newlines::LS, UTF8PROC_NLF2LS},
                                                      {Newlines::PS, UTF8PROC_NLF2PS}};
    const std::pair<Unassigned, unsigned> unassigned[] = {
        {Unassigned::Keep, 0}, {Unassigned::Strip, UTF8PROC_STRIPNA}, {Unassigned::Reject, UTF8PROC_REJECTNA}};
    std::vector<std::string> inputs = texts();
    inputs.push_back("ab\xFF");
    inputs.push_back("\xCD\xB8\xFF"); // unassigned, then invalid: the first error wins
    inputs.push_back("\xFF\xCD\xB8");
    int refused = 0, unassignedFound = 0;
    for (const auto& form : forms)
        for (const auto& newline : newlines)
            for (const auto& na : unassigned)
                for (unsigned bits = 0; bits < 32; ++bits) {
                    Options o;
                    o.form = form.first;
                    o.newlines = newline.first;
                    o.unassigned = na.first;
                    o.caseFold = bits & 1;
                    o.stripMarks = bits & 2;
                    o.stripIgnorable = bits & 4;
                    o.stripControl = bits & 8;
                    o.lump = bits & 16;
                    unsigned flags = form.second | newline.second | na.second;
                    const unsigned each[] = {UTF8PROC_CASEFOLD, UTF8PROC_STRIPMARK, UTF8PROC_IGNORE, UTF8PROC_STRIPCC,
                                             UTF8PROC_LUMP};
                    for (unsigned b = 0; b < 5; ++b)
                        flags |= bits >> b & 1 ? each[b] : 0u;
                    for (const std::string& s : inputs) {
                        const auto r = utf8::map(s, o);
                        same(r, cCorrect(s, flags));
                        if (r && form.second) { // difference 4, by its definition
                            assert(cMap(*r, form.second).text == *r);
                            assert(utf8::map(cMap(s, UTF8PROC_DECOMPOSE).text, o).value() == *r);
                            assert(utf8::map(cMap(s, UTF8PROC_COMPOSE).text, o).value() == *r);
                        }
                        refused += !r && r.error().code == errc::invalid_options;
                        unassignedFound += !r && r.error().code == errc::not_assigned;
                    }
                }
    assert(refused == 4 * 3 * 16 * static_cast<int>(inputs.size())); // Form::Keep with stripMarks, whatever the text
    assert(unassignedFound > 0 && corrected > 0);
    Options clean{Form::NFC};
    clean.stripControl = true;
    assert(utf8::map("e\xCC\x81\x01\xCC\xA3", clean).value() == "\xE1\xBA\xB9\xCC\x81");
    assert(cMap("e\xCC\x81\x01\xCC\xA3", UTF8PROC_COMPOSE | UTF8PROC_STRIPCC).text == "\xC3\xA9\xCC\xA3");
    clean.stripIgnorable = true; // CR LF with a soft hyphen between is one line break, as in C
    assert(utf8::map("a\r\xC2\xAD\nb", clean).value() == "a b");
    // U+1FB4 is the same as 03B1 0345 0301. The key without marks is a plain alpha for each.
    const std::string composed = "\xE1\xBE\xB4", apart = "\xCE\xB1\xCD\x85\xCC\x81";
    assert(utf8::nfkcCasefold(composed).value() == "\xCE\xAC\xCE\xB9");
    assert(utf8::nfkcCasefold(apart).value() == "\xCE\xAC\xCE\xB9");
    Options key{Form::NFKC};
    key.caseFold = key.stripMarks = true;
    assert(utf8::map(composed, key).value() == "\xCE\xB1" && utf8::map(apart, key).value() == "\xCE\xB1");

    // The contradictions that Options cannot express are errors, or silently ignored, in C.
    assert(cMap("a", UTF8PROC_COMPOSE | UTF8PROC_DECOMPOSE).code == UTF8PROC_ERROR_INVALIDOPTS);
    assert(cMap("\xEF\xAC\x81", UTF8PROC_COMPAT).text == "\xEF\xAC\x81");
}

bool surrogate(char32_t c) { return c >= 0xD800 && c <= 0xDFFF; }

// The names of the wrapper next to the names of Unicode, which C has as text.
const char* nameOf(utf8::Category c)
{
    using utf8::Category;
    static const std::pair<Category, const char*> names[] = {
        {Category::Cn, "Cn"}, {Category::Lu, "Lu"}, {Category::Ll, "Ll"}, {Category::Lt, "Lt"}, {Category::Lm, "Lm"},
        {Category::Lo, "Lo"}, {Category::Mn, "Mn"}, {Category::Mc, "Mc"}, {Category::Me, "Me"}, {Category::Nd, "Nd"},
        {Category::Nl, "Nl"}, {Category::No, "No"}, {Category::Pc, "Pc"}, {Category::Pd, "Pd"}, {Category::Ps, "Ps"},
        {Category::Pe, "Pe"}, {Category::Pi, "Pi"}, {Category::Pf, "Pf"}, {Category::Po, "Po"}, {Category::Sm, "Sm"},
        {Category::Sc, "Sc"}, {Category::Sk, "Sk"}, {Category::So, "So"}, {Category::Zs, "Zs"}, {Category::Zl, "Zl"},
        {Category::Zp, "Zp"}, {Category::Cc, "Cc"}, {Category::Cf, "Cf"}, {Category::Cs, "Cs"}, {Category::Co, "Co"}};
    for (const auto& n : names)
        if (n.first == c)
            return n.second;
    return "";
}

void samePoint(char32_t c)
{
    const utf8proc_int32_t i = cInt(c);
    assert(cInt(utf8::toUpper(c)) == utf8proc_toupper(i));
    assert(cInt(utf8::toLower(c)) == utf8proc_tolower(i));
    assert(cInt(utf8::toTitle(c)) == utf8proc_totitle(i));
    assert(std::string_view(nameOf(utf8::categoryOf(c))) == utf8proc_category_string(i));
    assert(utf8::displayWidth(c) == utf8proc_charwidth(i));

    const auto e = utf8::encode(c);
    if (c > 0x10FFFF || surrogate(c)) { // difference 3
        assert(!e && e.error().code == std::errc::invalid_argument && e.error().message != e.error().code.message());
        ++errors;
    } else {
        assert(*e == cEncode(std::u32string(1, c)));
        assert(*utf8::CodePoints(*e).begin() == c && utf8::isValid(*e));
    }
    compared += 6;
}

void testEveryCodePoint()
{
    for (char32_t c = 0; c < 0x110000 + 10; ++c)
        samePoint(c);
    for (const char32_t c : {0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu}) {
        samePoint(c);
        assert(utf8::toUpper(c) == c && utf8::categoryOf(c) == utf8::Category::Cn && utf8::displayWidth(c) == 1);
    }
    assert(cEncode(std::u32string(1, 0xD800)) == "\xED\xA0\x80" && cEncode(std::u32string(1, 0x110000)).empty());

    // Every one through every form, in pieces; every one before and after a mark; its parts never exceed 32.
    std::u32string piece, marked;
    for (char32_t c = 0; c < 0x110000; ++c) {
        if (!surrogate(c)) {
            piece += c;
            if (c < 0x30000 || c >= 0xE0000) // nothing but unassigned between
                marked += {U'\x0301', c, U'\x0323'};
        }
        if (c % 256 == 255 && !piece.empty()) {
            sameForms(cEncode(piece));
            sameCase(cEncode(piece));
            sameForms(cEncode(marked));
            sameParts(cEncode(marked));
            piece.clear();
            marked.clear();
        }
    }
}

// Random texts of one character from every class the grapheme rules, sorting and composition know.
void testRandom()
{
    const char32_t pool[] = {0,      U'a',   U'\r',  U'\n',  0x85,   0x0301, 0x0323, 0x0327, 0x0345, 0x034F,
                             0x1100, 0x1161, 0x11A8, 0xAC00, 0xAC01, 0x0600, 0x0903, 0x0915, 0x094D, 0x093C,
                             0x200D, 0xFE0F, 0x2764, 0x1F468, 0x1F3FB, 0x1F1F5, 0x1F1E9, 0xFFFD, 0x0344, 0xE9,
                             0x0E33, 0x20E3, 0x1E9B, 0xFB2C, 0x1D160, 0x378};
    std::uint32_t seed = 1;
    const auto next = [&seed] {
        seed = seed * 1664525 + 1013904223;
        return seed >> 16;
    };
    for (int i = 0; i < 20000; ++i) {
        std::u32string s;
        for (std::uint32_t n = next() % 12; n > 0; --n)
            s += pool[next() % std::size(pool)];
        std::string text = cEncode(s);
        if (i % 4 == 0 && !text.empty()) // damage one byte
            text[next() % text.size()] = static_cast<char>(next());
        sameForms(text);
        sameParts(text);
    }
}

void testNul()
{
    const std::string s = "e\xCC\x81\0e\xCC\x81"s;
    assert(utf8::nfc(s).value() == "\xC3\xA9\0\xC3\xA9"s);
    utf8proc_uint8_t* p = utf8proc_NFC(raw(s));
    assert(std::string(reinterpret_cast<const char*>(p)) == "\xC3\xA9"); // difference 1
    utf8proc_free(p);
    for (const std::string& t : texts()) { // without a NUL the C shortcuts agree
        if (t.find('\0') != std::string::npos)
            continue;
        const auto call = [](utf8proc_uint8_t* (*f)(const utf8proc_uint8_t*), const std::string& text) {
            utf8proc_uint8_t* q = f(raw(text));
            const std::string r = reinterpret_cast<const char*>(q);
            utf8proc_free(q);
            return r;
        };
        assert(utf8::nfc(t).value() == call(utf8proc_NFC, t) && utf8::nfd(t).value() == call(utf8proc_NFD, t));
        assert(utf8::nfkc(t).value() == call(utf8proc_NFKC, t) && utf8::nfkd(t).value() == call(utf8proc_NFKD, t));
        assert(utf8::nfkcCasefold(t).value() == call(utf8proc_NFKC_Casefold, call(utf8proc_NFD, t))); // difference 4
        compared += 5;
    }
    assert(utf8::nfc(utf8::Input()).value().empty() && utf8::isValid({}) && utf8::displayWidth(utf8::Input()) == 0);
    assert(utf8::Graphemes(utf8::Input()).begin() == utf8::Graphemes(utf8::Input()).end());
}

void testHostileMarks() // difference 2
{
    std::string s = "a";
    for (int i = 0; i < 20000; ++i)
        s += i >= 10000 ? "\xCC\xA3" : i % 3 ? "\xCC\x81" : "\xCC\x80"; // class 220 after 10000 of 230: C swaps them all
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    const CResult c = cMap(s, UTF8PROC_STABLE | UTF8PROC_COMPOSE);
    const auto t1 = Clock::now();
    const auto r = utf8::nfc(s);
    const auto t2 = Clock::now();
    same(r, c);
    assert(t2 - t1 < t1 - t0);
}

void testKnownAnswers()
{
    assert(utf8::nfc("Ga\xCC\xA8ska").value() == "G\xC4\x85ska");
    assert(utf8::nfkcCasefold("STRASSE").value() == utf8::nfkcCasefold("Stra\xC3\x9F" "e").value());
    Options plain;
    plain.form = Form::NFC;
    plain.stripMarks = true;
    assert(utf8::map("Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87", plain).value() == "Zazo\xC5\x82" "c");

    const auto count = [](std::string_view s) {
        const utf8::Graphemes g(s);
        return std::distance(g.begin(), g.end());
    };
    assert(count("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7") == 1);                 // family
    assert(count("\xF0\x9F\x87\xB5\xF0\x9F\x87\xB1\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA") == 2);                         // two flags
    assert(count("\r\n") == 1 && count("\n\r") == 2 && count("e\xCC\x81\xCC\xA3x") == 2 && count("\xE2\x82") == 2); // cut

    assert(utf8::toUpper("za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87").value() == "ZA\xC5\xBB\xC3\x93\xC5\x81\xC4\x86");
    assert(utf8::toUpper(U'\xDF') == 0x1E9E && utf8::toTitle(U'\x01C6') == 0x01C5 && utf8::toUpper(U'\x01C6') == 0x01C4);
    const std::pair<const char*, const char*> titles[] = {
        {"ala's DOG", "Ala's Dog"},
        {"they\xE2\x80\x99RE 'quoted' 3RD x-ray\tnew\nline", "They\xE2\x80\x99re 'Quoted' 3rd X-Ray\tNew\nLine"},
        {"\xC5\xBC\xC3\xB3\xC5\x81W \xC7\x86 \xC7\x84", "\xC5\xBB\xC3\xB3\xC5\x82w \xC7\x85 \xC7\x85"},
        {"o\xCC\x81SMY so\xC2\xAD" "FT", "O\xCC\x81smy So\xC2\xAD" "ft"}, // a mark and a soft hyphen end no word
        // One word for every other category that is a letter, a number or a mark: Lm, Lt, Lo, Nl, No, Mc, Me.
        {"hawai\xCA\xBBi", "Hawai\xCA\xBBi"},
        {"\xC7\x85" "A", "\xC7\x85" "a"},
        {"\xC2\xAA" "A", "\xC2\xAA" "a"},
        {"\xE2\x85\xB7" "A", "\xE2\x85\xA7" "a"},
        {"\xC2\xB2" "A", "\xC2\xB2" "a"},
        {"\xE0\xA4\x95\xE0\xA4\xBF" "A", "\xE0\xA4\x95\xE0\xA4\xBF" "a"},
        {"a\xE2\x83\x9D" "B", "A\xE2\x83\x9D" "b"},
        {"", ""},
    };
    for (const auto& t : titles)
        assert(utf8::toTitle(t.first).value() == t.second);

    assert(utf8::categoryOf(U'A') == utf8::Category::Lu && utf8::categoryOf(0xD800) == utf8::Category::Cs);
    assert(utf8::displayWidth("a\xCC\x81 \xE4\xB8\xAD") == 4 && utf8::displayWidth(U'\x4E2D') == 2);
    assert(utf8::unicodeVersion() == utf8proc_unicode_version() && utf8::unicodeVersion().size() >= 6);
}

// Every kind of input gives the same text; the dangerous ones do not compile.
void testInput()
{
    using utf8::Input;
    const std::string text = "a\xCC\x81";
    const std::vector<std::uint8_t> bytes(text.begin(), text.end());
    for (const Input in : {Input(text), Input(std::string_view(text)), Input("a\xCC\x81"), Input(bytes), Input(text.c_str())})
        assert(utf8::nfc(in).value() == "\xC3\xA1");
#ifdef __cpp_lib_char8_t
    assert(utf8::nfc(u8"a\u0301").value() == "\xC3\xA1" && utf8::nfc(std::u8string(u8"a\u0301")).value() == "\xC3\xA1");
    static_assert(!std::is_constructible_v<utf8::CodePoints, std::u8string> &&
                  !std::is_constructible_v<Input, char8_t (&)[8]>);
    const char8_t full8[] = {u8'a', u8'b'};
    assert(Input(full8).size() == 2);
#endif
    static_assert(!std::is_constructible_v<Input, char (&)[8]> && std::is_constructible_v<Input, const char (&)[8]>);
    static_assert(!std::is_constructible_v<Input, std::vector<int>> && !std::is_constructible_v<Input, int>);
    const struct {
        char name[3];
        char secret[7];
    } full = {{'a', 'b', 'c'}, "secret"}; // no NUL in name: the text ends with the array
    assert(utf8::toUpper(full.name).value() == "ABC" && Input("a\0b").size() == 1 && Input("").empty());

    // A temporary that owns its bytes is refused, a temporary view is fine.
    static_assert(!std::is_constructible_v<utf8::CodePoints, std::string> &&
                  !std::is_constructible_v<utf8::Graphemes, std::string> &&
                  !std::is_constructible_v<utf8::Graphemes, const std::string> &&
                  !std::is_constructible_v<utf8::Graphemes, std::vector<std::uint8_t>> &&
                  !std::is_constructible_v<utf8::Graphemes, std::array<std::uint8_t, 4>> &&
                  !std::is_constructible_v<utf8::Graphemes, const std::array<std::uint8_t, 4>>);
    static_assert(std::is_constructible_v<utf8::Graphemes, std::string_view> &&
                  std::is_constructible_v<utf8::Graphemes, utf8::span<const std::uint8_t>> &&
                  std::is_constructible_v<utf8::Graphemes, Input> && std::is_constructible_v<utf8::Graphemes, const char*> &&
                  std::is_constructible_v<utf8::Graphemes, const std::vector<std::uint8_t>&> &&
                  std::is_constructible_v<utf8::Graphemes, const std::array<std::uint8_t, 4>&> &&
                  std::is_constructible_v<utf8::Graphemes, std::string&> &&
                  std::is_constructible_v<utf8::Graphemes, const std::string&> &&
                  std::is_constructible_v<utf8::Graphemes, const char (&)[4]>);

    // Iterators: more than one pass, and copies that do not disturb each other.
    const utf8::Graphemes g(text);
    auto i = g.begin();
    const auto first = i++;
    assert(*first == text && i == g.end() && first != i && first == g.begin() && utf8::Graphemes::iterator() == i);
#ifdef __cpp_lib_ranges
    static_assert(std::ranges::forward_range<utf8::CodePoints> && std::ranges::forward_range<utf8::Graphemes>);
#endif
}

void testErrors()
{
    const auto text = [](utf8::Error e) -> std::string {
        try {
            utf8::orThrow(utf8::Result<void>(utf8::unexpected<utf8::Error>(e)));
        } catch (const std::system_error& x) {
            assert(x.code() == e.code);
            return x.what();
        }
        return "";
    };
    const std::error_code bad = errc::invalid_utf8;
    assert(std::string_view(bad.category().name()) == "utf8proc" && bad != std::error_code(-3, std::generic_category()));
    assert(text({bad, bad.message()}) == std::system_error(bad).what());
    assert(text({bad, "why"}).find("why") == 0);
    assert(utf8::orThrow(utf8::nfc("x")) == "x");
    for (int c = -6; c <= 0; ++c)
        assert(utf8::category().message(c) == utf8proc_errmsg(c));
}

} // namespace

int main()
{
#ifdef _MSC_VER // a failed assert prints and exits instead of opening a dialog
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
    testKnownAnswers();
    testInput();
    testErrors();
    testNul();
    testBadBytes();
    testCut();
    testOptions();
    testRandom();
    testEveryCodePoint();
    testHostileMarks();
    std::printf("OK: %d comparisons with C, %d of them errors\n", compared, errors);
}
