//
//  mediaProblems.js
//  interface/resources/html
//
//  Says why a video on a web page can't play. Darkride's web engine carries no licensed codecs, so an MP4 (H.264),
//  an HLS stream (.m3u8) or AAC sound fails where WebM (VP9, AV1), Ogg and MP3 play; without this the page shows a
//  black box and says nothing. Injected into every page a web view shows (controls/FlickableWebViewCore.qml), in its
//  own script world, so the page's scripts can't reach it.
//
//  For visitors: plain words over the video's box, never a technical term (mary's design, team/mary/brand/
//  ui-language/ERROR-MESSAGES.md, example 1).
//  For builders: one fixed line to the page's console, "darkride-media-problem:<mp4|hls|aac>[:<file name>]", which
//  the web view matches whole; Build mode shows the reason on the entity. Nothing else of the page goes to the app:
//  one of those three codes and, when it is 1 to 40 plain characters (A-Z a-z 0-9 . _ -), the file's name.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

/* global document, window, console, setTimeout, HTMLMediaElement, ResizeObserver */

(function () {
    "use strict";

    var MARK = "darkride-media-problem:";
    var MEDIA_ERR_SRC_NOT_SUPPORTED = 4;
    var NETWORK_EMPTY = 0;
    var NETWORK_NO_SOURCE = 3;
    var SOURCES_SETTLE_MS = 250;   // a <source> list fails one entry at a time: judge once the list is through

    // mary's design (team/mary/brand/ui-language/ERROR-MESSAGES.md, example 1): the words, the crossed-out play mark
    // and the Graphite colours (tokens.css). Everything scales with the box's width.
    var TITLE_VIDEO = "This video can\u2019t play here";
    var TITLE_STREAM = "This live stream can\u2019t play here";
    var TITLE_SOUND = "This sound can\u2019t play here";
    var WHAT_NEXT = "This world\u2019s owner can fix it.";
    var BACKGROUND = "#1c1c1f";            // --dr-background: a box with no poster (never black)
    var SCRIM = "rgba(0, 0, 0, 0.6)";      // --dr-scrim: over the video's own poster
    var TEXT = "#ececf0";                  // --dr-text
    var SECONDARY = "#a1a1a9";             // --dr-secondary-text (the mark too: never red)
    var TITLE_ONLY_WIDTH = 240;            // under this width or height: the mark and the title
    var TITLE_ONLY_HEIGHT = 135;
    var MARK_ONLY_WIDTH = 120;             // under this: the mark alone
    var FILL_ONLY_BELOW = 24;              // smaller than the mark's smallest size: the background alone

    var told = {};        // the codes already sent to the app from this document
    var covers = [];      // { media, host }

    // what the engine itself says it can play: a build that does carry a codec never gets the message for it
    function plays(tag, type) {
        try {
            return document.createElement(tag).canPlayType(type) !== "";
        } catch (e) {
            return true;
        }
    }

    // one of the fixed codes for a source the engine refused, or "" when it's none of ours (a missing file, a
    // format nobody knows, a page that emptied its own player)
    function kindOf(url, type) {
        url = String(url || "").split("#")[0].split("?")[0].toLowerCase();
        type = String(type || "").toLowerCase();
        if (/\.m3u8$/.test(url) || type.indexOf("mpegurl") >= 0) {
            return plays("video", "application/vnd.apple.mpegurl") ? "" : "hls";
        }
        if (/\.(mp4|m4v|mov)$/.test(url) || type.indexOf("video/mp4") === 0 || type.indexOf("video/quicktime") === 0) {
            return plays("video", "video/mp4; codecs=\"avc1.42E01E\"") ? "" : "mp4";
        }
        if (/\.(m4a|aac)$/.test(url) || type.indexOf("audio/mp4") === 0 || type.indexOf("audio/aac") === 0) {
            return plays("audio", "audio/mp4; codecs=\"mp4a.40.2\"") ? "" : "aac";
        }
        return "";
    }

    // the file's name for the builder's line: the source's last path segment exactly as written (nothing decoded),
    // and only when it is 1 to 40 of A-Z a-z 0-9 . _ - ; any other name is left out whole, never cut short
    function nameOf(url) {
        var path = String(url || "").split("#")[0].split("?")[0];
        var name = path.substring(path.lastIndexOf("/") + 1);
        return /^[A-Za-z0-9._-]{1,40}$/.test(name) ? name : "";
    }

    function tell(kind, url) {
        if (told[kind]) {
            return;
        }
        told[kind] = true;
        var name = nameOf(url);
        console.log(MARK + kind + (name ? ":" + name : ""));
    }

    function clamp(low, value, high) {
        return Math.max(low, Math.min(high, value));
    }

    function place(cover) {
        var box = cover.media.getBoundingClientRect();
        var show = cover.media.isConnected && box.width > 0 && box.height > 0;
        var style = cover.host.style;
        style.display = show ? "block" : "none";
        if (!show) {
            return;
        }
        style.left = (box.left + window.scrollX) + "px";
        style.top = (box.top + window.scrollY) + "px";
        style.width = box.width + "px";
        style.height = box.height + "px";

        var title = clamp(13, box.width * 0.045, 40);
        var mark = clamp(24, box.width * 0.12, 96);
        var fillOnly = box.width < FILL_ONLY_BELOW || box.height < FILL_ONLY_BELOW;
        var markOnly = box.width < MARK_ONLY_WIDTH;
        var titleOnly = markOnly || box.width < TITLE_ONLY_WIDTH || box.height < TITLE_ONLY_HEIGHT;
        if (cover.sound) {
            // a sound player's bar: its title alone, sized to fit the bar's height
            title = clamp(11, Math.min(title, box.height * 0.3), 40);
            cover.mark.style.display = "none";
            cover.title.style.display = fillOnly || markOnly ? "none" : "block";
            cover.title.style.fontSize = title + "px";
            cover.next.style.display = "none";
            return;
        }
        cover.mark.style.display = fillOnly ? "none" : "block";
        cover.mark.style.width = cover.mark.style.height = mark + "px";
        cover.mark.style.marginBottom = markOnly ? "0" : (title * 0.5) + "px";
        cover.title.style.display = fillOnly || markOnly ? "none" : "block";
        cover.title.style.fontSize = title + "px";
        cover.next.style.display = fillOnly || titleOnly ? "none" : "block";
        cover.next.style.fontSize = (title * 0.8) + "px";
        cover.next.style.marginTop = (title * 0.25) + "px";
    }

    function placeAll() {
        for (var i = 0; i < covers.length; i++) {
            place(covers[i]);
        }
    }

    function coverOf(media) {
        for (var i = 0; i < covers.length; i++) {
            if (covers[i].media === media) {
                return covers[i];
            }
        }
        return null;
    }

    function uncover(media) {
        for (var i = covers.length - 1; i >= 0; i--) {
            if (covers[i].media === media) {
                if (covers[i].watch) {
                    covers[i].watch.disconnect();
                }
                covers[i].host.remove();
                covers.splice(i, 1);
            }
        }
    }

    var SVG = "http://www.w3.org/2000/svg";

    function shape(tag, attributes) {
        var node = document.createElementNS(SVG, tag);
        for (var name in attributes) {
            node.setAttribute(name, attributes[name]);
        }
        return node;
    }

    // a play button crossed out: a circle and a filled triangle, a slash from top left to bottom right, and a small
    // gap cut around the slash
    function noPlayMark() {
        var svg = shape("svg", { viewBox: "0 0 48 48" });
        var mask = shape("mask", { id: "gap" });
        mask.appendChild(shape("rect", { width: 48, height: 48, fill: "#fff" }));
        mask.appendChild(shape("path", { d: "M9 9 L39 39", stroke: "#000", "stroke-width": 7, "stroke-linecap": "round" }));
        var defs = shape("defs", {});
        defs.appendChild(mask);
        var button = shape("g", { mask: "url(#gap)" });
        button.appendChild(shape("circle", { cx: 24, cy: 24, r: 19, fill: "none", stroke: SECONDARY, "stroke-width": 3 }));
        button.appendChild(shape("path", { d: "M19 15 L33 24 L19 33 Z", fill: SECONDARY, stroke: SECONDARY,
                                           "stroke-width": 2, "stroke-linejoin": "round" }));
        svg.appendChild(defs);
        svg.appendChild(button);
        svg.appendChild(shape("path", { d: "M9 9 L39 39", stroke: SECONDARY, "stroke-width": 3, "stroke-linecap": "round" }));
        return svg;
    }

    // a video that plays on its own, muted, with no controls is decoration (a loop on a wall): it fails quietly for
    // visitors, showing its poster or the page behind it; the builder still gets the line
    function isDecoration(media) {
        return media.autoplay && media.muted && !media.controls;
    }

    // a sound player gets words only when the page shows its controls (a play button that does nothing is a silent
    // failure); background sound with no controls stays quiet
    function wantsCover(media) {
        return media.tagName === "VIDEO" ? !isDecoration(media) : media.controls;
    }

    function sourceOf(media) {
        return media.currentSrc || media.getAttribute("src") || "";
    }

    // the message sits over the player's own box, in a closed shadow tree so the page's styles don't reach it. It
    // appears at once and never moves.
    function cover(media, kind) {
        if (!wantsCover(media) || coverOf(media) || !document.documentElement) {
            return;
        }
        var host = document.createElement("div");
        // it takes every click and hover over the box: the player's own controls under it would do nothing (a play
        // button that does nothing is a silent failure); it has no handlers of its own, so a click ends here
        host.style.cssText = "all: initial; position: absolute; z-index: 2147483647; cursor: default; display: none;";
        var root = host.attachShadow({ mode: "closed" });

        var sheet = document.createElement("style");
        sheet.textContent =
            ".box { position: absolute; left: 0; top: 0; right: 0; bottom: 0; display: flex; flex-direction: column;" +
            " align-items: center; justify-content: center; text-align: center; overflow: hidden;" +
            " font-family: -apple-system, 'Segoe UI', 'Helvetica Neue', Arial, sans-serif; }" +
            ".mark { flex: none; display: block; }" +
            ".title { font-weight: 600; line-height: 1.2; max-width: 80%; color: " + TEXT + "; }" +
            ".next { line-height: 1.25; max-width: 80%; color: " + SECONDARY + "; }";
        var box = document.createElement("div");
        box.className = "box";
        // the video's own poster stays in view under the scrim; with no poster the box takes the card background
        var sound = media.tagName === "AUDIO";
        // over a poster: the scrim down to 68% of the height, then fading to the solid background by 80%, so the
        // player's control bar at the bottom doesn't show (a vignette over the poster, not a band)
        box.style.background = !sound && media.getAttribute("poster")
            ? "linear-gradient(to bottom, " + SCRIM + " 0%, " + SCRIM + " 68%, " + BACKGROUND + " 80%, " + BACKGROUND + " 100%)"
            : BACKGROUND;
        var mark = noPlayMark();
        mark.setAttribute("class", "mark");
        var title = document.createElement("div");
        title.className = "title";
        title.textContent = kind === "hls" ? TITLE_STREAM : sound ? TITLE_SOUND : TITLE_VIDEO;
        var next = document.createElement("div");
        next.className = "next";
        next.textContent = WHAT_NEXT;
        box.appendChild(mark);
        box.appendChild(title);
        box.appendChild(next);
        root.appendChild(sheet);
        root.appendChild(box);

        document.documentElement.appendChild(host);
        var entry = { media: media, host: host, mark: mark, title: title, next: next, watch: null,
                      sound: sound, source: sourceOf(media) };
        if (typeof ResizeObserver === "function") {
            entry.watch = new ResizeObserver(function () { place(entry); });
            entry.watch.observe(media);
        }
        covers.push(entry);
        place(entry);
    }

    function report(media, kind, url) {
        if (!kind) {
            return;
        }
        tell(kind, url);
        cover(media, kind);
    }

    // a player whose own src was refused
    function judgeMedia(media) {
        if (media.error && media.error.code === MEDIA_ERR_SRC_NOT_SUPPORTED) {
            var url = sourceOf(media);
            report(media, kindOf(url, ""), url);
        }
    }

    // a player with a <source> list: only when every entry was refused (a page that offers WebM beside MP4 plays)
    function judgeSources(media) {
        if (media.networkState !== NETWORK_NO_SOURCE || media.readyState !== 0) {
            return;
        }
        var sources = media.querySelectorAll("source");
        for (var i = 0; i < sources.length; i++) {
            var url = sources[i].src || sources[i].getAttribute("src");
            var kind = kindOf(url, sources[i].getAttribute("type"));
            if (kind) {
                report(media, kind, url);
                return;
            }
        }
    }

    function isMedia(node) {
        return node && (node.tagName === "VIDEO" || node.tagName === "AUDIO");
    }

    // 'error' doesn't bubble: caught on its way down
    document.addEventListener("error", function (event) {
        var target = event.target;
        if (isMedia(target)) {
            judgeMedia(target);
        } else if (target && target.tagName === "SOURCE" && isMedia(target.parentNode)) {
            var media = target.parentNode;
            setTimeout(function () { judgeSources(media); }, SOURCES_SETTLE_MS);
        }
    }, true);

    // it plays after all: the words go
    ["loadeddata", "playing"].forEach(function (name) {
        document.addEventListener(name, function (event) {
            if (isMedia(event.target)) {
                uncover(event.target);
            }
        }, true);
    });

    // the page gave the player something else: the words go. A player that tries the same file again keeps them
    // (each try empties the player and fails again: taking the words off and on would repaint a still page per try).
    document.addEventListener("loadstart", function (event) {
        var entry = isMedia(event.target) ? coverOf(event.target) : null;
        if (entry && sourceOf(event.target) !== entry.source) {
            uncover(event.target);
        }
    }, true);
    document.addEventListener("emptied", function (event) {
        var media = event.target;
        if (isMedia(media) && coverOf(media)) {
            setTimeout(function () {
                if (media.networkState === NETWORK_EMPTY) {   // emptied and given nothing new
                    uncover(media);
                }
            }, 0);
        }
    }, true);

    window.addEventListener("resize", placeAll);
    document.addEventListener("scroll", placeAll, true);
})();
