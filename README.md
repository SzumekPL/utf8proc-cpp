<p align="center">
  <img width="643" src="docs/logo.svg" alt="utf8proc-cpp: unicode text for modern C++">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-17%20%7C%2023-a855f7?style=flat-square" alt="C++17 and C++23">
  <img src="https://img.shields.io/badge/utf8proc-2.12-fb7185?style=flat-square" alt="utf8proc 2.12">
  <img src="https://img.shields.io/badge/wrapper-one%20header-0ea5e9?style=flat-square" alt="the wrapper is one header">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-3fb950?style=flat-square" alt="MIT license"></a>
</p>

<p align="center">
  <a href="#-quick-start">Quick start</a> ·
  <a href="#-api">API</a> ·
  <a href="#-errors">Errors</a> ·
  <a href="#-differences-from-the-c-api">Differences from C</a>
</p>

<h1></h1>

<img align="right" width="50%" src="docs/typed.svg" alt="The same job: 20 lines in C, 2 with utf8proc-cpp">

**The utf8proc you know, without the pain of C.**

A small C++17/C++23 wrapper for [utf8proc](https://github.com/JuliaStrings/utf8proc) 2.12 (Unicode 18), the C library for UTF-8 text: normalization, upper and lower case, checking, and characters as a person sees them.

- **Easy:** `std::string` in, `std::string` out.
- **Safe:** no memory to free, and a zero byte does not end the text.
- **Clear:** errors are values (`std::expected`), or exceptions with `utf8::orThrow`.
- **Small:** one header, C++17 or C++23.
- **Fast on hard text:** the time grows with the length, not with its square.

<br clear="right">

## 🚀 Quick start

### Step 1. Add it to your project

<details>
<summary><b>As a subfolder</b></summary>
<br>

```cmake
add_subdirectory(utf8proc-cpp)
target_link_libraries(my_app PRIVATE utf8proc_cpp::utf8proc_cpp)
```

</details>

<details>
<summary><b>As an installed package</b></summary>
<br>

First `cmake --install build --prefix <folder>`, then:

```cmake
find_package(utf8proc_cpp CONFIG REQUIRED) # with -DCMAKE_PREFIX_PATH=<folder>
target_link_libraries(my_app PRIVATE utf8proc_cpp::utf8proc_cpp)
```

The install puts `utf8proc.h`, the library and the two C++17 headers in `utf8proc_cpp` subfolders, so it does not overwrite the files of a system utf8proc.

</details>

### Step 2. Use it

```cpp
#include <utf8proc.hpp>
#include <iostream>
#include <string>

int main()
{
    // "ą" can be one character, or the letter "a" with a tail: it looks the same, the bytes are different.
    const std::string a = "G\xC4\x85ska", b = "Ga\xCC\xA8ska";
    const auto na = utf8::nfc(a), nb = utf8::nfc(b);
    if (!na || !nb) { // the text is not correct UTF-8
        std::cerr << (na ? nb : na).error().message << '\n';
        return 1;
    }
    std::cout << (a == b) << (*na == *nb) << '\n'; // 01

    // What a person sees as one character, without allocations:
    for (const std::string_view letter : utf8::Graphemes(b))
        std::cout << '[' << letter << ']'; // [G][ą][s][k][a]
    std::cout << '\n';
}
```

Comparing without upper and lower case, and cleaning text, here with exceptions (`orThrow` throws `std::system_error`):

```cpp
bool sameName(const std::string& a, const std::string& b)
{
    return utf8::orThrow(utf8::nfkcCasefold(a)) == utf8::orThrow(utf8::nfkcCasefold(b)); // "STRASSE" and "Straße"
}

std::string searchKey(const std::string& text)
{
    utf8::Options o;
    o.form = utf8::Form::NFKC;
    o.caseFold = true;
    o.stripMarks = true;     // "Żółć" -> "zołc": the line in "ł" is not a separate character
    o.stripIgnorable = true;
    return utf8::orThrow(utf8::map(text, o));
}

std::string repaired(const std::string& text) // changes a bad byte to U+FFFD
{
    std::string out;
    for (const char32_t c : utf8::CodePoints(text))
        out += utf8::orThrow(utf8::encode(c));
    return out;
}
```

## 📖 API

Everything is in the namespace `utf8`. `Result<T>` is `std::expected<T, utf8::Error>`.

| Function | What it does |
|---|---|
| `nfc(text)`, `nfd(text)`, `nfkc(text)`, `nfkd(text)` | normalization; to compare text and for keys use `nfc` in most cases |
| `nfkcCasefold(text)` | to compare names without upper and lower case and without invisible characters |
| `map(text, Options)` | everything at once: form, case, accents, line ends, control characters and more |
| `isValid(text)`, `validPrefix(text)` | is it correct UTF-8; how many bytes from the start are correct |
| `CodePoints(text)` | a range for a `for` loop: one `char32_t` after another |
| `Graphemes(text)` | a range for a `for` loop: one character as a person sees it after another, as `std::string_view` |
| `toUpper`, `toLower`, `toTitle` | for a `char32_t` and for a whole text |
| `displayWidth` | the number of columns in a terminal, for a `char32_t` and for a whole text |
| `categoryOf(c)` | the category of a character: `Category::Lu`, `Category::Nd`, ... |
| `encode(c)` | one `char32_t` as UTF-8 |
| `unicodeVersion()` | the Unicode version, e.g. `"18.0.0"` |

The text can be any `std::string`, `std::string_view`, string literal (also `u8"..."` and `std::u8string` in C++20), or a `std::vector`, `std::array` or `span` of bytes, without a cast. The functions have no state, so you can use them from many threads.

`CodePoints` and `Graphemes` do not copy the text, so it must live longer than the loop. A temporary `std::string` or `std::vector` does not compile: give it a name first.

## 🧩 Bad UTF-8 and zeros in the text

- Functions that make new text return the error `invalid_utf8` for bad UTF-8. `validPrefix` tells you the place of the error.
- `CodePoints`, `Graphemes` and `displayWidth` do not report errors: every bad byte is one U+FFFD character. The parts from `Graphemes` always add up to the whole text, byte by byte.
- A zero byte is a normal character, and the length comes from the argument. Only a string literal, a `const char` array and a `const char*` end at the first zero, as in `std::string_view`: `nfc("a\0b")` sees only `a`.

## 🚨 Errors

`Error` has a `code` (`std::error_code`) and a `message`.

| Code | When |
|---|---|
| `utf8::errc::invalid_utf8` | the text is not correct UTF-8 |
| `utf8::errc::not_assigned` | `Unassigned::Reject`, and the text has a character that does not exist in this version of Unicode |
| `utf8::errc::invalid_options` | `stripMarks` without a normalization form |
| `std::errc::invalid_argument` | `encode`: half of a UTF-16 pair (a surrogate) or a value over U+10FFFF |

When there is no memory for the result, you get `std::bad_alloc`, as from any `std::string`.

## 🔍 Differences from the C API

These differences from C are there on purpose:

<details>
<summary><b>Show all 6 differences</b></summary>
<br>

1. A zero byte does not end the text. `utf8proc_NFC` and four similar C functions stop at the first one.
2. The time grows linearly with the length of the text. `utf8proc_map` gets slower with the square of the length on a long run of accents: 78 KB of such text takes 1.4 s. The wrapper sorts these characters itself, and the result is the same.
3. `map` with a form always gives normalized text, and the same result for texts that differ only in how they are written. C breaks this in two places: it removes control characters only after it has sorted the accents, and it changes the case before it splits the characters, but the Greek iota under a letter (U+0345) then becomes a normal letter. This is also true for `nfkcCasefold`.
4. `encode` rejects surrogates and values over U+10FFFF. For the first ones C writes bad UTF-8, for the others it returns 0.
5. A bad byte does not stop a loop over characters. C has only an error there.
6. You cannot write options that contradict each other (except `stripMarks` without a form). C rejects some of them and silently ignores others.

</details>

## 🔧 For developers

<details>
<summary><b>Build and test</b></summary>
<br>

You need CMake 3.24 or newer, a C++17 compiler (MSVC 2022, GCC, Clang) and Git. CMake downloads utf8proc (git, the release tag from the first `GIT_TAG` in `CMakeLists.txt`) and builds only the static library. It also downloads two headers that replace missing types in C++17: [tl::expected](https://github.com/TartanLlama/expected) v1.3.1 and [span-lite](https://github.com/martinmoene/span-lite) v0.11.0. C++23 does not use them.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

```powershell
ctest --test-dir build -C Release --output-on-failure
```

</details>

<details>
<summary><b>CI</b></summary>
<br>

- **CI** (`.github/workflows/ci.yml`) builds the project and runs the tests on every push to `main` and every PR: GCC and Clang on Ubuntu, MSVC on Windows, in Debug and Release (C++23), GCC in C++17, and GCC with ASan and UBSan (leaks, double free, access outside a buffer, undefined behavior). After the tests it installs the package and builds `test/consumer` with `find_package`, like another project would.
- **Upstream** (`.github/workflows/upstream.yml`) checks every Monday if there is a newer utf8proc release tag. If yes, it updates the first `GIT_TAG`, builds, runs the tests and opens an issue `Upstream <tag>: tests passed/failed` with the result and a ready change for `CMakeLists.txt` (one issue for each release). You can also start it by hand (Actions → Upstream → Run workflow).

</details>

## 🚧 Limits

- The case changes character by character: `toUpper("ß")` is `"ẞ"`, not `"SS"`, and the Greek sigma at the end of a word has no special rule. Rules for languages (e.g. the Turkish `i`) need the ICU library.
- For `toTitle` a word is a run of letters and digits, also with an apostrophe inside.
- `displayWidth` adds up characters, like `wcswidth`: an emoji made of several characters counts several times, and terminals do this in different ways.
- `map` and the `nf...` functions need about 4 bytes for each byte of text while they work.
- Not supported: your own mapping functions and the raw structure with the properties of a character.

## 📄 License

utf8proc uses the MIT license, and the Unicode data in it uses the Unicode license; it is linked statically here. The wrapper itself uses the MIT license (file `LICENSE`). The two C++17 headers installed with the package have their own licenses: tl::expected CC0, span-lite Boost Software License 1.0.

---

🤖 AI model used: Claude Opus 5.6 eXtra
