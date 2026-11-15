#pragma once
// Force-included in OpenTouch builds: NDK 27's libc++ (18) has no floating-point
// std::from_chars, which libc++ 20 (NDK 29, upstream's) provides.
#ifdef __cplusplus
#include <charconv>
#if defined(_LIBCPP_VERSION) && _LIBCPP_VERSION < 200000
#include <cerrno>
#include <cstdlib>
#include <string>

namespace std
{
    namespace opentouch_compat
    {
        template <typename T, typename Parse>
        from_chars_result parse_float(const char* first, const char* last, T& value, chars_format fmt, Parse parse)
        {
            // from_chars takes no leading whitespace or '+'; bionic's strtod is locale-independent.
            if (first == last || *first == '+' || *first == ' ' || *first == '\t' || *first == '\n')
                return {first, errc::invalid_argument};
            std::string text(first, last);
            const std::size_t sign = text[0] == '-' ? 1 : 0;
            const bool prefixed = text.size() > sign + 1 && text[sign] == '0' && (text[sign + 1] | 0x20) == 'x';
            std::ptrdiff_t added = 0;
            if (fmt == chars_format::hex && !prefixed)
            {
                // strtod needs the 0x that from_chars' hex format omits.
                text.insert(sign, "0x");
                added = 2;
            }
            else if (fmt != chars_format::hex && prefixed)
                text.resize(sign + 1); // "0x1" reads as 0 outside the hex format.
            errno = 0;
            char* end = nullptr;
            const T parsed = parse(text.c_str(), &end);
            const std::ptrdiff_t consumed = (end - text.c_str()) - added;
            if (consumed <= 0)
                return {first, errc::invalid_argument};
            const char* ptr = first + consumed;
            if (errno == ERANGE)
                return {ptr, errc::result_out_of_range};
            value = parsed;
            return {ptr, errc{}};
        }
    } // namespace opentouch_compat

    inline from_chars_result from_chars(const char* first, const char* last, float& value,
                                        chars_format fmt = chars_format::general)
    {
        return opentouch_compat::parse_float(first, last, value, fmt,
                                             [](const char* s, char** e) { return std::strtof(s, e); });
    }

    inline from_chars_result from_chars(const char* first, const char* last, double& value,
                                        chars_format fmt = chars_format::general)
    {
        return opentouch_compat::parse_float(first, last, value, fmt,
                                             [](const char* s, char** e) { return std::strtod(s, e); });
    }
} // namespace std
#endif
#endif
