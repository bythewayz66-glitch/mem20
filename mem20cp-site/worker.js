// creative.mem20.com — Cloudflare Worker front door for mem20 Creative Productions.
//
// Serves the mem20CP site straight from the mem20 repo (main branch), so
// pushing the repo updates the site. No build step, no stored copies to drift.
// Same pattern as kilnz.mem20.com (mem20kilnz/site + kilnz-site worker).
//
// Deploy (see README.md in this directory):
//   PUT /accounts/<account>/workers/scripts/mem20cp-site
//   PUT /accounts/<account>/workers/domains  {hostname: creative.mem20.com}

const RAW = "https://raw.githubusercontent.com/bythewayz66-glitch/mem20/main/mem20cp-site";

const ROUTES = {
  "/": [`${RAW}/index.html`, "text/html; charset=utf-8"],
  "/index.html": [`${RAW}/index.html`, "text/html; charset=utf-8"],
  "/the-private-three/issue-01.pdf": [`${RAW}/the-private-three/issue-01.pdf`, "application/pdf"],
  "/the-private-three/issue-01.cbz": [`${RAW}/the-private-three/issue-01.cbz`, "application/vnd.comicbook+zip"],
  "/the-private-three/issue-01-audiobook.mp3": [`${RAW}/the-private-three/issue-01-audiobook.mp3`, "audio/mpeg"],
  "/the-private-three/cover.jpg": [`${RAW}/the-private-three/cover.jpg`, "image/jpeg"],
  "/clauds-curser/issue-01-proof.pdf": [`${RAW}/clauds-curser/issue-01-proof.pdf`, "application/pdf"],
  "/clauds-curser/issue-01.pdf": [`${RAW}/clauds-curser/issue-01.pdf`, "application/pdf"],
  "/clauds-curser/issue-01.cbz": [`${RAW}/clauds-curser/issue-01.cbz`, "application/vnd.comicbook+zip"],
  "/clauds-curser/issue-01-audiobook.mp3": [`${RAW}/clauds-curser/issue-01-audiobook.mp3`, "audio/mpeg"],
  "/clauds-curser/cover.jpg": [`${RAW}/clauds-curser/cover.jpg`, "image/jpeg"],
  "/clauds-curser/cover.webp": [`${RAW}/clauds-curser/cover.webp`, "image/webp"],
  "/muse-cartoon/episode-01-animatic.mp4": [`${RAW}/muse-cartoon/episode-01-animatic.mp4`, "video/mp4"],
  "/muse-cartoon/episode-01-narration-aria.mp3": [`${RAW}/muse-cartoon/episode-01-narration-aria.mp3`, "audio/mpeg"],
  "/muse-cartoon/frame-01.webp": [`${RAW}/muse-cartoon/frame-01.webp`, "image/webp"],
  "/muse-cartoon/frame-02.webp": [`${RAW}/muse-cartoon/frame-02.webp`, "image/webp"],
  "/muse-cartoon/frame-03.webp": [`${RAW}/muse-cartoon/frame-03.webp`, "image/webp"],
  "/muse-cartoon/episode-01-full.mp4": [`${RAW}/muse-cartoon/episode-01-full.mp4`, "video/mp4"],
  "/muse-cartoon/episode-01-full-audio.mp3": [`${RAW}/muse-cartoon/episode-01-full-audio.mp3`, "audio/mpeg"],
  "/muse-cartoon/episode-01.srt": [`${RAW}/muse-cartoon/episode-01.srt`, "text/plain; charset=utf-8"],
  "/muse-cartoon/scene-01.webp": [`${RAW}/muse-cartoon/scene-01.webp`, "image/webp"],
  "/muse-cartoon/scene-02.webp": [`${RAW}/muse-cartoon/scene-02.webp`, "image/webp"],
  "/muse-cartoon/scene-03.webp": [`${RAW}/muse-cartoon/scene-03.webp`, "image/webp"],
  "/muse-cartoon/scene-04.webp": [`${RAW}/muse-cartoon/scene-04.webp`, "image/webp"],
  "/muse-cartoon/scene-05.webp": [`${RAW}/muse-cartoon/scene-05.webp`, "image/webp"],
  "/muse-cartoon/scene-06.webp": [`${RAW}/muse-cartoon/scene-06.webp`, "image/webp"],
  "/gabes-night-out/issue-01.pdf": [`${RAW}/gabes-night-out/issue-01.pdf`, "application/pdf"],
  "/gabes-night-out/issue-01.cbz": [`${RAW}/gabes-night-out/issue-01.cbz`, "application/vnd.comicbook+zip"],
  "/gabes-night-out/cover.jpg": [`${RAW}/gabes-night-out/cover.jpg`, "image/jpeg"],
  "/gabes-night-out/barcode.png": [`${RAW}/gabes-night-out/barcode.png`, "image/png"],
  "/the-water-shack-war/the-water-shack-war.pdf": [`${RAW}/the-water-shack-war/the-water-shack-war.pdf`, "application/pdf"],
  "/the-water-shack-war/the-water-shack-war-audiobook-aria.mp3": [`${RAW}/the-water-shack-war/the-water-shack-war-audiobook-aria.mp3`, "audio/mpeg"],
  "/the-water-shack-war/cover.webp": [`${RAW}/the-water-shack-war/cover.webp`, "image/webp"],
};

export default {
  async fetch(request) {
    const url = new URL(request.url);
    let route = ROUTES[url.pathname];
    // Separate page per property/department: /properties/<slug>/ and /teams/<slug>/
    const pageMatch = url.pathname.match(/^\/(properties|teams)\/([a-z0-9-]+)\/?$/);
    if (!route && pageMatch) {
      route = [`${RAW}/${pageMatch[1]}/${pageMatch[2]}/index.html`, "text/html; charset=utf-8"];
    }
    if (!route) {
      return new Response("creative.mem20.com — try /\n", {
        status: 404,
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
    }
    const [upstream, contentType] = route;
    const res = await fetch(upstream, { cf: { cacheTtl: 300, cacheEverything: true } });
    if (!res.ok) {
      return new Response(`upstream fetch failed: ${res.status} ${upstream}\n`, {
        status: 502,
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
    }
    return new Response(res.body, {
      status: 200,
      headers: {
        "content-type": contentType,
        "cache-control": "public, max-age=300",
        "x-mem20cp-source": upstream,
      },
    });
  },
};
