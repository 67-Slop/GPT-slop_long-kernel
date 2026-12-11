    .option push
    .option norelax
    lla tp, __thread_base
    .option pop
    li t0, 0x6000
    csrs sstatus, t0
    csrw fcsr, zero
