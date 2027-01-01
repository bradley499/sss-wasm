#include "runtime.hpp"

#include <sss/wasm/exceptions.hpp>

#include <chrono>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <mutex>
#include <utility>

#include <wasm_export.h>

#include <dlfcn.h>

#include "execution_watchdog.hpp"
#include "host_function_registry.hpp"

namespace sss::wasm
{
    namespace
    {
        /**
         * @brief Mutex protecting process-global WAMR initialization and teardown.
         */
        std::mutex global_runtime_mutex;

        /**
         * @brief True when a Runtime instance currently owns the process-global WAMR state.
         */
        bool runtime_instance_active = false;

        /**
         * @brief Minimum allowed WebAssembly execution stack size in bytes (1 KB).
         */
        constexpr uint32_t MINIMUM_STACK_SIZE_BYTES = 1024U;

        /**
         * @brief Minimum allowed WebAssembly host-managed heap size in bytes (1 KB).
         */
        constexpr uint32_t MINIMUM_HEAP_SIZE_BYTES = 1024U;

        /**
         * @brief Symbol name exported by native shared libraries to provide host function descriptors.
         */
        constexpr char const *LIBRARY_EXPORT_SYMBOL = "EXPORT_LIBRARY";

        /**
         * @brief Convert a typed function pointer into an untyped pointer without C-style casts.
         * @tparam FunctionPointer Function pointer type.
         * @param function_pointer Function pointer value to convert.
         * @returns Untyped pointer representation suitable for native symbol registration.
         */
        template <typename FunctionPointer> [[nodiscard]] void *to_void_pointer(FunctionPointer function_pointer) noexcept
        {
            static_assert((sizeof(FunctionPointer) == sizeof(void *)), "Function pointer size must match object pointer size");
            void *result = nullptr;
            std::memcpy(&result, &function_pointer, sizeof(result));
            return result;
        }

        /**
         * @brief Validate that an environment variable name is non-empty and omits '='.
         * @param name Environment variable name to validate.
         * @throws RuntimeException When name is empty or contains '='.
         */
        void validate_environment_variable_name(std::string const &name)
        {
            if (name.empty() || (name.find('=') != std::string::npos))
                throw RuntimeException("Invalid environment variable name \"" + name + "\"");
        }

        /**
         * @brief Native implementation of standard C getenv imported under module "env".
         * @param execution_environment Active WAMR execution environment for the calling module.
         * @param variable_name Null-terminated variable name string validated by WAMR.
         * @returns Guest linear memory offset to the resolved value, or 0 if unset or on error.
         */
        int32_t builtin_getenv_wrapper(wasm_exec_env_t execution_environment, char const *variable_name)
        {
            wasm_module_inst_t const module_instance = wasm_runtime_get_module_inst(execution_environment);
            if (module_instance == nullptr)
                return 0;

            try
            {
                auto *context = static_cast<ModuleInstanceContext *>(wasm_runtime_get_custom_data(module_instance));
                if ((context == nullptr) || (context->module == nullptr))
                    return 0;

                return context->module->resolve_environment_variable(variable_name);
            }
            catch (std::exception const &exception)
            {
                wasm_runtime_set_exception(module_instance, exception.what());
                return 0;
            }
            catch (...)
            {
                wasm_runtime_set_exception(module_instance, "Unknown C++ exception in getenv");
                return 0;
            }
        }

        /**
         * @brief Built-in native symbol descriptor registered under "env" for standard C getenv.
         */
        NativeSymbol builtin_environment_symbol{};
    } // namespace

    /**
     * @brief Scoped RAII guard tracking active public Runtime calls for safe teardown.
     */
    class OperationGuard
    {
    private:
        /**
         * @brief Non-owning pointer to the guarded Runtime instance.
         */
        Runtime const *m_runtime;

    public:
        /**
         * @brief Increment the active operation counter on runtime.
         * @param runtime Guarded Runtime instance.
         * @throws RuntimeException When runtime is shutting down.
         */
        explicit OperationGuard(Runtime const *runtime)
            : m_runtime(runtime)
        {
            this->m_runtime->begin_operation();
        }

        /**
         * @brief Decrement the active operation counter and notify waiting teardown.
         */
        ~OperationGuard()
        {
            this->m_runtime->end_operation();
        }

        OperationGuard(OperationGuard const &) = delete;
        OperationGuard &operator=(OperationGuard const &) = delete;
        OperationGuard(OperationGuard &&) = delete;
        OperationGuard &operator=(OperationGuard &&) = delete;
    };

    Runtime::Runtime(PrintCallback print_callback, bool const optimise, uint32_t const stack_size_bytes, uint32_t const heap_size_bytes, uint64_t const execution_timeout_milliseconds, std::vector<std::filesystem::path> const &library_paths, std::unordered_map<std::string, std::string> const &environment_variables)
        : m_print_callback(std::move(print_callback)),
          m_global_environment(std::make_shared<SharedEnvironment>(environment_variables)),
          m_stack_size_bytes(stack_size_bytes),
          m_heap_size_bytes(heap_size_bytes),
          m_execution_timeout_milliseconds(execution_timeout_milliseconds),
          m_watchdog(nullptr),
          m_lifecycle_mutex(),
          m_lifecycle_condition(),
          m_active_operations(0U),
          m_shutting_down(false),
          m_host_functions_mutex(),
          m_registered_functions(),
          m_loaded_libraries(),
          m_next_module_identifier(1U),
          m_modules_mutex(),
          m_modules({})
    {
        if (this->m_stack_size_bytes < MINIMUM_STACK_SIZE_BYTES)
            throw RuntimeException("Runtime stack size must be at least 1024 bytes");

        if (this->m_heap_size_bytes < MINIMUM_HEAP_SIZE_BYTES)
            throw RuntimeException("Runtime heap size must be at least 1024 bytes");

        {
            std::lock_guard<std::mutex> lock(global_runtime_mutex);
            if (runtime_instance_active)
                throw RuntimeException("Only one active Wasm runtime instance is supported per process");

            RuntimeInitArgs initialization_arguments;
            std::memset(&initialization_arguments, 0, sizeof(initialization_arguments));
            initialization_arguments.running_mode = RunningMode::Mode_Interp;
            if (optimise)
            {
                if (wasm_runtime_is_running_mode_supported(RunningMode::Mode_Fast_JIT))
                    initialization_arguments.running_mode = RunningMode::Mode_Fast_JIT;
                else
                    std::cerr << "sss-wasm: Optimisation is not available for this architecture!" << std::endl;
            }
            initialization_arguments.mem_alloc_type = Alloc_With_System_Allocator;

            if (!wasm_runtime_full_init(&initialization_arguments))
                throw RuntimeException("Failed to initialize runtime");

            builtin_environment_symbol = NativeSymbol{"getenv", to_void_pointer(&builtin_getenv_wrapper), "($)i", nullptr};
            if (!wasm_runtime_register_natives("env", &builtin_environment_symbol, 1U))
            {
                wasm_runtime_destroy();
                throw RuntimeException("Failed to register built-in environment functions");
            }

            runtime_instance_active = true;
        }

        try
        {
            if (this->m_execution_timeout_milliseconds > 0U)
                this->m_watchdog = std::make_unique<ExecutionWatchdog>();

            if (!library_paths.empty())
                this->load_libraries(library_paths);
        }
        catch (...)
        {
            this->m_watchdog.reset();
            this->unregister_functions();
            this->unload_libraries();
            std::lock_guard<std::mutex> lock(global_runtime_mutex);
            wasm_runtime_unregister_natives("env", &builtin_environment_symbol);
            wasm_runtime_destroy();
            runtime_instance_active = false;
            throw;
        }
    }

    Runtime::~Runtime()
    {
        {
            std::unique_lock<std::mutex> lifecycle_lock(this->m_lifecycle_mutex);
            this->m_shutting_down = true;
            while (this->m_active_operations > 0U)
            {
                lifecycle_lock.unlock();
                {
                    std::shared_lock<std::shared_mutex> modules_lock(this->m_modules_mutex);
                    for (auto const &entry : this->m_modules)
                        if (entry.second != nullptr)
                            entry.second->terminate();
                }
                lifecycle_lock.lock();
                if (this->m_active_operations > 0U)
                    this->m_lifecycle_condition.wait_for(lifecycle_lock, std::chrono::milliseconds(5),
                                                         [this]()
                                                         {
                                                             return (this->m_active_operations == 0U);
                                                         });
            }
        }

        this->m_watchdog.reset();

        std::unordered_map<ModuleIdentifier, std::shared_ptr<Module>> modules_to_destroy;
        {
            std::unique_lock<std::shared_mutex> lock(this->m_modules_mutex);
            modules_to_destroy.swap(this->m_modules);
        }
        modules_to_destroy.clear();

        this->unregister_functions();
        this->unload_libraries();

        std::lock_guard<std::mutex> lock(global_runtime_mutex);
        if (runtime_instance_active)
        {
            wasm_runtime_unregister_natives("env", &builtin_environment_symbol);
            wasm_runtime_destroy();
            runtime_instance_active = false;
        }
    }

    void Runtime::begin_operation() const
    {
        std::lock_guard<std::mutex> lock(this->m_lifecycle_mutex);
        if (this->m_shutting_down)
            throw RuntimeException("WebAssembly runtime is shutting down");
        ++this->m_active_operations;
    }

    void Runtime::end_operation() const noexcept
    {
        std::lock_guard<std::mutex> lock(this->m_lifecycle_mutex);
        if (this->m_active_operations > 0U)
            --this->m_active_operations;
        if (this->m_shutting_down && (this->m_active_operations == 0U))
            this->m_lifecycle_condition.notify_all();
    }

    void Runtime::register_function(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback)
    {
        OperationGuard const operation_guard(this);
        std::unique_lock<std::shared_mutex> lock(this->m_host_functions_mutex);
        this->register_function_unlocked(module_name, function_name, signature, std::move(callback));
    }

    void Runtime::set_environment_variable(std::string const &name, std::string const &value)
    {
        OperationGuard const operation_guard(this);
        validate_environment_variable_name(name);
        this->m_global_environment->set(name, value);
    }

    void Runtime::set_environment_variable(ModuleIdentifier const module_identifier, std::string const &name, std::string const &value)
    {
        OperationGuard const operation_guard(this);
        validate_environment_variable_name(name);
        std::shared_ptr<Module> target_module = this->find_module(module_identifier);
        target_module->set_environment_variable(name, value);
    }

    void Runtime::validate_host_registration_unlocked(std::string const &module_name, std::string const &function_name) const
    {
        if (module_name.empty())
            throw HostFunctionException("Host function module name cannot be empty");

        if (function_name.empty())
            throw HostFunctionException("Host function name cannot be empty");

        if ((module_name == "env") && (function_name == "getenv"))
            throw HostFunctionException("Host function \"env.getenv\" is reserved by the runtime");

        for (std::unique_ptr<RegisteredHostFunction> const &existing : this->m_registered_functions)
            if ((existing->module_name == module_name) && (existing->function_name == function_name))
                throw HostFunctionException("Duplicate host function registration for \"" + module_name + "." + function_name + "\"");
    }

    void Runtime::register_function_unlocked(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback)
    {
        this->validate_host_registration_unlocked(module_name, function_name);

        if (!callback)
            throw HostFunctionException("Host function callback for \"" + module_name + "." + function_name + "\" cannot be empty");

        std::unique_ptr<RegisteredHostFunction> entry = detail::create_registered_host_function(module_name, function_name, signature, std::move(callback));
        this->m_registered_functions.push_back(std::move(entry));
    }

    void Runtime::register_library_function_unlocked(std::string const &module_name, std::string const &function_name, std::string const &signature, LibraryFunction const library_function)
    {
        this->validate_host_registration_unlocked(module_name, function_name);

        if (library_function == nullptr)
            throw HostFunctionException("Library function pointer for \"" + module_name + "." + function_name + "\" cannot be null");

        std::unique_ptr<RegisteredHostFunction> entry = detail::create_registered_library_function(module_name, function_name, signature, library_function);
        this->m_registered_functions.push_back(std::move(entry));
    }

    void Runtime::unregister_functions() noexcept
    {
        std::unique_lock<std::shared_mutex> lock(this->m_host_functions_mutex);
        for (auto iterator = this->m_registered_functions.rbegin(); iterator != this->m_registered_functions.rend(); ++iterator)
        {
            RegisteredHostFunction *entry = iterator->get();
            if ((entry != nullptr) && !entry->module_name.empty())
                wasm_runtime_unregister_natives(entry->module_name.c_str(), &entry->native_symbol);
        }
        this->m_registered_functions.clear();
    }

    void Runtime::load_libraries(std::vector<std::filesystem::path> const &library_paths)
    {
        for (std::filesystem::path const &resolved_path : library_paths)
        {
            static_cast<void>(dlerror());
            void *library_handle = dlopen(resolved_path.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (library_handle == nullptr)
            {
                char const *open_error = dlerror();
                std::string const error_detail = ((open_error != nullptr) ? open_error : "unknown error");
                throw RuntimeException("Failed to load library \"" + resolved_path.string() + "\": " + error_detail);
            }

            static_cast<void>(dlerror());
            void *raw_export_symbol = dlsym(library_handle, LIBRARY_EXPORT_SYMBOL);
            if (raw_export_symbol == nullptr)
            {
                char const *symbol_error = dlerror();
                std::string const error_detail = ((symbol_error != nullptr) ? symbol_error : "symbol not found");
                dlclose(library_handle);
                throw RuntimeException("Library \"" + resolved_path.string() + "\" is missing \"" + LIBRARY_EXPORT_SYMBOL + "\": " + error_detail);
            }

            using LibraryExportFunction = int (*)(LibraryFunctionDescriptor const **exposed_functions);
            LibraryExportFunction library_export = nullptr;
            std::memcpy(&library_export, &raw_export_symbol, sizeof(library_export));

            LibraryFunctionDescriptor const *descriptors = nullptr;
            int const symbol_count = library_export(&descriptors);

            if ((descriptors == nullptr) || (symbol_count <= 0))
            {
                dlclose(library_handle);
                throw RuntimeException("Library \"" + resolved_path.string() + "\" exported invalid native symbols");
            }

            std::unique_lock<std::shared_mutex> lock(this->m_host_functions_mutex);
            size_t const previous_count = this->m_registered_functions.size();

            try
            {
                for (int index = 0; index < symbol_count; ++index)
                {
                    LibraryFunctionDescriptor const &descriptor = descriptors[index];
                    if ((descriptor.module_name == nullptr) || (descriptor.module_name[0] == '\0') || (descriptor.name == nullptr) || (descriptor.name[0] == '\0') || (descriptor.function == nullptr) || (descriptor.signature == nullptr))
                        throw HostFunctionException("Library \"" + resolved_path.string() + "\" exported an incomplete function descriptor at index " + std::to_string(index));

                    this->register_library_function_unlocked(descriptor.module_name, descriptor.name, descriptor.signature, descriptor.function);
                }
            }
            catch (...)
            {
                while (this->m_registered_functions.size() > previous_count)
                {
                    RegisteredHostFunction *entry = this->m_registered_functions.back().get();
                    wasm_runtime_unregister_natives(entry->module_name.c_str(), &entry->native_symbol);
                    this->m_registered_functions.pop_back();
                }
                dlclose(library_handle);
                throw;
            }

            this->m_loaded_libraries.push_back(LoadedLibrary{library_handle});
        }
    }

    void Runtime::unload_libraries() noexcept
    {
        for (auto iterator = this->m_loaded_libraries.rbegin(); iterator != this->m_loaded_libraries.rend(); ++iterator)
            if (iterator->handle != nullptr)
                dlclose(iterator->handle);
        this->m_loaded_libraries.clear();
    }

    ModuleIdentifier Runtime::load_module(std::vector<uint8_t> const &module_binary)
    {
        OperationGuard const operation_guard(this);
        ModuleIdentifier const module_identifier = this->m_next_module_identifier.fetch_add(1U, std::memory_order_relaxed);

        std::shared_ptr<Module> created_module;
        {
            std::shared_lock<std::shared_mutex> host_lock(this->m_host_functions_mutex);
            created_module = std::make_shared<Module>(module_identifier, module_binary, this->m_print_callback, this->m_stack_size_bytes, this->m_heap_size_bytes, this->m_execution_timeout_milliseconds, this->m_watchdog.get(), this->m_global_environment);
        }

        std::unique_lock<std::shared_mutex> lock(this->m_modules_mutex);
        this->m_modules.emplace(module_identifier, std::move(created_module));
        return module_identifier;
    }

    ModuleIdentifier Runtime::load_module(std::filesystem::path const &file_path)
    {
        OperationGuard const operation_guard(this);
        std::error_code error_code;
        if (!std::filesystem::is_regular_file(file_path, error_code))
            throw ModuleLoadException("WebAssembly module file does not exist: \"" + file_path.string() + "\"");

        std::ifstream input_stream(file_path, std::ios::binary | std::ios::ate);
        if (!input_stream.is_open())
            throw ModuleLoadException("Failed to open WebAssembly module file: \"" + file_path.string() + "\"");

        std::ifstream::pos_type const end_position = input_stream.tellg();
        if (end_position <= std::ifstream::pos_type(0))
            throw ModuleLoadException("WebAssembly module file is empty: \"" + file_path.string() + "\"");

        uint64_t const file_size = static_cast<uint64_t>(end_position);
        std::vector<uint8_t> module_binary(static_cast<size_t>(file_size));
        input_stream.seekg(0, std::ios::beg);
        input_stream.read(reinterpret_cast<char *>(module_binary.data()), static_cast<std::streamsize>(file_size));

        if (!input_stream)
            throw ModuleLoadException("Failed to read WebAssembly module file: \"" + file_path.string() + "\"");

        return this->load_module(module_binary);
    }

    void Runtime::unload_module(ModuleIdentifier const module_identifier)
    {
        OperationGuard const operation_guard(this);
        std::shared_ptr<Module> removed_module;
        {
            std::unique_lock<std::shared_mutex> lock(this->m_modules_mutex);
            auto const iterator = this->m_modules.find(module_identifier);
            if (iterator == this->m_modules.end())
                throw ModuleNotFoundException("Module " + std::to_string(module_identifier) + " is not loaded");

            removed_module = std::move(iterator->second);
            this->m_modules.erase(iterator);
        }
    }

    std::shared_ptr<Module> Runtime::find_module(ModuleIdentifier const module_identifier) const
    {
        std::shared_lock<std::shared_mutex> lock(this->m_modules_mutex);
        auto const iterator = this->m_modules.find(module_identifier);
        if (iterator == this->m_modules.end())
            throw ModuleNotFoundException("Module " + std::to_string(module_identifier) + " is not loaded");
        return iterator->second;
    }

    bool Runtime::is_module_faulted(ModuleIdentifier const module_identifier) const
    {
        OperationGuard const operation_guard(this);
        std::shared_ptr<Module> target_module = this->find_module(module_identifier);
        return target_module->is_faulted();
    }

    void Runtime::reset_module(ModuleIdentifier const module_identifier)
    {
        OperationGuard const operation_guard(this);
        std::shared_ptr<Module> target_module = this->find_module(module_identifier);
        target_module->reset();
    }

    void Runtime::terminate_module(ModuleIdentifier const module_identifier)
    {
        OperationGuard const operation_guard(this);
        std::shared_ptr<Module> target_module = this->find_module(module_identifier);
        target_module->terminate();
    }

    bool Runtime::has_function(ModuleIdentifier const module_identifier, std::string const &function_name, std::string const &signature) const
    {
        OperationGuard const operation_guard(this);
        std::shared_ptr<Module> target_module = this->find_module(module_identifier);
        return target_module->has_function(function_name, signature);
    }

    std::optional<Value> Runtime::call_function(ModuleIdentifier const module_identifier, std::string const &function_name, std::vector<Value> const &arguments)
    {
        OperationGuard const operation_guard(this);
        std::shared_ptr<Module> target_module = this->find_module(module_identifier);
        return target_module->call(function_name, arguments);
    }
} // namespace sss::wasm
