// QEMU virt is cache-coherent, and the outer kernel uses identity-mapped RAM.
#[repr(align(4096))]
struct NetDma([u8; 3 * 4096]);
static mut NET_DMA: NetDma = NetDma([0; 3 * 4096]);

fn net_dma_base() -> u64 {
    core::ptr::addr_of_mut!(NET_DMA) as *mut u8 as u64
}

fn dma_fence() -> u64 {
    unsafe { asm!("fence iorw, iorw", options(nostack)) }
    0
}

fn load16(address: u64) -> u64 {
    assert!(address & 1 == 0);
    u64::from(unsafe { read_volatile(address as *const u16) })
}

fn store16(address: u64, value: u64) -> u64 {
    assert!(address & 1 == 0 && value <= u16::MAX as u64);
    unsafe { write_volatile(address as *mut u16, value as u16) }
    value
}

// Word operations also serve MMIO: order them against previous and subsequent I/O.
fn load32(address: u64) -> u64 {
    assert!(address & 3 == 0);
    dma_fence();
    let value = unsafe { read_volatile(address as *const u32) };
    dma_fence();
    u64::from(value)
}

fn store32(address: u64, value: u64) -> u64 {
    assert!(address & 3 == 0 && value <= u32::MAX as u64);
    dma_fence();
    unsafe { write_volatile(address as *mut u32, value as u32) }
    dma_fence();
    value
}
