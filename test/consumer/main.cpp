#ifdef _WIN32
#include <windows.h> // without NOMINMAX on purpose: its min/max macros must not break utf8proc.hpp
#endif
#include <utf8proc.hpp>

int main()
{
    const auto name = utf8::nfc("Ga\xCC\xA8ska"); // a + combining ogonek
    return name && *name == "G\xC4\x85ska" && utf8::toUpper(U'g') == U'G' ? 0 : 1;
}
