#pragma once

#include <sss/wasm/types.hpp>

#include <stdexcept>
#include <string>

namespace sss::wasm
{
    /**
     * @brief Base exception thrown for all errors reported by the WebAssembly runtime library.
     */
    class SSS_WASM_API WasmException : public std::runtime_error
    {
    public:
        /**
         * @brief Construct a WebAssembly exception with an error description.
         * @param message Human-readable error message.
         */
        explicit WasmException(std::string const &message)
            : std::runtime_error(message)
        {
        }
    };

    /**
     * @brief Exception thrown when loading or parsing the runtime YAML configuration fails.
     */
    class SSS_WASM_API ConfigurationException : public WasmException
    {
    public:
        /**
         * @brief Construct a configuration exception with an error description.
         * @param message Human-readable error message.
         */
        explicit ConfigurationException(std::string const &message)
            : WasmException(message)
        {
        }
    };

    /**
     * @brief Exception thrown when global runtime initialization, state lifecycle, or library loading fails.
     */
    class SSS_WASM_API RuntimeException : public WasmException
    {
    public:
        /**
         * @brief Construct a runtime exception with an error description.
         * @param message Human-readable error message.
         */
        explicit RuntimeException(std::string const &message)
            : WasmException(message)
        {
        }
    };

    /**
     * @brief Exception thrown when registering or validating a native host function fails.
     */
    class SSS_WASM_API HostFunctionException : public WasmException
    {
    public:
        /**
         * @brief Construct a host function exception with an error description.
         * @param message Human-readable error message.
         */
        explicit HostFunctionException(std::string const &message)
            : WasmException(message)
        {
        }
    };

    /**
     * @brief Exception thrown when reading, validating, linking, or instantiating a WebAssembly module fails.
     */
    class SSS_WASM_API ModuleLoadException : public WasmException
    {
    public:
        /**
         * @brief Construct a module load exception with an error description.
         * @param message Human-readable error message.
         */
        explicit ModuleLoadException(std::string const &message)
            : WasmException(message)
        {
        }
    };

    /**
     * @brief Exception thrown when an operation references an unknown module identifier.
     */
    class SSS_WASM_API ModuleNotFoundException : public WasmException
    {
    public:
        /**
         * @brief Construct a module lookup exception with an error description.
         * @param message Human-readable error message.
         */
        explicit ModuleNotFoundException(std::string const &message)
            : WasmException(message)
        {
        }
    };

    /**
     * @brief Exception thrown when calling a module that entered a faulted state after a trap.
     */
    class SSS_WASM_API ModuleFaultedException : public WasmException
    {
    public:
        /**
         * @brief Construct a faulted module exception with an error description.
         * @param message Human-readable error message.
         */
        explicit ModuleFaultedException(std::string const &message)
            : WasmException(message)
        {
        }
    };

    /**
     * @brief Exception thrown when WebAssembly function lookup, argument checking, or execution fails.
     */
    class SSS_WASM_API ExecutionException : public WasmException
    {
    public:
        /**
         * @brief Construct a WebAssembly execution exception with an error description.
         * @param message Human-readable error message.
         */
        explicit ExecutionException(std::string const &message)
            : WasmException(message)
        {
        }
    };

    /**
     * @brief Exception thrown when WebAssembly function execution exceeds the configured timeout.
     */
    class SSS_WASM_API TimeoutException : public ExecutionException
    {
    public:
        /**
         * @brief Construct an execution timeout exception with an error description.
         * @param message Human-readable error message.
         */
        explicit TimeoutException(std::string const &message)
            : ExecutionException(message)
        {
        }
    };
} // namespace sss::wasm
