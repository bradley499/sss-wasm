#pragma once

#include <sss/wasm/types.hpp>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

/**
 * @brief Forward declaration of the loaded WebAssembly module structure.
 */
struct WASMModuleCommon;

/**
 * @brief Forward declaration of the instantiated WebAssembly module structure.
 */
struct WASMModuleInstanceCommon;

/**
 * @brief Forward declaration of the WebAssembly execution environment structure.
 */
struct WASMExecEnv;

namespace sss::wasm
{
    /**
     * @brief Forward declaration of the background execution watchdog.
     */
    class ExecutionWatchdog;

    class Module;

    /**
     * @brief Thread-safe key-value storage for environment variables shared across calls.
     */
    class SharedEnvironment
    {
    private:
        /**
         * @brief Reader-writer mutex protecting access to m_variables.
         */
        mutable std::shared_mutex m_mutex;

        /**
         * @brief Map of environment variable values keyed by variable name.
         */
        std::unordered_map<std::string, std::string> m_variables;

    public:
        /**
         * @brief Construct environment storage optionally seeded with initial variables.
         * @param initial_variables Initial name-to-value environment variable mapping.
         */
        explicit SharedEnvironment(std::unordered_map<std::string, std::string> initial_variables = {});

        SharedEnvironment(SharedEnvironment const &) = delete;
        SharedEnvironment &operator=(SharedEnvironment const &) = delete;
        SharedEnvironment(SharedEnvironment &&) = delete;
        SharedEnvironment &operator=(SharedEnvironment &&) = delete;

        /**
         * @brief Assign or overwrite an environment variable entry.
         * @param name Non-empty environment variable name.
         * @param value Environment variable string value.
         */
        void set(std::string const &name, std::string const &value);

        /**
         * @brief Look up an environment variable value by name.
         * @param name Environment variable name to search for.
         * @returns Variable value if present, or std::nullopt when absent.
         */
        [[nodiscard]] std::optional<std::string> find(std::string const &name) const;
    };

    /**
     * @brief Per-instance metadata attached to instantiated guest modules for native callbacks.
     */
    struct ModuleInstanceContext
    {
        /**
         * @brief Unique runtime identifier assigned to the owning module.
         */
        ModuleIdentifier module_identifier = 0U;

        /**
         * @brief Non-owning pointer to the owning Module instance.
         */
        Module *module = nullptr;
    };

    /**
     * @brief Loads, validates, and executes an instantiated WebAssembly module.
     */
    class Module
    {
    private:
        /**
         * @brief Cached guest heap allocation storing a resolved environment variable string.
         */
        struct CachedEnvironmentAllocation
        {
            /**
             * @brief Cached string value currently written into guest memory.
             */
            std::string value = {};

            /**
             * @brief Guest linear memory offset returned by wasm_runtime_module_malloc.
             */
            uint64_t app_offset = 0U;
        };

        /**
         * @brief Release all owned module and instance handles in reverse creation order.
         */
        void destroy() noexcept;

        /**
         * @brief Unique identifier assigned to this module instance.
         */
        ModuleIdentifier m_module_identifier;

        /**
         * @brief Per-instance context pointer bound to the underlying module instance.
         */
        ModuleInstanceContext m_instance_context;

        /**
         * @brief Optional callback invoked when this module emits print output.
         */
        PrintCallback m_print_callback;

        /**
         * @brief Execution stack size in bytes applied to this module.
         */
        uint32_t m_stack_size_bytes;

        /**
         * @brief Host-managed linear heap size in bytes applied to this module.
         */
        uint32_t m_heap_size_bytes;

        /**
         * @brief Per-call execution timeout in milliseconds, or 0 when disabled.
         */
        uint64_t m_execution_timeout_milliseconds;

        /**
         * @brief Non-owning pointer to the runtime execution watchdog, or nullptr when timeouts are disabled.
         */
        ExecutionWatchdog *m_watchdog;

        /**
         * @brief Shared fallback environment variables applied across all modules.
         */
        std::shared_ptr<SharedEnvironment> m_global_environment;

        /**
         * @brief Per-module environment variable overrides preserved across reset.
         */
        SharedEnvironment m_module_environment;

        /**
         * @brief Per-key guest heap allocations backing resolved getenv pointers.
         */
        std::unordered_map<std::string, CachedEnvironmentAllocation> m_environment_allocations;

        /**
         * @brief Owned copy of the module binary backing loaded bytecode pointers until unload completes.
         */
        std::vector<uint8_t> m_module_binary;

        /**
         * @brief Loaded WebAssembly module handle.
         */
        WASMModuleCommon *m_module;

        /**
         * @brief Instantiated WebAssembly module handle.
         */
        WASMModuleInstanceCommon *m_module_instance;

        /**
         * @brief Cached WAMR execution environment reused across serialized calls on this module.
         */
        WASMExecEnv *m_execution_environment;

        /**
         * @brief Indicates whether this module encountered a fatal runtime error.
         */
        std::atomic<bool> m_faulted;

        /**
         * @brief Indicates whether the most recent active call was aborted by timeout.
         */
        std::atomic<bool> m_timed_out;

        /**
         * @brief Mutex serializing calls on this module instance.
         */
        std::mutex m_execution_mutex;

        /**
         * @brief Mutex synchronizing active call termination against instance teardown.
         */
        std::mutex m_termination_mutex;

        /**
         * @brief True while a WebAssembly call is actively executing on m_module_instance.
         */
        bool m_call_active;

        /**
         * @brief Mark an active call as having exceeded its execution timeout.
         */
        void mark_timed_out() noexcept;

        /**
         * @brief Set whether an active WebAssembly call can currently receive termination requests.
         * @param active True when entering execution, false when leaving execution.
         */
        void set_call_active(bool active) noexcept;

        friend class CallTerminationGuard;

    public:
        /**
         * @brief Construct and instantiate a WebAssembly module from a binary buffer.
         * @param module_identifier Unique identifier assigned to this module instance.
         * @param module_binary Complete WebAssembly binary bytes.
         * @param print_callback Optional callback invoked on guest print output.
         * @param stack_size_bytes Execution stack size in bytes.
         * @param heap_size_bytes Host-managed linear heap size in bytes.
         * @param execution_timeout_milliseconds Execution timeout in milliseconds, or 0 for unlimited.
         * @param watchdog Non-owning execution watchdog pointer, or nullptr when timeout is disabled.
         * @param global_environment Shared fallback environment map across all runtime modules.
         * @throws ModuleLoadException When loading, import resolution, or instantiation fails.
         */
        explicit Module(ModuleIdentifier module_identifier, std::vector<uint8_t> const &module_binary, PrintCallback print_callback, uint32_t stack_size_bytes, uint32_t heap_size_bytes, uint64_t execution_timeout_milliseconds, ExecutionWatchdog *watchdog, std::shared_ptr<SharedEnvironment> global_environment);

        /**
         * @brief Deinstantiate and unload the WebAssembly module.
         */
        ~Module();

        Module(Module const &) = delete;
        Module &operator=(Module const &) = delete;
        Module(Module &&) = delete;
        Module &operator=(Module &&) = delete;

        /**
         * @brief Check whether this module encountered a fatal runtime error.
         * @returns True when the module is faulted, false otherwise.
         */
        [[nodiscard]] bool is_faulted() const noexcept;

        /**
         * @brief Request asynchronous termination of any active call on this module.
         */
        void terminate() noexcept;

        /**
         * @brief Reinstantiate the module to clear any fatal fault and reset guest state.
         * @throws ModuleLoadException When reinstantiation fails.
         * @throws ExecutionException When called re-entrantly on the executing module.
         */
        void reset();

        /**
         * @brief Set or overwrite a per-module environment variable override.
         * @param name Validated non-empty environment variable name.
         * @param value Environment variable string value.
         */
        void set_environment_variable(std::string const &name, std::string const &value);

        /**
         * @brief Resolve an environment variable for guest getenv calls into linear memory.
         * @param variable_name Null-terminated variable name read from guest memory.
         * @returns Guest linear memory offset to a null-terminated value, or 0 if unset or on allocation error.
         */
        [[nodiscard]] int32_t resolve_environment_variable(char const *variable_name);

        /**
         * @brief Check whether this module exports a function matching an optional signature.
         * @param function_name Name of the exported WebAssembly function.
         * @param signature Empty string to check existence only, or "(&lt;parameters&gt;)&lt;return&gt;" using
         *                  'i', 'I', 'f', 'F', and '?' wildcards.
         * @returns True when a matching exported function exists, false otherwise.
         * @throws ExecutionException When signature syntax or type tokens are invalid.
         */
        [[nodiscard]] bool has_function(std::string const &function_name, std::string const &signature = {}) const;

        /**
         * @brief Call an exported WebAssembly function with typed arguments.
         * @param function_name Name of the exported WebAssembly function.
         * @param arguments Ordered argument list matching the function signature.
         * @returns Optional scalar result value produced by the WebAssembly function, or std::nullopt for void.
         * @throws ModuleFaultedException When the module is already faulted.
         * @throws TimeoutException When execution exceeds the configured timeout.
         * @throws ExecutionException When lookup, signature validation, re-entrancy check, or execution fails.
         */
        std::optional<Value> call(std::string const &function_name, std::vector<Value> const &arguments = {});
    };
} // namespace sss::wasm
