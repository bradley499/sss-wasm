#pragma once

#include "module.hpp"

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace sss::wasm
{
    /**
     * @brief Forward declaration of the background execution watchdog.
     */
    class ExecutionWatchdog;

    /**
     * @brief Forward declaration of internal host function registration state.
     */
    struct RegisteredHostFunction;

    /**
     * @brief Loads, stores, and executes WebAssembly modules concurrently across threads.
     */
    class Runtime
    {
    private:
        /**
         * @brief Metadata for a dynamically loaded native shared library handle.
         */
        struct LoadedLibrary
        {
            /**
             * @brief Shared object handle returned by dlopen.
             */
            void *handle = nullptr;
        };

        /**
         * @brief Validate that module_name and function_name are non-empty, unreserved, and unregistered.
         * @param module_name Import module namespace exposed to WebAssembly modules.
         * @param function_name Import function name within module_name.
         * @throws HostFunctionException When validation fails or an entry already exists.
         */
        void validate_host_registration_unlocked(std::string const &module_name, std::string const &function_name) const;

        /**
         * @brief Register a host callback while holding an exclusive host-function write lock.
         * @param module_name Import module namespace exposed to WebAssembly modules.
         * @param function_name Import function name within module_name.
         * @param signature Signature descriptor string in runtime format.
         * @param callback Host callback invoked with caller identifier and decoded arguments.
         * @throws HostFunctionException When validation, duplicate detection, or registration fails.
         */
        void register_function_unlocked(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback);

        /**
         * @brief Register a direct shared library function while holding an exclusive host-function write lock.
         * @param module_name Import module namespace exposed to WebAssembly modules.
         * @param function_name Import function name within module_name.
         * @param signature Signature descriptor string in runtime format.
         * @param library_function Dynamically loaded native library adapter function pointer.
         * @throws HostFunctionException When validation, duplicate detection, or registration fails.
         */
        void register_library_function_unlocked(std::string const &module_name, std::string const &function_name, std::string const &signature, LibraryFunction library_function);

        /**
         * @brief Unregister all registered host functions in reverse registration order.
         */
        void unregister_functions() noexcept;

        /**
         * @brief Load and register native libraries from resolved shared object file paths.
         * @param library_paths Resolved paths to shared libraries exporting EXPORT_LIBRARY.
         * @throws RuntimeException When opening a library or resolving EXPORT_LIBRARY fails.
         * @throws HostFunctionException When exported descriptors are incomplete or duplicate.
         */
        void load_libraries(std::vector<std::filesystem::path> const &library_paths);

        /**
         * @brief Close all loaded dynamic libraries in reverse load order.
         */
        void unload_libraries() noexcept;

        /**
         * @brief Look up a loaded module by identifier under shared lock.
         * @param module_identifier Identifier of the module to look up.
         * @returns Shared pointer to the loaded Module.
         * @throws ModuleNotFoundException When no module has the specified identifier.
         */
        [[nodiscard]] std::shared_ptr<Module> find_module(ModuleIdentifier module_identifier) const;

        /**
         * @brief Record entry into an active public Runtime operation unless teardown has begun.
         * @throws RuntimeException When the runtime is shutting down.
         */
        void begin_operation() const;

        /**
         * @brief Record completion of an active public Runtime operation and notify teardown waiters.
         */
        void end_operation() const noexcept;

        friend class OperationGuard;

        /**
         * @brief Callback invoked when a loaded module prints text output.
         */
        PrintCallback m_print_callback;

        /**
         * @brief Shared environment variables applied as fallback across all loaded modules.
         */
        std::shared_ptr<SharedEnvironment> m_global_environment;

        /**
         * @brief Stack size in bytes applied to loaded modules.
         */
        uint32_t m_stack_size_bytes;

        /**
         * @brief Host-managed heap size in bytes applied to loaded modules.
         */
        uint32_t m_heap_size_bytes;

        /**
         * @brief Per-call execution timeout in milliseconds, or 0 when disabled.
         */
        uint64_t m_execution_timeout_milliseconds;

        /**
         * @brief Optional background watchdog scheduling per-call execution timeouts.
         */
        std::unique_ptr<ExecutionWatchdog> m_watchdog;

        /**
         * @brief Mutex coordinating in-flight public operations with safe runtime teardown.
         */
        mutable std::mutex m_lifecycle_mutex;

        /**
         * @brief Condition variable notified when in-flight operations complete during teardown.
         */
        mutable std::condition_variable m_lifecycle_condition;

        /**
         * @brief Number of public Runtime operations currently executing.
         */
        mutable uint64_t m_active_operations;

        /**
         * @brief Flag rejecting new operations once destruction begins.
         */
        bool m_shutting_down;

        /**
         * @brief Reader-writer mutex protecting host function and library registration.
         */
        mutable std::shared_mutex m_host_functions_mutex;

        /**
         * @brief Registered host callbacks kept alive for module import resolution.
         */
        std::vector<std::unique_ptr<RegisteredHostFunction>> m_registered_functions;

        /**
         * @brief Dynamically loaded shared library handles.
         */
        std::vector<LoadedLibrary> m_loaded_libraries;

        /**
         * @brief Monotonically increasing counter for assigning module identifiers.
         */
        std::atomic<ModuleIdentifier> m_next_module_identifier;

        /**
         * @brief Reader-writer mutex protecting access to the loaded module table.
         */
        mutable std::shared_mutex m_modules_mutex;

        /**
         * @brief Map of loaded modules keyed by their assigned ModuleIdentifier.
         */
        std::unordered_map<ModuleIdentifier, std::shared_ptr<Module>> m_modules;

    public:
        /**
         * @brief Construct a WebAssembly runtime with explicit execution settings and native libraries.
         * @param print_callback Callback invoked when modules print text output.
         * @param optimise True to enable Fast JIT mode when supported (falling back to interpreter mode otherwise), false for interpreter mode.
         * @param stack_size_bytes Stack size in bytes applied to loaded modules.
         * @param heap_size_bytes Host-managed heap size in bytes applied to loaded modules.
         * @param execution_timeout_milliseconds Per-call execution timeout in milliseconds, or 0 for unlimited.
         * @param library_paths Resolved paths to shared libraries exporting EXPORT_LIBRARY.
         * @param environment_variables Initial global environment variables applied to all modules.
         * @throws RuntimeException When settings are invalid, another runtime is active, WAMR init fails, or library loading fails.
         * @throws HostFunctionException When native library descriptors are invalid or duplicate.
         */
        explicit Runtime(PrintCallback print_callback, bool optimise, uint32_t stack_size_bytes, uint32_t heap_size_bytes, uint64_t execution_timeout_milliseconds, std::vector<std::filesystem::path> const &library_paths, std::unordered_map<std::string, std::string> const &environment_variables = {});

        /**
         * @brief Unload all modules, unregister host functions, close libraries, and release runtime resources.
         */
        ~Runtime();

        Runtime(Runtime const &) = delete;
        Runtime &operator=(Runtime const &) = delete;
        Runtime(Runtime &&) = delete;
        Runtime &operator=(Runtime &&) = delete;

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
         * @throws ModuleLoadException When size limits, loading, import resolution, or instantiation fails.
         * @throws RuntimeException When the runtime is shutting down.
         */
        [[nodiscard]] ModuleIdentifier load_module(std::vector<uint8_t> const &module_binary);

        /**
         * @brief Read a WebAssembly binary file from disk and instantiate it.
         * @param file_path Path to the WebAssembly binary file.
         * @returns Unique ModuleIdentifier assigned to the loaded module.
         * @throws ModuleLoadException When reading, size limits, loading, import resolution, or instantiation fails.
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
         * @param signature Empty string to check existence only, or "(&lt;parameters&gt;)&lt;return&gt;" using
         *                  'i', 'I', 'f', 'F', and '?' wildcards.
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
    };
} // namespace sss::wasm
