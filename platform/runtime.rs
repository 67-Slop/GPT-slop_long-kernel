#![no_std]
#![no_main]
#![allow(dead_code, unused_variables, unused_parens)]

use core::arch::{asm, global_asm};
use core::ptr::{read_volatile, write_volatile};

global_asm!(r#"
    .section .text.entry,"ax",@progbits
    .balign 4
    .globl _start
_start:
    .option push
    .option norelax
    lla gp, __global_pointer$
    lla sp, __stack_top
    .option pop
    lla t0, __bss_start
    lla t1, __bss_end
.Lclear_bss:
    bgeu t0, t1, .Lenter
    sd zero, 0(t0)
    addi t0, t0, 8
    j .Lclear_bss
.Lenter:
    tail long_kernel_entry
"#);

// The kernel supplies mapped byte-wide MMIO addresses.
fn mmio_read8(address: u64) -> u64 {
    u64::from(unsafe { read_volatile(address as *const u8) })
}

fn mmio_write8(address: u64, byte: u8) {
    unsafe { write_volatile(address as *mut u8, byte) }
}

fn read_time_counter() -> u64 {
    let ticks: u64;
    unsafe {
        asm!(".option push", ".option arch, +zicsr, +zicntr", "rdtime {ticks}", ".option pop",
             ticks = out(reg) ticks, options(nomem, nostack));
    }
    ticks
}

fn park() -> ! {
    loop { unsafe { asm!("wfi", options(nomem, nostack)); } }
}
