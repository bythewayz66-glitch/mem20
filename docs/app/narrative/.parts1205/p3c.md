## 12. Port authority: a census of thirty-two listeners, and a fail-closed audit

Two minutes after the governance chain, at 00:45Z, `0935358a` landed the port-authority evidence collector, and it is the clearest example in the window of the harvest practice working as designed.

The source is block 47 of the export — `0047_2026-08-07_Deploy_Context_Retrieval_bash.bash`, the real Python Port Authority evidence collector from the 7 August 2026 Deploy Context Retrieval conversation. What was kept verbatim is listed precisely: `run()`, `sha_bytes`/`sha_file`, the `sqlite3` online backup, the live listener census plus raw capture, the `consume()` classification (process attribution required, runtime-managed rules first, static map, else unclassified-listener), the fail-closed audit (`UNCLASSIFIED.json` plus exit 2, database **not** changed), the required-listener gate, timestamped evidence directories, and the `BEGIN IMMEDIATE` transactional record pattern.

What was adapted is listed just as precisely. The static map became `port_registry.py`, verified against the real census of 4 December: 32 entries, 10 required listeners, runtime-managed rules for containerd, tailscaled, cloudflared and kdeconnectd. The registry validation replaced the FreeStack 72-roadmap check. The JMCP pass-evidence check became a systemd health check over the required units. And the two recorders that were not in the export — `app.port_authority` and `app.final_closeout` — were re-implemented as mem20-native recorders over the collector's own SQLite evidence database.

