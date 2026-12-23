/* mem20 shared thin navbar + social footer (Jesse Dec 23, 2026).
   Identical on every mem20.com page: hamburger left, sign-in right.
   Socials: mem20cp is always the handle. */
(function () {
  if (window.__mem20Nav) return; window.__mem20Nav = true;
  var SOCIAL = [
    ["X @mem20cp", "https://x.com/mem20cp"],
    ["Bluesky @mem20cp", "https://bsky.app/profile/mem20cp.bsky.social"],
    ["Instagram @mem20cp", "https://www.instagram.com/mem20cp/"],
    ["Facebook mem20CP", "https://www.facebook.com/profile.php?id=61597576964394"],
    ["YouTube @mem20now", "https://www.youtube.com/@mem20now"],
    ["TikTok mem20CP", "https://www.tiktok.com/@mert87428"],
    ["Reddit mem20CP", "https://www.reddit.com/user/AspectLess2711/"]
  ];
  var MENU = [
    ["mem20 home", "https://mem20.com/"],
    ["Creative — mem20CP", "https://creative.mem20.com/"],
    ["Comics — 12 series, Issue 1 free", "https://creative.mem20.com/comics/"],
    ["Kickstarter — live, $15,000 goal", "https://www.kickstarter.com/projects/jaysonai/creative-mem20-mem20cp-comics-aiwarz-collectibles"],
    ["AiWarz TCG", "https://creative.mem20.com/aiwarz/"],
    ["Store", "https://creative.mem20.com/store/"],
    ["Shop", "https://shop.mem20.com/"],
    ["Press", "https://creative.mem20.com/press/"],
    ["Reward Forge", "https://rewardforge.mem20.com/"],
    ["Kilnz", "https://kilnz.mem20.com/"],
    ["ZCorpse", "https://creative.mem20.com/properties/zcorpse/"],
    ["Series archive", "https://mem20.com/series/"],
    ["Docs", "https://mem20.com/#docs"],
    ["Benchmarks", "https://mem20.com/#benchmarks"],
    ["GitHub", "https://github.com/bythewayz66-glitch/mem20"]
  ];
  var css = document.createElement("style");
  css.textContent =
    ".m20bar{position:sticky;top:0;z-index:9999;display:flex;align-items:center;gap:12px;" +
    "padding:8px 16px;background:#0b1116;color:#f5fafa;border-bottom:1px solid #22303a;" +
    "font:600 15px/1.3 system-ui,sans-serif}" +
    ".m20bar a{color:#f5fafa;text-decoration:none}.m20bar .sp{flex:1}" +
    ".m20burger{background:none;border:1px solid #3a4a56;border-radius:8px;color:#f5fafa;" +
    "width:40px;height:36px;font-size:18px;cursor:pointer}" +
    ".m20signin{background:#05ce78;color:#04241a!important;border-radius:999px;padding:8px 16px;font-weight:800}" +
    ".m20menu{display:none;position:sticky;top:53px;z-index:9998;background:#0e161d;" +
    "border-bottom:1px solid #22303a;padding:12px 16px;font:500 15px/1.9 system-ui,sans-serif}" +
    ".m20menu.open{display:block}.m20menu a{color:#dce8ee;text-decoration:none;display:block}" +
    ".m20menu a:hover{color:#05ce78}.m20menu .soc{border-top:1px solid #22303a;margin-top:8px;padding-top:8px}" +
    ".m20foot{background:#0b1116;color:#c9d6de;padding:18px 16px;font:500 14px/1.9 system-ui,sans-serif}" +
    ".m20foot a{color:#05ce78;text-decoration:none;margin-right:14px}";
  document.head.appendChild(css);

  function build() {
    var old = document.querySelector("body > nav, body nav");
    var bar = document.createElement("div"); bar.className = "m20bar";
    bar.innerHTML =
      '<button class="m20burger" aria-expanded="false" aria-label="Menu">☰</button>' +
      '<a href="https://mem20.com/"><b>mem20</b></a>' +
      '<a href="https://creative.mem20.com/">creative</a>' +
      '<span class="sp"></span>' +
      '<a class="m20signin" href="https://shop.mem20.com/login">Sign in</a>';
    var menu = document.createElement("div"); menu.className = "m20menu";
    menu.innerHTML = MENU.map(function (m) {
      return '<a href="' + m[1] + '">' + m[0] + "</a>";
    }).join("") + '<div class="soc">' + SOCIAL.map(function (s) {
      return '<a href="' + s[1] + '" target="_blank" rel="noopener">' + s[0] + " ↗</a>";
    }).join("") + "</div>";
    if (old && old.parentNode) { old.parentNode.replaceChild(bar, old); }
    else document.body.insertBefore(bar, document.body.firstChild);
    bar.parentNode.insertBefore(menu, bar.nextSibling);
    var btn = bar.querySelector(".m20burger");
    btn.addEventListener("click", function () {
      var open = menu.classList.toggle("open");
      btn.setAttribute("aria-expanded", open ? "true" : "false");
    });
    var foot = document.createElement("div"); foot.className = "m20foot";
    foot.innerHTML = "<b>mem20</b> · <a href=\"https://creative.mem20.com/\">creative.mem20.com</a>" +
      SOCIAL.map(function (s) {
        return '<a href="' + s[1] + '" target="_blank" rel="noopener">' + s[0] + "</a>";
      }).join("");
    document.body.appendChild(foot);
  }
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", build);
  else build();
})();
