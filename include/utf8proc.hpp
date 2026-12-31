#pragma once
// C++17/C++23 wrapper for utf8proc 2.12 (Unicode 18): normalization, case mapping, validation, code points and
// grapheme clusters of UTF-8 text. No objects to keep and no memory to free: std::string in and out. Errors carry
// the UTF8PROC_ERROR_* value (utf8::errc) as std::error_code. Every function is safe to call from many threads.
//
// Text may hold NUL bytes: they are characters like any other, the length always comes from the argument. Only a
// literal, a const char array and a const char* end at the first one, as in std::string_view.
// Invalid UTF-8 (overlong forms, surrogates, above U+10FFFF, cut sequences):
//  - functions that make new text (map, nfc..., toUpper...) give errc::invalid_utf8;
//  - CodePoints, Graphemes and displayWidth cannot fail: each byte that starts no valid sequence is one U+FFFD.

#include <utf8proc.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace utf8 {

// Everything up to Category is shared by the C++17 and C++23 variants below: one category object, so error codes
// compare equal in a program that mixes both standards.

// The UTF8PROC_ERROR_* values: e.code == utf8::errc::invalid_utf8.
enum class errc {
    not_enough_memory = UTF8PROC_ERROR_NOMEM, // never given here: a std::string throws std::bad_alloc
    overflow = UTF8PROC_ERROR_OVERFLOW,       // not with Unicode 18: one character that decomposes into over 32
    invalid_utf8 = UTF8PROC_ERROR_INVALIDUTF8,
    not_assigned = UTF8PROC_ERROR_NOTASSIGNED, // only with Unassigned::Reject
    invalid_options = UTF8PROC_ERROR_INVALIDOPTS,
};

} // namespace utf8

template <>
struct std::is_error_code_enum<utf8::errc> : std::true_type {};

namespace utf8 {

// name() "utf8proc"; message() is utf8proc_errmsg()'s text.
inline const std::error_category& category() noexcept
{
    struct ErrorCategory : std::error_category {
        const char* name() const noexcept override { return "utf8proc"; }
        std::string message(int c) const override { return utf8proc_errmsg(c); }
    };
    static const ErrorCategory c;
    return c;
}

inline std::error_code make_error_code(errc e) noexcept { return {static_cast<int>(e), category()}; }

struct Error {
    std::error_code code; // compare: e.code == utf8::errc::invalid_utf8
    std::string message;  // code.message(), or a clearer text for the errors the wrapper itself finds
};

// The normalization forms of UAX #15. Keep: no normalization.
enum class Form { Keep, NFC, NFD, NFKC, NFKD };

// What to turn LF, CR, CR LF and NEL (U+0085) into.
enum class Newlines {
    Keep,
    LF,
    LS, // line separator, U+2028
    PS, // paragraph separator, U+2029
};

// Code points without a character in this version of Unicode.
enum class Unassigned { Keep, Strip, Reject };

// For map(). A combination that C refuses or silently ignores (both composed and decomposed, compatibility without
// a form) cannot be written here; the one that is left is stripMarks without a form.
struct Options {
    Form form = Form::Keep;
    bool caseFold = false;       // for comparing without regard to case; sharp s becomes "ss"
    bool stripMarks = false;     // accents and other marks, but not the stroke of U+0142 (l); needs a form
    bool stripIgnorable = false; // invisible characters: soft hyphen, zero width space, joiners...
    bool stripControl = false;   // removes control characters; tab, and newlines if `newlines` is Keep, become spaces
    bool lump = false;           // look-alikes to ASCII: every space to ' ', dash to '-'...; see C's lump.md
    Newlines newlines = Newlines::Keep;
    Unassigned unassigned = Unassigned::Keep;
};

// The general category, under its Unicode names: Lu is an uppercase letter, Nd a decimal digit, Zs a space...
enum class Category {
    Cn = UTF8PROC_CATEGORY_CN, // not assigned; also anything above U+10FFFF
    Lu = UTF8PROC_CATEGORY_LU,
    Ll = UTF8PROC_CATEGORY_LL,
    Lt = UTF8PROC_CATEGORY_LT,
    Lm = UTF8PROC_CATEGORY_LM,
    Lo = UTF8PROC_CATEGORY_LO,
    Mn = UTF8PROC_CATEGORY_MN,
    Mc = UTF8PROC_CATEGORY_MC,
    Me = UTF8PROC_CATEGORY_ME,
    Nd = UTF8PROC_CATEGORY_ND,
    Nl = UTF8PROC_CATEGORY_NL,
    No = UTF8PROC_CATEGORY_NO,
    Pc = UTF8PROC_CATEGORY_PC,
    Pd = UTF8PROC_CATEGORY_PD,
    Ps = UTF8PROC_CATEGORY_PS,
    Pe = UTF8PROC_CATEGORY_PE,
    Pi = UTF8PROC_CATEGORY_PI,
    Pf = UTF8PROC_CATEGORY_PF,
    Po = UTF8PROC_CATEGORY_PO,
    Sm = UTF8PROC_CATEGORY_SM,
    Sc = UTF8PROC_CATEGORY_SC,
    Sk = UTF8PROC_CATEGORY_SK,
    So = UTF8PROC_CATEGORY_SO,
    Zs = UTF8PROC_CATEGORY_ZS,
    Zl = UTF8PROC_CATEGORY_ZL,
    Zp = UTF8PROC_CATEGORY_ZP,
    Cc = UTF8PROC_CATEGORY_CC,
    Cf = UTF8PROC_CATEGORY_CF,
    Cs = UTF8PROC_CATEGORY_CS,
    Co = UTF8PROC_CATEGORY_CO,
};

} // namespace utf8

// C++23: std::expected and std::span. Older: the header-only tl::expected and span-lite (which
// itself uses std::span in C++20), fetched by CMake and installed next to this header.
// Each variant opens its own inline namespace, so a program mixing C++17 and C++23 targets gets
// distinct symbols instead of one inline function name with two different return types.
#if __has_include(<version>)
#include <version>
#endif
#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
#include <expected>
#include <span>
namespace utf8 { inline namespace cxx23 {
using std::expected;
using std::span;
using std::unexpected;
#else
#include <nonstd/span.hpp>
#include <tl/expected.hpp>
namespace utf8 { inline namespace cxx17 {
using nonstd::span;
using tl::expected;
using tl::unexpected;
#endif

template <class T>
using Result = expected<T, Error>;

// The exception API for every function: throws std::system_error(code, message).
template <class T>
T orThrow(Result<T> r)
{
    if (!r) {
        const Error& e = r.error();
        if (e.message == e.code.message())
            throw std::system_error(e.code); // what() would repeat the same text twice
        throw std::system_error(e.code, e.message);
    }
    if constexpr (!std::is_void_v<T>)
        return std::move(*r);
}

// What every function reads: a std::string, std::string_view or literal (without its NUL), the same of char8_t
// (u8"..."), or a std::vector, std::array or span of std::uint8_t. Does not own the bytes: like a std::string_view,
// it is for parameters.
class Input : public span<const std::uint8_t> {
    using Span = span<const std::uint8_t>;

public:
    Input() = default;

    template <class T, std::enable_if_t<std::is_convertible_v<const T&, Span>, int> = 0>
    Input(const T& data) : Span(data)
    {
    }

    template <class T, std::enable_if_t<!std::is_convertible_v<const T&, Span> &&
                                            std::is_convertible_v<const T&, std::string_view>, int> = 0>
    Input(const T& text) : Input(std::string_view(text), 0)
    {
    }

#ifdef __cpp_lib_char8_t
    template <class T, std::enable_if_t<std::is_convertible_v<const T&, std::u8string_view>, int> = 0>
    Input(const T& text) : Input(std::u8string_view(text), 0)
    {
    }
    template <std::size_t N>
    Input(const char8_t (&text)[N]) : Input(upToNul(text), 0)
    {
    }
    template <std::size_t N>
    Input(char8_t (&)[N]) = delete; // as below
#endif

    // A literal, or a constant array without a NUL at the end: never read past it.
    template <std::size_t N>
    Input(const char (&text)[N]) : Input(upToNul(text), 0)
    {
    }

    // A buffer, not text: it would be read up to its first NUL. Say how much of it is data:
    // std::string_view(buf, n).
    template <std::size_t N>
    Input(char (&)[N]) = delete;

private:
    template <class Char>
    Input(std::basic_string_view<Char> s, int) : Span(reinterpret_cast<const std::uint8_t*>(s.data()), s.size())
    {
    }

    template <class Char, std::size_t N>
    static std::basic_string_view<Char> upToNul(const Char (&text)[N])
    {
        const std::basic_string_view<Char> all(text, N);
        return all.substr(0, all.find(Char()));
    }
};

namespace detail {

inline unexpected<Error> fail(std::error_code e) { return unexpected<Error>(Error{e, e.message()}); }

struct Decoded {
    char32_t value;
    std::size_t size; // in bytes
    bool valid;
};

// The first code point of `s`, which must not be empty.
inline Decoded decode(span<const std::uint8_t> s) noexcept
{
    utf8proc_int32_t c = -1;
    // At most 4 bytes, so the size always fits C's signed type; a negative one makes C read past the end.
    const utf8proc_ssize_t n =
        utf8proc_iterate(s.data(), static_cast<utf8proc_ssize_t>(std::min<std::size_t>(s.size(), 4)), &c);
    if (n < 1)
        return {0xFFFD, 1, false};
    return {static_cast<char32_t>(c), static_cast<std::size_t>(n), true};
}

// `c` must be a valid code point.
inline void append(std::string& out, char32_t c)
{
    utf8proc_uint8_t bytes[4];
    out.append(reinterpret_cast<const char*>(bytes),
               static_cast<std::size_t>(utf8proc_encode_char(static_cast<utf8proc_int32_t>(c), bytes)));
}

template <class F>
Result<std::string> mapEach(span<const std::uint8_t> text, F f)
{
    std::string out;
    out.reserve(text.size());
    while (!text.empty()) {
        const Decoded c = decode(text);
        if (!c.valid)
            return fail(errc::invalid_utf8);
        append(out, f(c.value));
        text = text.subspan(c.size);
    }
    return out;
}

} // namespace detail

// ---- Whole texts ----

// How many bytes at the start of the text are valid UTF-8: its size when all of it is, else where the first error is.
inline std::size_t validPrefix(Input text) noexcept
{
    std::size_t n = 0;
    while (n < text.size()) {
        const detail::Decoded c = detail::decode(text.subspan(n));
        if (!c.valid)
            break;
        n += c.size;
    }
    return n;
}

inline bool isValid(Input text) noexcept { return validPrefix(text) == text.size(); }

namespace detail {

// Gives what utf8proc_map gives, without its quadratic time on long runs of combining marks: 1 MB of them would take
// minutes.
inline Result<std::string> mapOnce(Input text, const Options& o)
{
    unsigned flags = UTF8PROC_STABLE;
    switch (o.form) {
    case Form::Keep: break;
    case Form::NFC: flags |= UTF8PROC_COMPOSE; break;
    case Form::NFD: flags |= UTF8PROC_DECOMPOSE; break;
    case Form::NFKC: flags |= UTF8PROC_COMPOSE | UTF8PROC_COMPAT; break;
    case Form::NFKD: flags |= UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT; break;
    }
    switch (o.newlines) {
    case Newlines::Keep: break;
    case Newlines::LF: flags |= UTF8PROC_NLF2LF; break;
    case Newlines::LS: flags |= UTF8PROC_NLF2LS; break;
    case Newlines::PS: flags |= UTF8PROC_NLF2PS; break;
    }
    switch (o.unassigned) {
    case Unassigned::Keep: break;
    case Unassigned::Strip: flags |= UTF8PROC_STRIPNA; break;
    case Unassigned::Reject: flags |= UTF8PROC_REJECTNA; break;
    }
    if (o.caseFold)
        flags |= UTF8PROC_CASEFOLD;
    if (o.stripMarks)
        flags |= UTF8PROC_STRIPMARK;
    if (o.stripIgnorable)
        flags |= UTF8PROC_IGNORE;
    if (o.stripControl)
        flags |= UTF8PROC_STRIPCC;
    if (o.lump)
        flags |= UTF8PROC_LUMP;
    if (o.stripMarks && o.form == Form::Keep) // utf8proc_decompose checks it, utf8proc_decompose_char does not
        return fail(errc::invalid_options);

    // The three steps of utf8proc_map: decompose, sort the marks, compose and encode.
    std::vector<utf8proc_int32_t> points;
    points.reserve(text.size() + 1);
    for (span<const std::uint8_t> rest = text; !rest.empty();) {
        const Decoded c = decode(rest);
        if (!c.valid)
            return fail(errc::invalid_utf8);
        utf8proc_int32_t parts[32]; // the longest in Unicode 18 is 18 (U+FDFA)
        const utf8proc_ssize_t n =
            utf8proc_decompose_char(static_cast<utf8proc_int32_t>(c.value), parts, 32, flags, nullptr);
        if (n < 0)
            return fail(static_cast<errc>(n));
        if (n > 32)
            return fail(errc::overflow);
        points.insert(points.end(), parts, parts + n);
        rest = rest.subspan(c.size);
    }
    if (o.form != Form::Keep) {
        const auto rank = [](utf8proc_int32_t c) { return utf8proc_get_property(c)->combining_class; };
        const auto isMark = [&](utf8proc_int32_t c) { return rank(c) > 0; };
        for (auto i = points.begin(); i != points.end();) {
            const auto first = std::find_if(i, points.end(), isMark);
            i = std::find_if_not(first, points.end(), isMark);
            if (i - first > 1)
                std::stable_sort(first, i, [&](auto a, auto b) { return rank(a) < rank(b); });
        }
    }
    const auto count = static_cast<utf8proc_ssize_t>(points.size());
    points.push_back(0); // C writes a NUL after the text
    const utf8proc_ssize_t size = utf8proc_reencode(points.data(), count, flags); // in place, as UTF-8
    if (size < 0)
        return fail(static_cast<errc>(size));
    return std::string(reinterpret_cast<const char*>(points.data()), static_cast<std::size_t>(size));
}

} // namespace detail

// Normalizes and cleans, see Options. With a form, texts that look the same (canonically equivalent) give the same
// result, and the result is normalized. C breaks both, because it does everything in one pass:
//  - it removes control characters after it has sorted the marks, so marks from both sides of one stay unsorted;
//  - it folds case before it sorts, but the Greek iota subscript, U+0345, is a mark that folds to a letter.
// Errors: invalid_utf8, not_assigned (Unassigned::Reject), invalid_options (stripMarks with Form::Keep).
inline Result<std::string> map(Input text, const Options& o)
{
    Result<std::string> before; // what `text` points to after the first pass
    const auto pass = [&](Options first) {
        first.unassigned = o.unassigned; // the first bad character decides about the error, as in C
        before = detail::mapOnce(text, first);
        if (before)
            text = *before;
        return before.has_value();
    };
    if (o.stripControl && o.form != Form::Keep) {
        Options clean = o; // all the cleaning: C joins CR LF after it has removed what stood between them
        clean.form = Form::NFD;
        clean.caseFold = false;
        if (!pass(clean))
            return before;
    }
    if (o.caseFold && o.form != Form::Keep && !pass(Options{Form::NFD}))
        return before;
    return detail::mapOnce(text, o);
}

// Normalization. Two texts that look the same can differ in bytes: compare them, and use them as keys, after nfc.
// nfkc also replaces compatibility characters: the ligature U+FB01 -> "fi", superscript 2 -> "2".
// Errors: invalid_utf8.
inline Result<std::string> nfc(Input text) { return map(text, Options{Form::NFC}); }
inline Result<std::string> nfd(Input text) { return map(text, Options{Form::NFD}); }
inline Result<std::string> nfkc(Input text) { return map(text, Options{Form::NFKC}); }
inline Result<std::string> nfkd(Input text) { return map(text, Options{Form::NFKD}); }

// For comparing identifiers without regard to case, look and invisible characters ("identifier caseless match" in the
// Unicode Standard). Not for showing to people. Errors: invalid_utf8.
inline Result<std::string> nfkcCasefold(Input text)
{
    Options o{Form::NFKC};
    o.caseFold = true;
    o.stripIgnorable = true;
    return map(text, o);
}

// ---- One code point: any value is allowed; one above U+10FFFF is Category::Cn, has width 1 and no other case ----

inline char32_t toUpper(char32_t c) noexcept
{
    return static_cast<char32_t>(utf8proc_toupper(static_cast<utf8proc_int32_t>(c)));
}
inline char32_t toLower(char32_t c) noexcept
{
    return static_cast<char32_t>(utf8proc_tolower(static_cast<utf8proc_int32_t>(c)));
}
// Differs from toUpper for a few letters only: U+01C6 (dz with caron) -> U+01C5 (Dz), not U+01C4 (DZ).
inline char32_t toTitle(char32_t c) noexcept
{
    return static_cast<char32_t>(utf8proc_totitle(static_cast<utf8proc_int32_t>(c)));
}

inline Category categoryOf(char32_t c) noexcept
{
    return static_cast<Category>(utf8proc_category(static_cast<utf8proc_int32_t>(c)));
}

// Columns in a terminal: 0 (marks, control characters), 1, or 2 (East Asian characters, emoji).
inline int displayWidth(char32_t c) noexcept { return utf8proc_charwidth(static_cast<utf8proc_int32_t>(c)); }

// One code point as UTF-8. Errors: std::errc::invalid_argument (a surrogate, or above U+10FFFF).
inline Result<std::string> encode(char32_t c)
{
    if (!utf8proc_codepoint_valid(static_cast<utf8proc_int32_t>(c)))
        return unexpected<Error>(Error{std::make_error_code(std::errc::invalid_argument),
                                       "a surrogate or a value above U+10FFFF is not a character"});
    std::string out;
    detail::append(out, c);
    return out;
}

// ---- The case and width of whole texts ----

// Letter by letter, without the special cases of Unicode: toUpper turns a sharp s into U+1E9E and not "SS", toLower
// knows no Greek final sigma. To compare without regard to case use nfkcCasefold. Errors: invalid_utf8.
inline Result<std::string> toUpper(Input text)
{
    return detail::mapEach(text, [](char32_t c) { return toUpper(c); });
}
inline Result<std::string> toLower(Input text)
{
    return detail::mapEach(text, [](char32_t c) { return toLower(c); });
}

// "ala's DOG" -> "Ala's Dog". Errors: invalid_utf8.
// shortcut: a word is a run of letters and digits, also with apostrophes inside; for the words of UAX #29 use ICU.
inline Result<std::string> toTitle(Input text)
{
    bool inWord = false;
    return detail::mapEach(text, [&](char32_t c) {
        const char32_t mapped = inWord ? toLower(c) : toTitle(c);
        switch (categoryOf(c)) {
        case Category::Lu:
        case Category::Ll:
        case Category::Lt:
        case Category::Lm:
        case Category::Lo:
        case Category::Nd:
        case Category::Nl:
        case Category::No: inWord = true; break;
        case Category::Mn:
        case Category::Mc:
        case Category::Me:
        case Category::Cf: break; // part of the character before
        default: inWord = inWord && (c == U'\'' || c == 0x2019);
        }
        return mapped;
    });
}

// ---- Iterating, without allocating ----

// A range over the parts of a text, for `for` and the standard algorithms. The text must outlive it and what it gives.
template <class Part>
class Parts {
public:
    class iterator {
    public:
        using iterator_category = std::input_iterator_tag; // C++17 asks more of the others: a real reference
        using iterator_concept = std::forward_iterator_tag;
        using value_type = typename Part::value_type;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = value_type;

        iterator() = default;
        value_type operator*() const noexcept { return value_; }
        iterator& operator++() noexcept
        {
            *this = iterator(rest_.subspan(size_));
            return *this;
        }
        iterator operator++(int) noexcept
        {
            const iterator old = *this;
            ++*this;
            return old;
        }
        friend bool operator==(const iterator& a, const iterator& b) noexcept
        {
            return a.rest_.size() == b.rest_.size();
        }
        friend bool operator!=(const iterator& a, const iterator& b) noexcept { return !(a == b); }

    private:
        friend class Parts;
        explicit iterator(span<const std::uint8_t> rest) noexcept : rest_(rest)
        {
            if (!rest_.empty())
                size_ = Part::read(rest_, value_);
        }

        span<const std::uint8_t> rest_; // from the current part to the end of the text
        std::size_t size_ = 0;          // of the current part, in bytes
        value_type value_{};
    };

    explicit Parts(Input text) noexcept : text_(text) {}
    // A temporary std::string, std::vector... would be gone before the loop starts: give it a name first.
    template <class T, std::enable_if_t<!std::is_lvalue_reference_v<T> &&
                                            !std::is_trivially_destructible_v<T>, int> = 0>
    explicit Parts(T&&) = delete;
    template <class T, std::size_t N>
    explicit Parts(const std::array<T, N>&&) = delete;

    iterator begin() const noexcept { return iterator(text_); }
    iterator end() const noexcept { return iterator(); }

private:
    span<const std::uint8_t> text_;
};

namespace detail {

struct CodePoint {
    using value_type = char32_t;
    static std::size_t read(span<const std::uint8_t> text, char32_t& value) noexcept
    {
        const Decoded c = decode(text);
        value = c.value;
        return c.size;
    }
};

struct Grapheme {
    using value_type = std::string_view;
    static std::size_t read(span<const std::uint8_t> text, std::string_view& value) noexcept
    {
        Decoded last = decode(text);
        std::size_t n = last.size;
        utf8proc_int32_t state = 0; // C allows a fresh one after every break
        while (n < text.size()) {
            const Decoded next = decode(text.subspan(n));
            if (utf8proc_grapheme_break_stateful(static_cast<utf8proc_int32_t>(last.value),
                                                 static_cast<utf8proc_int32_t>(next.value), &state))
                break;
            n += next.size;
            last = next;
        }
        value = {reinterpret_cast<const char*>(text.data()), n};
        return n;
    }
};

} // namespace detail

// for (char32_t c : utf8::CodePoints(text)). Never gives a surrogate or a value above U+10FFFF.
using CodePoints = Parts<detail::CodePoint>;

// for (std::string_view g : utf8::Graphemes(text)): what a person sees as one character (an extended grapheme cluster
// of UAX #29), such as a letter with its accents or an emoji family. Together the parts are always the whole text.
using Graphemes = Parts<detail::Grapheme>;

// The sum over the code points, like wcswidth. Terminals differ on emoji joined from many: here each one counts.
inline std::size_t displayWidth(Input text) noexcept
{
    std::size_t width = 0;
    for (const char32_t c : CodePoints(text))
        width += static_cast<std::size_t>(displayWidth(c));
    return width;
}

// The version of Unicode the library knows, such as "18.0.0".
inline std::string_view unicodeVersion() noexcept { return utf8proc_unicode_version(); }

}} // namespace utf8::cxx23 or utf8::cxx17
