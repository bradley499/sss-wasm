(module
  (import "env" "malloc" (func $malloc (param i32) (result i32)))
  (import "env" "free" (func $free (param i32)))
  (import "env" "printf" (func $printf (param i32 i32) (result i32)))

  (memory (export "memory") 1)
  (global $total_work (mut i64) (i64.const 0))

  (data (i32.const 1024) "worker=%d total=%lld\n\00")

  (func (export "run_work") (param $worker_identifier i32) (param $iterations i32) (result i64)
    (local $step i32)
    (local $scratch i32)

    (local.set $step (i32.const 0))
    (block $break_loop
      (loop $work_loop
        (br_if $break_loop (i32.ge_s (local.get $step) (local.get $iterations)))
        (local.set $scratch (call $malloc (i32.const 16)))
        (if (i32.eqz (local.get $scratch))
          (then (return (i64.const -1)))
        )
        (i32.store (local.get $scratch) (local.get $worker_identifier))
        (i32.store (i32.add (local.get $scratch) (i32.const 4)) (local.get $step))
        (global.set $total_work
          (i64.add
            (global.get $total_work)
            (i64.extend_i32_s
              (i32.add
                (i32.load (local.get $scratch))
                (i32.load (i32.add (local.get $scratch) (i32.const 4)))
              )
            )
          )
        )
        (call $free (local.get $scratch))
        (local.set $step (i32.add (local.get $step) (i32.const 1)))
        (br $work_loop)
      )
    )

    (i32.store (i32.const 2048) (local.get $worker_identifier))
    (i64.store (i32.const 2056) (global.get $total_work))
    (drop (call $printf (i32.const 1024) (i32.const 2048)))

    (global.get $total_work)
  )

  (func (export "get_total") (result i64)
    (global.get $total_work)
  )
)
