# SSS WASM
A C++ WebAssembly runtime library. Built on top of [WAMR (WebAssembly Micro Runtime)](https://github.com/bytecodealliance/wasm-micro-runtime), this project makes it easy to load and run WebAssembly modules from a C++ application. Modules can call back into your C++ code, use functions from external native shared libraries (`.so`), print output to a callback, and read environment variables.

This project can be compiled into a shared library or a static library.

## Prerequisites
This project requires certain packages to be installed onto the system during the build process. But most are not required during runtime. To see the full list of packages required for building the library, please see the contents of the file [DEPENDENCIES](DEPENDENCIES).

## Configuration
You can optionally pass a YAML configuration file when creating `sss::wasm::Wasm`. All options live under `wasm`:

|Property|Type|Default|Meaning|
|-|-|-|-|
|`optimise`|`boolean`|`false`|*Optional* - Enable Fast JIT mode when `true` (falling back to interpreter mode if Fast JIT is unsupported on the target architecture - writing a warning to `std::cerr`), or run in interpreter mode when `false`.|
|`stack_size`|`number`|`524288` (512 KB)|*Optional* - Stack size in bytes for each module (minimum 1024).|
|`heap_size`|`number`|`16777216` (16 MB)|*Optional* - Heap size in bytes for each module (minimum 1024).|
|`timeout_milliseconds`|`number`|`0`|*Optional* - Maximum time in milliseconds a single call can run before stopping (`0` means no limit).|
|`libraries`|Sequence (list) of `string`s|Empty|*Optional* - Paths to native shared libraries (`.so`) to load automatically. Relative paths are resolved from the configuration file's directory.|
|`environment`|Map of `string` to `string`|Empty|*Optional* - Default environment variables available to all modules via `getenv`.|

An example configuration might look like:
```yaml
wasm:
  optimise: true
  timeout_milliseconds: 500
  libraries:
    - "./libmy_library.so"
  environment:
    APP_MODE: "production"
```

## Library (C++)
Include `<sss/wasm/wasm.hpp>` to create a runtime, load modules, and call exported functions:

```cpp
#include <sss/wasm/wasm.hpp>

#include <iostream>

int main()
{
    auto on_print = [](sss::wasm::ModuleIdentifier const module_identifier, std::string_view const text)
    {
        std::cout << "[" << module_identifier << "] " << text << std::endl;
    };

    sss::wasm::Wasm runtime("configuration.yaml", on_print);
    sss::wasm::ModuleIdentifier const module = runtime.load_module("module.wasm");
    auto const result = runtime.call_function(module, "add", 19, 23);
    if (result.has_value())
        std::cout << "Result: " << std::get<int32_t>(result.value()) << "\n";
    runtime.unload_module(module);
    return 0;
}
```

### Host Callbacks
Use `register_function(module_name, function_name, signature, callback)` to expose a C++ function to WebAssembly modules:

```cpp
runtime.register_function("host", "log_text", "($)",
                          [](sss::wasm::ModuleIdentifier const module_identifier, std::vector<sss::wasm::HostArgument> const &arguments) -> std::optional<sss::wasm::Value>
                          {
                              std::cout << module_identifier << ": " << std::get<std::string_view>(arguments[0]) << "\n";
                              return std::nullopt;
                          });
```

Signatures have the form `"(<parameters>)<return>"` using `i` (`int32_t`), `I` (`int64_t`), `f` (`float`), `F` (`double`), `$` (`std::string_view` parameter), and `*~` (`sss::wasm::Buffer` parameter).

## Native libraries
To expose functions from an external `.so` library without linking against `sss-wasm`, share a header with `<sss/wasm/host_function.h>` and export the implementations with `<sss/wasm/library_export.hpp>`:

Shared header (`my_library.h`):
```c
#pragma once

#include <stdint.h>
#include <sss/wasm/host_function.h>

SSS_WASM_IMPORT("my_lib", "multiply", my_multiply)
int32_t my_multiply(int32_t const left, int32_t const right);

SSS_WASM_IMPORT("my_lib", "caller_identifier", my_caller_identifier)
int64_t my_caller_identifier(void);
```

Library source (`my_library.cpp`):
```cpp
#include "my_library.h"

#include <sss/wasm/library_export.hpp>

SSS_LIBRARY_EXPORT(my_multiply)
int32_t my_multiply(int32_t const left, int32_t const right)
{
    return (left * right);
}

SSS_LIBRARY_EXPORT(my_caller_identifier)
int64_t my_caller_identifier()
{
    return static_cast<int64_t>(sss::wasm::calling_module());
}
```
Parameter and return types are deduced automatically from your function signature (including adjacent pointer + `uint32_t` length pairs as buffers), and `sss::wasm::calling_module()` returns the ID of the module making the call. If you do not share a C/C++ header, use `SSS_LIBRARY_EXPORT("my_lib", "multiply", my_multiply)` directly.
