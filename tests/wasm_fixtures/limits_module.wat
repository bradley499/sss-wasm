(module
  (memory (export "memory") 1)

  (func (export "infinite_loop")
    (loop $again
      (br $again)
    )
  )

  (func (export "try_grow_memory") (param $pages i32) (result i32)
    (memory.grow (local.get $pages))
  )

  (func (export "healthy_value") (result i32)
    (i32.const 123)
  )
)
