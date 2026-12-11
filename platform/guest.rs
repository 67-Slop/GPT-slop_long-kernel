// The trailing 256 bytes hold x0..x31, outside the guest address space.
static mut GUEST_MEMORY: [u8; 65536 + 32 * 8] =
    *include_bytes!(env!("LONG_GUEST_IMAGE"));

fn workspace_base() -> u64 {
    core::ptr::addr_of_mut!(GUEST_MEMORY) as *mut u8 as u64
}
