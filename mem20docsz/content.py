# Per-product documentation content for docs.mem20.com.
#
# Every claim here was checked against the mem20 v4.0.0 codebase on
# 30 Nov 2026 (mcp/tools, memory_engine, mem20*z subsystems, teamz).
# "how" is how the capability actually works, "use" is what the buyer
# does with it, "limits" is what it does not do, stated plainly.
# Tool names are real MCP tools on the live surface. Service SKUs say
# what is human work and what is code, and never present a service
# promise as a shipped feature.

CONTENT = {
    # ---------------- store: personal ----------------
    "personal-vault": {
        "how": [
            "A mem20 namespace is a named, access-controlled partition of the memory store. Your vault is created with <code>memory_namespace_create</code>, owned by you, with an access list that says who can read and who can write. Everything you store goes in under that namespace, and recall only ever searches inside it.",
            "Storing is <code>memory_store</code> and <code>memory_shared_store</code>: each fact is written to the grounded ledger with an epistemic status — what kind of claim it is, and where it came from — so a fact and a guess never look the same later. Recall is <code>memory_recall</code> and <code>memory_shared_recall</code>, which match your question by words and meaning, not just keywords.",
            "The store itself is a local ledger of JSON lines plus a vector index. Nothing leaves your machine unless you put it there: there is no cloud sync, no telemetry, and no account on our side that can read it.",
        ],
        "use": [
            "After checkout, the team creates your namespace and sends you its name and a plain-language setup guide.",
            "Store facts with <code>memory_store</code> (or <code>memory_shared_store</code> with your namespace) — a topic, the content, and an epistemic status of <code>observed</code> for things that happened or <code>agent_generated</code> for things a model produced.",
            "Ask it things with <code>memory_recall</code> or <code>memory_shared_recall</code>, passing your namespace and your question in plain words.",
            "Start with the starter pack in the guide: a first dozen facts about you, so recall has something to find on day one.",
        ],
        "limits": [
            "Privacy rests on the namespace access list and the actor name you use — mem20 itself has no human-user login layer, so whoever holds your namespace name and can reach your server can read it. Keep the server private.",
            "Recall matches by words and meaning; it is not a database query. A fact stored under different words than your question may rank below a closer match.",
        ],
        "tools": ["memory_namespace_create", "memory_namespace_list", "memory_store", "memory_recall", "memory_shared_store", "memory_shared_recall"],
    },
    "journal-memory": {
        "how": [
            "Your notes become grounded memory. Each note is stored as a fact with its source attached, then recall finds it two ways at once: word matching (BM25) and meaning matching (vector search), fused together by <code>memory_recall_hybrid</code>. That is why it finds the note, not just the keyword — a question phrased differently from the note still matches by meaning.",
            "Notes are stored with <code>memory_store</code> and read back with <code>memory_recall_hybrid</code> or <code>memory_recall_semantic</code>. The ingest step is the plain <code>memory_engine</code> text path: your text, chunked, stored with its source, and indexed.",
        ],
        "use": [
            "After checkout you get the notes ingest pack: the guide and the exact calls to store a note, plus the recall call to ask questions of it.",
            "Write a note as a fact — topic, content, and where it came from — and store it with <code>memory_store</code>.",
            "Ask in your own words with <code>memory_recall_hybrid</code>: “what did I decide about the move last spring?” returns the note, with its source, so you can check it.",
        ],
        "limits": [
            "There is no dedicated plain-text-file ingest tool: notes are supplied as content, not pointed at as files. PDF, image, audio and code have their own ingest tools; plain text goes through the store call.",
            "Recall is ranked retrieval, not exact search. If two notes say similar things, the more relevant one wins — read the source attached to the answer to be sure.",
        ],
        "tools": ["memory_store", "memory_recall_hybrid", "memory_recall_semantic"],
    },
    "reading-memory": {
        "how": [
            "Your PDFs are read by <code>memory_ingest_pdf</code>, which extracts the text with PyMuPDF, splits it into chunks, and stores each chunk as grounded memory tagged with its source file and chunk number. Every chunk carries <code>source=file_path</code> and tags like <code>pdf</code>, <code>ingested</code> and <code>chunk_N</code>.",
            "Recall runs over those chunks with <code>memory_recall_hybrid</code> (word + meaning matching), so a question about what an author argued finds the passage even when you phrase it differently — and the answer keeps its source, so you can open the PDF and check the passage yourself.",
        ],
        "use": [
            "After checkout you get the PDF ingest pack: the guide and the ingest call.",
            "Ingest a PDF with <code>memory_ingest_pdf</code>, passing the file path. It returns how many chunks were stored.",
            "Ask across everything you have read with <code>memory_recall_hybrid</code>. Each result carries its source file, so follow it back to the page.",
        ],
        "limits": [
            "Only text that can be extracted from the PDF is stored. A scanned page with no text layer contributes nothing until it is OCR'd — use the photo ingest for that, and note it only reads visible text.",
            "Chunks are passages, not the whole document: recall returns the relevant passages, and you open the source for the full context.",
        ],
        "tools": ["memory_ingest_pdf", "memory_recall_hybrid"],
    },
    "photo-memory": {
        "how": [
            "Your photos are read by <code>memory_ingest_image</code>, which extracts the text visible in the image with OCR (pytesseract) and stores that text as memory, with the image file as its source. A whiteboard full of notes, a photographed document, a screenshot of a list — the words in them become searchable.",
            "Recall is the same word-and-meaning search as the rest of mem20: ask for the words you remember from the photo and the photo's text is what gets found.",
        ],
        "use": [
            "After checkout you get the image ingest pack: the guide and the ingest call.",
            "Ingest a photo with <code>memory_ingest_image</code>, passing the file path. The text found in it is stored with the photo as its source.",
            "Search the text with <code>memory_recall_hybrid</code> — “the whiteboard from the planning meeting” finds the photo whose whiteboard held those words.",
        ],
        "limits": [
            "This reads text in photos. It does not recognise objects, people, places or scenes: it cannot find “the dog” or “the beach house” unless those words appear as text in the photo.",
            "There is no captioning and no caption store — nothing is written about what a photo shows, only what it says.",
            "Your originals are never modified: ingest only reads them and adds the extracted text to memory.",
        ],
        "tools": ["memory_ingest_image", "memory_recall_hybrid"],
    },
    "voice-memory": {
        "how": [
            "Your voice notes are transcribed by <code>memory_ingest_audio</code>, which runs openai-whisper over the audio and stores the transcript as searchable memory, with the audio file as its source. The idea you had in the car becomes a fact you can ask about later, in your own words.",
            "Recall is the standard hybrid search: the transcript is ordinary memory once stored, so “what was that reminder about the dentist?” finds it by meaning as well as by words.",
        ],
        "use": [
            "After checkout you get the audio ingest pack: the guide and the ingest call.",
            "Ingest a voice note with <code>memory_ingest_audio</code>, passing the file path. The transcript is stored the same day.",
            "Search it with <code>memory_recall_hybrid</code> like any other memory.",
        ],
        "limits": [
            "Transcription needs openai-whisper installed on the machine running mem20. If it is not installed, the ingest call says so plainly instead of failing silently.",
            "Transcription quality follows the recording: background noise and mumbling cost accuracy, and the transcript is stored as transcribed — check the source audio for anything load-bearing.",
        ],
        "tools": ["memory_ingest_audio", "memory_recall_hybrid"],
    },
    "life-timeline": {
        "how": [
            "mem20's ledger is append-only: nothing is ever overwritten, so every version of a fact survives. <code>memorytimemachinez_as_of</code> reads the grounded ledger as it stood at an ISO timestamp you give it — what you knew then, what had changed by then, and when.",
            "Underneath is <code>memory_engine/temporal.py:as_of()</code>, which replays the ledger up to your date. Because the ledger rotates into timestamped archives past 20,000 lines and recall reads the live ledger plus the archives, the past stays reachable as the store grows.",
        ],
        "use": [
            "After checkout you get the timeline guide: the as-of call and how to read what it returns.",
            "Ask what you knew on a date with <code>memorytimemachinez_as_of</code>, passing the timestamp. It returns the facts as they stood then.",
            "Compare two dates to see what changed and when: run it for each date and diff the facts.",
        ],
        "limits": [
            "As-of recall shows the ledger's state at that time. Facts stored later do not appear, and facts later corrected still show their old version — that is the point, but do not mistake a past snapshot for the current truth.",
            "The timeline is only as complete as what was stored. A memory never written down cannot be rewound to.",
        ],
        "tools": ["memorytimemachinez_as_of", "memorytimemachinez_status", "memorytimemachinez_doctor"],
    },
    # ---------------- store: developers ----------------
    "mcp-starter": {
        "how": [
            "mem20 speaks MCP: the Model Context Protocol. The MCP server (<code>mcp/mcp_server.py</code>) exposes the whole tool catalog — 546 tools across 138 domains — over stdio JSON-RPC 2.0, with an HTTP health endpoint. Any agent or editor that speaks MCP can call it.",
            "The server runs as a systemd unit with <code>MEM20_STORE_PATH</code> pointing at the memory store, so it starts on boot and restarts on failure. The kit is the server config for your tools, a guided setup, and working example calls across the catalog.",
        ],
        "use": [
            "After checkout you get the config, the guided setup and the examples.",
            "Point your agent or editor at the MCP server: stdio, running <code>mcp/mcp_server.py</code> with <code>MEM20_STORE_PATH</code> set to your store.",
            "Start with the example calls: <code>memory_engine_health</code> to confirm the server answers, then <code>memory_store</code> and <code>memory_recall</code> for your first round-trip.",
            "The full catalog is in the complete tools reference on mem20.com.",
        ],
        "limits": [
            "The server is local-first: it runs on your machine and your tools connect to it there. Exposing it to the internet is your own setup, not part of the kit.",
            "Tool availability follows the server version you run: the 546-tool count is the v4.0.0 surface, and older or newer checkouts differ.",
        ],
        "tools": ["memory_engine_health"],
    },
    "code-memory": {
        "how": [
            "Your codebase is read by <code>memory_ingest_code</code>, which parses Python source with the standard library <code>ast</code> module and stores a summary of each file: the classes and functions it defines, as grounded memory with the file as its source. Recall then answers “where is this handled” and “what calls this” from those summaries.",
            "Recall is the hybrid word-and-meaning search, so a question in your own words finds the file whose summary matches — and the answer names the file, so you can go and look.",
        ],
        "use": [
            "After checkout you get the code ingest pack: the guide and the ingest call.",
            "Ingest a file or a repo path with <code>memory_ingest_code</code>. Each file's classes and functions are stored as memory.",
            "Ask your repo questions with <code>memory_recall_hybrid</code>: “where is checkout handled?” returns the files whose summaries match.",
        ],
        "limits": [
            "Python only. The tree-sitter path for other languages is not configured, and non-Python files are not parsed.",
            "Stored summaries list class and function names only — they do not record line numbers, so an answer tells you the file, not the line. Open the file for the exact location.",
        ],
        "tools": ["memory_ingest_code", "memory_recall_hybrid"],
    },
    "agent-template-pack": {
        "how": [
            "Teamz agents are definitions, not magic: a system prompt, a model, a set of skills, and a set of permissions. The template library holds real agent definitions used by the live Teamz fleet — 106 in the agents list, 36 in the runner's seed — each carrying its prompt, skills and permissions. This pack is 25 of them, picked for small projects: a researcher, a writer, a triage agent, a reviewer, and twenty-one more.",
            "Skills come from the skill catalog (<code>mem20agentz</code> skill index) and permissions from the permission sets (READ, STANDARD, MAKER, BUILDER, ALL). An agent only ever gets the tools its set allows.",
        ],
        "use": [
            "After checkout you get the 25 definitions as files: prompt, skills and permissions for each.",
            "Drop a definition into your own fleet's agent list. Give it a model and a memory method, and it is ready to dispatch.",
            "Tune the prompt to your project — the prompts are starting points, written for small jobs, and the tuning notes in the pack say what each block is for.",
        ],
        "limits": [
            "The 25 are a selection assembled for this pack, not a single shipped file that has existed in the repo: the definitions themselves are real, the curation is the team's.",
            "A template is a definition, not a running agent: it needs a runner (Teamz or your own) to do anything.",
        ],
        "tools": [],
    },
    "prompt-pack": {
        "how": [
            "Teamz agents work because their prompts tell them three things most agent prompts leave out: what to do when blocked, how to use memory, and that they have a shell. Those blocks are real text in the live agent endpoint — “When you are blocked”, the Memory block and the Shell block — pinned by tests so they cannot silently drift.",
            "The pack is those blocks plus the Orchestrator prompt itself: the prompt that triages work, assigns it by @mention in the Build Room, and checks it through the Reviewer. Plain-language tuning notes say what each block does, so you can make them yours instead of copying blindly.",
        ],
        "use": [
            "After checkout you get the blocks as text, with the tuning notes.",
            "Paste a block into your own agent's system prompt where it belongs: the blocked block where the agent can get stuck, the memory block where it should remember, the shell block where it may act.",
            "Run a small job and watch where the agent stops: the tuning notes say which block to tighten for each failure mode.",
        ],
        "limits": [
            "Prompts are not guardrails: a block tells the model what to do, it does not force it. A model can still ignore a block, and the pack cannot fix a model that does.",
            "The blocks are tuned for small jobs on the Teamz fleet (DeepSeek V4 Flash). Larger or different models may need the wording adjusted.",
        ],
        "tools": [],
    },
    "skill-transfer": {
        "how": [
            "A skill in mem20 is more than a file: it is the skill, its memory, and its health. <code>skillmemorytransferz_export</code> pulls a skill out of the procedural store or the ledger; <code>skillmemorytransferz_import</code> puts it into another agent's shared procedural store and grounded ledger; <code>skillmemorytransferz_transfer</code> does the whole move in one call, and <code>skillmemorytransferz_list</code> and <code>skillmemorytransferz_health</code> show what moved and whether it is healthy.",
            "The skill, its memory and its health check travel together, and the move is verified: the skill works on the other side, or the call says why it does not.",
        ],
        "use": [
            "After checkout you get the transfer guide: the export, import and verify calls.",
            "Export the skill from the source agent with <code>skillmemorytransferz_export</code>.",
            "Import it into the target agent with <code>skillmemorytransferz_import</code>, then check it with <code>skillmemorytransferz_health</code> before you rely on it.",
        ],
        "limits": [
            "Importing a skill over one with the same name silently overwrites it, with no versioning. Export the target's skill first if you might want it back.",
            "The health check reports counts and status; it is not a full functional test of the skill. Try the skill on a small job after the move.",
        ],
        "tools": ["skillmemorytransferz_export", "skillmemorytransferz_import", "skillmemorytransferz_transfer", "skillmemorytransferz_list", "skillmemorytransferz_health"],
    },
    "personal-search": {
        "how": [
            "<code>personalcognitivesearchz_search</code> searches across everything mem20 knows about your project in one call: people, places, plans, decisions. It runs word matching (BM25) and meaning matching (vector search) side by side and fuses the rankings, so a query in your own words finds facts phrased differently — and every result is tagged with its source, so you can check what it found.",
            "It searches every namespace you own in one call, rather than making you search each one separately.",
        ],
        "use": [
            "After checkout you get the search guide: the one call and how to read its results.",
            "Search with <code>personalcognitivesearchz_search</code>, passing your question in plain words. Results come back ranked, each with its source.",
            "Follow the source on anything load-bearing: the result tells you where it came from, and the source is the check.",
        ],
        "limits": [
            "One search covers the namespaces you own and can read. Namespaces you have no access to are not searched, and the search does not tell you they exist.",
            "Ranked retrieval, not an exact query: a fact stored under very different words may rank below a closer match.",
        ],
        "tools": ["personalcognitivesearchz_search"],
    },
    "what-if-sim": {
        "how": [
            "The counterfactual simulator branches a memory you supply, replays a decision with different choices, and compares the outcomes side by side. <code>counterfactualmemorysimulatorz_branch</code> makes the branch, <code>counterfactualmemorysimulatorz_replay</code> and <code>counterfactualmemorysimulatorz_counterfactual</code> run the alternative, <code>counterfactualmemorysimulatorz_compare</code> puts the outcomes next to each other, and <code>counterfactualmemorysimulatorz_outcome_probability</code> scores them.",
            "Branches never touch your real memory: the simulator is a pure function over the memory object you hand it.",
        ],
        "use": [
            "After checkout you get the simulator guide: the branch, replay and compare calls, worked through on an example decision.",
            "Branch a memory object with <code>counterfactualmemorysimulatorz_branch</code>, change the choice, replay with <code>counterfactualmemorysimulatorz_replay</code>, and compare with <code>counterfactualmemorysimulatorz_compare</code>.",
        ],
        "limits": [
            "It branches a memory object you supply — not your live ledger. You choose what goes into the branch, and the simulation only knows what you gave it.",
            "Outcome probability is arithmetic on rates you supply (base rate plus effect, clamped), not a model: it scores the numbers you hand it, it does not predict the world.",
        ],
        "tools": ["counterfactualmemorysimulatorz_branch", "counterfactualmemorysimulatorz_replay", "counterfactualmemorysimulatorz_counterfactual", "counterfactualmemorysimulatorz_compare", "counterfactualmemorysimulatorz_outcome_probability"],
    },
}

CONTENT.update({
    # ---------------- store: teams ----------------
    "team-namespace": {
        "how": [
            "One shared memory for your team: a namespace created with <code>memory_namespace_create</code>, with an access list that maps each person to a rank — read (1), write (2), admin (3). Enforcement is real code, not a promise: <code>memory_shared_store</code> requires write rank and <code>memory_shared_recall</code> requires read rank, checked on every call.",
            "Everyone on the team stores and recalls through the same namespace, so “who knows this?” has one answer: the namespace does. The starter pack gets the team going in the first week with a first set of shared facts and the calls to use them.",
        ],
        "use": [
            "After checkout, the team creates your namespace with its access list (up to five people) and sends you the starter pack.",
            "Store shared facts with <code>memory_shared_store</code> (namespace, content, epistemic status, actor).",
            "Recall them with <code>memory_shared_recall</code> (namespace, query, actor). Anyone with read rank sees the same memory.",
            "An admin changes the access list when someone joins or leaves — remove a reader and they stop reading.",
        ],
        "limits": [
            "Access ranks are per namespace, not per fact: anyone with read rank on the namespace can read everything in it. Keep genuinely private facts in a private namespace, not the shared one.",
            "Five people is the size this product is set up for. Larger teams need the Team tier on the main shop.",
        ],
        "tools": ["memory_namespace_create", "memory_shared_store", "memory_shared_recall"],
    },
    "standup-memory": {
        "how": [
            "Meeting notes become searchable shared memory. Notes are stored with <code>memory_store</code> or <code>memory_shared_store</code> — topic, content, epistemic status, actor — and recalled later with <code>memory_recall</code> or <code>memory_shared_recall</code>. Weeks later, “what was decided, when, and by whom?” is a recall call, and the note stays attached to the answer, with its source.",
            "It works from plain notes: no new tool to learn, no meeting software to install. The memory is the record.",
        ],
        "use": [
            "After checkout you get the notes guide: how to write a note so recall finds it later.",
            "After a meeting, store the note with <code>memory_shared_store</code> in the team namespace: what was said, who said it, when.",
            "Ask later with <code>memory_shared_recall</code>: “what did we decide about the launch date?” returns the note, with its source attached.",
        ],
        "limits": [
            "Notes are stored as written. mem20 does not extract decisions or track owners from your notes — there is no decision-extraction or owner-tracking capability. If the note does not say who owns a decision, recall cannot tell you.",
            "Recall is ranked search, not a database: a vague note ranks below a specific one. Write the decision in the note, plainly, and it will be found.",
        ],
        "tools": ["memory_store", "memory_shared_store", "memory_recall", "memory_shared_recall"],
    },
    "team-onboarding": {
        "how": [
            "A verified onboarding pack for each new hire, built from your live setup — not a stale doc. <code>mem20AIonbordz</code> probes the system as it actually runs (what is installed, what is live, what the tools are), generates a pack from those live facts, verifies the pack against the host, and pins it so it cannot silently drift.",
            "The commands are <code>mem20aionbordz new \"Name\"</code> to generate a pack, <code>verify &lt;pack&gt;</code> to check it, <code>pin &lt;pack&gt;</code> to freeze it, and <code>list</code> to see what exists. One pack per hire, each built from the truth on the day it was made.",
        ],
        "use": [
            "After checkout, the team sets onbordz up against your live system and generates the first pack with you.",
            "For each new hire, run <code>mem20aionbordz new \"Name\"</code>. Verify it with <code>verify</code>, pin it with <code>pin</code>, and hand it over.",
            "If the system changes, generate a fresh pack — the old pinned pack stays as the record of what the hire was told.",
        ],
        "limits": [
            "A pack is a snapshot of the live system on the day it was generated. It is verified then, not forever — regenerate when the system changes.",
            "Onbordz probes the host it runs on. If your estate spans several machines, a pack covers the one it probed.",
        ],
        "tools": [],
    },
    "team-graph": {
        "how": [
            "Your team's facts as a graph you can walk: people, projects, decisions, connected. <code>memory_recall_graph</code> returns facts linked by topic and tags, and <code>memory_graph_traverse</code> follows those links — from a person to their work, a decision to its reasons, an idea to what it connects to.",
            "The graph is the memory itself, not a separate database: facts are stored with topics and tags, and the links are the shared topics between them. It grows as the team works, because every fact stored adds its links.",
        ],
        "use": [
            "After checkout you get the graph guide: how topics and tags become links.",
            "Store facts with topics and tags (e.g. a person, a project) using <code>memory_shared_store</code>.",
            "Walk the graph with <code>memory_recall_graph</code> from a starting fact, then <code>memory_graph_traverse</code> to follow a link to what it connects to.",
        ],
        "limits": [
            "The graph is only as connected as your tagging: a fact stored with no topic and no tags is an island. Tag consistently and the graph works; tag sloppily and it thins out.",
            "Graph traversal runs through the memory tools, not a dedicated graph engine — very large graphs traverse in steps, not in one leap.",
        ],
        "tools": ["memory_recall_graph", "memory_graph_traverse"],
    },
    "team-audit": {
        "how": [
            "A real review of your team's memory: what is stored, what is stale, what is missing. The audit primitives are real tools — <code>memory_self_audit</code> for a census of the store, <code>memory_detect_gaps</code> for coverage scores and low-confidence subtopics, and <code>memory_index_health</code> for stale pointers and index health.",
            "The team runs those tools over your namespace and assembles the written report: the full census, the stale and missing entries listed plainly, and a prioritised fix list. You get the truth, not a score.",
        ],
        "use": [
            "After checkout, the team schedules the audit and tells you what access it needs (read rank on the namespace is enough).",
            "The team runs the audit tools, assembles the report, and walks you through it: what is stale, what is missing, what to fix first.",
            "Fixes are yours to make, or the team's if you ask — the report says which is which.",
        ],
        "limits": [
            "There is no single census-report generator: the written report and the prioritised fix list are assembled by a human from the audit tools' output. The tools give the facts; the judgement is the team's.",
            "An audit is a snapshot. Memory goes stale again as soon as the team keeps working — treat the fix list as a starting point, not a finish line.",
        ],
        "tools": ["memory_self_audit", "memory_detect_gaps", "memory_index_health"],
    },
    "team-agent": {
        "how": [
            "One Teamz agent working for your team, month to month, on your jobs. Teamz is the live agent fleet on the mem20 server: 107 agents, each with a system prompt, skills, permissions and a memory method, dispatched by an Orchestrator that assigns work by @mention in the Build Room and checked by a Reviewer before anything ships.",
            "Your agent gets skills and permissions set for you, memory of its own in a namespace, and an orchestrator to check its work. It runs on the Teamz runner, which ticks every 30 seconds and dispatches jobs from the live state.",
        ],
        "use": [
            "After checkout, the team sets your agent up: its prompt, its skills and permissions, its namespace, and its first jobs.",
            "Give it jobs through the orchestrator or directly: what to do, where the work lives, what done looks like.",
            "Watch it in the Build Room on teamz.mem20.com, where its work and the orchestrator's checks are visible.",
        ],
        "limits": [
            "This is a hosted service on the Teamz runner, not code you install: your agent runs on our server, on our schedule, and stops when the subscription stops.",
            "One agent, one set of jobs: it does the work you give it, in the order the orchestrator assigns. It is not a whole fleet — that is the Agent Fleet Build on the main shop.",
        ],
        "tools": [],
    },
    # ---------------- store: creative ----------------
    "kiln-starter": {
        "how": [
            "Kiln is mem20's own 3D modeler — native mem20, not a plugin. The engine is a C++ kernel with a Python pipeline around it (<code>mem20kilnz</code>): ingest a model, refine it, replay the build, and check it against a budget. The MCP tools <code>kilnz_status</code>, <code>kilnz_ground</code>, <code>kilnz_gate</code> and <code>kilnz_budget</code> are verification gates over the engine: status, grounding, the build gate, and the budget.",
            "Build outcomes are written to the grounded ledger, so a model carries its provenance: what was built, from what, and whether it passed the gate.",
        ],
        "use": [
            "After checkout you get Kiln set up with starter models and a first-project walkthrough.",
            "Run the walkthrough: ingest a starter model, refine it, and pass the build gate. You end with a model you made.",
            "Check a build with <code>kilnz_gate</code> before you ship it, and <code>kilnz_budget</code> when the model has to fit a size or cost.",
        ],
        "limits": [
            "Kiln is a modeler, not a renderer or a game engine: it builds and checks models, and hands them to whatever renders them.",
            "The starter models are starting points. A production model still needs your own modelling work — the walkthrough teaches the pipeline, it does not replace it.",
        ],
        "tools": ["kilnz_status", "kilnz_ground", "kilnz_gate", "kilnz_budget"],
    },
    "zcorps-comics": {
        "how": [
            "The Z Corps comics as digital files: the story so far, in one bundle. The published issues live in the mem20 repo under <code>comics/the-z-corps/</code> — issues 01 through 18, plus variant covers — and the first nine are readable on mem20.com under the Comicbook Artist series.",
            "The series is the same one the cartoon is being made from: Episode 1, “Chat Does Not Count”, is a 22-minute cartoon built from this story, and the series bible in the repo is the canon the comics and the cartoon both follow.",
        ],
        "use": [
            "After checkout you get the bundle: the published issues as high-resolution digital files, readable on any device.",
            "Read them in order from issue 01 — the story is serial, and later issues assume the earlier ones.",
            "The Comicbook Artist series on mem20.com carries the same story in web form if you would rather read there.",
        ],
        "limits": [
            "The bundle is the published issues so far — the story is ongoing, and future issues are not included.",
            "Digital files, not print: high-resolution pages for screens, not a printed book.",
        ],
        "tools": [],
    },
    "cartoon-starter": {
        "how": [
            "Everything to produce your first Z Corps-style episode: the pipeline, the templates and a guided first cut. The pipeline is the one that made Episode 1 — 22 scenes, 132 clips, 22 minutes — and it lives in the repo as the scene and shot workflow: per-shot clip files and generation records, the series bible, and the episode assembly.",
            "The templates are the scene and clip templates from that workflow: a scene is a set of shots, a shot is a clip with its generation record, and the episode is the assembly. The guided first cut walks you through one scene end to end, and you end with a cut you can watch.",
        ],
        "use": [
            "After checkout you get the pipeline, the templates, and the guided first cut.",
            "Work through the guided cut: pick a scene, build its shots from the templates, assemble them, and watch the result.",
            "The series bible is your canon reference: characters, pipes, and the rule that every episode ends “I love you” and fades to black.",
        ],
        "limits": [
            "There is no single packaged “pipeline” script: the pipeline is the demonstrated scene-and-shot workflow from Episode 1, and the guided first cut is a service built on those artifacts.",
            "A first cut is a first cut: Episode 1 took a full production run, and your episode will take real work beyond the guided cut.",
        ],
        "tools": [],
    },
    # ---------------- store: packages ----------------
    "pack-solo": {
        "how": [
            "Three products together, for less than buying them apart: Personal Memory Vault ($14.99), Journal Memory ($19.99) and Reading Memory ($24.99) — $59.97 of memory for $49, saving $10.97. One person, three kinds of memory: your own namespace, your notes, and everything you have read.",
            "Each member works exactly as its own documentation says — the bundle is a price, not a different product. Read the member pages for how each one works.",
        ],
        "use": [
            "After checkout, the team sets up all three: your namespace, the notes ingest pack, and the PDF ingest pack.",
            "Start with the vault: store a first dozen facts, then add notes, then your reading. Recall works across all three from the first day.",
        ],
        "limits": [
            "The bundle saves money; it does not merge the three into one store. Your notes and your reading live in the same namespace, but they are different kinds of memory with different ingest paths.",
        ],
        "tools": [],
        "members": ["personal-vault", "journal-memory", "reading-memory"],
    },
    "pack-developer": {
        "how": [
            "Four products together: MCP Starter Kit ($49), Code Memory ($59), Agent Template Pack ($34.99) and Prompt Pack ($19.99) — $162.98 of tools for $129, saving $33.98. Everything a developer needs to give their code and their agents memory.",
            "Each member works exactly as its own documentation says. One thing to know before you buy: Code Memory is Python-only, and its stored summaries list class and function names without line numbers — the bundle page does not repeat the “file and line” claim because it is not true.",
        ],
        "use": [
            "After checkout, the team sets up all four: the MCP server config, the code ingest pack, the 25 agent definitions, and the prompt blocks.",
            "Connect your editor over MCP first, then ingest your repo, then drop in an agent template and tune its prompt blocks.",
        ],
        "limits": [
            "Code Memory is Python-only: the tree-sitter path for other languages is not configured, and non-Python files are not parsed.",
            "The bundle is a price, not a different product: each member keeps its own limits.",
        ],
        "tools": [],
        "members": ["mcp-starter", "code-memory", "agent-template-pack", "prompt-pack"],
    },
    "pack-team": {
        "how": [
            "Three products together: Team Memory Namespace ($79), Team Onboarding Pack ($89) and Team Knowledge Graph ($99) — $267 of team memory for $199, saving $68. A small team, fully remembered: shared memory, verified onboarding, and the graph that connects it.",
            "Each member works exactly as its own documentation says — the bundle is a price, not a different product.",
        ],
        "use": [
            "After checkout, the team sets up all three: the shared namespace with its access list, onbordz against your live system, and the graph guide.",
            "Start with the namespace and its starter pack, then generate the first onboarding pack, then tag facts so the graph has links to walk.",
        ],
        "limits": [
            "Five people is the size this bundle is set up for. Larger teams need the Team tier on the main shop.",
            "The graph is only as connected as your tagging — tag consistently from the start.",
        ],
        "tools": [],
        "members": ["team-namespace", "team-onboarding", "team-graph"],
    },
    "pack-creator": {
        "how": [
            "Three products together: Kiln 3D Starter ($49), Z Corps Comic Bundle ($14.99) and Photo Memory ($29.99) — $93.98 of creative memory for $74.99, saving $18.99. Make things, remember things, and keep the pictures that started it.",
            "Each member works exactly as its own documentation says. One thing to know before you buy: Photo Memory reads the text visible in your photos (OCR) — it does not recognise objects, people or scenes, and it does not caption photos. The bundle page does not repeat the content-search claim because it is not true.",
        ],
        "use": [
            "After checkout, the team sets up Kiln with its starter models, sends the comic bundle, and gives you the image ingest pack.",
            "Make your first model, read the comics for the canon, and store your reference photos by the text in them.",
        ],
        "limits": [
            "Photo Memory is OCR text extraction, not visual search: it finds the words in a photo, not what the photo shows.",
            "The bundle is a price, not a different product: each member keeps its own limits.",
        ],
        "tools": [],
        "members": ["kiln-starter", "zcorps-comics", "photo-memory"],
    },
    # ---------------- store: hosted ----------------
    "hosted-personal": {
        "how": [
            "We run your mem20 for you: a private hosted instance, patched and backed up, set up by our team after checkout. Your memory, on our server, looked after — cancel any time.",
            "A hosted instance is a real deployment pattern: the MCP server runs as a systemd unit with its own store path, one unit per customer, so your memory is yours alone and no other customer can read it. Provisioning is manual — the team sets the instance up after checkout, it is not an automated self-serve platform.",
        ],
        "use": [
            "After checkout, the team contacts you, sets up your private instance, and sends you how to reach it.",
            "Use it like any mem20: store facts, recall them, connect over MCP. The team patches it and backs it up.",
            "Cancel any time: the subscription stops, and the team tells you plainly what happens to the instance and its store.",
        ],
        "limits": [
            "This is a manually-provisioned private instance, not a multi-tenant platform: there is no self-serve dashboard, no instant provisioning, and no shared hosting code in the product.",
            "Your memory lives on our server while you subscribe. Ask the team before you buy if you need the data to live only on your own machines — that is the Personal Memory Vault instead.",
        ],
        "tools": ["memory_engine_health"],
    },
})

CONTENT.update({
    # ---------------- shop: foundations ----------------
    "foundation-single": {
        "how": [
            "One mem20 service brought up, wired and documented — installed on your server, connected to the rest of your estate, and handed over with a runbook you can actually follow. You get a working service, not a slide deck about one.",
            "The install follows the same pattern as the services already running on the mem20 server: the subsystem as a systemd unit with restart-on-failure, wired into the live estate, and checked with a first probe before handover. Probes are the control plane's own kind — an HTTP probe against the service's health endpoint, falling back to a CLI probe — the same checks the control plane runs every day.",
            "The runbook is written for your estate, not copied from a template: what was installed, where it runs, how to check it, and what to do when it stops.",
        ],
        "use": [
            "After checkout, the team contacts you and agrees which subsystem to install and where it runs.",
            "The team installs it as a systemd unit, wires it into your estate, and runs the first probe live with you.",
            "You get the runbook and a handover call with the person who built it.",
        ],
        "limits": [
            "One subsystem, one install. A second subsystem is a second Foundation, or a Fleet Starter.",
            "The runbook is a human-authored document for your estate — there is no auto-generated runbook template in the product.",
        ],
        "tools": [],
    },
    "fleet-starter": {
        "how": [
            "A small working fleet with the control plane in front of it: up to five subsystems, one screen to watch them, and the wiring checked end to end. The control plane is mem20controlz — per-subsystem panels, REST-first probes with a CLI fallback, and auth that keeps the wrong people out.",
            "The wiring is checked with the fleet's own audit tooling: every fleet CLI audited against the command contract, and the wiring between subsystems verified, so the handover includes a CLI contract coverage report — not a claim that it works, but the report that proves it.",
        ],
        "use": [
            "After checkout, the team agrees the five subsystems with you and installs them as systemd units on your server.",
            "The control plane goes in front of them, and the wiring is checked end to end — every CLI against its contract.",
            "Handover is live: every service verified working before the team hands it over, with the coverage report in hand.",
        ],
        "limits": [
            "Up to five subsystems. More than five is a larger fleet build, priced on the size.",
            "One month of fixes after delivery is a service promise, not a shipped feature: the team fixes what breaks in that month, and says so in the handover.",
        ],
        "tools": [],
    },
    "hosting-monthly": {
        "how": [
            "We run it, patch it and keep it honest, month to month. Monitoring is the control plane's health endpoint and per-subsystem probes, plus the fleet's service-status check (systemd unit, PID, start time) — the same checks the mem20 server runs on itself. When something stops being honest, the status says so plainly instead of going quiet.",
            "Patching is dependency and security updates applied by the team, and the monthly status report is written in plain language: what is running, what changed, what broke and why.",
        ],
        "use": [
            "After checkout, the team takes over the running of your mem20: monitoring on, updates scheduled, report date agreed.",
            "Each month you get the status report in plain language. Cancel any time — the subscription stops and the team hands the running back to you with the current state written down.",
        ],
        "limits": [
            "Monitoring tells you when something is wrong; it does not fix it by itself. Fixes are the team's work under the subscription, not an automated healer.",
            "Patching and the monthly report are human work, not a shipped feature: the team does them, on the schedule agreed at handover.",
        ],
        "tools": [],
    },
    # ---------------- shop: operations ----------------
    "ops-audit": {
        "how": [
            "A real review of what is running and what it is costing you — every service, every port, every restart, and what each one is actually doing for you. The audit runs the fleet's own tooling: service-status (what is running, its systemd unit and start time), stale-code (processes running older code than their source), CLI coverage (every fleet CLI against its contract), wiring verification, and the toolchest estate inventory.",
            "The output is a written report, not a dashboard link: a service and port census, a persistence and restart review, and a prioritised fix list — what to fix first, and why.",
        ],
        "use": [
            "After checkout, the team schedules the audit and tells you what access it needs to your server.",
            "The team runs the audit tooling, assembles the report, and walks you through the fix list in priority order.",
        ],
        "limits": [
            "Usage per service is reviewed from the services themselves; there is no cost metering in mem20, so “cost per service” means the team's assessment of what each service costs you to run, not a metered bill.",
            "An audit is a snapshot: it is true on the day it was run, and the estate changes the day after.",
        ],
        "tools": [],
    },
    "control-plane-setup": {
        "how": [
            "One screen to see every subsystem and its real status. The control plane is mem20controlz: per-subsystem panels, REST-first probes with a CLI fallback when a service has no HTTP surface, and auth that is fail-closed — Cloudflare Access in front, plus an admin-password HMAC cookie, and a 503 with no secret rather than an open door.",
            "Probes tell the truth or say they cannot: a probe that fails reports the failure, and the panel shows the subsystem's real status instead of a green light it has not earned. The operator runbook is included, written for your estate.",
        ],
        "use": [
            "After checkout, the team installs the control plane on your server, registers your subsystems in it, and wires each probe.",
            "Your team operates it from the one screen: status per subsystem, and the runbook for what to do when one goes red.",
        ],
        "limits": [
            "The control plane does not send alerts: there is no alerting or notification mechanism in it. Status is checked by opening the control plane — if you need to be told when a service stops being honest, say so at handover and the team will agree how that is covered.",
            "The operator runbook is a human-authored document for your estate, not a generated artifact.",
        ],
        "tools": [],
    },
    "oncall-monthly": {
        "how": [
            "Someone answers when a service stops being honest. Incidents get a human, a note on the ledger, and a monthly review of what broke and why. The ledger is mem20's append-only record: incident notes are stored as grounded facts with their source, so the monthly review works from the record, not from memory.",
            "Escalation goes to the people who built it — the team that runs the estate, not a queue.",
        ],
        "use": [
            "After checkout, the team agrees how you reach them when something breaks, and what counts as an incident.",
            "When a service stops being honest, you call; a human answers, the incident goes on the ledger, and the monthly review covers what broke and why.",
        ],
        "limits": [
            "There is no incident system in the product: no ticketing, no automated paging, no SLA mechanism. The response target and escalation are service promises the team makes to you, not features you can check in code.",
            "On-call covers the mem20 estate the team runs for you. It does not cover systems outside that estate.",
        ],
        "tools": [],
    },
    # ---------------- shop: intelligence ----------------
    "memory-tiering": {
        "how": [
            "Your memory, tiered the way it should be: hot facts fast, cold facts kept, and nothing silently dropped when a store gets big. The mechanism is the ledger rotation in the memory engine: the live ledger holds 20,000 lines, then rotates into a timestamped archive, and recall reads the live ledger plus the archives — so a store that keeps growing stays recallable, and no fact is silently dropped when the line is crossed.",
            "Fast recall comes from the vector index (HNSW) over the store, and recall is verified against your live store with the benchmark scale corpora and the engine's own verify step — the same measurement the public benchmark reports use.",
        ],
        "use": [
            "After checkout, the team reviews your store's size and growth, applies the tiering to your estate, and verifies recall against your live store.",
            "You keep storing facts the same way. The rotation happens underneath, and recall keeps working past the point where an unrotated store would have gone quiet.",
        ],
        "limits": [
            "Tiering today is ledger rotation plus the vector index — the hot/warm/cold tiers (RAM, SSD, object store) exist as a specification, not as shipped code. Only the fast layer is implemented; the colder layers are not built yet.",
            "The rotation threshold is 20,000 ledger lines. There is no documented “2,000-fact recall bug” behind this product — the rotation exists because a store that never rotates eventually stops recalling, and the threshold is where the engine draws the line.",
        ],
        "tools": ["memory_engine_health"],
    },
    "agent-fleet-build": {
        "how": [
            "A full agent fleet, built for your organisation: agents with real skills and permissions, a team memory they all share, and an orchestrator that assigns work by @mention. This is Teamz as a product, not a demo — the same fleet that runs on the mem20 server today, 107 agents, each with a system prompt, skills, permissions and a memory method.",
            "Skills come from the skill catalog and permissions from the permission sets (READ, STANDARD, MAKER, BUILDER, ALL), so an agent only ever gets the tools its set allows. Shared memory is the team namespace every agent writes to and reads from. The Orchestrator triages work, assigns it by @mention in the Build Room, and the Reviewer checks it before anything ships.",
        ],
        "use": [
            "After checkout, the team designs the fleet with you: which agents, which skills and permissions, which memory each one gets.",
            "The fleet is built on your estate, the orchestrator and reviewer are wired in, and handover is with the team that runs it — live, in the Build Room, on your first real jobs.",
        ],
        "limits": [
            "Up to 107 agents, or your own count: the fleet is sized to your organisation, and the price covers the build as agreed at checkout.",
            "A fleet needs a runner to dispatch it and an orchestrator to drive it. The build includes both, on your estate — it is not a set of agent files left on a disk.",
        ],
        "tools": [],
    },
    "intelligence-monthly": {
        "how": [
            "Memory, cognition and agents, as a running service: your estate's intelligence kept current, measured against the public benchmarks, and improved every month. Measurement is the benchmark harness itself — LoCoMo, LongMemEval and BEAM, run the same way every time and published with the reader and the sample stated next to the score.",
            "Memory health checks run the engine's own verify step and the fleet's memchecks; agent performance is reviewed from the runner's usage state — what each agent did, how many calls it took, and what it cost in tokens.",
        ],
        "use": [
            "After checkout, the team sets the monthly cadence: the benchmark report, the memory health check, and the agent performance review, every month.",
            "Each month you get the report and the improvements shipped — not suggested. What changed, what it measured, and what is next.",
        ],
        "limits": [
            "Benchmarks measure the estate as it is: a monthly report can show the number going down as well as up, and the team reports it either way.",
            "Monthly improvements are service work by the team, scoped by the month — not an unlimited build queue.",
        ],
        "tools": [],
    },
    # ---------------- shop: creative ----------------
    "asset-pipeline": {
        "how": [
            "Your assets, from raw files to finished products. Two real pipelines do the work, and this product is the team running both for you. Kiln is the native 3D modeler: ingest a model, refine it, check it against the build gate, and the build outcome is written to the grounded ledger with its provenance. The comics pipeline is the Z Corps workflow: issues, shooting scripts and the series bible, produced the same way the published issues were made.",
            "Output is verified before it ships: Kiln's build gate checks a model before it goes out, and the comics workflow keeps every issue in the repo with its record.",
        ],
        "use": [
            "After checkout, the team agrees what you are producing — models, comics, media — and sets up the pipeline for it on your estate.",
            "You hand over raw files; the pipeline turns them into finished products, with the record of every step the pipeline keeps.",
            "The pipeline is yours to run yourself after: the team hands over the working setup, not just the outputs.",
        ],
        "limits": [
            "Kiln and the comics workflow are two separate systems, not one unified pipeline: there is no single pipeline spanning models, comics and media in the product. The team runs both; they do not merge into one.",
            "Kiln records build outcomes on the ledger, not every step of a build. The comics flow keeps its record in the repo, not on the ledger.",
        ],
        "tools": ["kilnz_status", "kilnz_ground", "kilnz_gate", "kilnz_budget"],
    },
    "game-vertical": {
        "how": [
            "A game vertical, built on mem20: the game harness, the agents that play it, and the memory that lets them learn from every session. The harness is mem20gamez — real reinforcement learning (DQN, PPO, SAC) over a Gymnasium wrapper for your game, with an HTTP server for health, reset, act, step and learn — and the simulator is mem20simz, a six-peer simulation runtime with a cockpit and a simulate endpoint.",
            "Memory is the engine's recall: the game agents recall from mem20 as they play, so what happened in one session is available in the next.",
        ],
        "use": [
            "After checkout, the team builds the vertical around your game: the harness, the agents that play it, and the memory wiring.",
            "Your game, your rules: the harness wraps your game, and the agents learn from every session they play.",
        ],
        "limits": [
            "Session memory across games rests on the recall wiring between the game agents and the memory engine — there is no dedicated per-game session store in the product. What an agent remembers is what was stored as memory.",
            "A working game, not a prototype — but the vertical is built for your game, and the build is scoped to it at checkout.",
        ],
        "tools": [],
    },
    "studio-monthly": {
        "how": [
            "A studio that ships every month: comics, episodes and art, produced on the mem20 pipeline with the same team that makes Z Corps. The pipeline is the real one — the comics workflow (18 published issues, shooting scripts, series bible) and the cartoon workflow (Episode 1: 22 scenes, 132 clips, 22 minutes) — and every issue is archived in the repo.",
            "Your brief, your characters: the studio works to your brief, and the finished work is yours.",
        ],
        "use": [
            "After checkout, the team agrees the monthly brief with you: what ships, and when.",
            "Each month you get finished work, on schedule, archived with the rest.",
        ],
        "limits": [
            "Monthly finished work is a service promise: the studio ships every month, and what ships is agreed in the brief — the retainer does not buy unlimited output.",
            "The Z Corps pipeline is the proof it works, not the product: your work is made on the same pipeline, but it is your brief and your characters.",
        ],
        "tools": [],
    },
    # ---------------- shop: support ----------------
    "migration": {
        "how": [
            "Your memory, moved without losing it: from wherever it lives now into mem20, verified fact by fact, with the old system left readable until you say otherwise. Ingest is the engine's own batch ingest — every fact written through the grounded ledger — and verification is the engine's verify step, which checks each claim against the ledger it was written to.",
            "Fact-by-fact means what it says: each fact is checked after the move, and a fact that does not verify is listed, not silently dropped. Zero silent loss is the standard the migration is measured against.",
        ],
        "use": [
            "After checkout, the team reviews where your memory lives now and agrees the migration plan with you.",
            "The team moves it fact by fact, verifies each one, and leaves the old system readable until you say otherwise.",
        ],
        "limits": [
            "There is no migrator for any named external system in the product: migration is done by the team using the ingest and verify tooling, scoped to your system at checkout.",
            "The rollback plan is a process document the team writes for your migration, not a feature in the product. It says how the move is undone; it does not undo it by itself.",
        ],
        "tools": [],
    },
    "training": {
        "how": [
            "Your team, trained on the system they actually run: a working session on your own estate, not a generic course. They leave able to operate mem20, not just describe it. The material is real — the employee manual (3,865 lines, verified against the live surface) and the onboarding system that generates verified packs from live host probes.",
            "The session is hands-on: your estate, your services, your runbook. The operator runbook is theirs to keep, and follow-up questions are answered afterwards.",
        ],
        "use": [
            "After checkout, the team schedules the session on your estate and agrees who attends.",
            "The session runs on your live system. Your team operates it, breaks it safely, and fixes it, with the team beside them.",
        ],
        "limits": [
            "The onboarding system onboards AI agents, not humans: the verified packs it generates are for agents joining the estate. Human training is the session itself, delivered on your estate using the manual.",
            "One session covers the system as it stands. If the estate changes substantially, a follow-up session is a new arrangement, not part of this one.",
        ],
        "tools": [],
    },
    "priority-support-monthly": {
        "how": [
            "Hands-on help from the people who built it, first in line. When something breaks, you talk to someone who knows the code — not a queue. The monthly check-in is a standing look at your estate: what is running, what changed, what needs attention.",
            "Fixes are shipped, not ticketed: the team fixes the problem and ships the fix, rather than opening a ticket and closing it with a workaround.",
        ],
        "use": [
            "After checkout, the team agrees how you reach them and sets the monthly check-in date.",
            "When something breaks, you go first in line. The team fixes it and tells you what broke and why.",
        ],
        "limits": [
            "This is a service, not a feature: it buys the team's time and attention, and it implies no software capability beyond the team itself.",
            "First in line means first among support customers, not instant: the team answers as fast as it can, and says plainly when it cannot.",
        ],
        "tools": [],
    },
    # ---------------- shop: tiers ----------------
    "team": {
        "how": [
            "Team — mem20 for a whole team, for a year. Shared memory, agents that work together, and the control plane to watch it all. The annual plan for teams that want it running, not evaluated.",
            "Shared memory is the team namespace every agent and person reads and writes, with access ranks enforced on every call. Agents carry skills and permissions from the permission sets, and the control plane shows every subsystem's real status on one screen.",
        ],
        "use": [
            "After checkout, the team sets the plan up on your estate: the shared namespace, the first agents, the control plane in front of them.",
            "One year, one price. The plan renews annually unless you say otherwise.",
        ],
        "limits": [
            "A team plan, not a fleet: the agent count is sized to a team, and a full 107-agent fleet is the Agent Fleet Build, not this tier.",
        ],
        "tools": [],
        "members": ["control-plane-setup", "agent-fleet-build"],
    },
    "business": {
        "how": [
            "Business — mem20 for a business that runs on memory. Everything in Team, plus the fleet, the intelligence service and priority support for a year.",
            "The full agent fleet is the Agent Fleet Build: up to 107 agents with skills, permissions and shared team memory, driven by the Orchestrator and checked by the Reviewer. The monthly intelligence service is the Intelligence Retainer: benchmarks, memory health checks and agent performance review every month, with improvements shipped. Priority support puts you first in line with the people who built it.",
        ],
        "use": [
            "After checkout, the team sets the plan up: the fleet, the control plane, the monthly intelligence cadence, and the support line.",
            "One year, one price — the same price as the Agent Fleet Build alone, with the intelligence service and priority support included for the year.",
        ],
        "limits": [
            "Everything in Team, plus the three named services. Anything outside them — studio work, a game vertical — is the Scale tier, not this one.",
        ],
        "tools": [],
        "members": ["team", "agent-fleet-build", "intelligence-monthly", "priority-support-monthly"],
    },
    "scale": {
        "how": [
            "Scale — mem20 at the size where memory is the product. Everything in Business, plus the studio pipeline, the game vertical and a dedicated review of your estate every quarter.",
            "The studio pipeline is the Studio Retainer: comics, episodes and art, produced monthly on the Z Corps pipeline. The game vertical is the Game Vertical: the harness, the agents that play it, and the memory that lets them learn. The quarterly estate review is the Operations Audit, run every quarter instead of once.",
        ],
        "use": [
            "After checkout, the team sets the plan up: everything in Business, plus the studio brief, the game vertical, and the quarterly review date.",
            "One year, one price, with the studio shipping monthly and the estate reviewed every quarter.",
        ],
        "limits": [
            "Everything in Business, plus the three named additions. Custom integrations and a named contact are the Enterprise tier, not this one.",
        ],
        "tools": [],
        "members": ["business", "studio-monthly", "game-vertical", "ops-audit"],
    },
    "enterprise": {
        "how": [
            "Enterprise — mem20 as your memory infrastructure, with the team behind it. Everything in Scale, plus a named contact, custom integrations and the roadmap shaped around you.",
            "A named contact is one person who knows your estate and answers for it. Custom integrations are built for your systems, by the team, as part of the plan. The roadmap is shaped around you: what gets built next is decided with you, not for you.",
        ],
        "use": [
            "After checkout, the team agrees the plan with you directly: the named contact, the integrations, and the first roadmap decisions.",
            "One year, one price. The plan is reviewed with you, and the roadmap moves with your needs.",
        ],
        "limits": [
            "Named contact, custom integrations and roadmap influence are service commitments, not shipped features: they are the team's time and attention, scoped in the plan as agreed at checkout.",
        ],
        "tools": [],
        "members": ["scale"],
    },
})
