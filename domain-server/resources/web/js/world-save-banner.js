//
//  world-save-banner.js
//  domain-server/resources/web/js
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

// The banner a world's admin pages show while the world is too big to back up. Past the size a world can be, the entity
// server stops sending its world file here, so this server's copy and its backups stay at the last save that fit
// (/api/world-save). Warning style, no dismiss; it goes by itself once a save fits again.
$(document).ready(function() {
  var CHECK_EVERY_MS = 30 * 1000;
  var MB = 1024 * 1024;

  // whole megabytes; one decimal where the size would read the same as the limit
  function megabytes(bytes, overBytes) {
    var whole = Math.round(bytes / MB);
    if (overBytes && bytes > overBytes && whole <= Math.round(overBytes / MB)) {
      return (Math.floor(bytes / MB * 10) / 10).toFixed(1);
    }
    return String(whole);
  }

  // in the reader's own time zone, with the date when it isn't today
  function since(isoTime) {
    var date = new Date(isoTime);
    if (isNaN(date.getTime())) {
      return null;
    }
    var time = date.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
    if (date.toDateString() === new Date().toDateString()) {
      return 'today at ' + time;
    }
    return 'on ' + date.toLocaleDateString([], { day: 'numeric', month: 'short' }) + ' at ' + time;
  }

  var banner = null;

  function show(refused, lastGoodSave) {
    var when = lastGoodSave ? since(lastGoodSave) : null;
    var size = megabytes(refused.size_bytes, refused.limit_bytes) + " MB, over the " + megabytes(refused.limit_bytes) +
      " MB a world can be. ";
    var title, body;
    if (when) {
      title = "Backups stopped " + when;
      body = "This world's file is " + size + "Changes since then are on this server only, and would be missing if " +
        "the world moves to another server or is restored from a backup. To back up again, make the world smaller, " +
        "for example by removing large entities or data stored by scripts. Backups start again by themselves once it fits.";
    } else {
      // the domain server has no copy yet: the world was too big from its first save
      title = "This world has no backup yet";
      body = "Its world file is " + size + "Everything in it is on this server only, and would be missing if the world " +
        "moves to another server. To back it up, make the world smaller, for example by removing large entities or " +
        "data stored by scripts. The first backup happens by itself once it fits.";
    }
    if (!banner) {
      banner = $('<div class="dr-banner" id="dr-world-save-banner" role="alert">' +
                 '<span class="glyphicon glyphicon-floppy-remove dr-banner-icon"></span>' +
                 '<div class="dr-banner-text"><strong></strong><p></p></div>' +
                 '</div>');
      var intro = $('.dr-page-intro').first();
      if (intro.length) {
        intro.after(banner);
      } else {
        $('.dr-main .container-fluid').first().prepend(banner);
      }
    }
    banner.find('strong').text(title);
    banner.find('p').text(body);
  }

  function check() {
    $.getJSON('/api/world-save').done(function(worldSave) {
      if (worldSave && worldSave.refused && worldSave.refused.size_bytes > 0) {
        show(worldSave.refused, worldSave.last_good_save);
      } else if (banner) {
        banner.remove();
        banner = null;
      }
    });
    // a failed check (the server restarting) leaves the page as it was
  }

  check();
  setInterval(check, CHECK_EVERY_MS);
});
