#include "sample_library.h"

#include <sss/wasm/library_export.hpp>

#include <cstring>

SSS_LIBRARY_EXPORT(sample_multiply)
int32_t sample_multiply(int32_t const left, int32_t const right)
{
    return (left * right);
}

SSS_LIBRARY_EXPORT(sample_caller_identifier)
int64_t sample_caller_identifier()
{
    return static_cast<int64_t>(sss::wasm::calling_module());
}

SSS_LIBRARY_EXPORT(sample_uppercase_bytes)
int32_t sample_uppercase_bytes(uint8_t *buffer, uint32_t const length)
{
    int32_t modified_count = 0;
    for (uint32_t index = 0U; index < length; ++index)
    {
        if ((buffer[index] >= static_cast<uint8_t>('a')) && (buffer[index] <= static_cast<uint8_t>('z')))
        {
            buffer[index] = static_cast<uint8_t>(buffer[index] - static_cast<uint8_t>('a' - 'A'));
            ++modified_count;
        }
    }
    return modified_count;
}

SSS_LIBRARY_EXPORT(sample_string_length)
int32_t sample_string_length(char const *text)
{
    return static_cast<int32_t>(std::strlen(text));
}

SSS_LIBRARY_EXPORT(extra_add_ten)
int32_t extra_add_ten(int32_t const value)
{
    return (value + 10);
}
