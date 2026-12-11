#pragma once

#include <sss/wasm/types.hpp>

#include <memory>
#include <string>
#include <vector>

#include <wasm_export.h>

namespace sss::wasm
{
    namespace detail
    {
        /**
         * @brief Parameter token classifications parsed from a host function signature string.
         */
        enum class HostParameterKind
        {
            /**
             * @brief Signed or unsigned 32-bit integer parameter ('i').
             */
            INT32,

            /**
             * @brief Signed or unsigned 64-bit integer parameter ('I').
             */
            INT64,

            /**
             * @brief 32-bit IEEE 754 floating-point parameter ('f').
             */
            FLOAT32,

            /**
             * @brief 64-bit IEEE 754 floating-point parameter ('F').
             */
            FLOAT64,

            /**
             * @brief Null-terminated WebAssembly linear memory string parameter ('$').
             */
            STRING,

            /**
             * @brief Pointer and byte-length pair inside WebAssembly linear memory ("*~").
             */
            BUFFER
        };

        /**
         * @brief Return type classifications parsed from a host function signature string.
         */
        enum class HostReturnKind
        {
            /**
             * @brief Host function returns no value.
             */
            VOID,

            /**
             * @brief Host function returns a 32-bit integer value ('i').
             */
            INT32,

            /**
             * @brief Host function returns a 64-bit integer value ('I').
             */
            INT64,

            /**
             * @brief Host function returns a 32-bit floating-point value ('f').
             */
            FLOAT32,

            /**
             * @brief Host function returns a 64-bit floating-point value ('F').
             */
            FLOAT64
        };
    } // namespace detail

    /**
     * @brief Heap-pinned state for one registered host function imported by WebAssembly modules.
     */
    struct RegisteredHostFunction
    {
        /**
         * @brief Import module namespace owning this function.
         */
        std::string module_name = {};

        /**
         * @brief Import function name within module_name.
         */
        std::string function_name = {};

        /**
         * @brief Original signature string registered with WAMR.
         */
        std::string signature = {};

        /**
         * @brief Parsed ordered parameter kinds decoded before invoking callback.
         */
        std::vector<detail::HostParameterKind> parameter_kinds = {};

        /**
         * @brief Parsed return kind validated after invoking callback.
         */
        detail::HostReturnKind return_kind = detail::HostReturnKind::VOID;

        /**
         * @brief Registered C++ host callback invoked on WebAssembly import calls.
         */
        HostCallback callback = {};

        /**
         * @brief Direct dynamically loaded native library function pointer, or nullptr for HostCallback entries.
         */
        LibraryFunction library_function = nullptr;

        /**
         * @brief Native symbol descriptor owned by this entry and registered with WAMR.
         */
        NativeSymbol native_symbol = {};
    };

    namespace detail
    {
        /**
         * @brief Validate, parse, and register a host callback with the underlying runtime.
         * @param module_name Import module namespace exposed to WebAssembly modules.
         * @param function_name Import function name within module_name.
         * @param signature Signature descriptor string in runtime format.
         * @param callback Host callback invoked with caller identifier and decoded arguments.
         * @returns Heap-pinned RegisteredHostFunction owning the live native registration.
         * @throws HostFunctionException When signature parsing or native registration fails.
         */
        [[nodiscard]] std::unique_ptr<RegisteredHostFunction> create_registered_host_function(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback);

        /**
         * @brief Validate, parse, and register a direct native library function with the underlying runtime.
         * @param module_name Import module namespace exposed to WebAssembly modules.
         * @param function_name Import function name within module_name.
         * @param signature Signature descriptor string in runtime format.
         * @param library_function Dynamically loaded native library adapter function pointer.
         * @returns Heap-pinned RegisteredHostFunction owning the live native registration.
         * @throws HostFunctionException When signature parsing or native registration fails.
         */
        [[nodiscard]] std::unique_ptr<RegisteredHostFunction> create_registered_library_function(std::string const &module_name, std::string const &function_name, std::string const &signature, LibraryFunction library_function);
    } // namespace detail
} // namespace sss::wasm
