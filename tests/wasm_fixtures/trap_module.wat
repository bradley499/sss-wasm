(module
  (import "env" "exit" (func $exit (param i32)))
  (import "env" "puts" (func $puts (param i32) (result i32)))

  (memory (export "memory") 1)

  (func (export "trigger_divide_by_zero") (param $numerator i32) (param $divisor i32) (result i32)
    (i32.div_s (local.get $numerator) (local.get $divisor))
  )

  (func (export "trigger_abort")
    (call $exit (i32.const 17))
  )

  (func (export "trigger_oob_puts") (result i32)
    (call $puts (i32.const 0x7FFFFFFF))
  )

  (func (export "healthy_add") (param $left i32) (param $right i32) (result i32)
    (i32.add (local.get $left) (local.get $right))
  )
)
