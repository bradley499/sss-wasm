#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <sss/wasm/host_function.h>

/**
 * @brief Operating mode enum shared across WebAssembly and native host code.
 */
typedef enum SampleMode
{
    /**
     * @brief Addition mode identifier.
     */
    SAMPLE_MODE_ADD = 1,

    /**
     * @brief Subtraction mode identifier.
     */
    SAMPLE_MODE_SUBTRACT = 2
} SampleMode;

/**
 * @brief Multiply two 32-bit integers on behalf of the calling WebAssembly module.
 * @param left First 32-bit integer operand.
 * @param right Second 32-bit integer operand.
 * @returns Product of left and right.
 */
SSS_WASM_IMPORT("sample", "multiply", sample_multiply)
int32_t sample_multiply(int32_t const left, int32_t const right);

/**
 * @brief Return the runtime identifier assigned to the calling WebAssembly module.
 * @returns Caller identifier encoded as a signed 64-bit integer.
 */
SSS_WASM_IMPORT("sample", "caller_identifier", sample_caller_identifier)
int64_t sample_caller_identifier(void);

/**
 * @brief Convert lowercase ASCII letters inside a guest buffer to uppercase in place.
 * @param buffer Pointer to the buffer in guest linear memory.
 * @param length Number of bytes in buffer.
 * @returns Count of characters converted to uppercase.
 */
SSS_WASM_IMPORT("sample", "uppercase_bytes", sample_uppercase_bytes)
int32_t sample_uppercase_bytes(uint8_t *buffer, uint32_t const length);

/**
 * @brief Measure the byte length of a null-terminated ASCII string in guest memory.
 * @param text Null-terminated guest string pointer.
 * @returns Character length of text excluding the terminating null byte.
 */
SSS_WASM_IMPORT("sample", "string_length", sample_string_length)
int32_t sample_string_length(char const *text);

/**
 * @brief Add ten to a 32-bit integer via a secondary module namespace in the same library.
 * @param value Input 32-bit integer operand.
 * @returns Input value incremented by 10.
 */
SSS_WASM_IMPORT("extra", "add_ten", extra_add_ten)
int32_t extra_add_ten(int32_t const value);

/**
 * @brief Invert a boolean flag supplied by a WebAssembly module.
 * @param flag Input boolean flag.
 * @returns Logical negation of flag.
 */
SSS_WASM_IMPORT("sample", "invert_flag", sample_invert_flag)
bool sample_invert_flag(bool const flag);

/**
 * @brief Toggle between SAMPLE_MODE_ADD and SAMPLE_MODE_SUBTRACT.
 * @param mode Current operating mode enum value.
 * @returns Alternate operating mode enum value.
 */
SSS_WASM_IMPORT("sample", "next_mode", sample_next_mode)
SampleMode sample_next_mode(SampleMode const mode);
