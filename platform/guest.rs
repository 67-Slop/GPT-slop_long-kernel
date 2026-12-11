// The last 256 bytes are the integer register file. Both buffers are word aligned.
const IMAGE_SIZE: usize = include_bytes!(env!("LONG_GUEST_IMAGE")).len();
#[repr(align(8))]
struct Backing([u8; IMAGE_SIZE]);

static BOOT_IMAGE: Backing = Backing(*include_bytes!(env!("LONG_GUEST_IMAGE")));
static mut GUEST_MEMORY: Backing = Backing([0; IMAGE_SIZE]);

fn workspace_base() -> u64 {
    core::ptr::addr_of_mut!(GUEST_MEMORY) as *mut u8 as u64
}

fn guest_ram_size() -> u64 {
    (IMAGE_SIZE - 32 * 8) as u64
}

fn reset_guest() -> u64 {
    const { assert!(IMAGE_SIZE % 8 == 0 && IMAGE_SIZE > 256); }
    let source = BOOT_IMAGE.0.as_ptr().cast::<u64>();
    let target = core::ptr::addr_of_mut!(GUEST_MEMORY).cast::<u64>();
    for word in 0..IMAGE_SIZE / 8 {
        unsafe { write_volatile(target.add(word), read_volatile(source.add(word))) }
    }
    0x8020_0000
}
