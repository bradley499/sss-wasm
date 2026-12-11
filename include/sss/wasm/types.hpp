#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#if defined(__GNUC__) || defined(__clang__)
/**
 * @brief Symbol visibility annotation applied to public library classes.
 */
#define SSS_WASM_API __attribute__((visibility("default")))
#else
/**
 * @brief Empty symbol visibility annotation when compiler visibility attributes are absent.
 */
#define SSS_WASM_API
#endif

namespace sss::wasm
{
    /**
     * @brief Unique numeric identifier assigned to a loaded WebAssembly module.
     */
    using ModuleIdentifier = uint64_t;

    /**
     * @brief Typed scalar value passed to or returned from a WebAssembly function.
     */
    using Value = std::variant<int32_t, int64_t, float, double>;

    /**
     * @brief Callback invoked when a WebAssembly module prints text output.
     * @param module_identifier Identifier of the module that emitted the text.
     * @param text Output text slice.
     */
    using PrintCallback = std::function<void(ModuleIdentifier module_identifier, std::string_view text)>;

    /**
     * @brief Mutable byte buffer inside a WebAssembly module's linear memory.
     */
    struct Buffer
    {
        /**
         * @brief Pointer to validated bytes inside WebAssembly linear memory.
         */
        uint8_t *data = nullptr;

        /**
         * @brief Length of the buffer in bytes.
         */
        uint32_t length = 0U;
    };

    /**
     * @brief Typed argument value passed from a WebAssembly module to a host function.
     */
    using HostArgument = std::variant<int32_t, int64_t, float, double, std::string_view, Buffer>;

    /**
     * @brief Host function callback invoked from a WebAssembly module with caller identification.
     * @param module_identifier Identifier of the calling WebAssembly module.
     * @param arguments Ordered typed argument list decoded from the WebAssembly call.
     * @returns Optional scalar return value when the host signature defines a return type.
     */
    using HostCallback = std::function<std::optional<Value>(ModuleIdentifier module_identifier, std::vector<HostArgument> const &arguments)>;

    /**
     * @brief Function pointer signature exported by dynamically loaded native host libraries.
     * @param module_identifier Identifier of the calling WebAssembly module.
     * @param arguments Pointer to the decoded argument array, or nullptr when zero arguments exist.
     * @param argument_count Number of elements in arguments.
     * @param return_value Output pointer receiving an optional scalar return value.
     */
    using LibraryFunction = void (*)(ModuleIdentifier module_identifier, HostArgument const *arguments, size_t argument_count, std::optional<Value> *return_value);

    /**
     * @brief Descriptor for one function exported by a dynamically loaded native host library.
     */
    struct LibraryFunctionDescriptor
    {
        /**
         * @brief Import module namespace exposed to WebAssembly modules.
         */
        char const *module_name = nullptr;

        /**
         * @brief Imported function name exposed to WebAssembly modules.
         */
        char const *name = nullptr;

        /**
         * @brief Native host implementation pointer.
         */
        LibraryFunction function = nullptr;

        /**
         * @brief WebAssembly import type signature string.
         */
        char const *signature = nullptr;
    };
} // namespace sss::wasm
