(module
  (import "host" "record_event" (func $host_record_event (param i32)))
  (import "host" "combine_scalars" (func $host_combine_scalars (param i32 i64 f32 f64) (result f64)))
  (import "host" "log_string" (func $host_log_string (param i32) (result i32)))
  (import "host" "transform_bytes" (func $host_transform_bytes (param i32 i32) (result i32)))
  (import "host" "throw_error" (func $host_throw_error))

  (memory (export "memory") 1)
  (data (i32.const 16) "hello-wasm\00")
  (data (i32.const 64) "abcd")

  (func (export "send_event") (param $event_identifier i32)
    (call $host_record_event (local.get $event_identifier))
  )

  (func (export "run_scalars") (param $first i32) (param $second i64) (param $third f32) (param $fourth f64) (result f64)
    (call $host_combine_scalars (local.get $first) (local.get $second) (local.get $third) (local.get $fourth))
  )

  (func (export "run_string") (result i32)
    (call $host_log_string (i32.const 16))
  )

  (func (export "run_bytes") (result i32)
    (call $host_transform_bytes (i32.const 64) (i32.const 4))
  )

  (func (export "run_empty_bytes") (result i32)
    (call $host_transform_bytes (i32.const 65536) (i32.const 0))
  )

  (func (export "read_byte") (param $address i32) (result i32)
    (i32.load8_u (local.get $address))
  )

  (func (export "run_out_of_bounds_string") (result i32)
    (call $host_log_string (i32.const 0x7FFFFFFF))
  )

  (func (export "run_out_of_bounds_bytes") (result i32)
    (call $host_transform_bytes (i32.const 0x7FFFFFF0) (i32.const 64))
  )

  (func (export "run_host_throw")
    (call $host_throw_error)
  )
)
