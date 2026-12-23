#include <sss/wasm/wasm.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <variant>
#include <vector>

namespace
{
    /**
     * @brief Read an entire compiled WebAssembly fixture file into memory.
     * @param fixture_filename File name of the compiled fixture module.
     * @returns Byte vector holding the WebAssembly module binary.
     */
    [[nodiscard]] std::vector<uint8_t> read_fixture_bytes(std::string const &fixture_filename)
    {
        std::filesystem::path const path = (std::filesystem::path(SSS_WASM_FIXTURES_DIRECTORY) / fixture_filename);
        std::ifstream input_stream(path, std::ios::binary | std::ios::ate);
        std::ifstream::pos_type const end_position = input_stream.tellg();
        size_t const file_size = static_cast<size_t>(end_position);
        std::vector<uint8_t> bytes(file_size);
        input_stream.seekg(0, std::ios::beg);
        input_stream.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(file_size));
        return bytes;
    }

    /**
     * @brief Test case verifying module loading, unloading, and error handling.
     */
    TEST(RuntimeTests, LoadAndUnloadModules)
    {
        sss::wasm::Wasm runtime;

        std::vector<uint8_t> const math_binary = read_fixture_bytes("math_module.wasm");
        sss::wasm::ModuleIdentifier const first_identifier = runtime.load_module(math_binary);
        sss::wasm::ModuleIdentifier const second_identifier = runtime.load_module(std::filesystem::path(SSS_WASM_FIXTURES_DIRECTORY) / "math_module.wasm");

        EXPECT_NE(first_identifier, second_identifier);

        runtime.unload_module(first_identifier);
        EXPECT_THROW(static_cast<void>(runtime.call_function(first_identifier, "get_counter")), std::runtime_error);
        EXPECT_THROW(runtime.unload_module(first_identifier), std::runtime_error);

        EXPECT_NO_THROW(static_cast<void>(runtime.call_function(second_identifier, "get_counter")));

        EXPECT_THROW(static_cast<void>(runtime.load_module(std::vector<uint8_t>{0x00U, 0x01U})), std::runtime_error);
        EXPECT_THROW(static_cast<void>(runtime.load_module(std::vector<uint8_t>{})), std::runtime_error);
        EXPECT_THROW(static_cast<void>(runtime.load_module(std::filesystem::path(SSS_WASM_FIXTURES_DIRECTORY) / "missing.wasm")), std::runtime_error);
    }

    /**
     * @brief Test case verifying generic typed function calls and signature validation.
     */
    TEST(RuntimeTests, GenericTypedFunctionCallsAndValidation)
    {
        sss::wasm::Wasm runtime;
        sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(read_fixture_bytes("math_module.wasm"));

        std::optional<sss::wasm::Value> const int32_result = runtime.call_function(module_identifier, "add_i32", {int32_t{19}, int32_t{23}});
        ASSERT_TRUE(int32_result.has_value());
        EXPECT_EQ(std::get<int32_t>(int32_result.value()), 42);

        std::optional<sss::wasm::Value> const int64_result = runtime.call_function(module_identifier, "add_i64", {int64_t{3000000000LL}, int64_t{4000000000LL}});
        ASSERT_TRUE(int64_result.has_value());
        EXPECT_EQ(std::get<int64_t>(int64_result.value()), 7000000000LL);

        std::optional<sss::wasm::Value> const float_result = runtime.call_function(module_identifier, "add_f32", {1.5F, 2.25F});
        ASSERT_TRUE(float_result.has_value());
        EXPECT_FLOAT_EQ(std::get<float>(float_result.value()), 3.75F);

        std::optional<sss::wasm::Value> const double_result = runtime.call_function(module_identifier, "add_f64", {10.5, 20.25});
        ASSERT_TRUE(double_result.has_value());
        EXPECT_DOUBLE_EQ(std::get<double>(double_result.value()), 30.75);

        EXPECT_FALSE(runtime.call_function(module_identifier, "increment_counter").has_value());
        EXPECT_FALSE(runtime.call_function(module_identifier, "increment_counter").has_value());
        std::optional<sss::wasm::Value> const counter_result = runtime.call_function(module_identifier, "get_counter");
        ASSERT_TRUE(counter_result.has_value());
        EXPECT_EQ(std::get<int32_t>(counter_result.value()), 2);

        std::optional<sss::wasm::Value> const variadic_int32_result = runtime.call_function(module_identifier, "add_i32", 19, 23);
        ASSERT_TRUE(variadic_int32_result.has_value());
        EXPECT_EQ(std::get<int32_t>(variadic_int32_result.value()), 42);

        std::optional<sss::wasm::Value> const variadic_mixed_value_result = runtime.call_function(module_identifier, "add_i32", sss::wasm::Value{10}, 15);
        ASSERT_TRUE(variadic_mixed_value_result.has_value());
        EXPECT_EQ(std::get<int32_t>(variadic_mixed_value_result.value()), 25);

        std::optional<sss::wasm::Value> const variadic_bool_result = runtime.call_function(module_identifier, "add_i32", true, false);
        ASSERT_TRUE(variadic_bool_result.has_value());
        EXPECT_EQ(std::get<int32_t>(variadic_bool_result.value()), 1);

        enum class SmallOperand : int32_t
        {
            LEFT = 12,
            RIGHT = 30
        };
        std::optional<sss::wasm::Value> const variadic_enum32_result = runtime.call_function(module_identifier, "add_i32", SmallOperand::LEFT, SmallOperand::RIGHT);
        ASSERT_TRUE(variadic_enum32_result.has_value());
        EXPECT_EQ(std::get<int32_t>(variadic_enum32_result.value()), 42);

        enum class WideOperand : int64_t
        {
            LEFT = 3000000000LL,
            RIGHT = 4000000000LL
        };
        std::optional<sss::wasm::Value> const variadic_enum64_result = runtime.call_function(module_identifier, "add_i64", WideOperand::LEFT, WideOperand::RIGHT);
        ASSERT_TRUE(variadic_enum64_result.has_value());
        EXPECT_EQ(std::get<int64_t>(variadic_enum64_result.value()), 7000000000LL);

        std::optional<sss::wasm::Value> const variadic_int64_result = runtime.call_function(module_identifier, "add_i64", int64_t{3000000000LL}, int64_t{4000000000LL});
        ASSERT_TRUE(variadic_int64_result.has_value());
        EXPECT_EQ(std::get<int64_t>(variadic_int64_result.value()), 7000000000LL);

        std::optional<sss::wasm::Value> const variadic_float_result = runtime.call_function(module_identifier, "add_f32", 1.5F, 2.25F);
        ASSERT_TRUE(variadic_float_result.has_value());
        EXPECT_FLOAT_EQ(std::get<float>(variadic_float_result.value()), 3.75F);

        std::optional<sss::wasm::Value> const variadic_double_result = runtime.call_function(module_identifier, "add_f64", 10.5, 20.25);
        ASSERT_TRUE(variadic_double_result.has_value());
        EXPECT_DOUBLE_EQ(std::get<double>(variadic_double_result.value()), 30.75);

        EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "add_i32", 1)), std::runtime_error);
        EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "add_i32", int64_t{1}, 2)), std::runtime_error);

        EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "missing_function")), std::runtime_error);
        EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "add_i32", {int32_t{1}})), std::runtime_error);
        EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "add_i32", {int64_t{1}, int32_t{2}})), std::runtime_error);
    }

    /**
     * @brief Test case verifying WAMR built-in minimal libc memory/string helpers and BH_VPRINTF callback routing.
     */
    TEST(RuntimeTests, BuiltinLibcAndPrintCallback)
    {
        std::mutex output_mutex;
        std::string captured_output;
        sss::wasm::ModuleIdentifier observed_identifier = 0U;

        sss::wasm::Wasm runtime({},
                                [&output_mutex, &captured_output, &observed_identifier](sss::wasm::ModuleIdentifier const module_identifier, std::string_view const text)
                                {
                                    std::lock_guard<std::mutex> lock(output_mutex);
                                    observed_identifier = module_identifier;
                                    captured_output.append(text);
                                });

        sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(read_fixture_bytes("console_and_memory_module.wasm"));

        std::optional<sss::wasm::Value> const memory_status = runtime.call_function(module_identifier, "exercise_memory_and_strings");
        ASSERT_TRUE(memory_status.has_value());
        EXPECT_EQ(std::get<int32_t>(memory_status.value()), 0);

        static_cast<void>(runtime.call_function(module_identifier, "emit_console_samples"));

        EXPECT_EQ(observed_identifier, module_identifier);
        EXPECT_EQ(captured_output, "i32=-7 i64=9000000000 hex=0x2a str=wasm float=3.25\n"
                                   "puts-line\n"
                                   "Z");
    }

    /**
     * @brief Test case verifying parallel execution across separate modules and tagged print output.
     */
    TEST(RuntimeTests, ConcurrentExecutionAcrossSeparateModules)
    {
        constexpr size_t MODULE_COUNT = 8U;
        constexpr int32_t ITERATION_COUNT = 25;

        std::mutex output_mutex;
        std::unordered_map<sss::wasm::ModuleIdentifier, std::string> outputs_by_module;

        sss::wasm::Wasm runtime({},
                                [&output_mutex, &outputs_by_module](sss::wasm::ModuleIdentifier const module_identifier, std::string_view const text)
                                {
                                    std::lock_guard<std::mutex> lock(output_mutex);
                                    outputs_by_module[module_identifier].append(text);
                                });

        std::vector<uint8_t> const binary = read_fixture_bytes("concurrency_module.wasm");

        std::vector<sss::wasm::ModuleIdentifier> module_identifiers;
        module_identifiers.reserve(MODULE_COUNT);
        for (size_t index = 0U; index < MODULE_COUNT; ++index)
            module_identifiers.push_back(runtime.load_module(binary));

        std::atomic<size_t> ready_count{0U};
        std::atomic<bool> start_flag{false};
        std::vector<std::thread> workers;
        workers.reserve(MODULE_COUNT);

        for (size_t index = 0U; index < MODULE_COUNT; ++index)
        {
            workers.emplace_back(
                [&runtime, &module_identifiers, &ready_count, &start_flag, index, ITERATION_COUNT]()
                {
                    ready_count.fetch_add(1U, std::memory_order_release);
                    while (!start_flag.load(std::memory_order_acquire))
                        std::this_thread::yield();

                    int32_t const worker_identifier = static_cast<int32_t>(index + 1U);
                    static_cast<void>(runtime.call_function(module_identifiers[index], "run_work", {worker_identifier, ITERATION_COUNT}));
                });
        }

        while (ready_count.load(std::memory_order_acquire) < MODULE_COUNT)
            std::this_thread::yield();
        start_flag.store(true, std::memory_order_release);

        for (std::thread &worker : workers)
            worker.join();

        for (size_t index = 0U; index < MODULE_COUNT; ++index)
        {
            int32_t const worker_identifier = static_cast<int32_t>(index + 1U);
            int64_t const expected_total = ((static_cast<int64_t>(ITERATION_COUNT) * static_cast<int64_t>(worker_identifier)) + ((static_cast<int64_t>(ITERATION_COUNT) * static_cast<int64_t>(ITERATION_COUNT - 1)) / 2));

            std::optional<sss::wasm::Value> const total_result = runtime.call_function(module_identifiers[index], "get_total");
            ASSERT_TRUE(total_result.has_value());
            EXPECT_EQ(std::get<int64_t>(total_result.value()), expected_total);

            std::string const expected_line = "worker=" + std::to_string(worker_identifier) + " total=" + std::to_string(expected_total) + "\n";
            EXPECT_EQ(outputs_by_module[module_identifiers[index]], expected_line);
        }
    }

    /**
     * @brief Test case verifying serialized contention on the same module.
     */
    TEST(RuntimeTests, SameModuleThreadContention)
    {
        sss::wasm::Wasm runtime;
        sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(read_fixture_bytes("math_module.wasm"));

        constexpr size_t THREAD_COUNT = 4U;
        constexpr size_t CALLS_PER_THREAD = 50U;

        std::vector<std::thread> workers;
        workers.reserve(THREAD_COUNT);
        for (size_t thread_index = 0U; thread_index < THREAD_COUNT; ++thread_index)
        {
            workers.emplace_back(
                [&runtime, module_identifier]()
                {
                    for (size_t call_index = 0U; call_index < CALLS_PER_THREAD; ++call_index)
                        static_cast<void>(runtime.call_function(module_identifier, "increment_counter"));
                });
        }

        for (std::thread &worker : workers)
            worker.join();

        std::optional<sss::wasm::Value> const counter_result = runtime.call_function(module_identifier, "get_counter");
        ASSERT_TRUE(counter_result.has_value());
        EXPECT_EQ(std::get<int32_t>(counter_result.value()), static_cast<int32_t>(THREAD_COUNT * CALLS_PER_THREAD));
    }

    /**
     * @brief Test case verifying fatal runtime traps permanently fault the affected module.
     */
    TEST(RuntimeTests, FatalTrapFaultsModule)
    {
        sss::wasm::Wasm runtime;
        std::vector<uint8_t> const trap_binary = read_fixture_bytes("trap_module.wasm");

        sss::wasm::ModuleIdentifier const divide_module = runtime.load_module(trap_binary);
        EXPECT_FALSE(runtime.is_module_faulted(divide_module));
        EXPECT_THROW(static_cast<void>(runtime.call_function(divide_module, "trigger_divide_by_zero", {int32_t{10}, int32_t{0}})), std::runtime_error);
        EXPECT_TRUE(runtime.is_module_faulted(divide_module));
        EXPECT_THROW(static_cast<void>(runtime.call_function(divide_module, "healthy_add", {int32_t{7}, int32_t{8}})), std::runtime_error);

        runtime.reset_module(divide_module);
        EXPECT_FALSE(runtime.is_module_faulted(divide_module));
        std::optional<sss::wasm::Value> const recovered_result = runtime.call_function(divide_module, "healthy_add", {int32_t{7}, int32_t{8}});
        ASSERT_TRUE(recovered_result.has_value());
        EXPECT_EQ(std::get<int32_t>(recovered_result.value()), 15);

        sss::wasm::ModuleIdentifier const stateful_module = runtime.load_module(read_fixture_bytes("math_module.wasm"));
        static_cast<void>(runtime.call_function(stateful_module, "increment_counter"));
        static_cast<void>(runtime.call_function(stateful_module, "increment_counter"));
        EXPECT_EQ(std::get<int32_t>(runtime.call_function(stateful_module, "get_counter").value()), 2);
        runtime.reset_module(stateful_module);
        EXPECT_EQ(std::get<int32_t>(runtime.call_function(stateful_module, "get_counter").value()), 0);

        sss::wasm::ModuleIdentifier const abort_module = runtime.load_module(trap_binary);
        EXPECT_THROW(static_cast<void>(runtime.call_function(abort_module, "trigger_abort")), std::runtime_error);
        EXPECT_THROW(static_cast<void>(runtime.call_function(abort_module, "healthy_add", {int32_t{7}, int32_t{8}})), std::runtime_error);

        sss::wasm::ModuleIdentifier const memory_module = runtime.load_module(trap_binary);
        EXPECT_THROW(static_cast<void>(runtime.call_function(memory_module, "trigger_oob_puts")), std::runtime_error);
        EXPECT_THROW(static_cast<void>(runtime.call_function(memory_module, "healthy_add", {int32_t{7}, int32_t{8}})), std::runtime_error);

        sss::wasm::ModuleIdentifier const healthy_module = runtime.load_module(trap_binary);
        std::optional<sss::wasm::Value> const sum_result = runtime.call_function(healthy_module, "healthy_add", {int32_t{7}, int32_t{8}});
        ASSERT_TRUE(sum_result.has_value());
        EXPECT_EQ(std::get<int32_t>(sum_result.value()), 15);
    }

    /**
     * @brief Test case verifying clean sequential Runtime teardown and re-initialization.
     */
    TEST(RuntimeTests, SequentialRuntimeLifecycle)
    {
        std::vector<uint8_t> const math_binary = read_fixture_bytes("math_module.wasm");

        for (int cycle = 0; cycle < 2; ++cycle)
        {
            sss::wasm::Wasm runtime;
            sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(math_binary);

            std::optional<sss::wasm::Value> const sum_result = runtime.call_function(module_identifier, "add_i32", {int32_t{100 + cycle}, int32_t{23}});
            ASSERT_TRUE(sum_result.has_value());
            EXPECT_EQ(std::get<int32_t>(sum_result.value()), 123 + cycle);
        }
    }

    /**
     * @brief Write text content to a temporary YAML file and return its path.
     * @param filename File name inside the system temporary directory.
     * @param content YAML document contents.
     * @returns Filesystem path to the created file.
     */
    [[nodiscard]] std::filesystem::path write_temporary_yaml(std::string const &filename, std::string const &content)
    {
        std::filesystem::path const output_path = (std::filesystem::temp_directory_path() / filename);
        std::ofstream output_stream(output_path, std::ios::trunc);
        output_stream << content;
        output_stream.close();
        return output_path;
    }

    /**
     * @brief Test case verifying dynamic loading of shared libraries from a YAML configuration file.
     */
    TEST(RuntimeTests, DynamicLibraryLoadingFromYaml)
    {
        std::filesystem::path const library_path(SSS_WASM_TEST_NATIVE_LIBRARY_PATH);
        std::filesystem::path const relative_library_path = std::filesystem::relative(library_path, std::filesystem::temp_directory_path());
        std::filesystem::path const yaml_path = write_temporary_yaml("sss_wasm_libraries_valid.yaml", "wasm:\n  optimise: true\n  libraries:\n    - \"" + relative_library_path.string() + "\"\n");

        sss::wasm::Wasm runtime(yaml_path);
        sss::wasm::ModuleIdentifier const first_identifier = runtime.load_module(read_fixture_bytes("native_import_module.wasm"));
        sss::wasm::ModuleIdentifier const second_identifier = runtime.load_module(read_fixture_bytes("native_import_module.wasm"));

        std::optional<sss::wasm::Value> const compute_result = runtime.call_function(first_identifier, "compute", {int32_t{6}, int32_t{7}});
        ASSERT_TRUE(compute_result.has_value());
        EXPECT_EQ(std::get<int32_t>(compute_result.value()), 43);

        std::optional<sss::wasm::Value> const first_caller = runtime.call_function(first_identifier, "get_caller_identifier");
        std::optional<sss::wasm::Value> const second_caller = runtime.call_function(second_identifier, "get_caller_identifier");
        ASSERT_TRUE(first_caller.has_value());
        ASSERT_TRUE(second_caller.has_value());
        EXPECT_EQ(std::get<int64_t>(first_caller.value()), static_cast<int64_t>(first_identifier));
        EXPECT_EQ(std::get<int64_t>(second_caller.value()), static_cast<int64_t>(second_identifier));
        EXPECT_NE(first_identifier, second_identifier);

        std::optional<sss::wasm::Value> const uppercase_result = runtime.call_function(second_identifier, "uppercase_greeting");
        ASSERT_TRUE(uppercase_result.has_value());
        EXPECT_EQ(std::get<int32_t>(uppercase_result.value()), 5);

        std::string greeting;
        for (int32_t offset = 0; offset < 5; ++offset)
        {
            std::optional<sss::wasm::Value> const byte_result = runtime.call_function(second_identifier, "read_greeting_byte", {offset});
            ASSERT_TRUE(byte_result.has_value());
            greeting.push_back(static_cast<char>(std::get<int32_t>(byte_result.value())));
        }
        EXPECT_EQ(greeting, "HELLO");

        std::optional<sss::wasm::Value> const text_length_result = runtime.call_function(second_identifier, "measure_library_text");
        ASSERT_TRUE(text_length_result.has_value());
        EXPECT_EQ(std::get<int32_t>(text_length_result.value()), 12);

        std::optional<sss::wasm::Value> const extra_result = runtime.call_function(second_identifier, "add_ten_via_extra", {int32_t{32}});
        ASSERT_TRUE(extra_result.has_value());
        EXPECT_EQ(std::get<int32_t>(extra_result.value()), 42);

        std::optional<sss::wasm::Value> const inverted_true_result = runtime.call_function(second_identifier, "check_invert_flag", true);
        ASSERT_TRUE(inverted_true_result.has_value());
        EXPECT_EQ(std::get<int32_t>(inverted_true_result.value()), 0);

        std::optional<sss::wasm::Value> const inverted_false_result = runtime.call_function(second_identifier, "check_invert_flag", false);
        ASSERT_TRUE(inverted_false_result.has_value());
        EXPECT_EQ(std::get<int32_t>(inverted_false_result.value()), 1);

        enum class TestMode : int32_t
        {
            ADD = 1,
            SUBTRACT = 2
        };
        std::optional<sss::wasm::Value> const next_mode_result = runtime.call_function(second_identifier, "check_next_mode", TestMode::ADD);
        ASSERT_TRUE(next_mode_result.has_value());
        EXPECT_EQ(std::get<int32_t>(next_mode_result.value()), static_cast<int32_t>(TestMode::SUBTRACT));

        enum class TestWideStatus : int64_t
        {
            READY = 10000000000LL,
            DONE = 20000000000LL
        };
        std::optional<sss::wasm::Value> const next_wide_result = runtime.call_function(second_identifier, "check_next_wide_status", TestWideStatus::READY);
        ASSERT_TRUE(next_wide_result.has_value());
        EXPECT_EQ(std::get<int64_t>(next_wide_result.value()), static_cast<int64_t>(TestWideStatus::DONE));

        std::filesystem::remove(yaml_path);
    }

    /**
     * @brief Register standard test host callbacks targeting host_callback_module.wasm.
     * @param runtime Runtime instance receiving the host registrations.
     * @param events_mutex Mutex protecting recorded_events.
     * @param recorded_events Output vector storing (module_identifier, event_identifier) pairs.
     * @param recorded_string Output string updated by host.log_string.
     * @param throw_message Message thrown by host.throw_error.
     */
    void register_standard_host_callbacks(sss::wasm::Wasm &runtime, std::mutex &events_mutex, std::vector<std::pair<sss::wasm::ModuleIdentifier, int32_t>> &recorded_events, std::string &recorded_string, std::string const &throw_message)
    {
        runtime.register_function("host", "record_event", "(i)",
                                  [&events_mutex, &recorded_events](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      std::lock_guard<std::mutex> lock(events_mutex);
                                      recorded_events.emplace_back(module_identifier, std::get<int32_t>(arguments[0]));
                                      return std::nullopt;
                                  });

        runtime.register_function("host", "combine_scalars", "(iIfF)F",
                                  [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      int32_t const first = std::get<int32_t>(arguments[0]);
                                      int64_t const second = std::get<int64_t>(arguments[1]);
                                      float const third = std::get<float>(arguments[2]);
                                      double const fourth = std::get<double>(arguments[3]);
                                      return sss::wasm::Value{(((static_cast<double>(first) + static_cast<double>(second)) + static_cast<double>(third)) + fourth)};
                                  });

        runtime.register_function("host", "log_string", "($)i",
                                  [&recorded_string](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      std::string_view const text = std::get<std::string_view>(arguments[0]);
                                      recorded_string = std::string(text);
                                      return sss::wasm::Value{static_cast<int32_t>(text.size())};
                                  });

        runtime.register_function("host", "transform_bytes", "(*~)i",
                                  [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      sss::wasm::Buffer const buffer = std::get<sss::wasm::Buffer>(arguments[0]);
                                      for (uint32_t index = 0U; index < buffer.length; ++index)
                                          if ((buffer.data[index] >= static_cast<uint8_t>('a')) && (buffer.data[index] <= static_cast<uint8_t>('z')))
                                              buffer.data[index] = static_cast<uint8_t>(buffer.data[index] - static_cast<uint8_t>('a' - 'A'));
                                      return sss::wasm::Value{static_cast<int32_t>(buffer.length)};
                                  });

        runtime.register_function("host", "throw_error", "()",
                                  [throw_message](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      static_cast<void>(arguments);
                                      throw std::runtime_error(throw_message);
                                  });
    }

    /**
     * @brief Test case verifying host callbacks receive the exact calling ModuleIdentifier across concurrent threads.
     */
    TEST(RuntimeTests, HostCallbackCallerIdentificationAndConcurrency)
    {
        constexpr size_t MODULE_COUNT = 6U;

        std::mutex events_mutex;
        std::vector<std::pair<sss::wasm::ModuleIdentifier, int32_t>> recorded_events;
        std::string recorded_string;

        sss::wasm::Wasm runtime;
        register_standard_host_callbacks(runtime, events_mutex, recorded_events, recorded_string, "host exception");

        std::vector<uint8_t> const binary = read_fixture_bytes("host_callback_module.wasm");
        std::vector<sss::wasm::ModuleIdentifier> module_identifiers;
        module_identifiers.reserve(MODULE_COUNT);
        for (size_t index = 0U; index < MODULE_COUNT; ++index)
            module_identifiers.push_back(runtime.load_module(binary));

        std::atomic<size_t> ready_count{0U};
        std::atomic<bool> start_flag{false};
        std::vector<std::thread> workers;
        workers.reserve(MODULE_COUNT);

        for (size_t index = 0U; index < MODULE_COUNT; ++index)
        {
            workers.emplace_back(
                [&runtime, &module_identifiers, &ready_count, &start_flag, index]()
                {
                    ready_count.fetch_add(1U, std::memory_order_release);
                    while (!start_flag.load(std::memory_order_acquire))
                        std::this_thread::yield();

                    int32_t const event_identifier = static_cast<int32_t>((index + 1U) * 100U);
                    static_cast<void>(runtime.call_function(module_identifiers[index], "send_event", {event_identifier}));
                });
        }

        while (ready_count.load(std::memory_order_acquire) < MODULE_COUNT)
            std::this_thread::yield();
        start_flag.store(true, std::memory_order_release);

        for (std::thread &worker : workers)
            worker.join();

        ASSERT_EQ(recorded_events.size(), MODULE_COUNT);
        std::unordered_map<sss::wasm::ModuleIdentifier, int32_t> observed_by_module;
        for (auto const &entry : recorded_events)
            observed_by_module.emplace(entry.first, entry.second);

        for (size_t index = 0U; index < MODULE_COUNT; ++index)
        {
            int32_t const expected_event = static_cast<int32_t>((index + 1U) * 100U);
            ASSERT_NE(observed_by_module.find(module_identifiers[index]), observed_by_module.end());
            EXPECT_EQ(observed_by_module[module_identifiers[index]], expected_event);
        }

        runtime.reset_module(module_identifiers[0]);
        recorded_events.clear();
        static_cast<void>(runtime.call_function(module_identifiers[0], "send_event", {int32_t{999}}));
        ASSERT_EQ(recorded_events.size(), 1U);
        EXPECT_EQ(recorded_events[0].first, module_identifiers[0]);
        EXPECT_EQ(recorded_events[0].second, 999);
    }

    /**
     * @brief Test case verifying scalar types, strings, and mutable buffers across host callbacks.
     */
    TEST(RuntimeTests, HostCallbackScalarsStringsAndBuffers)
    {
        std::mutex events_mutex;
        std::vector<std::pair<sss::wasm::ModuleIdentifier, int32_t>> recorded_events;
        std::string recorded_string;

        sss::wasm::Wasm runtime;
        register_standard_host_callbacks(runtime, events_mutex, recorded_events, recorded_string, "host exception");

        sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(read_fixture_bytes("host_callback_module.wasm"));

        std::optional<sss::wasm::Value> const scalar_result = runtime.call_function(module_identifier, "run_scalars", {int32_t{10}, int64_t{3000000000LL}, 2.5F, 1.25});
        ASSERT_TRUE(scalar_result.has_value());
        EXPECT_DOUBLE_EQ(std::get<double>(scalar_result.value()), 3000000013.75);

        std::optional<sss::wasm::Value> const string_result = runtime.call_function(module_identifier, "run_string");
        ASSERT_TRUE(string_result.has_value());
        EXPECT_EQ(std::get<int32_t>(string_result.value()), 10);
        EXPECT_EQ(recorded_string, "hello-wasm");

        std::optional<sss::wasm::Value> const bytes_result = runtime.call_function(module_identifier, "run_bytes");
        ASSERT_TRUE(bytes_result.has_value());
        EXPECT_EQ(std::get<int32_t>(bytes_result.value()), 4);

        std::string mutated_bytes;
        for (int32_t address = 64; address < 68; ++address)
        {
            std::optional<sss::wasm::Value> const byte_result = runtime.call_function(module_identifier, "read_byte", {address});
            ASSERT_TRUE(byte_result.has_value());
            mutated_bytes.push_back(static_cast<char>(std::get<int32_t>(byte_result.value())));
        }
        EXPECT_EQ(mutated_bytes, "ABCD");

        std::optional<sss::wasm::Value> const empty_bytes_result = runtime.call_function(module_identifier, "run_empty_bytes");
        ASSERT_TRUE(empty_bytes_result.has_value());
        EXPECT_EQ(std::get<int32_t>(empty_bytes_result.value()), 0);
    }

    /**
     * @brief Test case verifying host registration validation, out-of-bounds traps, and exception handling.
     */
    TEST(RuntimeTests, HostCallbackErrorsTrapsAndValidation)
    {
        sss::wasm::HostCallback const no_operation_callback = [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
        {
            static_cast<void>(module_identifier);
            static_cast<void>(arguments);
            return std::nullopt;
        };

        {
            sss::wasm::Wasm runtime;

            EXPECT_THROW(runtime.register_function("", "name", "()", no_operation_callback), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "", "()", no_operation_callback), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "name", "()", sss::wasm::HostCallback{}), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "name", "", no_operation_callback), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "name", "ii", no_operation_callback), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "name", "(*)", no_operation_callback), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "name", "(~)", no_operation_callback), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "name", "(i)ii", no_operation_callback), sss::wasm::HostFunctionException);
            EXPECT_THROW(runtime.register_function("mod", "name", "(x)", no_operation_callback), sss::wasm::HostFunctionException);

            std::mutex events_mutex;
            std::vector<std::pair<sss::wasm::ModuleIdentifier, int32_t>> recorded_events;
            std::string recorded_string;
            register_standard_host_callbacks(runtime, events_mutex, recorded_events, recorded_string, "deliberate host failure");

            EXPECT_THROW(runtime.register_function("host", "record_event", "(i)", no_operation_callback), sss::wasm::HostFunctionException);

            std::vector<uint8_t> const binary = read_fixture_bytes("host_callback_module.wasm");

            sss::wasm::ModuleIdentifier const throw_module = runtime.load_module(binary);
            try
            {
                static_cast<void>(runtime.call_function(throw_module, "run_host_throw"));
                FAIL() << "Expected sss::wasm::ExecutionException from throwing host callback";
            }
            catch (sss::wasm::ExecutionException const &exception)
            {
                EXPECT_NE(std::string(exception.what()).find("deliberate host failure"), std::string::npos);
            }
            EXPECT_TRUE(runtime.is_module_faulted(throw_module));

            sss::wasm::ModuleIdentifier const out_of_bounds_string_module = runtime.load_module(binary);
            recorded_string.clear();
            EXPECT_THROW(static_cast<void>(runtime.call_function(out_of_bounds_string_module, "run_out_of_bounds_string")), sss::wasm::ExecutionException);
            EXPECT_TRUE(recorded_string.empty());
            EXPECT_TRUE(runtime.is_module_faulted(out_of_bounds_string_module));

            sss::wasm::ModuleIdentifier const out_of_bounds_bytes_module = runtime.load_module(binary);
            EXPECT_THROW(static_cast<void>(runtime.call_function(out_of_bounds_bytes_module, "run_out_of_bounds_bytes")), sss::wasm::ExecutionException);
            EXPECT_TRUE(runtime.is_module_faulted(out_of_bounds_bytes_module));
        }

        std::vector<uint8_t> const binary = read_fixture_bytes("host_callback_module.wasm");
        sss::wasm::Wasm mismatch_runtime;
        mismatch_runtime.register_function("host", "record_event", "(i)",
                                           [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                           {
                                               static_cast<void>(module_identifier);
                                               static_cast<void>(arguments);
                                               return sss::wasm::Value{int32_t{7}};
                                           });
        mismatch_runtime.register_function("host", "combine_scalars", "(iIfF)F",
                                           [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                           {
                                               static_cast<void>(module_identifier);
                                               static_cast<void>(arguments);
                                               return sss::wasm::Value{int32_t{1}};
                                           });
        mismatch_runtime.register_function("host", "log_string", "($)i",
                                           [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                           {
                                               static_cast<void>(module_identifier);
                                               static_cast<void>(arguments);
                                               return std::nullopt;
                                           });
        mismatch_runtime.register_function("host", "transform_bytes", "(*~)i",
                                           [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                           {
                                               static_cast<void>(module_identifier);
                                               static_cast<void>(arguments);
                                               return sss::wasm::Value{int32_t{0}};
                                           });
        mismatch_runtime.register_function("host", "throw_error", "()", no_operation_callback);

        sss::wasm::ModuleIdentifier const void_mismatch = mismatch_runtime.load_module(binary);
        EXPECT_THROW(static_cast<void>(mismatch_runtime.call_function(void_mismatch, "send_event", {int32_t{1}})), std::runtime_error);
        EXPECT_TRUE(mismatch_runtime.is_module_faulted(void_mismatch));

        sss::wasm::ModuleIdentifier const type_mismatch = mismatch_runtime.load_module(binary);
        EXPECT_THROW(static_cast<void>(mismatch_runtime.call_function(type_mismatch, "run_scalars", {int32_t{1}, int64_t{2}, 3.0F, 4.0})), std::runtime_error);
        EXPECT_TRUE(mismatch_runtime.is_module_faulted(type_mismatch));

        sss::wasm::ModuleIdentifier const missing_return = mismatch_runtime.load_module(binary);
        EXPECT_THROW(static_cast<void>(mismatch_runtime.call_function(missing_return, "run_string")), std::runtime_error);
        EXPECT_TRUE(mismatch_runtime.is_module_faulted(missing_return));
    }

    /**
     * @brief Test case verifying host callbacks, strings, buffers, and caller identification under Fast JIT mode.
     */
    TEST(RuntimeTests, HostCallbackFastJitMode)
    {
        std::filesystem::path const jit_yaml_path = write_temporary_yaml("sss_wasm_host_jit.yaml", "wasm:\n  optimise: true\n");

        std::mutex events_mutex;
        std::vector<std::pair<sss::wasm::ModuleIdentifier, int32_t>> recorded_events;
        std::string recorded_string;

        {
            sss::wasm::Wasm runtime(jit_yaml_path);
            register_standard_host_callbacks(runtime, events_mutex, recorded_events, recorded_string, "jit host error");

            sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(read_fixture_bytes("host_callback_module.wasm"));

            static_cast<void>(runtime.call_function(module_identifier, "send_event", {int32_t{77}}));
            ASSERT_EQ(recorded_events.size(), 1U);
            EXPECT_EQ(recorded_events[0].first, module_identifier);
            EXPECT_EQ(recorded_events[0].second, 77);

            std::optional<sss::wasm::Value> const scalar_result = runtime.call_function(module_identifier, "run_scalars", {int32_t{2}, int64_t{3}, 4.5F, 5.5});
            ASSERT_TRUE(scalar_result.has_value());
            EXPECT_DOUBLE_EQ(std::get<double>(scalar_result.value()), 15.0);

            std::optional<sss::wasm::Value> const string_result = runtime.call_function(module_identifier, "run_string");
            ASSERT_TRUE(string_result.has_value());
            EXPECT_EQ(std::get<int32_t>(string_result.value()), 10);
            EXPECT_EQ(recorded_string, "hello-wasm");

            std::optional<sss::wasm::Value> const bytes_result = runtime.call_function(module_identifier, "run_bytes");
            ASSERT_TRUE(bytes_result.has_value());
            EXPECT_EQ(std::get<int32_t>(bytes_result.value()), 4);
            EXPECT_EQ(std::get<int32_t>(runtime.call_function(module_identifier, "read_byte", {int32_t{64}}).value()), static_cast<int32_t>('A'));
        }

        std::filesystem::remove(jit_yaml_path);
    }

    /**
     * @brief Test case verifying module load fails when an imported function cannot be resolved.
     */
    TEST(RuntimeTests, UnresolvedImportThrowsOnLoad)
    {
        sss::wasm::Wasm runtime;

        try
        {
            static_cast<void>(runtime.load_module(read_fixture_bytes("native_import_module.wasm")));
            FAIL() << "Expected std::runtime_error for unresolved sample.multiply import";
        }
        catch (std::runtime_error const &exception)
        {
            EXPECT_NE(std::string(exception.what()).find("sample.multiply"), std::string::npos);
        }

        try
        {
            static_cast<void>(runtime.load_module(read_fixture_bytes("unresolved_import_module.wasm")));
            FAIL() << "Expected std::runtime_error for unresolved missing_lib.missing_func import";
        }
        catch (std::runtime_error const &exception)
        {
            EXPECT_NE(std::string(exception.what()).find("missing_lib.missing_func"), std::string::npos);
        }
    }

    /**
     * @brief Test case verifying invalid library YAML files throw and clean up WAMR safely.
     */
    TEST(RuntimeTests, InvalidLibrariesYamlThrowsAndCleansUp)
    {
        std::filesystem::path const missing_yaml_path = (std::filesystem::temp_directory_path() / "sss_wasm_does_not_exist.yaml");
        std::filesystem::remove(missing_yaml_path);
        EXPECT_THROW(sss::wasm::Wasm{missing_yaml_path}, std::runtime_error);

        std::filesystem::path const malformed_yaml_path = write_temporary_yaml("sss_wasm_libraries_invalid.yaml", "invalid: [1, 2]\n");
        EXPECT_THROW(sss::wasm::Wasm{malformed_yaml_path}, std::runtime_error);
        std::filesystem::remove(malformed_yaml_path);

        std::filesystem::path const missing_library_yaml_path = write_temporary_yaml("sss_wasm_libraries_missing_so.yaml", "wasm:\n  libraries:\n    - \"/nonexistent/path/libmissing.so\"\n");
        EXPECT_THROW(sss::wasm::Wasm{missing_library_yaml_path}, std::runtime_error);
        std::filesystem::remove(missing_library_yaml_path);

        std::filesystem::path const invalid_optimise_yaml_path = write_temporary_yaml("sss_wasm_invalid_optimise.yaml", "wasm:\n  optimise: not_a_bool\n");
        EXPECT_THROW(sss::wasm::Wasm{invalid_optimise_yaml_path}, std::runtime_error);
        std::filesystem::remove(invalid_optimise_yaml_path);

        std::filesystem::path const optimise_only_yaml_path = write_temporary_yaml("sss_wasm_optimise_only.yaml", "wasm:\n  optimise: true\n  stack_size: 65536\n  heap_size: 1048576\n");
        {
            sss::wasm::Wasm optimised_runtime(optimise_only_yaml_path);
            sss::wasm::ModuleIdentifier const module_identifier = optimised_runtime.load_module(read_fixture_bytes("console_and_memory_module.wasm"));
            std::optional<sss::wasm::Value> const memory_status = optimised_runtime.call_function(module_identifier, "exercise_memory_and_strings");
            ASSERT_TRUE(memory_status.has_value());
            EXPECT_EQ(std::get<int32_t>(memory_status.value()), 0);
        }
        std::filesystem::remove(optimise_only_yaml_path);

        std::filesystem::path const zero_stack_yaml_path = write_temporary_yaml("sss_wasm_zero_stack.yaml", "wasm:\n  stack_size: 0\n");
        EXPECT_THROW(sss::wasm::Wasm{zero_stack_yaml_path}, sss::wasm::ConfigurationException);
        std::filesystem::remove(zero_stack_yaml_path);

        std::filesystem::path const small_stack_yaml_path = write_temporary_yaml("sss_wasm_small_stack.yaml", "wasm:\n  stack_size: 512\n");
        EXPECT_THROW(sss::wasm::Wasm{small_stack_yaml_path}, sss::wasm::ConfigurationException);
        std::filesystem::remove(small_stack_yaml_path);

        std::filesystem::path const negative_heap_yaml_path = write_temporary_yaml("sss_wasm_negative_heap.yaml", "wasm:\n  heap_size: -1\n");
        EXPECT_THROW(sss::wasm::Wasm{negative_heap_yaml_path}, sss::wasm::ConfigurationException);
        std::filesystem::remove(negative_heap_yaml_path);

        std::filesystem::path const zero_heap_yaml_path = write_temporary_yaml("sss_wasm_zero_heap.yaml", "wasm:\n  heap_size: 0\n");
        EXPECT_THROW(sss::wasm::Wasm{zero_heap_yaml_path}, sss::wasm::ConfigurationException);
        std::filesystem::remove(zero_heap_yaml_path);

        std::filesystem::path const small_heap_yaml_path = write_temporary_yaml("sss_wasm_small_heap.yaml", "wasm:\n  heap_size: 512\n");
        EXPECT_THROW(sss::wasm::Wasm{small_heap_yaml_path}, sss::wasm::ConfigurationException);
        std::filesystem::remove(small_heap_yaml_path);

        std::filesystem::path const minimum_sizes_yaml_path = write_temporary_yaml("sss_wasm_minimum_sizes.yaml", "wasm:\n  stack_size: 1024\n  heap_size: 1024\n");
        {
            sss::wasm::Wasm minimum_runtime(minimum_sizes_yaml_path);
            sss::wasm::ModuleIdentifier const minimum_module_identifier = minimum_runtime.load_module(read_fixture_bytes("math_module.wasm"));
            std::optional<sss::wasm::Value> const minimum_sum_result = minimum_runtime.call_function(minimum_module_identifier, "add_i32", {int32_t{10}, int32_t{15}});
            ASSERT_TRUE(minimum_sum_result.has_value());
            EXPECT_EQ(std::get<int32_t>(minimum_sum_result.value()), 25);
        }
        std::filesystem::remove(minimum_sizes_yaml_path);

        sss::wasm::Wasm healthy_runtime;
        sss::wasm::ModuleIdentifier const module_identifier = healthy_runtime.load_module(read_fixture_bytes("math_module.wasm"));
        std::optional<sss::wasm::Value> const sum_result = healthy_runtime.call_function(module_identifier, "add_i32", {int32_t{3}, int32_t{4}});
        ASSERT_TRUE(sum_result.has_value());
        EXPECT_EQ(std::get<int32_t>(sum_result.value()), 7);
    }

    /**
     * @brief Read a null-terminated environment string returned by environment_module.wasm getenv.
     * @param runtime Active Wasm runtime instance.
     * @param module_identifier Identifier of the loaded environment_module instance.
     * @param key_offset Guest memory offset holding the variable name.
     * @returns Resolved string value, or std::nullopt when getenv returns null.
     */
    [[nodiscard]] std::optional<std::string> read_guest_environment_string(sss::wasm::Wasm &runtime, sss::wasm::ModuleIdentifier const module_identifier, int32_t const key_offset)
    {
        std::optional<sss::wasm::Value> const address_result = runtime.call_function(module_identifier, "lookup_address", {key_offset});
        if (!address_result.has_value())
            return std::nullopt;

        int32_t address = std::get<int32_t>(address_result.value());
        if (address == 0)
            return std::nullopt;

        std::string text;
        while (true)
        {
            std::optional<sss::wasm::Value> const byte_result = runtime.call_function(module_identifier, "read_byte", {address});
            if (!byte_result.has_value())
                return std::nullopt;

            int32_t const character_code = std::get<int32_t>(byte_result.value());
            if (character_code == 0)
                break;

            text.push_back(static_cast<char>(character_code));
            ++address;
        }
        return text;
    }

    /**
     * @brief Test case verifying global and per-module environment variables, caching, and reset persistence.
     */
    TEST(RuntimeTests, EnvironmentVariablesGlobalPerModuleAndReset)
    {
        constexpr int32_t KEY_APP_MODE = 16;
        constexpr int32_t KEY_MODULE_ROLE = 32;
        constexpr int32_t KEY_MISSING = 48;
        constexpr int32_t KEY_EMPTY = 64;

        sss::wasm::Wasm runtime;
        std::vector<uint8_t> const binary = read_fixture_bytes("environment_module.wasm");
        sss::wasm::ModuleIdentifier const first_module = runtime.load_module(binary);
        sss::wasm::ModuleIdentifier const second_module = runtime.load_module(binary);

        EXPECT_FALSE(read_guest_environment_string(runtime, first_module, KEY_MISSING).has_value());
        EXPECT_EQ(std::get<int32_t>(runtime.call_function(first_module, "value_length", {KEY_MISSING}).value()), -1);

        runtime.set_environment_variable("APP_MODE", "global-default");
        std::optional<std::string> const first_global = read_guest_environment_string(runtime, first_module, KEY_APP_MODE);
        std::optional<std::string> const second_global = read_guest_environment_string(runtime, second_module, KEY_APP_MODE);
        ASSERT_TRUE(first_global.has_value());
        ASSERT_TRUE(second_global.has_value());
        EXPECT_EQ(first_global.value(), "global-default");
        EXPECT_EQ(second_global.value(), "global-default");

        runtime.set_environment_variable(first_module, "APP_MODE", "override-a");
        runtime.set_environment_variable(first_module, "MODULE_ROLE", "worker-a");
        EXPECT_EQ(read_guest_environment_string(runtime, first_module, KEY_APP_MODE).value(), "override-a");
        EXPECT_EQ(read_guest_environment_string(runtime, second_module, KEY_APP_MODE).value(), "global-default");
        EXPECT_EQ(read_guest_environment_string(runtime, first_module, KEY_MODULE_ROLE).value(), "worker-a");
        EXPECT_FALSE(read_guest_environment_string(runtime, second_module, KEY_MODULE_ROLE).has_value());

        EXPECT_EQ(std::get<int32_t>(runtime.call_function(first_module, "check_two_simultaneous").value()), 1);

        int32_t const first_pointer = std::get<int32_t>(runtime.call_function(first_module, "lookup_address", {KEY_APP_MODE}).value());
        int32_t const second_pointer = std::get<int32_t>(runtime.call_function(first_module, "lookup_address", {KEY_APP_MODE}).value());
        EXPECT_NE(first_pointer, 0);
        EXPECT_EQ(first_pointer, second_pointer);

        runtime.set_environment_variable(first_module, "APP_MODE", "updated-a");
        EXPECT_EQ(read_guest_environment_string(runtime, first_module, KEY_APP_MODE).value(), "updated-a");

        runtime.set_environment_variable("EMPTY_VAL", "");
        std::optional<std::string> const empty_value = read_guest_environment_string(runtime, first_module, KEY_EMPTY);
        ASSERT_TRUE(empty_value.has_value());
        EXPECT_EQ(empty_value.value(), "");
        EXPECT_EQ(std::get<int32_t>(runtime.call_function(first_module, "value_length", {KEY_EMPTY}).value()), 0);

        runtime.reset_module(first_module);
        EXPECT_EQ(read_guest_environment_string(runtime, first_module, KEY_APP_MODE).value(), "updated-a");
        EXPECT_EQ(read_guest_environment_string(runtime, first_module, KEY_MODULE_ROLE).value(), "worker-a");
        EXPECT_EQ(read_guest_environment_string(runtime, first_module, KEY_EMPTY).value(), "");

        EXPECT_THROW(runtime.set_environment_variable("", "value"), std::runtime_error);
        EXPECT_THROW(runtime.set_environment_variable("BAD=KEY", "value"), std::runtime_error);
        EXPECT_THROW(runtime.set_environment_variable(first_module, "", "value"), std::runtime_error);
        EXPECT_THROW(runtime.set_environment_variable(first_module, "BAD=KEY", "value"), std::runtime_error);
        EXPECT_THROW(runtime.set_environment_variable(999999U, "APP_MODE", "value"), std::runtime_error);
    }

    /**
     * @brief Test case verifying YAML environment configuration and validation under Fast JIT mode.
     */
    TEST(RuntimeTests, EnvironmentVariablesFromYamlAndFastJit)
    {
        constexpr int32_t KEY_APP_MODE = 16;
        constexpr int32_t KEY_EMPTY = 64;

        std::filesystem::path const valid_yaml_path = write_temporary_yaml("sss_wasm_environment_valid.yaml", "wasm:\n"
                                                                                                              "  optimise: true\n"
                                                                                                              "  environment:\n"
                                                                                                              "    APP_MODE: \"yaml-production\"\n"
                                                                                                              "    EMPTY_VAL: \"\"\n");

        {
            sss::wasm::Wasm runtime(valid_yaml_path);
            sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(read_fixture_bytes("environment_module.wasm"));

            EXPECT_EQ(read_guest_environment_string(runtime, module_identifier, KEY_APP_MODE).value(), "yaml-production");
            EXPECT_EQ(read_guest_environment_string(runtime, module_identifier, KEY_EMPTY).value(), "");

            runtime.set_environment_variable(module_identifier, "APP_MODE", "jit-override");
            EXPECT_EQ(read_guest_environment_string(runtime, module_identifier, KEY_APP_MODE).value(), "jit-override");
        }
        std::filesystem::remove(valid_yaml_path);

        std::filesystem::path const non_map_yaml_path = write_temporary_yaml("sss_wasm_environment_non_map.yaml", "wasm:\n  environment: [\"a\", \"b\"]\n");
        EXPECT_THROW(sss::wasm::Wasm{non_map_yaml_path}, std::runtime_error);
        std::filesystem::remove(non_map_yaml_path);

        std::filesystem::path const invalid_key_yaml_path = write_temporary_yaml("sss_wasm_environment_bad_key.yaml", "wasm:\n  environment:\n    \"BAD=KEY\": \"value\"\n");
        EXPECT_THROW(sss::wasm::Wasm{invalid_key_yaml_path}, sss::wasm::ConfigurationException);
        std::filesystem::remove(invalid_key_yaml_path);
    }

    /**
     * @brief Test case verifying that only one active Wasm runtime instance is allowed per process.
     */
    TEST(RuntimeTests, SingleRuntimeInstanceEnforced)
    {
        sss::wasm::Wasm primary_runtime;
        EXPECT_THROW(sss::wasm::Wasm{}, sss::wasm::RuntimeException);
    }

    /**
     * @brief Test case verifying execution timeouts and manual asynchronous termination in Interpreter and Fast JIT modes.
     */
    TEST(RuntimeTests, ExecutionTimeoutAndManualTermination)
    {
        std::vector<uint8_t> const limits_binary = read_fixture_bytes("limits_module.wasm");

        for (bool const optimise_mode : {false, true})
        {
            std::filesystem::path const timeout_yaml_path = write_temporary_yaml("sss_wasm_timeout.yaml", "wasm:\n"
                                                                                                          "  optimise: " +
                                                                                                              std::string(optimise_mode ? "true" : "false") +
                                                                                                              "\n"
                                                                                                              "  timeout_milliseconds: 50\n");

            {
                sss::wasm::Wasm runtime(timeout_yaml_path);
                sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(limits_binary);

                EXPECT_EQ(std::get<int32_t>(runtime.call_function(module_identifier, "healthy_value").value()), 123);
                EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "infinite_loop")), sss::wasm::TimeoutException);
                EXPECT_TRUE(runtime.is_module_faulted(module_identifier));
                EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "healthy_value")), sss::wasm::ModuleFaultedException);

                runtime.reset_module(module_identifier);
                EXPECT_FALSE(runtime.is_module_faulted(module_identifier));
                EXPECT_EQ(std::get<int32_t>(runtime.call_function(module_identifier, "healthy_value").value()), 123);
            }

            std::filesystem::remove(timeout_yaml_path);
        }

        sss::wasm::Wasm runtime;
        sss::wasm::ModuleIdentifier const module_identifier = runtime.load_module(limits_binary);
        std::future<void> execution_future = std::async(std::launch::async,
                                                        [&runtime, module_identifier]()
                                                        {
                                                            EXPECT_THROW(static_cast<void>(runtime.call_function(module_identifier, "infinite_loop")), sss::wasm::ExecutionException);
                                                        });

        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        runtime.terminate_module(module_identifier);
        execution_future.get();

        EXPECT_TRUE(runtime.is_module_faulted(module_identifier));
        runtime.reset_module(module_identifier);
        EXPECT_EQ(std::get<int32_t>(runtime.call_function(module_identifier, "healthy_value").value()), 123);
    }

    /**
     * @brief Test case verifying callback exception firewalls, reserved symbols, and same-module re-entrancy guards.
     */
    TEST(RuntimeTests, CallbackExceptionsAndReentrancySafety)
    {
        {
            sss::wasm::Wasm print_runtime({},
                                          [](sss::wasm::ModuleIdentifier const module_identifier, std::string_view const text)
                                          {
                                              static_cast<void>(module_identifier);
                                              static_cast<void>(text);
                                              throw std::runtime_error("print callback failure");
                                          });
            sss::wasm::ModuleIdentifier const print_module = print_runtime.load_module(read_fixture_bytes("console_and_memory_module.wasm"));
            EXPECT_NO_THROW(static_cast<void>(print_runtime.call_function(print_module, "emit_console_samples")));
        }

        sss::wasm::Wasm runtime;
        EXPECT_THROW(runtime.register_function("env", "getenv", "($)i",
                                               [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                               {
                                                   static_cast<void>(module_identifier);
                                                   static_cast<void>(arguments);
                                                   return sss::wasm::Value{int32_t{0}};
                                               }),
                     sss::wasm::HostFunctionException);

        sss::wasm::ModuleIdentifier const helper_module = runtime.load_module(read_fixture_bytes("math_module.wasm"));

        runtime.register_function("host", "record_event", "(i)",
                                  [&runtime, helper_module](sss::wasm::ModuleIdentifier const calling_module, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      int32_t const mode = std::get<int32_t>(arguments[0]);
                                      if (mode == 1)
                                          static_cast<void>(runtime.call_function(calling_module, "healthy_add"));
                                      else if (mode == 2)
                                          runtime.reset_module(calling_module);
                                      else
                                          static_cast<void>(runtime.call_function(helper_module, "add_i32", {int32_t{20}, int32_t{22}}));
                                      return std::nullopt;
                                  });
        runtime.register_function("host", "combine_scalars", "(iIfF)F",
                                  [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      static_cast<void>(arguments);
                                      return sss::wasm::Value{0.0};
                                  });
        runtime.register_function("host", "log_string", "($)i",
                                  [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      static_cast<void>(arguments);
                                      return sss::wasm::Value{int32_t{0}};
                                  });
        runtime.register_function("host", "transform_bytes", "(*~)i",
                                  [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      static_cast<void>(arguments);
                                      return sss::wasm::Value{int32_t{0}};
                                  });
        runtime.register_function("host", "throw_error", "()",
                                  [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                                  {
                                      static_cast<void>(module_identifier);
                                      static_cast<void>(arguments);
                                      return std::nullopt;
                                  });

        sss::wasm::ModuleIdentifier const callback_module = runtime.load_module(read_fixture_bytes("host_callback_module.wasm"));

        EXPECT_THROW(static_cast<void>(runtime.call_function(callback_module, "send_event", {int32_t{1}})), sss::wasm::ExecutionException);
        runtime.reset_module(callback_module);

        EXPECT_THROW(static_cast<void>(runtime.call_function(callback_module, "send_event", {int32_t{2}})), sss::wasm::ExecutionException);
        runtime.reset_module(callback_module);

        EXPECT_THROW(static_cast<void>(runtime.call_function(callback_module, "send_event", {int32_t{3}})), sss::wasm::ExecutionException);
        EXPECT_FALSE(runtime.is_module_faulted(helper_module));
        std::optional<sss::wasm::Value> const helper_result = runtime.call_function(helper_module, "add_i32", {int32_t{20}, int32_t{22}});
        ASSERT_TRUE(helper_result.has_value());
        EXPECT_EQ(std::get<int32_t>(helper_result.value()), 42);
    }

    /**
     * @brief Test case verifying typed public exception hierarchy across shared library boundaries.
     */
    TEST(RuntimeTests, TypedExceptionHierarchy)
    {
        EXPECT_THROW(sss::wasm::Wasm{std::filesystem::path(SSS_WASM_FIXTURES_DIRECTORY) / "missing_config.yaml"}, sss::wasm::ConfigurationException);

        sss::wasm::Wasm runtime;
        EXPECT_THROW(static_cast<void>(runtime.load_module(std::vector<uint8_t>{0x00U, 0x01U})), sss::wasm::ModuleLoadException);
        EXPECT_THROW(static_cast<void>(runtime.load_module(std::vector<uint8_t>{0x00U, 0x61U, 0x6FU, 0x74U, 0x01U, 0x00U, 0x00U, 0x00U})), sss::wasm::ModuleLoadException);
        EXPECT_THROW(runtime.unload_module(999999U), sss::wasm::ModuleNotFoundException);
        EXPECT_THROW(runtime.terminate_module(999999U), sss::wasm::ModuleNotFoundException);
        EXPECT_THROW(static_cast<void>(runtime.is_module_faulted(999999U)), sss::wasm::ModuleNotFoundException);

        sss::wasm::ModuleIdentifier const trap_module = runtime.load_module(read_fixture_bytes("trap_module.wasm"));
        EXPECT_THROW(static_cast<void>(runtime.call_function(trap_module, "trigger_abort")), sss::wasm::ExecutionException);
        EXPECT_THROW(static_cast<void>(runtime.call_function(trap_module, "healthy_add", {int32_t{1}, int32_t{2}})), sss::wasm::ModuleFaultedException);
    }

    /**
     * @brief Test case verifying runtime destruction proactively terminates runaway calls without hanging.
     */
    TEST(RuntimeTests, DestructorTerminatesRunawayModule)
    {
        std::unique_ptr<sss::wasm::Wasm> runtime = std::make_unique<sss::wasm::Wasm>();
        sss::wasm::ModuleIdentifier const module_identifier = runtime->load_module(read_fixture_bytes("limits_module.wasm"));
        sss::wasm::Wasm *runtime_pointer = runtime.get();

        std::future<void> execution_future = std::async(std::launch::async,
                                                        [runtime_pointer, module_identifier]()
                                                        {
                                                            EXPECT_THROW(static_cast<void>(runtime_pointer->call_function(module_identifier, "infinite_loop")), sss::wasm::ExecutionException);
                                                        });

        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        runtime.reset();
        execution_future.get();
    }

    /**
     * @brief Test case verifying exported function existence queries and optional signature matching.
     */
    TEST(RuntimeTests, HasFunctionQueryAndSignatureMatching)
    {
        sss::wasm::Wasm runtime;
        sss::wasm::ModuleIdentifier const math_module = runtime.load_module(read_fixture_bytes("math_module.wasm"));
        sss::wasm::ModuleIdentifier const memory_module = runtime.load_module(read_fixture_bytes("console_and_memory_module.wasm"));
        sss::wasm::ModuleIdentifier const trap_module = runtime.load_module(read_fixture_bytes("trap_module.wasm"));

        EXPECT_TRUE(runtime.has_function(math_module, "add_i32"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_i32", ""));
        EXPECT_TRUE(runtime.has_function(math_module, "add_i32", "(?)?"));
        EXPECT_FALSE(runtime.has_function(math_module, "missing_function"));
        EXPECT_FALSE(runtime.has_function(math_module, ""));
        EXPECT_FALSE(runtime.has_function(memory_module, "memory"));

        EXPECT_TRUE(runtime.has_function(math_module, "add_i32", "(ii)i"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_i64", "(II)I"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_f32", "(ff)f"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_f64", "(FF)F"));
        EXPECT_TRUE(runtime.has_function(math_module, "increment_counter", "()"));
        EXPECT_TRUE(runtime.has_function(math_module, "get_counter", "()i"));

        EXPECT_TRUE(runtime.has_function(math_module, "add_i32", "(ii)?"));
        EXPECT_FALSE(runtime.has_function(math_module, "add_i64", "(ii)?"));
        EXPECT_FALSE(runtime.has_function(math_module, "get_counter", "(ii)?"));
        EXPECT_TRUE(runtime.has_function(math_module, "increment_counter", "()?"));
        EXPECT_TRUE(runtime.has_function(math_module, "get_counter", "()?"));
        EXPECT_FALSE(runtime.has_function(math_module, "add_i32", "()?"));

        EXPECT_TRUE(runtime.has_function(math_module, "increment_counter", "(?)"));
        EXPECT_FALSE(runtime.has_function(math_module, "get_counter", "(?)"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_i32", "(?)i"));
        EXPECT_TRUE(runtime.has_function(math_module, "get_counter", "(?)i"));
        EXPECT_FALSE(runtime.has_function(math_module, "add_i64", "(?)i"));
        EXPECT_FALSE(runtime.has_function(math_module, "increment_counter", "(?)i"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_i64", "(?)I"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_f32", "(?)f"));
        EXPECT_TRUE(runtime.has_function(math_module, "add_f64", "(?)F"));

        EXPECT_FALSE(runtime.has_function(math_module, "add_i32", "(ii)I"));
        EXPECT_FALSE(runtime.has_function(math_module, "add_i32", "(i)i"));
        EXPECT_FALSE(runtime.has_function(math_module, "add_i32", "(ii)"));

        EXPECT_THROW(static_cast<void>(runtime.call_function(trap_module, "trigger_abort")), sss::wasm::ExecutionException);
        EXPECT_TRUE(runtime.is_module_faulted(trap_module));
        EXPECT_TRUE(runtime.has_function(trap_module, "healthy_add", "(ii)i"));
        EXPECT_FALSE(runtime.has_function(trap_module, "missing_function"));

        EXPECT_THROW(static_cast<void>(runtime.has_function(999999U, "add_i32")), sss::wasm::ModuleNotFoundException);

        EXPECT_THROW(static_cast<void>(runtime.has_function(math_module, "missing_function", "bad")), sss::wasm::ExecutionException);
        EXPECT_THROW(static_cast<void>(runtime.has_function(math_module, "add_i32", "(ii")), sss::wasm::ExecutionException);
        EXPECT_THROW(static_cast<void>(runtime.has_function(math_module, "add_i32", "(x)i")), sss::wasm::ExecutionException);
        EXPECT_THROW(static_cast<void>(runtime.has_function(math_module, "add_i32", "(i?)i")), sss::wasm::ExecutionException);
        EXPECT_THROW(static_cast<void>(runtime.has_function(math_module, "add_i32", "(ii)ii")), sss::wasm::ExecutionException);
        EXPECT_THROW(static_cast<void>(runtime.has_function(math_module, "add_i32", "(ii)x")), sss::wasm::ExecutionException);
        EXPECT_THROW(static_cast<void>(runtime.has_function(math_module, "add_i32", "($)i")), sss::wasm::ExecutionException);
    }

    /**
     * @brief Test case verifying automatic thread attachment and cached execution environment reuse across threads, resets, and runtime lifecycles.
     */
    TEST(RuntimeTests, ThreadEnvironmentAndExecutionEnvironmentReuse)
    {
        std::vector<uint8_t> const math_binary = read_fixture_bytes("math_module.wasm");
        std::vector<uint8_t> const trap_binary = read_fixture_bytes("trap_module.wasm");

        for (bool const use_fast_jit : {false, true})
        {
            std::filesystem::path const yaml_path = write_temporary_yaml("sss_wasm_thread_env.yaml", std::string("wasm:\n  optimise: ") + (use_fast_jit ? "true\n" : "false\n"));
            {
                sss::wasm::Wasm runtime(yaml_path);
                sss::wasm::ModuleIdentifier const math_module = runtime.load_module(math_binary);
                sss::wasm::ModuleIdentifier const trap_module = runtime.load_module(trap_binary);

                EXPECT_EQ(std::get<int32_t>(runtime.call_function(math_module, "add_i32", 4, 5).value()), 9);
                EXPECT_EQ(std::get<int32_t>(runtime.call_function(math_module, "add_i32", 6, 7).value()), 13);

                std::thread single_worker(
                    [&runtime, math_module]()
                    {
                        for (int32_t iteration = 0; iteration < 500; ++iteration)
                        {
                            std::optional<sss::wasm::Value> const sum_result = runtime.call_function(math_module, "add_i32", iteration, 1);
                            ASSERT_TRUE(sum_result.has_value());
                            EXPECT_EQ(std::get<int32_t>(sum_result.value()), (iteration + 1));
                        }
                    });
                single_worker.join();

                constexpr size_t worker_count = 4U;
                constexpr int32_t calls_per_worker = 50;
                std::vector<std::thread> workers;
                workers.reserve(worker_count);
                for (size_t worker_index = 0U; worker_index < worker_count; ++worker_index)
                {
                    workers.emplace_back(
                        [&runtime, math_module, calls_per_worker]()
                        {
                            for (int32_t iteration = 0; iteration < calls_per_worker; ++iteration)
                                EXPECT_FALSE(runtime.call_function(math_module, "increment_counter").has_value());
                        });
                }
                for (std::thread &worker : workers)
                    worker.join();

                std::optional<sss::wasm::Value> const counter_result = runtime.call_function(math_module, "get_counter");
                ASSERT_TRUE(counter_result.has_value());
                EXPECT_EQ(std::get<int32_t>(counter_result.value()), (static_cast<int32_t>(worker_count) * calls_per_worker));

                EXPECT_THROW(static_cast<void>(runtime.call_function(trap_module, "trigger_abort")), sss::wasm::ExecutionException);
                EXPECT_TRUE(runtime.is_module_faulted(trap_module));
                EXPECT_THROW(static_cast<void>(runtime.call_function(trap_module, "healthy_add", 1, 2)), sss::wasm::ModuleFaultedException);

                runtime.reset_module(trap_module);
                EXPECT_FALSE(runtime.is_module_faulted(trap_module));

                std::thread post_reset_worker(
                    [&runtime, trap_module]()
                    {
                        std::optional<sss::wasm::Value> const add_result = runtime.call_function(trap_module, "healthy_add", 20, 22);
                        ASSERT_TRUE(add_result.has_value());
                        EXPECT_EQ(std::get<int32_t>(add_result.value()), 42);
                    });
                post_reset_worker.join();
            }
            std::filesystem::remove(yaml_path);
        }

        std::unique_ptr<sss::wasm::Wasm> active_runtime = std::make_unique<sss::wasm::Wasm>();
        sss::wasm::ModuleIdentifier active_module = active_runtime->load_module(math_binary);
        sss::wasm::Wasm *runtime_pointer = active_runtime.get();

        std::promise<void> first_call_done_promise;
        std::future<void> first_call_done_future = first_call_done_promise.get_future();
        std::promise<void> second_runtime_ready_promise;
        std::future<void> second_runtime_ready_future = second_runtime_ready_promise.get_future();
        std::promise<void> second_call_done_promise;
        std::future<void> second_call_done_future = second_call_done_promise.get_future();
        std::promise<void> second_runtime_destroyed_promise;
        std::future<void> second_runtime_destroyed_future = second_runtime_destroyed_promise.get_future();

        std::thread persistent_worker(
            [&runtime_pointer, &active_module, &first_call_done_promise, &second_runtime_ready_future, &second_call_done_promise, &second_runtime_destroyed_future]()
            {
                std::optional<sss::wasm::Value> const first_result = runtime_pointer->call_function(active_module, "add_i32", 10, 15);
                ASSERT_TRUE(first_result.has_value());
                EXPECT_EQ(std::get<int32_t>(first_result.value()), 25);
                first_call_done_promise.set_value();

                second_runtime_ready_future.wait();
                std::optional<sss::wasm::Value> const second_result = runtime_pointer->call_function(active_module, "add_i32", 20, 22);
                ASSERT_TRUE(second_result.has_value());
                EXPECT_EQ(std::get<int32_t>(second_result.value()), 42);
                second_call_done_promise.set_value();

                second_runtime_destroyed_future.wait();
            });

        first_call_done_future.wait();
        active_runtime.reset();

        active_runtime = std::make_unique<sss::wasm::Wasm>();
        active_module = active_runtime->load_module(math_binary);
        runtime_pointer = active_runtime.get();
        second_runtime_ready_promise.set_value();

        second_call_done_future.wait();
        active_runtime.reset();
        second_runtime_destroyed_promise.set_value();
        persistent_worker.join();
    }
} // namespace
