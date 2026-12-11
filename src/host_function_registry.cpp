#include "host_function_registry.hpp"

#include <sss/wasm/exceptions.hpp>

#include <array>
#include <cstring>
#include <exception>
#include <utility>

#include "module.hpp"

namespace sss::wasm::detail
{
    namespace
    {
        /**
         * @brief Convert a typed function pointer into an untyped pointer without C-style casts.
         * @tparam FunctionPointer Function pointer type.
         * @param function_pointer Function pointer value to convert.
         * @returns Untyped pointer representation suitable for native registration.
         */
        template <typename FunctionPointer> [[nodiscard]] void *to_void_pointer(FunctionPointer function_pointer) noexcept
        {
            static_assert((sizeof(FunctionPointer) == sizeof(void *)), "Function pointer size must match object pointer size");
            void *result = nullptr;
            std::memcpy(&result, &function_pointer, sizeof(result));
            return result;
        }

        /**
         * @brief Copy a typed scalar value out of a 64-bit raw argument slot.
         * @tparam ScalarType Destination scalar type.
         * @param raw_arguments Raw 64-bit argument array supplied by WAMR.
         * @param slot_index Slot index to read from raw_arguments.
         * @returns Copied scalar value.
         */
        template <typename ScalarType> [[nodiscard]] ScalarType read_scalar_slot(uint64_t const *raw_arguments, size_t const slot_index) noexcept
        {
            ScalarType value{};
            std::memcpy(&value, &raw_arguments[slot_index], sizeof(value));
            return value;
        }

        /**
         * @brief Validate and write an expected scalar variant alternative into raw_arguments[0].
         * @tparam ScalarType Expected scalar alternative stored inside return_value.
         * @param module_instance Calling WAMR module instance receiving error messages on mismatch.
         * @param return_value Scalar Value returned by the host callback.
         * @param raw_arguments Raw 64-bit argument buffer whose slot 0 receives the return value.
         */
        template <typename ScalarType> void write_return_slot(wasm_module_inst_t const module_instance, Value const &return_value, uint64_t *raw_arguments) noexcept
        {
            if (!std::holds_alternative<ScalarType>(return_value))
            {
                wasm_runtime_set_exception(module_instance, "Host function return type mismatch");
                return;
            }

            ScalarType const typed_result = std::get<ScalarType>(return_value);
            std::memcpy(&raw_arguments[0], &typed_result, sizeof(typed_result));
        }

        /**
         * @brief Stack buffer capacity used for zero-allocation library import argument decoding.
         */
        constexpr size_t INLINE_ARGUMENT_CAPACITY = 16U;

        /**
         * @brief Validate and parse a host function signature into parameter and return descriptors.
         * @param signature Signature string in format "(&lt;parameters&gt;)&lt;optional_return&gt;".
         * @param parameter_kinds Output vector populated with parsed parameter kinds.
         * @param return_kind Output value set to the parsed return kind.
         * @throws HostFunctionException When signature syntax or type tokens are invalid.
         */
        void parse_host_signature(std::string const &signature, std::vector<HostParameterKind> &parameter_kinds, HostReturnKind &return_kind)
        {
            parameter_kinds.clear();
            return_kind = HostReturnKind::VOID;

            if ((signature.size() < 2U) || (signature[0] != '('))
                throw HostFunctionException("Invalid host function signature \"" + signature + "\"");

            size_t index = 1U;
            bool found_closing_parenthesis = false;
            while (index < signature.size())
            {
                char const token = signature[index];
                if (token == ')')
                {
                    found_closing_parenthesis = true;
                    ++index;
                    break;
                }

                switch (token)
                {
                    case 'i':
                        parameter_kinds.push_back(HostParameterKind::INT32);
                        break;
                    case 'I':
                        parameter_kinds.push_back(HostParameterKind::INT64);
                        break;
                    case 'f':
                        parameter_kinds.push_back(HostParameterKind::FLOAT32);
                        break;
                    case 'F':
                        parameter_kinds.push_back(HostParameterKind::FLOAT64);
                        break;
                    case '$':
                        parameter_kinds.push_back(HostParameterKind::STRING);
                        break;
                    case '*':
                        if (((index + 1U) >= signature.size()) || (signature[index + 1U] != '~'))
                            throw HostFunctionException("Pointer token '*' in signature \"" + signature + "\" must be followed by '~'");
                        parameter_kinds.push_back(HostParameterKind::BUFFER);
                        ++index;
                        break;
                    default:
                        throw HostFunctionException("Unsupported parameter token in host function signature \"" + signature + "\"");
                }

                ++index;
            }

            if (!found_closing_parenthesis)
                throw HostFunctionException("Missing closing ')' in host function signature \"" + signature + "\"");

            if (index == signature.size())
                return;

            if ((index + 1U) != signature.size())
                throw HostFunctionException("Multiple return types are not supported in host function signature \"" + signature + "\"");

            switch (signature[index])
            {
                case 'i':
                    return_kind = HostReturnKind::INT32;
                    break;
                case 'I':
                    return_kind = HostReturnKind::INT64;
                    break;
                case 'f':
                    return_kind = HostReturnKind::FLOAT32;
                    break;
                case 'F':
                    return_kind = HostReturnKind::FLOAT64;
                    break;
                default:
                    throw HostFunctionException("Unsupported return token in host function signature \"" + signature + "\"");
            }
        }

        /**
         * @brief Decode raw WAMR 64-bit argument slots into an output HostArgument array.
         * @param parameter_kinds Ordered parameter descriptors for the host function.
         * @param raw_arguments Raw 64-bit argument buffer supplied by WAMR.
         * @param destination Pre-sized output buffer receiving parameter_kinds.size() entries.
         */
        void decode_host_arguments(std::vector<HostParameterKind> const &parameter_kinds, uint64_t const *raw_arguments, HostArgument *destination) noexcept
        {
            size_t slot_index = 0U;
            for (size_t argument_index = 0U; argument_index < parameter_kinds.size(); ++argument_index)
            {
                switch (parameter_kinds[argument_index])
                {
                    case HostParameterKind::INT32:
                        destination[argument_index] = read_scalar_slot<int32_t>(raw_arguments, slot_index);
                        slot_index += 1U;
                        break;
                    case HostParameterKind::INT64:
                        destination[argument_index] = read_scalar_slot<int64_t>(raw_arguments, slot_index);
                        slot_index += 1U;
                        break;
                    case HostParameterKind::FLOAT32:
                        destination[argument_index] = read_scalar_slot<float>(raw_arguments, slot_index);
                        slot_index += 1U;
                        break;
                    case HostParameterKind::FLOAT64:
                        destination[argument_index] = read_scalar_slot<double>(raw_arguments, slot_index);
                        slot_index += 1U;
                        break;
                    case HostParameterKind::STRING:
                    {
                        uintptr_t const address = read_scalar_slot<uintptr_t>(raw_arguments, slot_index);
                        char const *text_pointer = reinterpret_cast<char const *>(address);
                        destination[argument_index] = std::string_view((text_pointer != nullptr) ? text_pointer : "");
                        slot_index += 1U;
                        break;
                    }
                    case HostParameterKind::BUFFER:
                    {
                        uintptr_t const address = read_scalar_slot<uintptr_t>(raw_arguments, slot_index);
                        uint32_t const buffer_length = read_scalar_slot<uint32_t>(raw_arguments, (slot_index + 1U));
                        uint8_t *data_pointer = reinterpret_cast<uint8_t *>(address);
                        destination[argument_index] = Buffer{data_pointer, buffer_length};
                        slot_index += 2U;
                        break;
                    }
                }
            }
        }

        /**
         * @brief Raw native trampoline dispatching WebAssembly import calls to Runtime host callbacks.
         * @param execution_environment Active WAMR execution environment for the calling module.
         * @param raw_arguments Raw 64-bit argument slots populated by WAMR and overwritten with return value.
         */
        void host_function_trampoline(wasm_exec_env_t execution_environment, uint64_t *raw_arguments)
        {
            wasm_module_inst_t const module_instance = wasm_runtime_get_module_inst(execution_environment);
            if (module_instance == nullptr)
                return;

            auto const *descriptor = static_cast<RegisteredHostFunction const *>(wasm_runtime_get_function_attachment(execution_environment));
            if (descriptor == nullptr)
            {
                wasm_runtime_set_exception(module_instance, "Missing host function descriptor");
                return;
            }

            auto const *context = static_cast<ModuleInstanceContext const *>(wasm_runtime_get_custom_data(module_instance));
            if (context == nullptr)
            {
                wasm_runtime_set_exception(module_instance, "Missing module instance context");
                return;
            }

            if ((raw_arguments == nullptr) && (!descriptor->parameter_kinds.empty() || (descriptor->return_kind != HostReturnKind::VOID)))
            {
                wasm_runtime_set_exception(module_instance, "Missing raw argument buffer for host function call");
                return;
            }

            size_t const argument_count = descriptor->parameter_kinds.size();
            std::optional<Value> return_value;
            try
            {
                if (descriptor->library_function != nullptr)
                {
                    if (argument_count <= INLINE_ARGUMENT_CAPACITY)
                    {
                        std::array<HostArgument, INLINE_ARGUMENT_CAPACITY> stack_arguments{};
                        if (argument_count > 0U)
                            decode_host_arguments(descriptor->parameter_kinds, raw_arguments, stack_arguments.data());

                        descriptor->library_function(context->module_identifier, ((argument_count == 0U) ? nullptr : stack_arguments.data()), argument_count, &return_value);
                    }
                    else
                    {
                        std::vector<HostArgument> heap_arguments(argument_count);
                        decode_host_arguments(descriptor->parameter_kinds, raw_arguments, heap_arguments.data());
                        descriptor->library_function(context->module_identifier, heap_arguments.data(), argument_count, &return_value);
                    }
                }
                else
                {
                    std::vector<HostArgument> decoded_arguments(argument_count);
                    if (argument_count > 0U)
                        decode_host_arguments(descriptor->parameter_kinds, raw_arguments, decoded_arguments.data());

                    return_value = descriptor->callback(context->module_identifier, decoded_arguments);
                }
            }
            catch (std::exception const &exception)
            {
                wasm_runtime_set_exception(module_instance, exception.what());
                return;
            }
            catch (...)
            {
                wasm_runtime_set_exception(module_instance, "Unknown C++ exception thrown by host function");
                return;
            }

            if (descriptor->return_kind == HostReturnKind::VOID)
            {
                if (return_value.has_value())
                    wasm_runtime_set_exception(module_instance, "Void host function returned a value");
                return;
            }

            if (!return_value.has_value())
            {
                wasm_runtime_set_exception(module_instance, "Host function did not return a value");
                return;
            }

            raw_arguments[0] = 0U;
            switch (descriptor->return_kind)
            {
                case HostReturnKind::INT32:
                    write_return_slot<int32_t>(module_instance, return_value.value(), raw_arguments);
                    break;
                case HostReturnKind::INT64:
                    write_return_slot<int64_t>(module_instance, return_value.value(), raw_arguments);
                    break;
                case HostReturnKind::FLOAT32:
                    write_return_slot<float>(module_instance, return_value.value(), raw_arguments);
                    break;
                case HostReturnKind::FLOAT64:
                    write_return_slot<double>(module_instance, return_value.value(), raw_arguments);
                    break;
                case HostReturnKind::VOID:
                    break;
            }
        }

        /**
         * @brief Allocate, parse, populate, and register one host or library entry with WAMR.
         * @param module_name Import module namespace exposed to WebAssembly modules.
         * @param function_name Import function name within module_name.
         * @param signature Signature descriptor string in runtime format.
         * @param callback Host callback when registering a HostCallback, or empty.
         * @param library_function Direct library function pointer when registering a shared library function, or nullptr.
         * @returns Heap-pinned RegisteredHostFunction owning the live native registration.
         * @throws HostFunctionException When signature parsing or native registration fails.
         */
        [[nodiscard]] std::unique_ptr<RegisteredHostFunction> register_host_entry(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback, LibraryFunction const library_function)
        {
            std::vector<HostParameterKind> parameter_kinds;
            HostReturnKind return_kind = HostReturnKind::VOID;
            parse_host_signature(signature, parameter_kinds, return_kind);

            std::unique_ptr<RegisteredHostFunction> entry = std::make_unique<RegisteredHostFunction>();
            entry->module_name = module_name;
            entry->function_name = function_name;
            entry->signature = signature;
            entry->parameter_kinds = std::move(parameter_kinds);
            entry->return_kind = return_kind;
            entry->callback = std::move(callback);
            entry->library_function = library_function;
            entry->native_symbol = NativeSymbol{entry->function_name.c_str(), to_void_pointer(&host_function_trampoline), entry->signature.c_str(), entry.get()};

            if (!wasm_runtime_register_natives_raw(entry->module_name.c_str(), &entry->native_symbol, 1U))
                throw HostFunctionException("Failed to register host function \"" + entry->module_name + "." + entry->function_name + "\"");

            return entry;
        }
    } // namespace

    std::unique_ptr<RegisteredHostFunction> create_registered_host_function(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback)
    {
        return register_host_entry(module_name, function_name, signature, std::move(callback), nullptr);
    }

    std::unique_ptr<RegisteredHostFunction> create_registered_library_function(std::string const &module_name, std::string const &function_name, std::string const &signature, LibraryFunction const library_function)
    {
        return register_host_entry(module_name, function_name, signature, HostCallback{}, library_function);
    }
} // namespace sss::wasm::detail
