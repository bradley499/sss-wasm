#include <sss/wasm/wasm.hpp>

#include <cstdint>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include <yaml-cpp/yaml.h>

#include "runtime.hpp"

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
         * @brief Default WebAssembly execution stack size in bytes (512 KB).
         */
        constexpr uint32_t DEFAULT_STACK_SIZE_BYTES = (512U * 1024U);

        /**
         * @brief Default WebAssembly host-managed heap size in bytes (16 MB).
         */
        constexpr uint32_t DEFAULT_HEAP_SIZE_BYTES = ((16U * 1024U) * 1024U);

        /**
         * @brief Default per-call execution timeout in milliseconds (0 disables the watchdog).
         */
        constexpr uint64_t DEFAULT_EXECUTION_TIMEOUT_MILLISECONDS = 0U;

        /**
         * @brief Parsed settings extracted from the optional YAML runtime configuration file.
         */
        struct ParsedConfiguration
        {
            /**
             * @brief True to execute modules in Fast JIT mode when supported (falling back to interpreter mode otherwise), false for interpreter mode.
             */
            bool optimise = false;

            /**
             * @brief Stack size in bytes for loaded modules.
             */
            uint32_t stack_size_bytes = DEFAULT_STACK_SIZE_BYTES;

            /**
             * @brief Host-managed heap size in bytes for loaded modules.
             */
            uint32_t heap_size_bytes = DEFAULT_HEAP_SIZE_BYTES;

            /**
             * @brief Per-call execution timeout in milliseconds, or 0 when unlimited.
             */
            uint64_t execution_timeout_milliseconds = DEFAULT_EXECUTION_TIMEOUT_MILLISECONDS;

            /**
             * @brief Resolved paths to native shared libraries to load.
             */
            std::vector<std::filesystem::path> library_paths = {};

            /**
             * @brief Initial global environment variables applied across all loaded modules.
             */
            std::unordered_map<std::string, std::string> environment_variables = {};
        };

        /**
         * @brief Parse an optional unsigned integer field from a YAML map node.
         * @tparam IntegerType Unsigned integer target type (such as uint32_t or uint64_t).
         * @param parent_node Parent YAML map node.
         * @param field_name Field key inside parent_node.
         * @param default_value Fallback value when the field is absent or null.
         * @param configuration_file_path Source file path included in error messages.
         * @returns Parsed unsigned integer value or default_value.
         * @throws ConfigurationException When the field is not a valid unsigned integer scalar.
         */
        template <typename IntegerType> [[nodiscard]] IntegerType parse_optional_unsigned(YAML::Node const &parent_node, char const *field_name, IntegerType const default_value, std::filesystem::path const &configuration_file_path)
        {
            YAML::Node const field_node = parent_node[field_name];
            if (!field_node.IsDefined() || field_node.IsNull())
                return default_value;

            if (!field_node.IsScalar())
                throw ConfigurationException("Configuration \"wasm." + std::string(field_name) + "\" must be an integer scalar: \"" + configuration_file_path.string() + "\"");

            try
            {
                return field_node.as<IntegerType>();
            }
            catch (YAML::Exception const &exception)
            {
                throw ConfigurationException("Failed to parse \"wasm." + std::string(field_name) + "\" as unsigned integer in \"" + configuration_file_path.string() + "\": " + exception.what());
            }
        }

        /**
         * @brief Parse the "wasm" configuration section from an optional YAML file.
         * @param configuration_file_path Path to the YAML configuration file, or empty path for defaults.
         * @returns ParsedConfiguration populated from the file or defaults.
         * @throws ConfigurationException When the file is missing, invalid YAML, or malformed.
         */
        [[nodiscard]] ParsedConfiguration parse_configuration_file(std::filesystem::path const &configuration_file_path)
        {
            ParsedConfiguration parsed;
            if (configuration_file_path.empty())
                return parsed;

            std::error_code error_code;
            if (!std::filesystem::is_regular_file(configuration_file_path, error_code))
                throw ConfigurationException("Configuration file does not exist: \"" + configuration_file_path.string() + "\"");

            YAML::Node root_node;
            try
            {
                root_node = YAML::LoadFile(configuration_file_path.string());
            }
            catch (YAML::Exception const &exception)
            {
                throw ConfigurationException("Failed to parse configuration file \"" + configuration_file_path.string() + "\": " + exception.what());
            }

            if (!root_node.IsMap())
                throw ConfigurationException("Configuration root must be a YAML map: \"" + configuration_file_path.string() + "\"");

            YAML::Node const wasm_node = root_node["wasm"];
            if (!wasm_node.IsDefined() || !wasm_node.IsMap())
                throw ConfigurationException("Configuration must contain a \"wasm\" map: \"" + configuration_file_path.string() + "\"");

            YAML::Node const optimise_node = wasm_node["optimise"];
            if (optimise_node.IsDefined() && !optimise_node.IsNull())
            {
                if (!optimise_node.IsScalar())
                    throw ConfigurationException("Configuration \"wasm.optimise\" must be a boolean scalar: \"" + configuration_file_path.string() + "\"");

                try
                {
                    parsed.optimise = optimise_node.as<bool>();
                }
                catch (YAML::Exception const &exception)
                {
                    throw ConfigurationException("Failed to parse \"wasm.optimise\" as boolean in \"" + configuration_file_path.string() + "\": " + exception.what());
                }
            }

            parsed.stack_size_bytes = parse_optional_unsigned<uint32_t>(wasm_node, "stack_size", DEFAULT_STACK_SIZE_BYTES, configuration_file_path);
            if (parsed.stack_size_bytes < MINIMUM_STACK_SIZE_BYTES)
                throw ConfigurationException("Configuration \"wasm.stack_size\" must be at least 1024 bytes: \"" + configuration_file_path.string() + "\"");

            parsed.heap_size_bytes = parse_optional_unsigned<uint32_t>(wasm_node, "heap_size", DEFAULT_HEAP_SIZE_BYTES, configuration_file_path);
            if (parsed.heap_size_bytes < MINIMUM_HEAP_SIZE_BYTES)
                throw ConfigurationException("Configuration \"wasm.heap_size\" must be at least 1024 bytes: \"" + configuration_file_path.string() + "\"");

            parsed.execution_timeout_milliseconds = parse_optional_unsigned<uint64_t>(wasm_node, "timeout_milliseconds", DEFAULT_EXECUTION_TIMEOUT_MILLISECONDS, configuration_file_path);

            YAML::Node const libraries_node = wasm_node["libraries"];
            if (libraries_node.IsDefined() && !libraries_node.IsNull())
            {
                if (!libraries_node.IsSequence())
                    throw ConfigurationException("Configuration \"wasm.libraries\" must be a YAML sequence: \"" + configuration_file_path.string() + "\"");

                std::filesystem::path const base_directory = configuration_file_path.parent_path();
                for (YAML::Node const &library_entry : libraries_node)
                {
                    if (!library_entry.IsScalar())
                        throw ConfigurationException("Library entry in \"" + configuration_file_path.string() + "\" must be a file path string");

                    std::filesystem::path const configured_path(library_entry.as<std::string>());
                    parsed.library_paths.push_back((configured_path.is_relative() ? (base_directory / configured_path) : configured_path));
                }
            }

            YAML::Node const environment_node = wasm_node["environment"];
            if (environment_node.IsDefined() && !environment_node.IsNull())
            {
                if (!environment_node.IsMap())
                    throw ConfigurationException("Configuration \"wasm.environment\" must be a YAML map: \"" + configuration_file_path.string() + "\"");

                for (auto const &environment_entry : environment_node)
                {
                    if (!environment_entry.first.IsScalar() || !environment_entry.second.IsScalar())
                        throw ConfigurationException("Entries in \"wasm.environment\" must be scalar key-value pairs: \"" + configuration_file_path.string() + "\"");

                    std::string const variable_name = environment_entry.first.as<std::string>();
                    if (variable_name.empty() || (variable_name.find('=') != std::string::npos))
                        throw ConfigurationException("Invalid environment variable name \"" + variable_name + "\" in \"" + configuration_file_path.string() + "\"");

                    parsed.environment_variables[variable_name] = environment_entry.second.as<std::string>();
                }
            }

            return parsed;
        }
    } // namespace

    Wasm::Wasm(std::filesystem::path const &configuration_file_path, PrintCallback print_callback)
        : m_runtime(
              [&configuration_file_path, &print_callback]()
              {
                  ParsedConfiguration const parsed = parse_configuration_file(configuration_file_path);
                  return std::make_unique<Runtime>(std::move(print_callback), parsed.optimise, parsed.stack_size_bytes, parsed.heap_size_bytes, parsed.execution_timeout_milliseconds, parsed.library_paths, parsed.environment_variables);
              }())
    {
    }

    Wasm::~Wasm() = default;

    void Wasm::register_function(std::string const &module_name, std::string const &function_name, std::string const &signature, HostCallback callback)
    {
        this->m_runtime->register_function(module_name, function_name, signature, std::move(callback));
    }

    void Wasm::set_environment_variable(std::string const &name, std::string const &value)
    {
        this->m_runtime->set_environment_variable(name, value);
    }

    void Wasm::set_environment_variable(ModuleIdentifier const module_identifier, std::string const &name, std::string const &value)
    {
        this->m_runtime->set_environment_variable(module_identifier, name, value);
    }

    ModuleIdentifier Wasm::load_module(std::vector<uint8_t> const &module_binary)
    {
        return this->m_runtime->load_module(module_binary);
    }

    ModuleIdentifier Wasm::load_module(std::filesystem::path const &file_path)
    {
        return this->m_runtime->load_module(file_path);
    }

    void Wasm::unload_module(ModuleIdentifier const module_identifier)
    {
        this->m_runtime->unload_module(module_identifier);
    }

    bool Wasm::is_module_faulted(ModuleIdentifier const module_identifier) const
    {
        return this->m_runtime->is_module_faulted(module_identifier);
    }

    void Wasm::reset_module(ModuleIdentifier const module_identifier)
    {
        this->m_runtime->reset_module(module_identifier);
    }

    void Wasm::terminate_module(ModuleIdentifier const module_identifier)
    {
        this->m_runtime->terminate_module(module_identifier);
    }

    bool Wasm::has_function(ModuleIdentifier const module_identifier, std::string const &function_name, std::string const &signature) const
    {
        return this->m_runtime->has_function(module_identifier, function_name, signature);
    }

    std::optional<Value> Wasm::call_function(ModuleIdentifier const module_identifier, std::string const &function_name, std::vector<Value> const &arguments)
    {
        return this->m_runtime->call_function(module_identifier, function_name, arguments);
    }
} // namespace sss::wasm
