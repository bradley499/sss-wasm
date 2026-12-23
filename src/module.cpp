#include "module.hpp"

#include <sss/wasm/exceptions.hpp>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <wasm_export.h>

#include "execution_watchdog.hpp"

namespace
{
    /**
     * @brief Active module print routing state for the current operating system thread.
     */
    struct ActivePrintTarget
    {
        /**
         * @brief Identifier of the module currently executing on this thread.
         */
        sss::wasm::ModuleIdentifier module_identifier = 0U;

        /**
         * @brief Pointer to the active module print callback, or nullptr if unset.
         */
        sss::wasm::PrintCallback const *callback = nullptr;
    };

    /**
     * @brief Per-thread target receiving WAMR BH_VPRINTF output during module calls.
     */
    thread_local ActivePrintTarget active_print_target{};
} // namespace

/**
 * @brief Hook invoked by WAMR os_printf and os_vprintf for built-in libc print output.
 * @param format Null-terminated printf format string.
 * @param arguments Variadic argument list forwarded from WAMR.
 * @returns Number of formatted characters, or a negative value on error.
 */
extern "C" int sss_wasm_vprintf(char const *format, va_list arguments)
{
    if (format == nullptr)
        return -1;

    try
    {
        va_list measurement_arguments;
        va_copy(measurement_arguments, arguments);
        int const required_length = std::vsnprintf(nullptr, 0U, format, measurement_arguments);
        va_end(measurement_arguments);

        if (required_length < 0)
            return required_length;

        if ((active_print_target.callback != nullptr) && (*active_print_target.callback))
        {
            std::string formatted(static_cast<size_t>(required_length) + 1U, '\0');
            std::vsnprintf(formatted.data(), formatted.size(), format, arguments);
            formatted.pop_back();
            (*active_print_target.callback)(active_print_target.module_identifier, formatted);
        }

        return required_length;
    }
    catch (...)
    {
        return -1;
    }
}

namespace sss::wasm
{
    namespace
    {
        /**
         * @brief Minimum allowed WebAssembly execution stack size in bytes (1 KB).
         */
        constexpr uint32_t MINIMUM_STACK_SIZE_BYTES = 1024U;

        /**
         * @brief Minimum allowed WebAssembly host-managed heap size in bytes (1 KB).
         */
        constexpr uint32_t MINIMUM_HEAP_SIZE_BYTES = 1024U;

        /**
         * @brief Mutex serializing first-time WAMR thread-environment initialization across threads.
         */
        std::mutex thread_environment_mutex;

        /**
         * @brief Thread-local RAII guard attaching worker threads once and detaching on thread exit.
         */
        class ThreadEnvironmentGuard
        {
        private:
            /**
             * @brief True when this guard initialized the calling thread's WAMR environment.
             */
            bool m_owns_thread_environment;

        public:
            /**
             * @brief Construct an unattached thread environment guard.
             */
            explicit ThreadEnvironmentGuard() noexcept
                : m_owns_thread_environment(false)
            {
            }

            /**
             * @brief Destroy the calling thread's WAMR environment when owned by this guard.
             */
            ~ThreadEnvironmentGuard()
            {
                if (this->m_owns_thread_environment)
                {
                    wasm_runtime_destroy_thread_env();
                    this->m_owns_thread_environment = false;
                }
            }

            ThreadEnvironmentGuard(ThreadEnvironmentGuard const &) = delete;
            ThreadEnvironmentGuard &operator=(ThreadEnvironmentGuard const &) = delete;
            ThreadEnvironmentGuard(ThreadEnvironmentGuard &&) = delete;
            ThreadEnvironmentGuard &operator=(ThreadEnvironmentGuard &&) = delete;

            /**
             * @brief Ensure the calling thread has an initialized WAMR thread environment.
             * @returns True when the thread environment is ready, false when initialization failed.
             */
            [[nodiscard]] bool ensure_attached() noexcept
            {
                if (wasm_runtime_thread_env_inited())
                    return true;

                std::lock_guard<std::mutex> lock(thread_environment_mutex);
                if (wasm_runtime_thread_env_inited())
                    return true;

                if (!wasm_runtime_init_thread_env())
                    return false;

                this->m_owns_thread_environment = true;
                return true;
            }
        };

        /**
         * @brief Per-thread guard attaching worker threads once and detaching on thread exit.
         */
        thread_local ThreadEnvironmentGuard thread_environment_guard;

        /**
         * @brief Flag indicating whether the current thread is already inside a module call or reset.
         */
        thread_local bool thread_execution_active = false;

        /**
         * @brief Scoped RAII guard preventing nested module execution or reset on the same thread.
         */
        class ReentrancyGuard
        {
        private:
            /**
             * @brief Tracks whether this guard acquired thread-level execution ownership.
             */
            bool m_active;

        public:
            /**
             * @brief Reject nested module calls or resets on the calling thread and record entry.
             * @throws ExecutionException When a module call or reset is already active on this thread.
             */
            explicit ReentrancyGuard()
                : m_active(false)
            {
                if (thread_execution_active)
                    throw ExecutionException("Nested WebAssembly call or reset on the same thread is not supported");
                thread_execution_active = true;
                this->m_active = true;
            }

            /**
             * @brief Release thread-level execution ownership on scope exit.
             */
            ~ReentrancyGuard()
            {
                if (this->m_active)
                    thread_execution_active = false;
            }

            ReentrancyGuard(ReentrancyGuard const &) = delete;
            ReentrancyGuard &operator=(ReentrancyGuard const &) = delete;
            ReentrancyGuard(ReentrancyGuard &&) = delete;
            ReentrancyGuard &operator=(ReentrancyGuard &&) = delete;
        };

        /**
         * @brief Size of error message buffer passed to WAMR loading and instantiation APIs.
         */
        constexpr size_t ERROR_BUFFER_SIZE = 1024U;

        /**
         * @brief Scoped RAII guard ensuring thread attachment and managing print routing.
         */
        class ExecutionScope
        {
        private:
            /**
             * @brief Restore the previous thread-local print target.
             */
            void cleanup() noexcept
            {
                if (this->m_has_print_target)
                {
                    active_print_target = this->m_previous_target;
                    this->m_has_print_target = false;
                }
            }

            /**
             * @brief Indicates whether this scope replaced the thread-local print target.
             */
            bool m_has_print_target;

            /**
             * @brief Previously bound print target saved for restoration on scope exit.
             */
            ActivePrintTarget m_previous_target;

        public:
            /**
             * @brief Ensure the calling thread is attached and optionally bind print target.
             * @param module_identifier Identifier of the executing module.
             * @param print_callback Pointer to module print callback, or nullptr.
             * @throws ExecutionException When WAMR thread environment setup fails.
             */
            explicit ExecutionScope(ModuleIdentifier const module_identifier = 0U, PrintCallback const *print_callback = nullptr)
                : m_has_print_target(false),
                  m_previous_target(active_print_target)
            {
                if (!thread_environment_guard.ensure_attached())
                    throw ExecutionException("Failed to initialize WebAssembly thread environment");

                if (print_callback != nullptr)
                {
                    active_print_target.module_identifier = module_identifier;
                    active_print_target.callback = print_callback;
                    this->m_has_print_target = true;
                }
            }

            /**
             * @brief Restore print routing on scope exit.
             */
            ~ExecutionScope()
            {
                this->cleanup();
            }

            ExecutionScope(ExecutionScope const &) = delete;
            ExecutionScope &operator=(ExecutionScope const &) = delete;
            ExecutionScope(ExecutionScope &&) = delete;
            ExecutionScope &operator=(ExecutionScope &&) = delete;
        };

        /**
         * @brief Convert a public Value variant into a WAMR wasm_val_t matching expected_kind.
         * @param value Public scalar Value variant.
         * @param expected_kind Expected WAMR parameter value kind.
         * @param function_name Function name included in error messages.
         * @param parameter_index Zero-based parameter index included in error messages.
         * @returns Populated WAMR wasm_val_t structure.
         * @throws ExecutionException When the variant type does not match expected_kind.
         */
        [[nodiscard]] wasm_val_t to_wamr_value(Value const &value, wasm_valkind_t const expected_kind, std::string const &function_name, uint32_t const parameter_index)
        {
            wasm_val_t converted_value;
            std::memset(&converted_value, 0, sizeof(converted_value));

            std::visit(
                [&converted_value](auto const typed_value)
                {
                    using ScalarType = std::decay_t<decltype(typed_value)>;
                    if constexpr (std::is_same_v<ScalarType, int32_t>)
                    {
                        converted_value.kind = WASM_I32;
                        converted_value.of.i32 = typed_value;
                    }
                    else if constexpr (std::is_same_v<ScalarType, int64_t>)
                    {
                        converted_value.kind = WASM_I64;
                        converted_value.of.i64 = typed_value;
                    }
                    else if constexpr (std::is_same_v<ScalarType, float>)
                    {
                        converted_value.kind = WASM_F32;
                        converted_value.of.f32 = typed_value;
                    }
                    else if constexpr (std::is_same_v<ScalarType, double>)
                    {
                        converted_value.kind = WASM_F64;
                        converted_value.of.f64 = typed_value;
                    }
                },
                value);

            if (converted_value.kind != expected_kind)
                throw ExecutionException("Argument type mismatch for function \"" + function_name + "\" at parameter index " + std::to_string(parameter_index));

            return converted_value;
        }

        /**
         * @brief Convert a WAMR wasm_val_t result into a public Value variant.
         * @param wamr_value WAMR scalar value returned by a function invocation.
         * @param function_name Function name included in error messages.
         * @param result_index Zero-based result index included in error messages.
         * @returns Public Value variant holding the converted scalar value.
         * @throws ExecutionException When the WAMR result kind is unsupported.
         */
        [[nodiscard]] Value from_wamr_value(wasm_val_t const &wamr_value, std::string const &function_name, uint32_t const result_index)
        {
            switch (wamr_value.kind)
            {
                case WASM_I32:
                    return Value{wamr_value.of.i32};
                case WASM_I64:
                    return Value{wamr_value.of.i64};
                case WASM_F32:
                    return Value{wamr_value.of.f32};
                case WASM_F64:
                    return Value{wamr_value.of.f64};
                default:
                    throw ExecutionException("Unsupported WebAssembly result type for function \"" + function_name + "\" at result index " + std::to_string(result_index));
            }
        }

        /**
         * @brief Parsed parameter and return constraints extracted from a function query signature.
         */
        struct ParsedQuerySignature
        {
            /**
             * @brief True when parameter count and types must match parameters.
             */
            bool check_parameters = false;

            /**
             * @brief Expected ordered parameter value kinds when check_parameters is true.
             */
            std::vector<wasm_valkind_t> parameters = {};

            /**
             * @brief True when return count and type must match expect_void_return or return_kind.
             */
            bool check_return = false;

            /**
             * @brief True when the queried function must return zero values.
             */
            bool expect_void_return = false;

            /**
             * @brief Expected single result value kind when check_return is true and expect_void_return is false.
             */
            wasm_valkind_t return_kind = WASM_I32;
        };

        /**
         * @brief Convert a scalar query signature token into a WAMR value kind.
         * @param token Signature character token ('i', 'I', 'f', or 'F').
         * @returns Matching WAMR value kind, or std::nullopt when token is unsupported.
         */
        [[nodiscard]] std::optional<wasm_valkind_t> query_token_to_wamr_kind(char const token) noexcept
        {
            switch (token)
            {
                case 'i':
                    return WASM_I32;
                case 'I':
                    return WASM_I64;
                case 'f':
                    return WASM_F32;
                case 'F':
                    return WASM_F64;
                default:
                    return std::nullopt;
            }
        }

        /**
         * @brief Parse an optional function query signature supporting '?' wildcards.
         * @param signature Empty string for existence-only check, or "(&lt;parameters&gt;)&lt;return&gt;".
         * @returns Parsed signature constraints ready for export comparison.
         * @throws ExecutionException When signature syntax or type tokens are invalid.
         */
        [[nodiscard]] ParsedQuerySignature parse_query_signature(std::string const &signature)
        {
            ParsedQuerySignature parsed;
            if (signature.empty())
                return parsed;

            if ((signature.size() < 2U) || (signature[0] != '('))
                throw ExecutionException("Invalid function query signature \"" + signature + "\"");

            size_t const closing_index = signature.find(')', 1U);
            if (closing_index == std::string::npos)
                throw ExecutionException("Missing closing ')' in function query signature \"" + signature + "\"");

            std::string const parameter_section = signature.substr(1U, (closing_index - 1U));
            if (parameter_section != "?")
            {
                parsed.check_parameters = true;
                parsed.parameters.reserve(parameter_section.size());
                for (char const token : parameter_section)
                {
                    std::optional<wasm_valkind_t> const value_kind = query_token_to_wamr_kind(token);
                    if (!value_kind.has_value())
                        throw ExecutionException("Unsupported parameter token in function query signature \"" + signature + "\"");
                    parsed.parameters.push_back(value_kind.value());
                }
            }

            size_t const return_index = (closing_index + 1U);
            size_t const remaining_length = (signature.size() - return_index);
            if (remaining_length == 0U)
            {
                parsed.check_return = true;
                parsed.expect_void_return = true;
                return parsed;
            }

            if (remaining_length != 1U)
                throw ExecutionException("Multiple return types are not supported in function query signature \"" + signature + "\"");

            char const return_token = signature[return_index];
            if (return_token == '?')
                return parsed;

            std::optional<wasm_valkind_t> const return_kind = query_token_to_wamr_kind(return_token);
            if (!return_kind.has_value())
                throw ExecutionException("Unsupported return token in function query signature \"" + signature + "\"");

            parsed.check_return = true;
            parsed.expect_void_return = false;
            parsed.return_kind = return_kind.value();
            return parsed;
        }
    } // namespace

    /**
     * @brief Scoped RAII guard coordinating active-call state and execution timeout scheduling.
     */
    class CallTerminationGuard
    {
    private:
        /**
         * @brief Executing Module protected by this guard.
         */
        Module *m_module;

        /**
         * @brief Non-owning pointer to the execution watchdog, or nullptr when disabled.
         */
        ExecutionWatchdog *m_watchdog;

        /**
         * @brief Scheduled watchdog cancellation token, or 0 when unscheduled.
         */
        uint64_t m_token;

    public:
        /**
         * @brief Mark target_module active and optionally arm the timeout watchdog.
         * @param target_module Module entering execution.
         * @param execution_timeout_milliseconds Timeout limit in milliseconds, or 0 for unlimited.
         * @param watchdog Execution watchdog pointer, or nullptr when timeout is disabled.
         */
        explicit CallTerminationGuard(Module *target_module, uint64_t const execution_timeout_milliseconds, ExecutionWatchdog *watchdog)
            : m_module(target_module),
              m_watchdog(watchdog),
              m_token(0U)
        {
            this->m_module->set_call_active(true);

            if ((this->m_watchdog != nullptr) && (execution_timeout_milliseconds > 0U))
            {
                try
                {
                    std::chrono::steady_clock::time_point const deadline = (std::chrono::steady_clock::now() + std::chrono::milliseconds(execution_timeout_milliseconds));
                    Module *captured_module = this->m_module;
                    this->m_token = this->m_watchdog->schedule(deadline,
                                                               [captured_module]()
                                                               {
                                                                   captured_module->mark_timed_out();
                                                                   captured_module->terminate();
                                                               });
                }
                catch (...)
                {
                    this->m_module->set_call_active(false);
                    throw;
                }
            }
        }

        /**
         * @brief Disarm active-call state and cancel any pending watchdog timer.
         */
        ~CallTerminationGuard()
        {
            this->m_module->set_call_active(false);
            if ((this->m_watchdog != nullptr) && (this->m_token != 0U))
                this->m_watchdog->cancel(this->m_token);
        }

        CallTerminationGuard(CallTerminationGuard const &) = delete;
        CallTerminationGuard &operator=(CallTerminationGuard const &) = delete;
        CallTerminationGuard(CallTerminationGuard &&) = delete;
        CallTerminationGuard &operator=(CallTerminationGuard &&) = delete;
    };

    SharedEnvironment::SharedEnvironment(std::unordered_map<std::string, std::string> initial_variables)
        : m_mutex(),
          m_variables(std::move(initial_variables))
    {
    }

    void SharedEnvironment::set(std::string const &name, std::string const &value)
    {
        std::unique_lock<std::shared_mutex> lock(this->m_mutex);
        this->m_variables[name] = value;
    }

    std::optional<std::string> SharedEnvironment::find(std::string const &name) const
    {
        std::shared_lock<std::shared_mutex> lock(this->m_mutex);
        auto const iterator = this->m_variables.find(name);
        if (iterator == this->m_variables.end())
            return std::nullopt;
        return iterator->second;
    }

    Module::Module(ModuleIdentifier const module_identifier, std::vector<uint8_t> const &module_binary, PrintCallback print_callback, uint32_t const stack_size_bytes, uint32_t const heap_size_bytes, uint64_t const execution_timeout_milliseconds, ExecutionWatchdog *watchdog, std::shared_ptr<SharedEnvironment> global_environment)
        : m_module_identifier(module_identifier),
          m_instance_context{module_identifier, this},
          m_print_callback(std::move(print_callback)),
          m_stack_size_bytes(stack_size_bytes),
          m_heap_size_bytes(heap_size_bytes),
          m_execution_timeout_milliseconds(execution_timeout_milliseconds),
          m_watchdog(watchdog),
          m_global_environment(std::move(global_environment)),
          m_module_environment(),
          m_environment_allocations(),
          m_module_binary(module_binary),
          m_module(nullptr),
          m_module_instance(nullptr),
          m_execution_environment(nullptr),
          m_faulted(false),
          m_timed_out(false),
          m_execution_mutex(),
          m_termination_mutex(),
          m_call_active(false)
    {
        if (this->m_module_binary.empty())
            throw ModuleLoadException("Cannot load an empty WebAssembly module binary");

        if (this->m_module_binary.size() > static_cast<size_t>(std::numeric_limits<uint32_t>::max()))
            throw ModuleLoadException("WebAssembly module binary size exceeds 32-bit runtime limit");

        if (this->m_stack_size_bytes < MINIMUM_STACK_SIZE_BYTES)
            throw ModuleLoadException("Module stack size must be at least 1024 bytes");

        if (this->m_heap_size_bytes < MINIMUM_HEAP_SIZE_BYTES)
            throw ModuleLoadException("Module heap size must be at least 1024 bytes");

        ExecutionScope const execution_scope;
        char error_buffer[ERROR_BUFFER_SIZE] = {};
        this->m_module = wasm_runtime_load(this->m_module_binary.data(), static_cast<uint32_t>(this->m_module_binary.size()), error_buffer, static_cast<uint32_t>(sizeof(error_buffer)));
        if (this->m_module == nullptr)
        {
            this->destroy();
            throw ModuleLoadException(error_buffer);
        }

        int32_t const import_count = wasm_runtime_get_import_count(this->m_module);
        for (int32_t index = 0; index < import_count; ++index)
        {
            wasm_import_t import_information;
            std::memset(&import_information, 0, sizeof(import_information));
            wasm_runtime_get_import_type(this->m_module, index, &import_information);

            if ((import_information.kind == WASM_IMPORT_EXPORT_KIND_FUNC) && !import_information.linked)
            {
                std::string const import_module_name = ((import_information.module_name != nullptr) ? std::string(import_information.module_name) : std::string());
                std::string const import_function_name = ((import_information.name != nullptr) ? std::string(import_information.name) : std::string());
                this->destroy();
                throw ModuleLoadException("Unresolved imported function \"" + import_module_name + "." + import_function_name + "\"");
            }
        }

        this->m_module_instance = wasm_runtime_instantiate(this->m_module, this->m_stack_size_bytes, this->m_heap_size_bytes, error_buffer, static_cast<uint32_t>(sizeof(error_buffer)));
        if (this->m_module_instance == nullptr)
        {
            this->destroy();
            throw ModuleLoadException(error_buffer);
        }

        wasm_runtime_set_custom_data(this->m_module_instance, &this->m_instance_context);

        this->m_execution_environment = wasm_runtime_create_exec_env(this->m_module_instance, this->m_stack_size_bytes);
        if (this->m_execution_environment == nullptr)
        {
            this->destroy();
            throw ModuleLoadException("Failed to create execution environment");
        }
    }

    Module::~Module()
    {
        std::lock_guard<std::mutex> lock(this->m_execution_mutex);
        std::lock_guard<std::mutex> termination_lock(this->m_termination_mutex);
        this->destroy();
    }

    void Module::destroy() noexcept
    {
        this->m_environment_allocations.clear();
        if (this->m_execution_environment != nullptr)
        {
            wasm_runtime_destroy_exec_env(this->m_execution_environment);
            this->m_execution_environment = nullptr;
        }
        if (this->m_module_instance != nullptr)
        {
            wasm_runtime_deinstantiate(this->m_module_instance);
            this->m_module_instance = nullptr;
        }
        if (this->m_module != nullptr)
        {
            wasm_runtime_unload(this->m_module);
            this->m_module = nullptr;
        }
        this->m_module_binary.clear();
    }

    void Module::mark_timed_out() noexcept
    {
        this->m_timed_out.store(true, std::memory_order_release);
    }

    void Module::set_call_active(bool const active) noexcept
    {
        std::lock_guard<std::mutex> lock(this->m_termination_mutex);
        this->m_call_active = active;
    }

    bool Module::is_faulted() const noexcept
    {
        return this->m_faulted.load(std::memory_order_acquire);
    }

    void Module::terminate() noexcept
    {
        std::lock_guard<std::mutex> lock(this->m_termination_mutex);
        if (this->m_call_active && (this->m_module_instance != nullptr))
            wasm_runtime_terminate(this->m_module_instance);
    }

    void Module::reset()
    {
        ReentrancyGuard const reentrancy_guard;
        std::lock_guard<std::mutex> lock(this->m_execution_mutex);
        ExecutionScope const execution_scope;

        this->m_faulted.store(true, std::memory_order_release);
        this->m_timed_out.store(false, std::memory_order_release);
        this->m_environment_allocations.clear();
        {
            std::lock_guard<std::mutex> termination_lock(this->m_termination_mutex);
            if (this->m_execution_environment != nullptr)
            {
                wasm_runtime_destroy_exec_env(this->m_execution_environment);
                this->m_execution_environment = nullptr;
            }
            if (this->m_module_instance != nullptr)
            {
                wasm_runtime_deinstantiate(this->m_module_instance);
                this->m_module_instance = nullptr;
            }
        }

        char error_buffer[ERROR_BUFFER_SIZE] = {};
        WASMModuleInstanceCommon *new_module_instance = wasm_runtime_instantiate(this->m_module, this->m_stack_size_bytes, this->m_heap_size_bytes, error_buffer, static_cast<uint32_t>(sizeof(error_buffer)));
        if (new_module_instance == nullptr)
            throw ModuleLoadException(error_buffer);

        wasm_runtime_set_custom_data(new_module_instance, &this->m_instance_context);

        WASMExecEnv *new_execution_environment = wasm_runtime_create_exec_env(new_module_instance, this->m_stack_size_bytes);
        if (new_execution_environment == nullptr)
        {
            wasm_runtime_deinstantiate(new_module_instance);
            throw ModuleLoadException("Failed to create execution environment");
        }

        {
            std::lock_guard<std::mutex> termination_lock(this->m_termination_mutex);
            this->m_module_instance = new_module_instance;
            this->m_execution_environment = new_execution_environment;
        }

        this->m_faulted.store(false, std::memory_order_release);
    }

    void Module::set_environment_variable(std::string const &name, std::string const &value)
    {
        this->m_module_environment.set(name, value);
    }

    int32_t Module::resolve_environment_variable(char const *variable_name)
    {
        if ((variable_name == nullptr) || (variable_name[0] == '\0'))
            return 0;

        std::string const key(variable_name);
        std::optional<std::string> resolved = this->m_module_environment.find(key);
        if (!resolved.has_value() && (this->m_global_environment != nullptr))
            resolved = this->m_global_environment->find(key);

        if (!resolved.has_value())
            return 0;

        auto const iterator = this->m_environment_allocations.find(key);
        if (iterator != this->m_environment_allocations.end())
        {
            if ((iterator->second.value == resolved.value()) && (iterator->second.app_offset != 0U))
                return static_cast<int32_t>(iterator->second.app_offset);

            if (iterator->second.app_offset != 0U)
                wasm_runtime_module_free(this->m_module_instance, iterator->second.app_offset);

            this->m_environment_allocations.erase(iterator);
        }

        uint64_t const allocation_size = static_cast<uint64_t>(resolved.value().size() + 1U);
        void *native_pointer = nullptr;
        uint64_t const app_offset = wasm_runtime_module_malloc(this->m_module_instance, allocation_size, &native_pointer);
        if ((app_offset == 0U) || (native_pointer == nullptr))
        {
            if (wasm_runtime_get_exception(this->m_module_instance) == nullptr)
                wasm_runtime_set_exception(this->m_module_instance, "Failed to allocate guest memory for environment variable");
            return 0;
        }

        if (app_offset > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
        {
            wasm_runtime_module_free(this->m_module_instance, app_offset);
            if (wasm_runtime_get_exception(this->m_module_instance) == nullptr)
                wasm_runtime_set_exception(this->m_module_instance, "Guest environment variable allocation exceeded 32-bit address space");
            return 0;
        }

        std::memcpy(native_pointer, resolved.value().c_str(), static_cast<size_t>(allocation_size));
        this->m_environment_allocations.emplace(key, CachedEnvironmentAllocation{resolved.value(), app_offset});
        return static_cast<int32_t>(static_cast<uint32_t>(app_offset));
    }

    bool Module::has_function(std::string const &function_name, std::string const &signature) const
    {
        ParsedQuerySignature const parsed_signature = parse_query_signature(signature);
        if (this->m_module == nullptr)
            return false;

        int32_t const export_count = wasm_runtime_get_export_count(this->m_module);
        if (export_count <= 0)
            return false;

        for (int32_t export_index = 0; export_index < export_count; ++export_index)
        {
            wasm_export_t export_information;
            std::memset(&export_information, 0, sizeof(export_information));
            wasm_runtime_get_export_type(this->m_module, export_index, &export_information);

            if ((export_information.kind != WASM_IMPORT_EXPORT_KIND_FUNC) || (export_information.name == nullptr))
                continue;

            if (function_name != export_information.name)
                continue;

            if (!parsed_signature.check_parameters && !parsed_signature.check_return)
                return true;

            wasm_func_type_t const function_type = export_information.u.func_type;
            if (function_type == nullptr)
                return false;

            if (parsed_signature.check_parameters)
            {
                uint32_t const parameter_count = wasm_func_type_get_param_count(function_type);
                if (static_cast<size_t>(parameter_count) != parsed_signature.parameters.size())
                    return false;

                for (uint32_t parameter_index = 0U; parameter_index < parameter_count; ++parameter_index)
                    if (wasm_func_type_get_param_valkind(function_type, parameter_index) != parsed_signature.parameters[parameter_index])
                        return false;
            }

            if (parsed_signature.check_return)
            {
                uint32_t const result_count = wasm_func_type_get_result_count(function_type);
                if (parsed_signature.expect_void_return)
                {
                    if (result_count != 0U)
                        return false;
                }
                else
                {
                    if ((result_count != 1U) || (wasm_func_type_get_result_valkind(function_type, 0U) != parsed_signature.return_kind))
                        return false;
                }
            }

            return true;
        }

        return false;
    }

    std::optional<Value> Module::call(std::string const &function_name, std::vector<Value> const &arguments)
    {
        ReentrancyGuard const reentrancy_guard;
        std::lock_guard<std::mutex> lock(this->m_execution_mutex);
        if (this->m_faulted.load(std::memory_order_acquire) || (this->m_execution_environment == nullptr))
            throw ModuleFaultedException("Module " + std::to_string(this->m_module_identifier) + " is faulted after a fatal runtime error");

        this->m_timed_out.store(false, std::memory_order_release);

        ExecutionScope const execution_scope(this->m_module_identifier, &this->m_print_callback);

        wasm_function_inst_t function_instance = wasm_runtime_lookup_function(this->m_module_instance, function_name.c_str());
        if (function_instance == nullptr)
            throw ExecutionException("Function lookup missing \"" + function_name + "\"");

        uint32_t const parameter_count = wasm_func_get_param_count(function_instance, this->m_module_instance);
        if (arguments.size() != static_cast<size_t>(parameter_count))
            throw ExecutionException("Function \"" + function_name + "\" expects " + std::to_string(parameter_count) + " argument(s), got " + std::to_string(arguments.size()));

        std::vector<wasm_val_t> wasm_arguments(static_cast<size_t>(parameter_count));
        if (parameter_count > 0U)
        {
            std::vector<wasm_valkind_t> parameter_types(static_cast<size_t>(parameter_count));
            wasm_func_get_param_types(function_instance, this->m_module_instance, parameter_types.data());

            for (uint32_t index = 0U; index < parameter_count; ++index)
                wasm_arguments[index] = to_wamr_value(arguments[index], parameter_types[index], function_name, index);
        }

        uint32_t const result_count = wasm_func_get_result_count(function_instance, this->m_module_instance);
        if (result_count > 1U)
            throw ExecutionException("Function \"" + function_name + "\" returns multiple values (" + std::to_string(result_count) + "), which is not supported");

        wasm_val_t wasm_result;
        std::memset(&wasm_result, 0, sizeof(wasm_result));

        wasm_runtime_clear_exception(this->m_module_instance);

        bool call_succeeded = false;
        {
            CallTerminationGuard const termination_guard(this, this->m_execution_timeout_milliseconds, this->m_watchdog);
            call_succeeded = wasm_runtime_call_wasm_a(this->m_execution_environment, function_instance, result_count, ((result_count == 1U) ? &wasm_result : nullptr), parameter_count, ((parameter_count > 0U) ? wasm_arguments.data() : nullptr));
        }

        if (!call_succeeded)
        {
            this->m_faulted.store(true, std::memory_order_release);
            char const *exception_pointer = wasm_runtime_get_exception(this->m_module_instance);
            std::string exception_message = ((exception_pointer != nullptr) ? std::string(exception_pointer) : std::string("Unknown WebAssembly execution trap"));
            wasm_runtime_clear_exception(this->m_module_instance);

            {
                std::lock_guard<std::mutex> termination_lock(this->m_termination_mutex);
                if (this->m_execution_environment != nullptr)
                {
                    wasm_runtime_destroy_exec_env(this->m_execution_environment);
                    this->m_execution_environment = nullptr;
                }
            }

            if (this->m_timed_out.load(std::memory_order_acquire))
                throw TimeoutException("WebAssembly execution exceeded timeout of " + std::to_string(this->m_execution_timeout_milliseconds) + " milliseconds");

            throw ExecutionException(exception_message);
        }

        if (result_count == 0U)
            return std::nullopt;

        return from_wamr_value(wasm_result, function_name, 0U);
    }
} // namespace sss::wasm
