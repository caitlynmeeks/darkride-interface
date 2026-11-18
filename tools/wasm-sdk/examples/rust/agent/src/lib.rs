//
//  lib.rs
//  tools/wasm-sdk/examples/rust/agent/src
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  agent, in Rust: a script the world's assignment client runs (a world's persistent scripts), on the typed API of
//  an agent (darkride::agent). It comes in as an avatar at (0, 1, 0), counts its frames, answers "ping" with "pong"
//  on the channel darkride.example.agent, stops itself on "stop", and says how it went when it stops.
//  `cargo test` in this folder runs the test at the end against the library's stand-in engine.
//

use darkride::agent::{Agent, Avatar, Messages, Script};
use darkride::{print, OrLog, Vec3};
use std::cell::Cell;

const CHANNEL: &str = "darkride.example.agent";

thread_local! {
    static FRAMES: Cell<u64> = const { Cell::new(0) };
    static PONGS: Cell<u64> = const { Cell::new(0) };
}

fn heard(channel: String, message: String, sender: String, _local_only: bool, _from_own_scripts: bool) {
    if channel != CHANNEL {
        return;
    }
    match message.as_str() {
        "ping" => {
            let pongs = PONGS.with(|pongs| {
                pongs.set(pongs.get() + 1);
                pongs.get()
            });
            let frames = FRAMES.with(Cell::get);
            Messages::send_message(CHANNEL, &format!("pong {pongs} after {frames} frames")).or_log();
            print!("rust agent: ping from {sender}, pong {pongs}");
        }
        "stop" => {
            print!("rust agent: asked to stop by {sender}");
            Script::stop().or_log();
        }
        _ => {}
    }
}

fn start() {
    Agent::set_is_avatar(true).or_log();
    Avatar::set_position(Vec3::new(0.0, 1.0, 0.0)).or_log();
    Messages::subscribe(CHANNEL).or_log();
    if Messages::on_message_received(heard).is_none() || Script::on_update(|_| FRAMES.with(|f| f.set(f.get() + 1))).is_none() {
        darkride::error("rust agent: cannot connect its signals");
        return;
    }
    print!("rust agent: started as {}, an avatar: {}", Agent::session_uuid().or_log(), Agent::is_avatar().or_log());
}

fn stop() {
    print!("rust agent: stopping after {} frames and {} pongs", FRAMES.with(Cell::get), PONGS.with(Cell::get));
}

darkride::script!(start, stop);

#[cfg(test)]
mod tests {
    use super::*;
    use darkride::testing::{self, Call};
    use darkride::Value;

    fn message(text: &str) -> [Value; 5] {
        [CHANNEL.into(), text.into(), "{driver}".into(), false.into(), false.into()]
    }

    #[test]
    fn comes_in_as_an_avatar_answers_ping_and_stops_on_stop() {
        let agent = testing::add_global("Agent");
        let avatar = testing::add_global("Avatar");
        let messages = testing::add_global("Messages");
        let script = testing::add_global("Script");
        testing::add_signal(messages, "messageReceived");
        testing::add_signal(script, "update");
        testing::set_property(agent, "sessionUUID", "{me}");
        testing::on_call(|call: &Call| Ok(if call.method == "isAvatar" { true.into() } else { Value::Undefined }));
        testing::start(start);

        assert_eq!(testing::calls_of("setIsAvatar")[0].args, [Value::Bool(true)]);
        assert_eq!(testing::calls_of("subscribe")[0].args, [Value::from(CHANNEL)]);
        assert_eq!(Vec3::from_value(&testing::property(avatar, "position")), Some(Vec3::new(0.0, 1.0, 0.0)));

        testing::emit(script, "update", &[Value::Float(0.016)]);
        testing::emit(script, "update", &[Value::Float(0.016)]);
        testing::emit(messages, "messageReceived", &["another.channel".into(), "ping".into(), "{x}".into(), false.into(), false.into()]);
        testing::emit(messages, "messageReceived", &message("ping"));
        let sent = testing::calls_of("sendMessage");
        assert_eq!(sent.len(), 1, "only a ping on its own channel is answered");
        assert_eq!(sent[0].args, [Value::from(CHANNEL), Value::from("pong 1 after 2 frames")]);

        testing::emit(messages, "messageReceived", &message("stop"));
        assert_eq!(testing::calls_of("stop").len(), 1);
        testing::stop(stop);
        assert_eq!(
            testing::printed(),
            [
                "rust agent: started as {me}, an avatar: true",
                "rust agent: ping from {driver}, pong 1",
                "rust agent: asked to stop by {driver}",
                "rust agent: stopping after 2 frames and 1 pongs",
            ]
        );
    }
}
