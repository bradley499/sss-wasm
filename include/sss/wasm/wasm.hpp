#pragma once

#include "exceptions.hpp"
#include "types.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace sss::wasm
{
    /**
     * @brief Forward declaration of the internal WebAssembly execution runtime.
     */
    class Runtime;

    namespace detail
    {
        /**
         * @brief Determine whether ArgumentType can be forwarded to Wasm::call_function.
         * @tparam ArgumentType Candidate argument type passed to call_function.
         * @returns True for supported enums and types constructible as Value, false otherwise.
         */
        template <typename ArgumentType> [[nodiscard]] constexpr bool is_supported_call_argument() noexcept
        {
            using PlainType = std::decay_t<ArgumentType>;
            if constexpr (std::is_enum_v<PlainType>)
            {
                using UnderlyingType = std::underlying_type_t<PlainType>;
                return ((sizeof(UnderlyingType) <= 4U) || (sizeof(UnderlyingType) == 8U));
            }
            else
            {
                return std::is_constructible_v<Value, ArgumentType>;
            }
        }

        /**
         * @brief Convert a scalar or enum call argument into a public Value variant.
         * @tparam ArgumentType Scalar or enum argument type.
         * @param argument Argument value forwarded from call_function.
         * @returns Public Value holding the converted argument.
         */
        template <typename ArgumentType> [[nodiscard]] Value to_call_value(ArgumentType &&argument)
        {
            using PlainType = std::decay_t<ArgumentType>;
            if constexpr (std::is_enum_v<PlainType>)
            {
                using UnderlyingType = std::underlying_type_t<PlainType>;
                static_assert(((sizeof(UnderlyingType) <= 4U) || (sizeof(UnderlyingType) == 8U)), "Unsupported WebAssembly enum size");
                if constexpr (sizeof(UnderlyingType) <= 4U)
                    return Value{static_cast<int32_t>(static_cast<UnderlyingType>(argument))};
                else
                    return Value{static_cast<int64_t>(static_cast<UnderlyingType>(argument))};
            }
            else
            {
                return Value(std::forward<ArgumentType>(argument));
            }
        }
    } // namespace detail

    /**
     * @brief Top-level entry point managing WebAssembly configuration, module lifecycle, and execution.
     */
    class SSS_WASM_API Wasm
    {
    public:
        /**
         * @brief Construct and configure the WebAssembly environment from an optional YAML file and print callback.
         * @param configuration_file_path Optional path to a YAML configuration file.
         * @param print_callback Callback invoked when modules print text output.
         * @throws ConfigurationException When YAML configuration parsing or validation fails.
         * @throws RuntimeException When runtime initialization, library loading, or single-instance checks fail.
         * @throws HostFunctionException When native library function descriptors are invalid or duplicate.
         */
        explicit Wasm(std::filesystem::path const &configuration_file_path = {}, PrintCallback print_callback = {});

        /**
         * @brief Unload all modules and release underlying WebAssembly runtime resources.
         */
        ~Wasm();

        Wasm(Wasm const &) = delete;
        Wasm &operator=(Wasm const &) = delete;
        Wasm(Wasm &&) = delete;
        Wasm &operator=(Wasm &&) = delete;

        /**
         * @brief Register a C++ host callback callable by imported name from WebAssembly modules.
         * @param module_name Import module namespace exposed to WebAssembly modules.
         * @param function_name Import function name within module_name.
         * @param signature Signature string in format "(&lt;parameters&gt;)&lt;optional_return&gt;" where parameters use
         *                  'i' (int32_t), 'I' (int64_t), 'f' (float), 'F' (double), '$' (std::string_view),
         *                  and "*~" (Buffer), and optional_return uses empty, 'i', 'I', 'f', or 'F'.
         * @param callback Host callback receiving the calling ModuleIdentifier and decoded arguments.
         * @throws HostFunctionException When names are empty, callback is null, signature is invalid, reserved, or duplicate.
         * @throws RuntimeException When the runtime is shutting down.
         */
        void register_function(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback);

        /**
         * @brief Set or overwrite an environment variable shared across all loaded and future modules.
         * @param name Non-empty environment variable name not containing '='.
         * @param value Environment variable string value.
         * @throws RuntimeException When name is empty, contains '=', or runtime is shutting down.
         */
        void set_environment_variable(std::string const &name, std::string const &value);

        /**
         * @brief Set or overwrite a per-module environment variable override.
         * @param module_identifier Identifier of the target module.
         * @param name Non-empty environment variable name not containing '='.
         * @param value Environment variable string value.
         * @throws RuntimeException When name is invalid or runtime is shutting down.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         */
        void set_environment_variable(ModuleIdentifier module_identifier, std::string const &name, std::string const &value);

        /**
         * @brief Load and instantiate a WebAssembly module from a binary buffer.
         * @param module_binary Complete WebAssembly binary bytes.
         * @returns Unique ModuleIdentifier assigned to the loaded module.
         * @throws ModuleLoadException When loading, import resolution, or instantiation fails.
         * @throws RuntimeException When the runtime is shutting down.
         */
        [[nodiscard]] ModuleIdentifier load_module(std::vector<uint8_t> const &module_binary);

        /**
         * @brief Read a WebAssembly binary file from disk and instantiate it.
         * @param file_path Path to the WebAssembly binary file.
         * @returns Unique ModuleIdentifier assigned to the loaded module.
         * @throws ModuleLoadException When reading, loading, import resolution, or instantiation fails.
         * @throws RuntimeException When the runtime is shutting down.
         */
        [[nodiscard]] ModuleIdentifier load_module(std::filesystem::path const &file_path);

        /**
         * @brief Unload a module from the runtime registry.
         * @param module_identifier Identifier of the module to unload.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         * @throws RuntimeException When the runtime is shutting down.
         */
        void unload_module(ModuleIdentifier module_identifier);

        /**
         * @brief Check whether a loaded module has encountered a fatal runtime error.
         * @param module_identifier Identifier of the module to inspect.
         * @returns True when the module is faulted, false otherwise.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         * @throws RuntimeException When the runtime is shutting down.
         */
        [[nodiscard]] bool is_module_faulted(ModuleIdentifier module_identifier) const;

        /**
         * @brief Reinstantiate a module to clear any fatal fault and reset guest state.
         * @param module_identifier Identifier of the module to reset.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         * @throws ModuleLoadException When reinstantiation fails.
         * @throws ExecutionException When called re-entrantly on the executing module.
         * @throws RuntimeException When the runtime is shutting down.
         */
        void reset_module(ModuleIdentifier module_identifier);

        /**
         * @brief Request asynchronous termination of any active execution inside a loaded module.
         * @param module_identifier Identifier of the target module.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         * @throws RuntimeException When the runtime is shutting down.
         */
        void terminate_module(ModuleIdentifier module_identifier);

        /**
         * @brief Check whether a loaded module exports a function matching an optional signature.
         * @param module_identifier Identifier of the target module.
         * @param function_name Name of the exported WebAssembly function.
         * @param signature Empty string to check existence only, or "(&lt;parameters&gt;)&lt;return&gt;" where
         *                  &lt;parameters&gt; is '?' (any parameters) or zero or more of 'i' (int32_t),
         *                  'I' (int64_t), 'f' (float), or 'F' (double), and &lt;return&gt; is empty (void),
         *                  '?' (any return), 'i', 'I', 'f', or 'F'.
         * @returns True when a matching exported function exists, false otherwise.
         * @throws ExecutionException When signature syntax or type tokens are invalid.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         * @throws RuntimeException When the runtime is shutting down.
         */
        [[nodiscard]] bool has_function(ModuleIdentifier module_identifier, std::string const &function_name, std::string const &signature = {}) const;

        /**
         * @brief Call an exported function on a loaded module in a thread-safe manner.
         * @param module_identifier Identifier of the target module.
         * @param function_name Name of the exported WebAssembly function.
         * @param arguments Ordered argument list matching the function signature.
         * @returns Optional scalar result value produced by the WebAssembly function, or std::nullopt for void.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         * @throws ModuleFaultedException When the module is already faulted.
         * @throws TimeoutException When execution exceeds the configured timeout.
         * @throws ExecutionException When lookup, signature check, re-entrancy check, or execution fails.
         * @throws RuntimeException When the runtime is shutting down.
         */
        std::optional<Value> call_function(ModuleIdentifier module_identifier, std::string const &function_name, std::vector<Value> const &arguments = {});

        /**
         * @brief Call an exported function on a loaded module using variadic scalar or enum arguments.
         * @tparam Arguments Scalar or enum argument types convertible to Value.
         * @param module_identifier Identifier of the target module.
         * @param function_name Name of the exported WebAssembly function.
         * @param arguments Ordered scalar or enum arguments forwarded as Value entries.
         * @returns Optional scalar result value produced by the WebAssembly function, or std::nullopt for void.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         * @throws ModuleFaultedException When the module is already faulted.
         * @throws TimeoutException When execution exceeds the configured timeout.
         * @throws ExecutionException When lookup, signature check, re-entrancy check, or execution fails.
         * @throws RuntimeException When the runtime is shutting down.
         */
        template <typename... Arguments, typename = std::enable_if_t<((sizeof...(Arguments) > 0U) && (detail::is_supported_call_argument<Arguments>() && ...))>> std::optional<Value> call_function(ModuleIdentifier const module_identifier, std::string const &function_name, Arguments &&...arguments)
        {
            return this->call_function(module_identifier, function_name, std::vector<Value>{detail::to_call_value(std::forward<Arguments>(arguments))...});
        }

    private:
        /**
         * @brief Owned internal runtime instance configured from YAML settings.
         */
        std::unique_ptr<Runtime> m_runtime;
    };
} // namespace sss::wasm
