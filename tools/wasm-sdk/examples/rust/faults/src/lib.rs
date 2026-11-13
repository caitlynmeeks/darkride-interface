//
//  lib.rs
//  tools/wasm-sdk/examples/rust/faults/src
//
//  Created by scripting on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  faults: what a creator sees in the script log when a Rust script goes wrong. It makes a call the engine
//  refuses (a warning with this file's line), then panics on its thirtieth frame (an error with this file's line).
//  The engine stops a script that panicked (its stop function still runs), so the timer set before the panic and
//  the next frame's line never show. Expected in the script log:
//      faults: started
//      [warning] src/lib.rs:<line>: noSuchMethod: TypeError: ...
//      faults: went on after the refused call
//      faults: frame 30, reading a rail that is not there
//      [error] panic at src/lib.rs:<line>:<column>: index out of bounds: the len is 0 but the index is 3
//      faults: bye
//

use darkride::{global, print, set_timeout};
use std::cell::Cell;

thread_local! {
    static FRAMES: Cell<u32> = const { Cell::new(0) };
}

fn start() {
    let script = global("Script").unwrap();
    print!("faults: started");

    // a method the engine does not have: logged as a warning with this line, and the script goes on
    script.run("noSuchMethod", &[]);
    print!("faults: went on after the refused call");

    let _ = set_timeout(3000, || print!("faults: the timer still fired after the panic"));

    script.connect("update", |_| {
        let frame = FRAMES.with(|frames| {
            frames.set(frames.get() + 1);
            frames.get()
        });
        if frame == 30 {
            let rails: Vec<u32> = Vec::new();
            print!("faults: frame 30, reading a rail that is not there");
            let rail = rails[3]; // panics: index out of bounds
            print!("faults: not reached {rail}");
        }
        if frame == 31 {
            print!("faults: update still arrives after the panic");
        }
    });
}

fn stop() {
    print!("faults: bye");
}

darkride::script!(start, stop);
