(module
  (import "missing_lib" "missing_func" (func $missing_function))

  (func (export "invoke")
    (call $missing_function)
  )
)
