//
//  memory.rs
//  tools/wasm-sdk/rust/darkride/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The bytes the host and the module hand each other.
//
//  The host places arguments and results in the module's memory through the module's `alloc` export; the module
//  takes them (copies them out and frees them). A result the module returns to the host stays the module's: it is
//  kept until the module returns its next result, and dropped then. (The C side exports `free` for the host to
//  call; a Rust module cannot export a function of that name beside the C library's own, and the host reads a
//  result before it calls into the module again, so keeping one result is enough.)
//
//  In a script (wasm32) a pointer is an address in the module's memory. In a test on the developer's computer
//  there is no such memory, so a pointer is the number of a buffer in a table that stands in for it; the same
//  code runs over both, and the table can say whether every buffer the host placed was taken.
//

use std::cell::RefCell;

thread_local! {
    /// The last result returned to the host.
    static RETURNED: RefCell<Vec<u8>> = const { RefCell::new(Vec::new()) };
}

pub(crate) fn pack(pointer: u32, length: usize) -> i64 {
    ((pointer as i64) << 32) | (length as u32 as i64)
}

pub(crate) fn unpack(packed: i64) -> (u32, usize) {
    (((packed as u64) >> 32) as u32, (packed as u64 & 0xffff_ffff) as usize)
}

/// The bytes of a packed result from the host, taken; empty for an empty result (0).
pub(crate) fn take_packed(packed: i64) -> Vec<u8> {
    if packed == 0 {
        return Vec::new();
    }
    let (pointer, length) = unpack(packed);
    take(pointer, length)
}

/// Bytes handed to the host as a result: kept until the next result is handed over.
pub(crate) fn lend(bytes: Vec<u8>) -> i64 {
    if bytes.is_empty() {
        return 0;
    }
    RETURNED.with(|returned| {
        let mut returned = returned.borrow_mut();
        *returned = bytes;
        pack(returned_pointer(&returned), returned.len())
    })
}

#[cfg(target_arch = "wasm32")]
mod place {
    use std::alloc::Layout;

    fn layout(size: usize) -> Layout {
        // the host asks for `size` bytes and later names the same size, so the two layouts agree
        Layout::from_size_align(size.max(1), 1).unwrap()
    }

    pub(crate) fn alloc(size: usize) -> u32 {
        unsafe { std::alloc::alloc(layout(size)) as usize as u32 }
    }

    pub(crate) fn take(pointer: u32, length: usize) -> Vec<u8> {
        if pointer == 0 {
            return Vec::new();
        }
        let address = pointer as usize as *mut u8;
        unsafe {
            let bytes = std::slice::from_raw_parts(address, length).to_vec();
            std::alloc::dealloc(address, layout(length));
            bytes
        }
    }

    pub(crate) fn returned_pointer(bytes: &[u8]) -> u32 {
        bytes.as_ptr() as usize as u32
    }
}

#[cfg(not(target_arch = "wasm32"))]
mod place {
    use std::cell::RefCell;
    use std::collections::HashMap;

    /// The "address" of the one returned result.
    const RETURNED_POINTER: u32 = 0xffff_0000;

    struct Table {
        next: u32,
        buffers: HashMap<u32, Vec<u8>>,
    }

    thread_local! {
        static TABLE: RefCell<Table> = RefCell::new(Table { next: 0x1000, buffers: HashMap::new() });
    }

    pub(crate) fn alloc(size: usize) -> u32 {
        TABLE.with(|table| {
            let mut table = table.borrow_mut();
            let pointer = table.next;
            table.next += 16;
            table.buffers.insert(pointer, vec![0; size]);
            pointer
        })
    }

    pub(crate) fn take(pointer: u32, length: usize) -> Vec<u8> {
        if pointer == 0 {
            return Vec::new();
        }
        let bytes = TABLE.with(|table| table.borrow_mut().buffers.remove(&pointer));
        let bytes = bytes.unwrap_or_else(|| panic!("the module took a buffer the host never placed, or took it twice ({pointer:#x})"));
        assert_eq!(bytes.len(), length, "the module took a buffer with another length than the host placed");
        bytes
    }

    pub(crate) fn returned_pointer(_bytes: &[u8]) -> u32 {
        RETURNED_POINTER
    }

    /// The host writing into a buffer it got from `alloc`.
    pub(crate) fn write(pointer: u32, bytes: &[u8]) {
        TABLE.with(|table| {
            let mut table = table.borrow_mut();
            let buffer = table.buffers.get_mut(&pointer).expect("the host writes only where alloc answered");
            assert_eq!(buffer.len(), bytes.len());
            buffer.copy_from_slice(bytes);
        })
    }

    /// The host reading a result the module returned.
    pub(crate) fn read_returned(packed: i64) -> Vec<u8> {
        if packed == 0 {
            return Vec::new();
        }
        let (pointer, length) = super::unpack(packed);
        assert_eq!(pointer, RETURNED_POINTER, "a result must be the one the module returned last");
        super::RETURNED.with(|returned| {
            let returned = returned.borrow();
            assert_eq!(returned.len(), length);
            returned.clone()
        })
    }

    /// How many buffers the host placed and the module has not taken.
    pub(crate) fn outstanding() -> usize {
        TABLE.with(|table| table.borrow().buffers.len())
    }

    pub(crate) fn reset() {
        TABLE.with(|table| table.borrow_mut().buffers.clear());
        super::RETURNED.with(|returned| returned.borrow_mut().clear());
    }
}

pub(crate) use place::*;
