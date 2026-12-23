(module
  (import "sample" "multiply" (func $sample_multiply (param i32 i32) (result i32)))
  (import "sample" "caller_identifier" (func $sample_caller_identifier (result i64)))
  (import "sample" "uppercase_bytes" (func $sample_uppercase_bytes (param i32 i32) (result i32)))
  (import "sample" "string_length" (func $sample_string_length (param i32) (result i32)))
  (import "extra" "add_ten" (func $extra_add_ten (param i32) (result i32)))
  (import "sample" "invert_flag" (func $sample_invert_flag (param i32) (result i32)))
  (import "sample" "next_mode" (func $sample_next_mode (param i32) (result i32)))
  (import "sample" "next_wide_status" (func $sample_next_wide_status (param i64) (result i64)))

  (memory (export "memory") 1)
  (data (i32.const 64) "hello")
  (data (i32.const 96) "library-text\00")

  (func (export "compute") (param $left i32) (param $right i32) (result i32)
    (i32.add (call $sample_multiply (local.get $left) (local.get $right)) (i32.const 1))
  )

  (func (export "get_caller_identifier") (result i64)
    (call $sample_caller_identifier)
  )

  (func (export "uppercase_greeting") (result i32)
    (call $sample_uppercase_bytes (i32.const 64) (i32.const 5))
  )

  (func (export "read_greeting_byte") (param $offset i32) (result i32)
    (i32.load8_u (i32.add (i32.const 64) (local.get $offset)))
  )

  (func (export "measure_library_text") (result i32)
    (call $sample_string_length (i32.const 96))
  )

  (func (export "add_ten_via_extra") (param $value i32) (result i32)
    (call $extra_add_ten (local.get $value))
  )

  (func (export "check_invert_flag") (param $flag i32) (result i32)
    (call $sample_invert_flag (local.get $flag))
  )

  (func (export "check_next_mode") (param $mode i32) (result i32)
    (call $sample_next_mode (local.get $mode))
  )

  (func (export "check_next_wide_status") (param $status i64) (result i64)
    (call $sample_next_wide_status (local.get $status))
  )
)
