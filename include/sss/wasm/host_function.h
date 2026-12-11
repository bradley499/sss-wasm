#pragma once

#ifdef __cplusplus
/**
 * @brief Linkage specifier emitted by shared function declarations in C++ translation units.
 */
#define SSS_WASM_EXTERN_C extern "C"
#else
/**
 * @brief Empty linkage specifier emitted by shared function declarations in C translation units.
 */
#define SSS_WASM_EXTERN_C
#endif

#ifdef __wasm__
/**
 * @brief Annotate a shared host function declaration for WebAssembly guest import resolution.
 * @param module_import_name Import module name string literal.
 * @param function_import_name Import function name string literal.
 * @param function_identifier Declared C or C++ function identifier.
 */
#define SSS_WASM_IMPORT(module_import_name, function_import_name, function_identifier) SSS_WASM_EXTERN_C __attribute__((import_module(module_import_name), import_name(function_import_name)))
#elif defined(__cplusplus)
/**
 * @brief Annotate a shared host function declaration with import metadata, C linkage, and default visibility.
 * @param module_import_name Import module name string literal.
 * @param function_import_name Import function name string literal.
 * @param function_identifier Declared C or C++ function identifier.
 */
#define SSS_WASM_IMPORT(module_import_name, function_import_name, function_identifier) \
    [[maybe_unused]] static constexpr char const *sss_wasm_module_##function_identifier = module_import_name; \
    [[maybe_unused]] static constexpr char const *sss_wasm_import_##function_identifier = function_import_name; \
    SSS_WASM_EXTERN_C __attribute__((visibility("default")))
#else
/**
 * @brief Annotate a shared host function declaration with C linkage and default symbol visibility.
 * @param module_import_name Import module name string literal.
 * @param function_import_name Import function name string literal.
 * @param function_identifier Declared C function identifier.
 */
#define SSS_WASM_IMPORT(module_import_name, function_import_name, function_identifier) SSS_WASM_EXTERN_C __attribute__((visibility("default")))
#endif
