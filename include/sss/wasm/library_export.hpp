#pragma once

#include "types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace sss::wasm
{
    namespace detail
    {
        /**
         * @brief Return thread-local storage holding the calling module identifier for shared libraries.
         * @returns Mutable reference to the per-thread active ModuleIdentifier.
         */
        __attribute__((visibility("hidden"))) inline ModuleIdentifier &active_calling_module_storage() noexcept
        {
            thread_local ModuleIdentifier active_module_identifier = 0U;
            return active_module_identifier;
        }

        /**
         * @brief Scoped guard binding the active calling ModuleIdentifier for native library invocation.
         */
        class CallingModuleScope
        {
        private:
            /**
             * @brief Previously active module identifier restored on scope exit.
             */
            ModuleIdentifier m_previous_module_identifier;

        public:
            /**
             * @brief Bind module_identifier as the active calling module on the current thread.
             * @param module_identifier Identifier of the WebAssembly module invoking the library function.
             */
            explicit CallingModuleScope(ModuleIdentifier const module_identifier) noexcept
                : m_previous_module_identifier(active_calling_module_storage())
            {
                active_calling_module_storage() = module_identifier;
            }

            /**
             * @brief Restore the previous active module identifier on scope exit.
             */
            ~CallingModuleScope()
            {
                active_calling_module_storage() = this->m_previous_module_identifier;
            }

            CallingModuleScope(CallingModuleScope const &) = delete;
            CallingModuleScope &operator=(CallingModuleScope const &) = delete;
            CallingModuleScope(CallingModuleScope &&) = delete;
            CallingModuleScope &operator=(CallingModuleScope &&) = delete;
        };

        /**
         * @brief Return per-library static storage holding registered host function descriptors.
         * @returns Mutable reference to the hidden vector of registered descriptors.
         */
        __attribute__((visibility("hidden"))) inline std::vector<LibraryFunctionDescriptor> &registered_library_descriptors() noexcept
        {
            static std::vector<LibraryFunctionDescriptor> descriptors;
            return descriptors;
        }

        /**
         * @brief Static registration helper appending a function descriptor during shared library loading.
         */
        class LibraryFunctionRegistrar
        {
        public:
            /**
             * @brief Construct and register one native library function entry.
             * @param module_name Target library import module namespace.
             * @param import_name Imported function name exposed to WebAssembly modules.
             * @param function Generated native adapter callback pointer.
             * @param signature Null-terminated deduced WebAssembly type signature string.
             */
            explicit LibraryFunctionRegistrar(char const *module_name, char const *import_name, LibraryFunction const function, char const *signature)
            {
                registered_library_descriptors().push_back(LibraryFunctionDescriptor{module_name, import_name, function, signature});
            }

            LibraryFunctionRegistrar(LibraryFunctionRegistrar const &) = delete;
            LibraryFunctionRegistrar &operator=(LibraryFunctionRegistrar const &) = delete;
            LibraryFunctionRegistrar(LibraryFunctionRegistrar &&) = delete;
            LibraryFunctionRegistrar &operator=(LibraryFunctionRegistrar &&) = delete;
        };

        /**
         * @brief Determine whether ParameterType can act as the pointer half of a memory buffer pair.
         * @tparam ParameterType Unqualified C or C++ parameter type.
         * @returns True for uint8_t or void pointer variants, false otherwise.
         */
        template <typename ParameterType> [[nodiscard]] constexpr bool is_buffer_pointer() noexcept
        {
            using PlainType = std::remove_cv_t<ParameterType>;
            return (std::is_same_v<PlainType, uint8_t *> || std::is_same_v<PlainType, uint8_t const *> || std::is_same_v<PlainType, void *> || std::is_same_v<PlainType, void const *>);
        }

        /**
         * @brief Return the runtime return-type character token for ReturnType.
         * @tparam ReturnType Unqualified C or C++ return type.
         * @returns Signature token character, or '\0' for void.
         */
        template <typename ReturnType> [[nodiscard]] constexpr char return_signature_token() noexcept
        {
            using PlainType = std::remove_cv_t<ReturnType>;
            if constexpr (std::is_void_v<PlainType>)
                return '\0';
            else if constexpr (std::is_same_v<PlainType, bool> || std::is_same_v<PlainType, int32_t> || std::is_same_v<PlainType, uint32_t>)
                return 'i';
            else if constexpr (std::is_same_v<PlainType, int64_t> || std::is_same_v<PlainType, uint64_t>)
                return 'I';
            else if constexpr (std::is_same_v<PlainType, float>)
                return 'f';
            else if constexpr (std::is_same_v<PlainType, double>)
                return 'F';
            else if constexpr (std::is_enum_v<PlainType>)
            {
                using UnderlyingType = std::underlying_type_t<PlainType>;
                static_assert(((sizeof(UnderlyingType) <= 4U) || (sizeof(UnderlyingType) == 8U)), "Unsupported host library enum size");
                if constexpr (sizeof(UnderlyingType) <= 4U)
                    return 'i';
                else
                    return 'I';
            }
            else
                static_assert((sizeof(PlainType) != sizeof(PlainType)), "Unsupported host library return type");
        }

        /**
         * @brief Convert a native scalar return value into a public Value variant.
         * @tparam ReturnType Native return type.
         * @param value Returned scalar value.
         * @returns Public Value holding the converted scalar.
         */
        template <typename ReturnType> [[nodiscard]] Value to_return_value(ReturnType const value) noexcept
        {
            using PlainType = std::remove_cv_t<ReturnType>;
            if constexpr (std::is_same_v<PlainType, bool> || std::is_same_v<PlainType, uint32_t>)
                return Value{static_cast<int32_t>(value)};
            else if constexpr (std::is_same_v<PlainType, uint64_t>)
                return Value{static_cast<int64_t>(value)};
            else if constexpr (std::is_enum_v<PlainType>)
            {
                using UnderlyingType = std::underlying_type_t<PlainType>;
                static_assert(((sizeof(UnderlyingType) <= 4U) || (sizeof(UnderlyingType) == 8U)), "Unsupported host library enum size");
                if constexpr (sizeof(UnderlyingType) <= 4U)
                    return Value{static_cast<int32_t>(static_cast<UnderlyingType>(value))};
                else
                    return Value{static_cast<int64_t>(static_cast<UnderlyingType>(value))};
            }
            else
                return Value{value};
        }

        /**
         * @brief Return the number of signature characters emitted for a single parameter type.
         * @tparam ParameterType Native parameter type.
         * @returns Number of signature characters required (1 or 2).
         */
        template <typename ParameterType> [[nodiscard]] constexpr size_t parameter_token_length() noexcept
        {
            using PlainType = std::remove_cv_t<ParameterType>;
            return (std::is_same_v<PlainType, Buffer> ? 2U : 1U);
        }

        /**
         * @brief Write signature token characters for a single parameter type at offset.
         * @tparam ParameterType Native parameter type.
         * @param buffer Destination character buffer.
         * @param offset Starting index inside buffer.
         */
        template <typename ParameterType> constexpr void write_parameter_tokens(char *buffer, size_t const offset) noexcept
        {
            using PlainType = std::remove_cv_t<ParameterType>;
            if constexpr (std::is_same_v<PlainType, bool> || std::is_same_v<PlainType, int32_t> || std::is_same_v<PlainType, uint32_t>)
                buffer[offset] = 'i';
            else if constexpr (std::is_same_v<PlainType, int64_t> || std::is_same_v<PlainType, uint64_t>)
                buffer[offset] = 'I';
            else if constexpr (std::is_same_v<PlainType, float>)
                buffer[offset] = 'f';
            else if constexpr (std::is_same_v<PlainType, double>)
                buffer[offset] = 'F';
            else if constexpr (std::is_enum_v<PlainType>)
            {
                using UnderlyingType = std::underlying_type_t<PlainType>;
                static_assert(((sizeof(UnderlyingType) <= 4U) || (sizeof(UnderlyingType) == 8U)), "Unsupported host library enum size");
                if constexpr (sizeof(UnderlyingType) <= 4U)
                    buffer[offset] = 'i';
                else
                    buffer[offset] = 'I';
            }
            else if constexpr (std::is_same_v<PlainType, char const *> || std::is_same_v<PlainType, std::string_view>)
                buffer[offset] = '$';
            else if constexpr (std::is_same_v<PlainType, Buffer>)
            {
                buffer[offset] = '*';
                buffer[offset + 1U] = '~';
            }
            else
                static_assert((sizeof(PlainType) != sizeof(PlainType)), "Unsupported host library parameter type");
        }

        /**
         * @brief Extract a typed native parameter value from one decoded HostArgument.
         * @tparam ParameterType Target native parameter type.
         * @param argument Decoded host argument variant.
         * @returns Extracted native parameter value.
         */
        template <typename ParameterType> [[nodiscard]] ParameterType extract_parameter(HostArgument const &argument)
        {
            using PlainType = std::remove_cv_t<ParameterType>;
            if constexpr (std::is_same_v<PlainType, bool>)
                return (std::get<int32_t>(argument) != 0);
            else if constexpr (std::is_same_v<PlainType, uint32_t>)
                return static_cast<uint32_t>(std::get<int32_t>(argument));
            else if constexpr (std::is_same_v<PlainType, uint64_t>)
                return static_cast<uint64_t>(std::get<int64_t>(argument));
            else if constexpr (std::is_enum_v<PlainType>)
            {
                using UnderlyingType = std::underlying_type_t<PlainType>;
                static_assert(((sizeof(UnderlyingType) <= 4U) || (sizeof(UnderlyingType) == 8U)), "Unsupported host library enum size");
                if constexpr (sizeof(UnderlyingType) <= 4U)
                    return static_cast<PlainType>(static_cast<UnderlyingType>(std::get<int32_t>(argument)));
                else
                    return static_cast<PlainType>(static_cast<UnderlyingType>(std::get<int64_t>(argument)));
            }
            else if constexpr (std::is_same_v<PlainType, char const *>)
                return std::get<std::string_view>(argument).data();
            else
                return std::get<PlainType>(argument);
        }

        /**
         * @brief Recursive compile-time mapper building signatures and unpacking HostArguments.
         * @tparam Parameters Ordered parameter types of the wrapped native function.
         */
        template <typename... Parameters> struct ParameterPackMapper;

        /**
         * @brief Internal dispatcher separating adjacent memory buffer pairs from single parameters.
         * @tparam UseBufferPair True when the leading two parameters form a pointer and uint32_t length pair.
         * @tparam Parameters Remaining parameter types.
         */
        template <bool UseBufferPair, typename... Parameters> struct ParameterMapperImplementation;

        /**
         * @brief Base parameter mapper when all parameters have been collected.
         */
        template <> struct ParameterPackMapper<>
        {
            /**
             * @brief Signature character count contributed by an empty parameter list.
             */
            static constexpr size_t SIGNATURE_LENGTH = 0U;

            /**
             * @brief Terminate compile-time signature emission.
             * @param buffer Destination character buffer.
             * @param offset Current write index.
             */
            static constexpr void write_signature(char *buffer, size_t const offset) noexcept
            {
                static_cast<void>(buffer);
                static_cast<void>(offset);
            }

            /**
             * @brief Invoke callable once all decoded arguments have been collected.
             * @tparam Callable Target callable type.
             * @tparam Collected Collected argument types.
             * @param callable Target callable to invoke.
             * @param arguments Original decoded host argument array.
             * @param argument_index Current index in arguments.
             * @param collected Collected C or C++ call arguments.
             * @returns Result returned by callable.
             */
            template <typename Callable, typename... Collected> static decltype(auto) invoke_with(Callable &&callable, HostArgument const *arguments, size_t const argument_index, Collected &&...collected)
            {
                static_cast<void>(arguments);
                static_cast<void>(argument_index);
                return callable(std::forward<Collected>(collected)...);
            }
        };

        /**
         * @brief Parameter mapper specialization handling adjacent pointer and uint32_t buffer pairs.
         * @tparam PointerType Guest pointer parameter type.
         * @tparam LengthType Guest byte-length parameter type.
         * @tparam RemainingParameters Subsequent parameter types.
         */
        template <typename PointerType, typename LengthType, typename... RemainingParameters> struct ParameterMapperImplementation<true, PointerType, LengthType, RemainingParameters...>
        {
            /**
             * @brief Remaining mapper instantiated for tail parameters.
             */
            using TailMapper = ParameterPackMapper<RemainingParameters...>;

            /**
             * @brief Total parameter signature length including this "*~" pair and tail parameters.
             */
            static constexpr size_t SIGNATURE_LENGTH = (2U + TailMapper::SIGNATURE_LENGTH);

            /**
             * @brief Write "*~" and recurse to tail parameters.
             * @param buffer Destination character buffer.
             * @param offset Current write index.
             */
            static constexpr void write_signature(char *buffer, size_t const offset) noexcept
            {
                buffer[offset] = '*';
                buffer[offset + 1U] = '~';
                TailMapper::write_signature(buffer, (offset + 2U));
            }

            /**
             * @brief Unpack one Buffer argument into adjacent pointer and length parameters.
             * @tparam Callable Target callable type.
             * @tparam Collected Previously collected arguments.
             * @param callable Target callable to invoke.
             * @param arguments Decoded host argument array.
             * @param argument_index Current index in arguments.
             * @param collected Previously collected arguments.
             * @returns Result returned by callable.
             */
            template <typename Callable, typename... Collected> static decltype(auto) invoke_with(Callable &&callable, HostArgument const *arguments, size_t const argument_index, Collected &&...collected)
            {
                Buffer const buffer = std::get<Buffer>(arguments[argument_index]);
                return TailMapper::invoke_with(std::forward<Callable>(callable), arguments, (argument_index + 1U), std::forward<Collected>(collected)..., static_cast<PointerType>(buffer.data), static_cast<LengthType>(buffer.length));
            }
        };

        /**
         * @brief Parameter mapper specialization handling a single parameter followed by remaining parameters.
         * @tparam SingleParameter Leading parameter type.
         * @tparam RemainingParameters Subsequent parameter types.
         */
        template <typename SingleParameter, typename... RemainingParameters> struct ParameterMapperImplementation<false, SingleParameter, RemainingParameters...>
        {
            /**
             * @brief Remaining mapper instantiated for tail parameters.
             */
            using TailMapper = ParameterPackMapper<RemainingParameters...>;

            /**
             * @brief Number of signature characters emitted for SingleParameter.
             */
            static constexpr size_t TOKEN_LENGTH = parameter_token_length<SingleParameter>();

            /**
             * @brief Total parameter signature length including SingleParameter and tail parameters.
             */
            static constexpr size_t SIGNATURE_LENGTH = (TOKEN_LENGTH + TailMapper::SIGNATURE_LENGTH);

            /**
             * @brief Write SingleParameter tokens and recurse to tail parameters.
             * @param buffer Destination character buffer.
             * @param offset Current write index.
             */
            static constexpr void write_signature(char *buffer, size_t const offset) noexcept
            {
                write_parameter_tokens<SingleParameter>(buffer, offset);
                TailMapper::write_signature(buffer, (offset + TOKEN_LENGTH));
            }

            /**
             * @brief Extract one HostArgument and recurse to tail parameters.
             * @tparam Callable Target callable type.
             * @tparam Collected Previously collected arguments.
             * @param callable Target callable to invoke.
             * @param arguments Decoded host argument array.
             * @param argument_index Current index in arguments.
             * @param collected Previously collected arguments.
             * @returns Result returned by callable.
             */
            template <typename Callable, typename... Collected> static decltype(auto) invoke_with(Callable &&callable, HostArgument const *arguments, size_t const argument_index, Collected &&...collected)
            {
                return TailMapper::invoke_with(std::forward<Callable>(callable), arguments, (argument_index + 1U), std::forward<Collected>(collected)..., extract_parameter<SingleParameter>(arguments[argument_index]));
            }
        };

        /**
         * @brief Single-parameter recursive step forwarding directly to the non-pair implementation.
         * @tparam SingleParameter Lone parameter type.
         */
        template <typename SingleParameter> struct ParameterPackMapper<SingleParameter> : ParameterMapperImplementation<false, SingleParameter>
        {
        };

        /**
         * @brief Multi-parameter recursive step detecting adjacent buffer pairs at compile time.
         * @tparam FirstParameter Leading parameter type.
         * @tparam SecondParameter Second parameter type.
         * @tparam RemainingParameters Subsequent parameter types.
         */
        template <typename FirstParameter, typename SecondParameter, typename... RemainingParameters> struct ParameterPackMapper<FirstParameter, SecondParameter, RemainingParameters...> : ParameterMapperImplementation<(is_buffer_pointer<FirstParameter>() && std::is_same_v<std::remove_cv_t<SecondParameter>, uint32_t>), FirstParameter, SecondParameter, RemainingParameters...>
        {
        };

        /**
         * @brief Build the null-terminated WebAssembly import signature string for a function signature.
         * @tparam ReturnType Unqualified C or C++ return type.
         * @tparam Parameters Ordered parameter types.
         * @returns Fixed-size constexpr array containing "(&lt;params&gt;)&lt;return&gt;\0".
         */
        template <typename ReturnType, typename... Parameters> [[nodiscard]] constexpr auto build_library_signature() noexcept
        {
            using Mapper = ParameterPackMapper<Parameters...>;
            constexpr char RETURN_TOKEN = return_signature_token<ReturnType>();
            constexpr size_t RETURN_LENGTH = ((RETURN_TOKEN != '\0') ? 1U : 0U);
            constexpr size_t TOTAL_LENGTH = (((Mapper::SIGNATURE_LENGTH + 2U) + RETURN_LENGTH) + 1U);

            std::array<char, TOTAL_LENGTH> buffer{};
            buffer[0] = '(';
            Mapper::write_signature(buffer.data(), 1U);
            buffer[1U + Mapper::SIGNATURE_LENGTH] = ')';
            if constexpr (RETURN_LENGTH == 1U)
                buffer[2U + Mapper::SIGNATURE_LENGTH] = RETURN_TOKEN;
            buffer[TOTAL_LENGTH - 1U] = '\0';
            return buffer;
        }

        /**
         * @brief Adapter generator binding a compile-time function pointer to its signature and wrapper.
         * @tparam FunctionPointer Pointer to the native host function.
         * @tparam SignatureType Pointer type extracted from FunctionPointer.
         */
        template <auto FunctionPointer, typename SignatureType = decltype(FunctionPointer)> struct LibraryFunctionAdapter;

        /**
         * @brief Adapter specialization decomposing a C or C++ function pointer type.
         * @tparam FunctionPointer Pointer to the native host function.
         * @tparam ReturnType Return type of FunctionPointer.
         * @tparam Parameters Ordered parameter types of FunctionPointer.
         */
        template <auto FunctionPointer, typename ReturnType, typename... Parameters> struct LibraryFunctionAdapter<FunctionPointer, ReturnType (*)(Parameters...)>
        {
            /**
             * @brief Deduce null-terminated runtime signature string matching FunctionPointer.
             */
            static constexpr auto SIGNATURE = build_library_signature<ReturnType, Parameters...>();

            /**
             * @brief LibraryFunction entry point binding calling module ID and unpacking HostArguments.
             * @param module_identifier Identifier of the calling WebAssembly module.
             * @param arguments Decoded argument array passed by the runtime.
             * @param argument_count Number of entries in arguments.
             * @param return_value Output slot populated for non-void functions.
             */
            static void invoke(ModuleIdentifier const module_identifier, HostArgument const *arguments, size_t const argument_count, std::optional<Value> *return_value)
            {
                static_cast<void>(argument_count);
                CallingModuleScope const calling_scope(module_identifier);

                if constexpr (std::is_void_v<std::remove_cv_t<ReturnType>>)
                    ParameterPackMapper<Parameters...>::invoke_with(FunctionPointer, arguments, 0U);
                else
                    *return_value = to_return_value(ParameterPackMapper<Parameters...>::invoke_with(FunctionPointer, arguments, 0U));
            }
        };
    } // namespace detail

    /**
     * @brief Return the identifier of the WebAssembly module invoking the current host library function.
     * @returns Active calling ModuleIdentifier on the current thread, or 0 outside a library call.
     */
    [[nodiscard]] inline ModuleIdentifier calling_module() noexcept
    {
        return detail::active_calling_module_storage();
    }
} // namespace sss::wasm

/**
 * @brief Register a host library function using explicit module and import names.
 * @param library_name Target library import module namespace string literal.
 * @param import_name Imported function name string literal exposed to WebAssembly modules.
 * @param function_identifier Declared C or C++ function identifier to register.
 */
#define SSS_WASM_LIBRARY_EXPORT_3(library_name, import_name, function_identifier) \
    namespace \
    { \
        ::sss::wasm::detail::LibraryFunctionRegistrar const sss_wasm_registrar_##function_identifier(library_name, import_name, &::sss::wasm::detail::LibraryFunctionAdapter<&function_identifier>::invoke, ::sss::wasm::detail::LibraryFunctionAdapter<&function_identifier>::SIGNATURE.data()); \
    }

/**
 * @brief Register a host library function using import metadata recorded by SSS_WASM_IMPORT.
 * @param function_identifier Declared C or C++ function identifier to register.
 */
#define SSS_WASM_LIBRARY_EXPORT_1(function_identifier) SSS_WASM_LIBRARY_EXPORT_3(sss_wasm_module_##function_identifier, sss_wasm_import_##function_identifier, function_identifier)

/**
 * @brief Select the three-argument or one-argument library export macro overload.
 * @param first_argument First variadic argument forwarded from SSS_LIBRARY_EXPORT.
 * @param second_argument Second variadic argument or candidate macro.
 * @param third_argument Third variadic argument or unused placeholder.
 * @param selected_macro Selected implementation macro name.
 */
#define SSS_WASM_SELECT_LIBRARY_EXPORT(first_argument, second_argument, third_argument, selected_macro, ...) selected_macro

/**
 * @brief Register a host library function for WebAssembly import with automatic signature deduction.
 *        Accepts either SSS_LIBRARY_EXPORT(function_identifier) or SSS_LIBRARY_EXPORT(library_name, import_name, function_identifier).
 */
#define SSS_LIBRARY_EXPORT(...) SSS_WASM_SELECT_LIBRARY_EXPORT(__VA_ARGS__, SSS_WASM_LIBRARY_EXPORT_3, unused_placeholder, SSS_WASM_LIBRARY_EXPORT_1, unused_placeholder)(__VA_ARGS__)

/**
 * @brief Export all registered host function descriptors for a shared library.
 * @param exposed_functions Output pointer receiving the LibraryFunctionDescriptor array.
 * @returns Number of exported descriptors, or 0 when no entries are registered.
 */
extern "C" __attribute__((visibility("default"), used)) inline int EXPORT_LIBRARY(sss::wasm::LibraryFunctionDescriptor const **exposed_functions)
{
    std::vector<sss::wasm::LibraryFunctionDescriptor> const &descriptors = sss::wasm::detail::registered_library_descriptors();
    *exposed_functions = (descriptors.empty() ? nullptr : descriptors.data());
    return static_cast<int>(descriptors.size());
}
