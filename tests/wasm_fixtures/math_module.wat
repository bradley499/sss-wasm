(module
  (global $counter (mut i32) (i32.const 0))

  (func (export "add_i32") (param $left i32) (param $right i32) (result i32)
    (i32.add (local.get $left) (local.get $right))
  )

  (func (export "add_i64") (param $left i64) (param $right i64) (result i64)
    (i64.add (local.get $left) (local.get $right))
  )

  (func (export "add_f32") (param $left f32) (param $right f32) (result f32)
    (f32.add (local.get $left) (local.get $right))
  )

  (func (export "add_f64") (param $left f64) (param $right f64) (result f64)
    (f64.add (local.get $left) (local.get $right))
  )

  (func (export "increment_counter")
    (global.set $counter (i32.add (global.get $counter) (i32.const 1)))
  )

  (func (export "get_counter") (result i32)
    (global.get $counter)
  )
)
