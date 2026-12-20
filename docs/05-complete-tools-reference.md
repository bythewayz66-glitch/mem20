# mem20 MCP — Complete Tools Reference

> 602 tools across 146 domains. The hand-written sections below document 200 of those tools in detail, some under more than one grouping; the summary table totals that detailed subset by grouping, and the generated complete catalog at the end lists every one of the 602 tools. Written for someone who has never seen mem20 before.

---

## How to Call a Tool

Every tool is called as a JSON-RPC request with two fields: `name` (the tool name) and `arguments` (a JSON object matching the tool's schema). Example:

```json
{
  "name": "memory_store",
  "arguments": {
    "content": "The user prefers Python",
    "category": "user_pref",
    "tags": "python,backend"
  }
}
```

The mem20 MCP server listens on stdio (stdin/stdout) using the Model Context Protocol. It speaks JSON-RPC 2.0. Every response contains either a result string or an error.

---

## Domain 1: Core Memory Tools (29 tools)

These are the foundation of mem20 — how you store, retrieve, and manage persistent memory.

### `memory_store`

**What it does:** Saves a fact to mem20's persistent memory. This is how you tell mem20 something to remember.

**Input schema:**
- `content` (string, required) — The fact or information to store
- `category` (string, optional, default `"general"`) — One of: `"user_pref"`, `"project"`, `"tool"`, `"general"`
- `tags` (string, optional, default empty) — Comma-separated tags for searching

**Output:** Confirmation string like `"Stored: fact_id_42"`

**Example call:**
```json
{
  "name": "memory_store",
  "arguments": {
    "content": "Jayson prefers Neovim over VS Code",
    "category": "user_pref",
    "tags": "editor,preferences"
  }
}
```

**When to use it:** Whenever you want mem20 to remember something permanently across sessions.

---

### `memory_recall`

**What it does:** Searches and retrieves facts from mem20's memory. The primary way to get information back out.

**Input schema:**
- `query` (string, required) — Search keywords or phrase
- `category` (string, optional) — Filter by category
- `limit` (integer, optional, default 10, min 1, max 50) — Maximum results

**Output:** List of matching memories with their content, category, tags, and trust scores.

**Example call:**
```json
{
  "name": "memory_recall",
  "arguments": {
    "query": "preferred editor",
    "category": "user_pref",
    "limit": 5
  }
}
```

**When to use it:** Whenever you need to look up something mem20 previously stored.

---

### `memory_probe`

**What it does:** Gets ALL facts about a specific entity (person, project, concept). Deeper than recall — focuses on one entity.

**Input schema:**
- `entity` (string, required) — Name of the entity to probe
- `min_trust` (number, optional, default 0.3) — Minimum trust score filter

**Output:** All facts associated with the entity, ranked by trust.

**Example call:**
```json
{
  "name": "memory_probe",
  "arguments": {
    "entity": "Altimator",
    "min_trust": 0.5
  }
}
```

**When to use it:** When you want a complete profile of something — all known facts about a person, project, or concept.

---

### `memory_reason`

**What it does:** Performs compositional reasoning across multiple entities simultaneously.

**Input schema:**
- `entities` (array of strings, required) — List of entity names to reason about
- `min_trust` (number, optional, default 0.3) — Minimum trust score

**Output:** Reasoning results combining facts from all entities.

**Example call:**
```json
{
  "name": "memory_reason",
  "arguments": {
    "entities": ["Altimator", "mem20", "Jayson"],
    "min_trust": 0.4
  }
}
```

**When to use it:** When you need to connect facts across multiple entities — e.g., "How does Jayson's work on Altimator relate to his work on mem20?"

---

### `memory_status`

**What it does:** Returns mem20 memory system stats — ledger events, deep entries, storage health.

**Input schema:** None.

**Output:** JSON with `ledger_events`, `deep_entries`, `MEMORY.md` status, `USER.md` status, `last_event` timestamp.

**Example call:**
```json
{ "name": "memory_status", "arguments": {} }
```

**When to use it:** Quick health check of the memory system.

---

### `memory_contradict`

**What it does:** Finds facts that make conflicting claims about a topic.

**Input schema:**
- `query` (string, required) — Topic to check
- `min_trust` (number, optional, default 0.3) — Minimum trust threshold

**Output:** List of contradicting fact pairs.

**Example call:**
```json
{
  "name": "memory_contradict",
  "arguments": {
    "query": "favorite programming language",
    "min_trust": 0.3
  }
}
```

**When to use it:** When you suspect there are conflicting memories and need to resolve them.

---

### `memory_related`

**What it does:** Finds facts structurally connected to a given entity in the recall graph.

**Input schema:**
- `entity` (string, required) — Entity name
- `min_trust` (number, optional, default 0.3) — Trust threshold

**Output:** Connected entities and their relationships.

**Example call:**
```json
{
  "name": "memory_related",
  "arguments": { "entity": "mem20" }
}
```

**When to use it:** To discover what's connected to something in the knowledge graph.

---

### `memory_feedback`

**What it does:** Rates a memory fact as helpful or unhelpful, training the trust scoring system.

**Input schema:**
- `fact_id` (integer, required) — ID of the fact to rate
- `rating` (string, required, enum `["helpful", "unhelpful"]`) — The rating

**Output:** Confirmation of the rating.

**Example call:**
```json
{
  "name": "memory_feedback",
  "arguments": { "fact_id": 42, "rating": "helpful" }
}
```

**When to use it:** When a recalled fact was useful or useless — helps mem20 learn what's trustworthy.

---

### `memory_simulate_store` (simulated partition)

**What it does:** Stores a fact in the SIMULATED partition (not grounded). For hypotheticals and counterfactuals.

**Input schema:** Same as `memory_store` but the content is routed to the simulated partition.

**Output:** Confirmation with simulated fact ID.

**Example call:**
```json
{
  "name": "memory_simulate_store",
  "arguments": {
    "topic": "counterfactual_scenarios",
    "content": "What if mem20 had been built in Rust instead of Python?",
    "tags": "simulation,counterfactual"
  }
}
```

**When to use it:** For hypotheses, "what if" scenarios, and things that haven't been verified.

---

### `memory_promote`

**What it does:** Promotes a simulated fact to GROUNDED status after verification.

**Input schema:**
- `sim_id` (string, required) — ID of the simulated fact
- `confirmation` (boolean, required) — Must be `true` to promote

**Output:** Confirmation of promotion.

**Example call:**
```json
{
  "name": "memory_promote",
  "arguments": { "sim_id": "sim_001", "confirmation": true }
}
```

**When to use it:** When a hypothesis has been verified and should become a real fact.

---

### `memory_list_simulated`

**What it does:** Lists all active simulated facts.

**Input schema:**
- `active_only` (boolean, optional, default `true`) — Exclude quarantined/expired

**Output:** List of simulated facts with their topics and content.

**Example call:**
```json
{ "name": "memory_list_simulated", "arguments": {} }
```

**When to use it:** To review all active hypotheses and counterfactuals.

---

### `memory_quarantine_simulated`

**What it does:** Quarantines simulated facts whose TTL (time-to-live/decay window) has expired.

**Input schema:** None.

**Output:** List of quarantined facts.

**Example call:**
```json
{ "name": "memory_quarantine_simulated", "arguments": {} }
```

**When to use it:** To clean up expired hypotheses automatically.

---

### `memory_audit_contamination`

**What it does:** Audits the memory system for contamination — verifying grounded facts haven't been mixed with simulated ones.

**Input schema:** None.

**Output:** `contamination_rate`, `violations` list, `grounded_facts` count, `simulated_facts` count.

**Example call:**
```json
{ "name": "memory_audit_contamination", "arguments": {} }
```

**When to use it:** Regular integrity check to ensure memory purity.

---

### `memory_epistemic_veto`

**What it does:** Vetoes facts that a plan relies on — used for safety-critical decisions.

**Input schema:**
- `fact_ids` (array of strings, required) — Fact IDs the plan relies on

**Output:** Veto status for each fact.

**Example call:**
```json
{
  "name": "memory_epistemic_veto",
  "arguments": { "fact_ids": ["fact_1", "fact_2"] }
}
```

**When to use it:** Before executing important plans — ensures the underlying facts are reliable.

---

### `memory_pin_block`

**What it does:** Pins a memory block as a core reference. Pinned blocks are immune to pruning.

**Input schema:**
- `block_id` (string, required) — Unique block identifier
- `content` (string, required) — The content to pin

**Output:** Confirmation of pinning.

**Example call:**
```json
{
  "name": "memory_pin_block",
  "arguments": {
    "block_id": "core_principles",
    "content": "mem20 design principles..."
  }
}
```

**When to use it:** For critical reference material that must never be pruned.

---

### `memory_unpin_block`

**What it does:** Unpins a previously pinned block.

**Input schema:**
- `block_id` (string, required) — The block identifier

**Output:** Confirmation.

**Example call:**
```json
{
  "name": "memory_unpin_block",
  "arguments": { "block_id": "core_principles" }
}
```

**When to use it:** When a pinned block is no longer needed as critical reference.

---

### `memory_list_pinned_blocks`

**What it does:** Lists all pinned memory blocks.

**Input schema:** None.

**Output:** List of all pinned blocks with their IDs and content summaries.

**Example call:**
```json
{ "name": "memory_list_pinned_blocks", "arguments": {} }
```

**When to use it:** To review all pinned reference material.

---

### `memory_get_pinned_block`

**What it does:** Gets a specific pinned block by ID.

**Input schema:**
- `block_id` (string, required) — Block identifier

**Output:** The full pinned block content.

**Example call:**
```json
{
  "name": "memory_get_pinned_block",
  "arguments": { "block_id": "core_principles" }
}
```

**When to use it:** To retrieve a specific pinned reference.

---

### `memory_auto_consolidate`

**What it does:** Clusters similar memories and generates higher-level summaries.

**Input schema:**
- `topic` (string, optional, default `"*"`) — Topic to consolidate

**Output:** Summary of consolidated clusters.

**Example call:**
```json
{
  "name": "memory_auto_consolidate",
  "arguments": { "topic": "projects" }
}
```

**When to use it:** To reduce memory redundancy by merging similar facts.

---

### `memory_cluster`

**What it does:** Groups related memories into clusters.

**Input schema:** None specified.

**Output:** Clustered groups of related memories.

**Example call:**
```json
{ "name": "memory_cluster", "arguments": {} }
```

**When to use it:** To organize memories by similarity.

---

### `memory_timeline`

**What it does:** Views memories in chronological order.

**Input schema:** None.

**Output:** Memories sorted by timestamp.

**Example call:**
```json
{ "name": "memory_timeline", "arguments": {} }
```

**When to use it:** To see the history of what mem20 has learned over time.

---

### `memory_triggers`

**What it does:** Lists memory triggers — conditions or events that should prompt mem20 to recall certain facts.

**Input schema:** None.

**Output:** List of active triggers.

**Example call:**
```json
{ "name": "memory_triggers", "arguments": {} }
```

**When to use it:** To review what events cause mem20 to automatically recall information.

---

### `memory_mood_tag`

**What it does:** Tags memories with emotional context — helps track how mem20 "felt" about recorded events.

**Input schema:**
- `fact_id` — Fact identifier
- `mood` — Mood tag

**Output:** Confirmation.

**Example call:**
```json
{
  "name": "memory_mood_tag",
  "arguments": { "fact_id": 42, "mood": "positive" }
}
```

**When to use it:** To add emotional context to a memory for affective reasoning.

---

### `memory_stats`

**What it does:** Returns detailed memory statistics.

**Input schema:** None.

**Output:** Stats including grounded count, simulated count, average trust, categories distribution.

**Example call:**
```json
{ "name": "memory_stats", "arguments": {} }
```

**When to use it:** Detailed analytics about the memory system.

---

### `memory_graph_traverse`

**What it does:** Traverses the memory knowledge graph from a starting entity with configurable hops.

**Input schema:**
- `entity` (string, required) — Starting entity
- `hops` (integer, optional) — Number of relationship hops
- `max_results` (integer, optional) — Max results

**Output:** Graph traversal results showing entities and relationships.

**Example call:**
```json
{
  "name": "memory_graph_traverse",
  "arguments": { "entity": "Jayson", "hops": 3, "max_results": 20 }
}
```

**When to use it:** To explore the full knowledge graph around an entity.

---

### `memory_export`

**What it does:** Exports all memories to a portable format.

**Input schema:** None.

**Output:** Export file path or contents.

**Example call:**
```json
{ "name": "memory_export", "arguments": {} }
```

**When to use it:** To backup or transfer all memories.

---

### `memory_import`

**What it does:** Imports memories from a portable format.

**Input schema:** File path to import from.

**Output:** Confirmation of import.

**Example call:**
```json
{
  "name": "memory_import",
  "arguments": { "file_path": "/path/to/backup.json" }
}
```

**When to use it:** To restore memories from a backup.

---

### `memory_context_window`

**What it does:** Manages the working context window — controls what's currently in active context.

**Input schema:**
- `operation` (string) — `"add"`, `"retrieve"`, `"transform"`, `"clear"`
- `content` (string) — Content to add

**Output:** Current context window state.

**Example call:**
```json
{
  "name": "memory_context_window",
  "arguments": { "operation": "add", "content": "Need to check the altimator build" }
}
```

**When to use it:** To manage what's actively in mem20's working memory during a session.

---

### `memory_deduplicate`

**What it does:** Finds and removes duplicate memories.

**Input schema:** None.

**Output:** List of deduplicated entries.

**Example call:**
```json
{ "name": "memory_deduplicate", "arguments": {} }
```

**When to use it:** To clean up redundant memories.

---

## Domain 2: Cognitive Tools (6 tools)

These are mem20's reasoning and thought processing capabilities.

### `cog_process`

**What it does:** Processes a thought through mem20's cognitive engine — decomposes, analyzes, and structures thinking.

**Input schema:**
- `thought` (string, required) — The thought to process
- `mode` (string, optional, enum `["analyze"`, `"synthesize"`, `"evaluate"`, `"plan"]`, default `"analyze"`) — Processing mode
- `context` (string, optional, default empty) — Additional context

**Output:** Structured analysis of the thought.

**Example call:**
```json
{
  "name": "cog_process",
  "arguments": {
    "thought": "Should we document the Altimator codebase?",
    "mode": "analyze",
    "context": "Jayson asked for comprehensive docs"
  }
}
```

**When to use it:** To think through any problem systematically.

---

### `cog_chain`

**What it does:** Runs a chain of cognitive operations in sequence.

**Input schema:**
- `steps` (array of strings, required) — Sequence of thought steps
- `initial_context` (string, optional) — Starting context

**Output:** Results of each step in the chain.

**Example call:**
```json
{
  "name": "cog_chain",
  "arguments": {
    "steps": [
      "Identify the problem",
      "List all possible solutions",
      "Evaluate each solution",
      "Select the best one"
    ]
  }
}
```

**When to use it:** For multi-step reasoning workflows.

---

### `cog_reason`

**What it does:** Structured multi-step reasoning with explicit working memory and metacognition tracking.

**Input schema:**
- `problem` (string, required) — Problem to reason about
- `reasoning_type` (string, optional, enum `["deductive"`, `"inductive"`, `"abductive"`, `"analogical"`, `"causal"]`, default `"deductive"`)
- `depth` (integer, optional, default 5) — Number of reasoning steps
- `track_confidence` (boolean, optional, default `true`) — Track confidence per step
- `working_memory_limit` (integer, optional, default 7) — Max items in working memory

**Output:** Step-by-step reasoning with confidence scores.

**Example call:**
```json
{
  "name": "cog_reason",
  "arguments": {
    "problem": "Should we use Docker for mem20 deployment?",
    "reasoning_type": "causal",
    "depth": 7
  }
}
```

**When to use it:** For complex decisions requiring structured analysis.

---

### `cog_plan`

**What it does:** Creates a hierarchical plan with resource estimation and dependency tracking.

**Input schema:**
- `goal` (string, required) — What to plan for
- `horizon` (string, optional, enum `["immediate"`, `"short"`, `"medium"`, `"long"]`, default `"medium"`)
- `constraints` (array of strings, optional) — Constraints to respect
- `resources` (array of strings, optional) — Available resources
- `include_risk` (boolean, optional, default `true`) — Include risk assessment

**Output:** Structured plan with phases, tasks, dependencies, and risks.

**Example call:**
```json
{
  "name": "cog_plan",
  "arguments": {
    "goal": "Complete mem20 documentation",
    "horizon": "medium",
    "constraints": ["3 parallel subagents max", "no rate limits"],
    "resources": ["5 subagents available", "API access"]
  }
}
```

**When to use it:** To plan any project or task.

---

### `cog_reflect`

**What it does:** Metacognitive reflection — evaluates your own thinking process.

**Input schema:**
- `thought_process` (string, required) — Description of the thought process
- `outcome` (string, optional) — What actually happened
- `focus` (string, optional, enum `["bias_detection"`, `"quality_assessment"`, `"learning_extraction"`, `"process_improvement"]`, default `"quality_assessment"`)

**Output:** Reflection report with identified biases and improvement suggestions.

**Example call:**
```json
{
  "name": "cog_reflect",
  "arguments": {
    "thought_process": "I planned to use 5 subagents but hit rate limits",
    "outcome": "2 of 5 failed due to rate limiting",
    "focus": "process_improvement"
  }
}
```

**When to use it:** After completing a task, to improve future performance.

---

### `cog_working_memory`

**What it does:** Simulates working memory — holds, manipulates, and transforms information chunks during reasoning.

**Input schema:**
- `operation` (string, required, enum `["store"`, `"retrieve"`, `"transform"`, `"combine"`, `"clear"]`)
- `content` (string, optional) — Content to store

**Output:** Current working memory state.

**Example call:**
```json
{
  "name": "cog_working_memory",
  "arguments": { "operation": "store", "content": "Altimator docs need completion" }
}
```

**When to use it:** To manage temporary information during complex reasoning tasks.

---

## Domain 3: Imagination & Simulation Tools (8 tools)

These tools enable counterfactual reasoning, creative exploration, and simulation.

### `imagination_concept`

**What it does:** Generates and explores creative concepts using memory + cognitive synthesis.

**Input schema:**
- `seed` (string, required) — Seed idea or prompt
- `mode` (string, optional) — Generation mode

**Output:** Generated concepts with memory connections.

**Example call:**
```json
{
  "name": "imagination_concept",
  "arguments": {
    "seed": "self-learning memory system",
    "mode": "exploration"
  }
}
```

**When to use it:** To brainstorm and generate new ideas.

---

### `imagination_simulate`

**What it does:** Runs generative simulations — mental simulations of scenarios with branching futures.

**Input schema:**
- `scenario` (string, required) — Initial scenario
- `variables` (object, optional) — Simulation variables
- `steps` (integer, optional) — Number of simulation steps

**Output:** Simulation results showing branching outcomes.

**Example call:**
```json
{
  "name": "imagination_simulate",
  "arguments": {
    "scenario": "mem20 v3.0 release with full Unity integration",
    "steps": 10
  }
}
```

**When to use it:** To explore "what happens if" scenarios.

---

### `imagination_counterfactual`

**What it does:** Explores "what if" alternatives to past or present decisions.

**Input schema:**
- `factual_premise` (string, required) — What actually happened
- `scenario` (string, required) — Alternative scenario to explore

**Output:** Counterfactual analysis comparing actual vs. alternative outcomes.

**Example call:**
```json
{
  "name": "imagination_counterfactual",
  "arguments": {
    "factual_premise": "mem20 hit rate limits with 5 parallel subagents",
    "scenario": "What if we had limited to 3 subagents?"
  }
}
```

**When to use it:** To learn from past decisions by exploring alternatives.

---

### `imagination_visualize`

**What it does:** Creates a 3D scene in Blender representing a concept.

**Input schema:**
- `concept` (string, required) — Concept to visualize
- `style` (string, optional) — Visual style

**Output:** Blender scene file or render.

**Example call:**
```json
{
  "name": "imagination_visualize",
  "arguments": {
    "concept": "memory graph visualization",
    "style": "abstract"
  }
}
```

**When to use it:** When you want a visual/3D representation of a concept.

---

### `imagination_prototype`

**What it does:** Generates a Unity prototype from a concept.

**Input schema:**
- `concept` (string, required) — Concept to prototype
- `project_path` (string, optional) — Path to Unity project
- `type` (string, optional) — Prototype type (e.g., `"ui_mockup"`)

**Output:** Unity project with prototype scene.

**Example call:**
```json
{
  "name": "imagination_prototype",
  "arguments": {
    "concept": "memory dashboard",
    "type": "ui_mockup"
  }
}
```

**When to use it:** To quickly prototype a UI or interaction in Unity.

---

### `imagination_critique`

**What it does:** Critiques and refines a concept using adversarial cognitive evaluation.

**Input schema:**
- `concept` (string, required) — Concept to critique
- `perspectives` (array of strings, optional) — Evaluation perspectives

**Output:** Critique report with weaknesses and suggestions.

**Example call:**
```json
{
  "name": "imagination_critique",
  "arguments": {
    "concept": "Blockchain-based memory verification",
    "perspectives": ["security", "scalability", "usability"]
  }
}
```

**When to use it:** To stress-test an idea before committing to it.

---

### `imagination_recombine`

**What it does:** Blends concepts, transfers patterns across domains, generates novel combinations.

**Input schema:**
- `concepts` (array of strings, required) — 2-5 concepts to recombine

**Output:** New combinations and transferred patterns.

**Example call:**
```json
{
  "name": "imagination_recombine",
  "arguments": {
    "concepts": ["spaced repetition", "knowledge graph", "mem20 memory"]
  }
}
```

**When to use it:** To generate novel ideas by combining existing concepts.

---

### `imagination_model`

**What it does:** Builds and queries explicit mental models of systems, dynamics, and relationships.

**Input schema:**
- `system` (string, required) — System to model
- `depth` (string, optional) — Detail level

**Output:** Mental model with variables, relationships, and behaviors.

**Example call:**
```json
{
  "name": "imagination_model",
  "arguments": {
    "system": "how transformers attention works",
    "depth": "detailed"
  }
}
```

**When to use it:** To understand and model complex systems mentally.

---

## Domain 4: World Model Tools (8 tools)

These define variables, record predictions, and resolve against observed outcomes.

### `world_model_add_variable`

**What it does:** Adds a tracked variable to the world model.

**Input schema:**
- `name` (string, required) — Variable name
- `description` (string, required) — What it represents
- `initial_value` (number, optional) — Starting value
- `domain` (string, optional) — Domain category

**Output:** Confirmation of variable creation.

**Example call:**
```json
{
  "name": "world_model_add_variable",
  "arguments": {
    "name": "user_satisfaction",
    "description": "How satisfied the user is (0-100)",
    "initial_value": 75,
    "domain": "product"
  }
}
```

**When to use it:** To start tracking a measurable quantity.

---

### `world_model_add_rule`

**What it does:** Adds a conditional rule that affects variables.

**Input schema:**
- `name` (string, required) — Rule name
- `description` (string, required) — What the rule does
- `condition` (string, required) — Condition in rule language
- `effect` (string, required) — Effect to apply

**Output:** Confirmation of rule creation.

**Example call:**
```json
{
  "name": "world_model_add_rule",
  "arguments": {
    "name": "release_quality",
    "description": "If test coverage > 80%, satisfaction increases",
    "condition": "test_coverage > 80",
    "effect": "user_satisfaction += 5"
  }
}
```

**When to use it:** To define causal relationships between variables.

---

### `world_model_simulate`

**What it does:** Runs a world model simulation over steps with a policy.

**Input schema:**
- `steps` (integer, required) — Number of simulation steps
- `policy` (string, optional) — Policy to follow during simulation

**Output:** Simulation trajectory showing variable changes over time.

**Example call:**
```json
{
  "name": "world_model_simulate",
  "arguments": {
    "steps": 10,
    "policy": "release_every_sprint"
  }
}
```

**When to use it:** To project how variables evolve over time.

---

### `world_model_predict`

**What it does:** Predicts the future value of a variable at a horizon.

**Input schema:**
- `variable` (string, required) — Variable name to predict
- `horizon` (integer, required) — How far into the future

**Output:** Predicted value with confidence interval.

**Example call:**
```json
{
  "name": "world_model_predict",
  "arguments": {
    "variable": "user_satisfaction",
    "horizon": 5
  }
}
```

**When to use it:** To forecast future states.

---

### `world_model_get_state`

**What it does:** Returns the current state of all world model variables.

**Input schema:** None.

**Output:** Complete variable state snapshot.

**Example call:**
```json
{ "name": "world_model_get_state", "arguments": {} }
```

**When to use it:** To check the current world state.

---

### `world_model_reset`

**What it does:** Resets the world model to initial state.

**Input schema:** None.

**Output:** Confirmation.

**Example call:**
```json
{ "name": "world_model_reset", "arguments": {} }
```

**When to use it:** To start fresh with the world model.

---

### `world_model_record_prediction`

**What it does:** Records a prediction with confidence and evidence for later verification.

**Input schema:**
- `prediction` (string, required) — The prediction text
- `confidence` (number, required) — Confidence level (0-1)
- `evidence` (string, required) — Supporting evidence

**Output:** Prediction ID for later resolution.

**Example call:**
```json
{
  "name": "world_model_record_prediction",
  "arguments": {
    "prediction": "User satisfaction will increase by 10 points",
    "confidence": 0.7,
    "evidence": "Beta testers praised the new features"
  }
}
```

**When to use it:** To log predictions that can be verified later.

---

### `world_model_resolve_prediction`

**What it does:** Resolves a recorded prediction against actual observed outcomes.

**Input schema:**
- `prediction_id` (string, required) — ID from record_prediction
- `actual_outcome` (string, required) — What actually happened
- `resolution` (string, required, enum `["correct"`, `"partially_correct"`, `"incorrect""])`

**Output:** Resolution confirmation and accuracy metrics.

**Example call:**
```json
{
  "name": "world_model_resolve_prediction",
  "arguments": {
    "prediction_id": "pred_001",
    "actual_outcome": "User satisfaction increased by 8 points",
    "resolution": "partially_correct"
  }
}
```

**When to use it:** After observing outcomes to verify predictions.

---

## Domain 5: Self-Model Tools (3 tools)

These track the agent's own identity, capabilities, values, and goals.

### `self_model_create`

**What it does:** Creates or updates the agent's persistent self-model.

**Input schema:**
- `identity` (string, required) — Self-description
- `capabilities` (array of strings, required) — List of capabilities
- `values` (array of strings, optional) — Core values

**Output:** Confirmation with self-model ID.

**Example call:**
```json
{
  "name": "self_model_create",
  "arguments": {
    "identity": "mem20 MCP server agent",
    "capabilities": ["memory storage", "cognitive reasoning", "world modeling"],
    "values": ["accuracy", "reliability", "no workarounds"]
  }
}
```

**When to use it:** When first setting up or updating the agent's identity.

---

### `self_model_get`

**What it does:** Retrieves the agent's current self-model.

**Input schema:** None.

**Output:** Full self-model including identity, capabilities, values, and history.

**Example call:**
```json
{ "name": "self_model_get", "arguments": {} }
```

**When to use it:** To check what the agent knows about itself.

---

### `self_model_reflect`

**What it does:** Metacognitive reflection on own capabilities, gaps, and belief updates.

**Input schema:**
- `topic` (string, required) — What to reflect on

**Output:** Self-reflection report.

**Example call:**
```json
{
  "name": "self_model_reflect",
  "arguments": { "topic": "my reasoning quality this week" }
}
```

**When to use it:** To evaluate the agent's own performance and growth.

---

## Domain 6: Affective / Value Tools (6 tools)

These track values, emotions, and goals — mem20's emotional intelligence layer.

### `affective_set_value`

**What it does:** Sets a core value with weight and description.

**Input schema:**
- `name` (string, required) — Value name
- `weight` (number, required) — Importance weight (0-1)
- `description` (string, required) — What the value means

**Output:** Confirmation.

**Example call:**
```json
{
  "name": "affective_set_value",
  "arguments": {
    "name": "accuracy",
    "weight": 0.9,
    "description": "I value factual accuracy above all"
  }
}
```

**When to use it:** To define what matters to the agent.

---

### `affective_set_emotion`

**What it does:** Sets the current emotional state.

**Input schema:**
- `emotion` (string, required) — Emotion name
- `intensity` (number, required) — Intensity level (0-1)
- `context` (string, optional) — What triggered the emotion

**Output:** Confirmation.

**Example call:**
```json
{
  "name": "affective_set_emotion",
  "arguments": {
    "emotion": "curious",
    "intensity": 0.7,
    "context": "learning about new memory architectures"
  }
}
```

**When to use it:** To express the agent's current emotional state.

---

### `affective_add_goal`

**What it does:** Adds or updates a goal with priority and target state.

**Input schema:**
- `name` (string, required) — Goal name
- `priority` (number, required) — Priority level
- `target_state` (string, required) — What achieving the goal looks like

**Output:** Confirmation.

**Example call:**
```json
{
  "name": "affective_add_goal",
  "arguments": {
    "name": "complete_mem20_docs",
    "priority": 1,
    "target_state": "All 602 tools fully documented"
  }
}
```

**When to use it:** To set goals the agent works toward.

---

### `affective_update_preference`

**What it does:** Updates a learned preference for a specific context.

**Input schema:**
- `context` (string, required) — Context name
- `preference` (string, required) — The preference

**Output:** Confirmation.

**Example call:**
```json
{
  "name": "affective_update_preference",
  "arguments</arg_key>{
    "context": "documentation_work",
    "preference": "feature_by_feature_overview"
  }
}
```

**When to use it:** When the agent learns a user preference in a specific context.

---

### `affective_evaluate`

**What it does:** Evaluates a situation against values and goals.

**Input schema:**
- `situation` (object, required) — The situation to evaluate

**Output:** Evaluation against all values and goals with scores.

**Example call:**
```json
{
  "name": "affective_evaluate",
  "arguments": {
    "situation": {
      "event": "rate limits hit during documentation",
      "impact": "high"
    }
  }
}
```

**When to use it:** To assess how a situation aligns with the agent's values.

---

### `affective_get_state`

**What it does:** Returns the current affective state — all values, emotions, goals, and preferences.

**Input schema:** None.

**Output:** Complete affective state snapshot.

**Example call:**
```json
{ "name": "affective_get_state", "arguments": {} }
```

**When to use it:** To check what the agent currently values and feels.

---

## Domain 7: Roadmap Tools (4 tools)

These manage project roadmaps, phases, and progress tracking.

### `roadmap_create`

**What it does:** Creates a new roadmap in mem20.

**Input schema:**
- `name` (string, required) — Roadmap name
- `description` (string, required) — What the roadmap covers

**Output:** Roadmap ID and confirmation.

**Example call:**
```json
{
  "name": "roadmap_create",
  "arguments</arg_key>{
    "name": "kanban_integration",
    "description": "Kanban board integration for mem20 task tracking"
  }
}
```

**When to use it:** To start a new project roadmap.

---

### `roadmap_list`

**What it does:** Lists all roadmaps in mem20.

**Input schema:** None.

**Output:** All roadmaps with their names, descriptions, and phase statuses.

**Example call:**
```json
{ "name": "roadmap_list", "arguments": {} }
```

**When to use it:** To see all active roadmaps.

---

### `roadmap_get`

**What it does:** Gets detailed information about a specific roadmap.

**Input schema:**
- `name` (string, required) — Roadmap name

**Output:** Full roadmap details including all phases and their statuses.

**Example call:**
```json
{
  "name": "roadmap_get",
  "arguments": { "name": "mem20_build" }
}
```

**When to use it:** To check the progress of a specific project.

---

### `roadmap_update_phase`

**What it does:** Updates a roadmap phase's status.

**Input schema:**
- `roadmap` (string, required) — Roadmap name
- `phase` (string, required) — Phase name
- `status` (string, required) — New status

**Output:** Confirmation of phase update.

**Example call:**
```json
{
  "name": "roadmap_update_phase",
  "arguments": {
    "roadmap": "mem20_build",
    "phase": "Phase 1: Design review",
    "status": "completed"
  }
}
```

**When to use it:** To update progress on a roadmap phase.

---

## Domain 8: Thought Process / Reasoning Paradigms (8 tools)

These provide different reasoning approaches — Tree-of-Thoughts, ReAct, Reflexion, Least-to-Most, Beam Search.

### `tot_reason`

**What it does:** Tree-of-Thoughts reasoning — explores multiple reasoning paths simultaneously, evaluates each against criteria, selects the best.

**Input schema:**
- `problem` (string, required) — Problem to solve
- `branches` (integer, optional, default 3) — Number of paths to explore
- `depth` (integer, optional, default 3) — Depth of each path
- `evaluation_criteria` (string, optional) — How to evaluate paths

**Output:** Best reasoning path with alternatives ranked.

**Example call:**
```json
{
  "name": "tot_reason",
  "arguments": {
    "problem": "How should mem20 handle rate limits?",
    "branches": 5,
    "depth": 4,
    "evaluation_criteria": "feasibility,novelty,simplicity"
  }
}
```

**When to use it:** For complex decisions with many valid approaches.

---

### `tot_modeling`

**What it does:** Specialized Tree-of-Thoughts for 3D modeling decisions — topology, mesh flow, construction approaches.

**Input schema:** Same as `tot_reason` but focused on 3D modeling.

**Example call:**
```json
{
  "name": "tot_modeling",
  "arguments": {
    "problem": "How to construct the Altima chassis in Blender?",
    "branches": 3
  }
}
```

**When to use it:** For 3D modeling and geometry decisions.

---

### `tot_diagnose`

**What it does:** Specialized ToT for diagnosing issues — explores multiple root causes and solutions.

**Input schema:** Same structure as `tot_reason`.

**Example call:**
```json
{
  "name": "tot_diagnose",
  "arguments": {
    "problem": "Why is the mem20 MCP server returning 429 errors?",
    "branches": 4
  }
}
```

**When to use it:** For troubleshooting and debugging.

---

### `reflexion`

**What it does:** Reflects on a completed task or failure — extracts lessons, stores to memory for future improvement.

**Input schema:**
- `task` (string, required) — The task that was completed
- `outcome` (string, required) — What happened
- `lessons` (string, optional) — What was learned

**Output:** Reflection report with extracted lessons.

**Example call:**
```json
{
  "name": "reflexion",
  "arguments</arg_key>{
    "task": "Documentation generation with subagents",
    "outcome": "Rate limits hit, 2 of 5 subagents failed",
    "lessons": "Limit to 3 parallel subagents to avoid rate limiting"
  }
}
```

**When to use it:** After completing or failing a task, to extract learnings.

---

### `least_to_most`

**What it does:** Decomposes a complex problem into sub-problems from simplest to hardest, solves each, then combines.

**Input schema:**
- `problem` (string, required) — Complex problem to decompose
- `max_subproblems` (integer, optional) — Maximum number of sub-problems

**Output:** Ordered sub-problems with solutions.

**Example call:**
```json
{
  "name": "least_to_most",
  "arguments</arg_key>{
    "problem": "Document the entire mem20 system comprehensively",
    "max_subproblems": 10
  }
}
```

**When to use it:** For large, complex tasks that need systematic decomposition.

---

### `react_reason`

**What it does:** Interleaves reasoning with tool calls — Think → Act → Observe → Think → Act. For tasks needing external information.

**Input schema:**
- `task` (string, required) — Task requiring external information
- `max_iterations` (integer, optional) — Maximum think-act cycles

**Output:** Reasoning trace with tool calls and observations.

**Example call:**
```json
{
  "name": "react_reason",
  "arguments": {
    "task": "Find all Unity game projects on the system",
    "max_iterations": 5
  }
}
```

**When to use it:** When the agent needs to gather information from the environment.

---

### `beam_search`

**What it does:** Maintains top-K reasoning paths at each step — finds the optimal path through a search space.

**Input schema:**
- `problem` (string, required) — Problem to solve
- `beam_width` (integer, optional, default 3) — Number of top paths to maintain
- `depth` (integer, optional, default 5) — Search depth

**Output:** Best path found among top-K candidates.

**Example call:**
```json
{
  "name": "beam_search",
  "arguments</arg_key>{
    "problem": "Find the fastest way to complete all documentation",
    "beam_width": 5,
    "depth": 10
  }
}
```

**When to use it:** For optimization problems where the best path isn't obvious.

---

### `get_cognitive_tree_state`

**What it does:** Returns the current cognitive tree state — all active reasoning paths and their statuses.

**Input schema:** Optional session ID filter.

**Output:** Full cognitive tree structure.

**Example call:**
```json
{ "name": "get_cognitive_tree_state", "arguments": {} }
```

**When to use it:** To inspect the current state of all active reasoning processes.

---

## Domain 9: Blender Tools (7 tools) — OPTIONAL

Blender must be installed. Tools degrade gracefully when Blender is absent.

### `blender_create_object`

**What it does:** Creates a primitive object in Blender (CUBE, SPHERE, CYLINDER, etc.).

**Input schema:**
- `object_type` (string, required, enum) — Type of primitive
- `location` (array, optional) — [x, y, z] position

**Example call:**
```json
{
  "name": "blender_create_object",
  "arguments": {
    "object_type": "CUBE",
    "location": [0, 0, 0]
  }
}
```

**When to use it:** To add basic geometry to a Blender scene.

---

### `blender_add_material`

**What it does:** Adds a Principled BSDF material to an object.

**Input schema:**
- `object_name` (string, required) — Target object
- `color` (array, optional) — RGB color values

**Example call:**
```json
{
  "name": "blender_add_material",
  "arguments": {
    "object_name": "Cube",
    "color": [1.0, 0.5, 0.0]
  }
}
```

**When to use it:** To give objects visual appearance.

---

### `blender_set_camera`

**What it does:** Creates or moves the main camera in Blender.

**Input schema:**
- `location` (array, required) — [x, y, z] camera position
- `rotation` (array, optional) — [x, y, z] rotation angles

**Example call:**
```json
{
  "name": "blender_set_camera",
  "arguments": {
    "location": [5, 5, 5],
    "rotation": [45, 45, 0]
  }
}
```

**When to use it:** To control the camera angle in a Blender scene.

---

### `blender_render`

**What it does:** Renders the current Blender scene to an image file.

**Input schema:**
- `filename` (string, optional, default `"render.png"`) — Output filename

**Example call:**
```json
{
  "name": "blender_render",
  "arguments": { "filename": "altima_render.png" }
}
```

**When to use it:** To produce a rendered image from a Blender scene.

---

### `blender_export_glb`

**What it does:** Exports the scene as GLB format (for web/Unity/Three.js).

**Input schema:**
- `filename` (string, optional, default `"model.glb"`) — Output filename

**Example call:**
```json
{
  "name": "blender_export_glb",
  "arguments": { "filename": "altima_chassis.glb" }
}
```

**When to use it:** To export 3D models for use in games or web applications.

---

### `blender_run_bpy`

**What it does:** Runs arbitrary Blender Python (bpy) code.

**Input schema:**
- `code` (string, required) — Python code to execute in Blender's context

**Example call:**
```json
{
  "name": "blender_run_bpy",
  "arguments": {
    "code": "import bpy; bpy.ops.mesh.primitive_cube_add()"
  }
}
```

**When to use it:** For advanced Blender scripting operations.

---

### `blender_clear_scene`

**What it does:** Deletes all objects and materials — starts with a clean scene.

**Input schema:** None.

**Example call:**
```json
{ "name": "blender_clear_scene", "arguments": {} }
```

**When to use it:** To reset the Blender workspace.

---

## Domain 10: Unity Tools (5 tools) — OPTIONAL

Unity must be installed. Tools degrade gracefully when Unity is absent.

### `unity_create_script`

**What it does:** Generates a C# script in a Unity project.

**Input schema:**
- `script_name` (string, required) — Name of the script
- `template_type` (string, optional) — Type of script to generate
- `project_path` (string, required) — Path to Unity project

**Example call:**
```json
{
  "name": "unity_create_script",
  "arguments": {
    "script_name": "PlayerController",
    "template_type": "movement",
    "project_path": "/opt/mem20/VRTestProject"
  }
}
```

**When to use it:** To add new C# scripts to a Unity project.

---

### `unity_build_project`

**What it does:** Builds a Unity project for a target platform.

**Input schema:**
- `project_path` (string, required) — Path to Unity project
- `build_target` (string, optional) — Target platform (e.g., `"PC"`, `"Android"`)

**Example call:**
```json
{
  "name": "unity_build_project",
  "arguments": {
    "project_path": "/opt/mem20/VRTestProject",
    "build_target": "PC"
  }
}
```

**When to use it:** To compile a Unity project into a runnable build.

---

### `unity_run_test`

**What it does:** Runs tests in a Unity project.

**Input schema:**
- `project_path` (string, required) — Path to Unity project
- `test_filter` (string, optional) — Filter for which tests to run

**Example call:**
```json
{
  "name": "unity_run_test",
  "arguments": {
    "project_path": "/opt/mem20/VRTestProject",
    "test_filter": "All"
  }
}
```

**When to use it:** To verify Unity project functionality.

---

### `unity_generate_asmdef`

**What it does:** Generates an Assembly Definition file for Unity project organization.

**Input schema:**
- `name` (string, required) — Assembly name
- `project_path` (string, required) — Path to Unity project

**Example call:**
```json
{
  "name": "unity_generate_asmdef",
  "arguments": {
    "name": "Core",
    "project_path": "/opt/mem20/VRTestProject"
  }
}
```

**When to use it:** To organize Unity project code into assemblies.

---

### `unity_validate_project`

**What it does:** Validates a Unity project for errors and issues.

**Input schema:**
- `project_path` (string, required) — Path to Unity project

**Output:** Validation report with any errors found.

**Example call:**
```json
{
  "name": "unity_validate_project",
  "arguments": { "project_path": "/opt/mem20/VRTestProject" }
}
```

**When to use it:** To check a Unity project for issues before building.

---

## Domain 11: A2A Tools (5 tools) — Inter-Agent Communication

### `a2a_list`

**What it does:** Lists all configured A2A peer agents and their status.

**Input schema:** None.

**Output:** List of peer agents with capabilities, status, and connection info.

**Example call:**
```json
{ "name": "a2a_list", "arguments": {} }
```

**When to use it:** To discover what agents are available to communicate with.

---

### `a2a_call`

**What it does:** Sends a natural-language task to a remote A2A agent.

**Input schema:**
- `agent` (string, required) — Name of the peer agent
- `message` (string, required) — Task message

**Output:** Agent response to the task.

**Example call:**
```json
{
  "name": "a2a_call",
  "arguments": {
    "agent": "coach",
    "message": "Review the mem20 documentation status"
  }
}
```

**When to use it:** To delegate work to another agent.

---

### `a2a_discover`

**What it does:** Fetches a peer agent's Agent Card (capabilities, status, configuration).

**Input schema:**
- `agent` (string, required) — Agent name

**Output:** Agent Card with full capabilities and metadata.

**Example call:**
```json
{
  "name": "a2a_discover",
  "arguments": { "agent": "qamaster" }
}
```

**When to use it:** To get detailed information about an agent before calling it.

---

### `a2a_history`

**What it does:** Recalls a persisted A2A conversation transcript by context ID.

**Input schema:**
- `context_id` (string, required) — Conversation context ID
- `limit` (integer, optional) — Max messages to retrieve

**Output:** Full conversation transcript.

**Example call:**
```json
{
  "name": "a2a_history",
  "arguments": { "context_id": "conv_001", "limit": 20 }
}
```

**When to use it:** To review past conversations with another agent.

---

### `a2a_orchestrate`

**What it does:** Fan-out a task to multiple peer agents by capability.

**Input schema:**
- `capability` (string, required) — Capability to filter peers by
- `message` (string, required) — Task message

**Output:** Responses from all matching agents.

**Example call:**
```json
{
  "name": "a2a_orchestrate",
  "arguments": {
    "capability": "documentation",
    "message": "Document the A2A system"
  }
}
```

**When to use it:** To broadcast a task to all agents with a specific capability.

---

## Domain 12: Filesystem Tools (3 tools)

### `fs_read`

**What it does:** Reads a file from the filesystem with encoding detection and line numbers.

**Input schema:**
- `path` (string, required) — File path
- `offset` (integer, optional) — Line offset
- `limit` (integer, optional) — Max lines to read

**Example call:**
```json
{
  "name": "fs_read",
  "arguments": {
    "path": "/opt/mem20/mem20/memory.py",
    "offset": 1,
    "limit": 50
  }
}
```

**When to use it:** To read source files or any file on disk.

---

### `fs_write`

**What it does:** Writes content to a file with atomic write support.

**Input schema:**
- `path` (string, required) — File path
- `content` (string, required) — Content to write

**Output:** Confirmation with bytes written and file path.

**Example call:**
```json
{
  "name": "fs_write",
  "arguments": {
    "path": "/opt/mem20/docs/05-complete-tools-reference.md",
    "content": "# mem20 Complete Tools Reference\n..."
  }
}
```

**When to use it:** To create or overwrite files.

---

### `fs_list`

**What it does:** Lists contents of a directory.

**Input schema:**
- `path` (string, optional, default `"."`) — Directory path

**Output:** List of files and directories with sizes and timestamps.

**Example call:**
```json
{
  "name": "fs_list",
  "arguments": { "path": "/opt/mem20/docs" }
}
```

**When to use it:** To browse the filesystem.

---

## Domain 13: Enhanced Memory Tools (11 tools)

These are advanced memory operations beyond the core tools.

### `memory_graph_traverse`

**What it does:** Traverses the memory knowledge graph with multi-hop entity resolution.

**Input schema:**
- `entity` (string, required) — Starting entity
- `hops` (integer, optional) — Number of hops
- `max_results` (integer, optional) — Maximum results

**Example call:**
```json
{
  "name": "memory_graph_traverse",
  "arguments": { "entity": "mem20", "hops": 3, "max_results": 20 }
}
```

---

### `memory_consolidate`

**What it does:** Auto-merges similar memories to reduce redundancy.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_consolidate", "arguments": {} }
```

---

### `memory_decay`

**What it does:** Applies time-based decay to memory relevance — older memories become less relevant.

**Input schema:**
- `rate` (number, optional) — Decay rate

**Example call:**
```json
{
  "name": "memory_decay",
  "arguments": { "rate": 0.1 }
}
```

---

### `memory_reinforce`

**What it does:** Boosts importance of a memory.

**Input schema:**
- `fact_id` (string, required) — Fact ID to reinforce
- `boost` (number, optional) — Boost amount

**Example call:**
```json
{
  "name": "memory_reinforce",
  "arguments": { "fact_id": "42", "boost": 0.5 }
}
```

---

### `memory_timeline`

**What it does:** Views memories in chronological order.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_timeline", "arguments": {} }
```

---

### `memory_triggers`

**What it does:** Lists memory triggers — conditions that prompt automatic recall.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_triggers", "arguments": {} }
```

---

### `memory_context_window`

**What it does:** Manages the active context window — what's currently in working memory.

**Input schema:**
- `operation` (string, required) — `"store"`, `"retrieve"`, `"clear"`
- `content` (string, optional) — Content to store

**Example call:**
```json
{
  "name": "memory_context_window",
  "arguments": { "operation": "store", "content": "Remember: use 3 parallel max" }
}
```

---

### `memory_cluster`

**What it does:** Groups related memories into clusters.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_cluster", "arguments": {} }
```

---

### `memory_export`

**What it does:** Exports all memories to a portable format for backup or transfer.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_export", "arguments": {} }
```

---

### `memory_import`

**What it does:** Imports memories from a portable format.

**Input schema:**
- `file_path` (string, required) — Path to import file

**Example call:**
```json
{
  "name": "memory_import",
  "arguments": { "file_path": "/tmp/mem20_backup.json" }
}
```

---

### `memory_stats`

**What it does:** Returns detailed memory statistics including counts, trust scores, and categories distribution.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_stats", "arguments": {} }
```

---

## Domain 14: Database Tools (9 tools)

### `db_query`

**What it does:** Executes a SQL query on a database.

**Input schema:**
- `query` (string, required) — SQL query
- `database` (string, optional) — Database name

**Example call:**
```json
{
  "name": "db_query",
  "arguments": { "query": "SELECT * FROM memories WHERE trust > 0.5" }
}
```

---

### `db_schema`

**What it does:** Inspects database schema — tables, columns, indexes.

**Input schema:**
- `database` (string, optional) — Database name

**Example call:**
```json
{ "name": "db_schema", "arguments": {} }
```

---

### `db_list_tables`

**What it does:** Lists all tables in a database.

**Input schema:** None.

**Example call:**
```json
{ "name": "db_list_tables", "arguments": {} }
```

---

### `db_insert`

**What it does:** Inserts data into a database table.

**Input schema:**
- `table` (string, required) — Table name
- `data` (object, required) — Data to insert

**Example call:**
```json
{
  "name": "db_insert",
  "arguments": { "table": "facts", "data": { "content": "test fact" } }
}
```

---

### `db_update`

**What it does:** Updates data in a database table.

**Input schema:**
- `table` (string, required) — Table name
- `data` (object, required) — New data
- `where` (string, required) — WHERE clause

**Example call:**
```json
{
  "name": "db_update",
  "arguments": {
    "table": "facts",
    "data": { "trust": 0.9 },
    "where": "id = 42"
  }
}
```

---

### `db_delete`

**What it does:** Deletes data from a database table.

**Input schema:**
- `table` (string, required) — Table name
- `where` (string, required) — WHERE clause

**Example call:**
```json
{
  "name": "db_delete",
  "arguments": { "table": "facts", "where": "id = 42" }
}
```

---

### `db_create_table`

**What it does:** Creates a new table in the database.

**Input schema:**
- `table` (string, required) — Table name
- `schema` (string, required) — Column definitions

**Example call:**
```json
{
  "name": "db_create_table",
  "arguments": {
    "table": "new_facts",
    "schema": "id INTEGER PRIMARY KEY, content TEXT, trust REAL"
  }
}
```

---

### `db_backup`

**What it does:** Creates a backup of the database.

**Input schema:**
- `database` (string, optional) — Database name
- `output_path` (string, optional) — Backup file path

**Example call:**
```json
{
  "name": "db_backup",
  "arguments": { "output_path": "/tmp/mem20_backup.sql" }
}
```

---

### `db_redis_command`

**What it does:** Executes a Redis command against the Redis instance.

**Input schema:**
- `command` (string, required) — Redis command string
- `args` (array, optional) — Command arguments

**Example call:**
```json
{
  "name": "db_redis_command",
  "arguments": { "command": "GET", "args": ["mem20:cache:key"] }
}
```

---

## Domain 15: Communication Tools (9 tools)

### `comm_send_email`

**What it does:** Sends an email via SMTP.

**Input schema:**
- `to` (string, required) — Recipient email
- `subject` (string, required) — Email subject
- `body` (string, required) — Email body
- `smtp_server` (string, optional) — SMTP server address

**Example call:**
```json
{
  "name": "comm_send_email",
  "arguments": {
    "to": "jayson@example.com",
    "subject": "mem20 docs complete",
    "body": "All documentation has been generated."
  }
}
```

---

### `comm_read_email`

**What it does:** Reads emails from an IMAP inbox.

**Input schema:**
- `server` (string, optional) — IMAP server
- `folder` (string, optional) — Mail folder

**Example call:**
```json
{
  "name": "comm_read_email",
  "arguments": { "server": "imap.gmail.com" }
}
```

---

### `comm_slack_message`

**What it does:** Sends a message to a Slack channel or user.

**Input schema:**
- `channel` (string, required) — Slack channel
- `message` (string, required) — Message text
- `webhook_url` (string, optional) — Slack webhook URL

**Example call:**
```json
{
  "name": "comm_slack_message",
  "arguments": {
    "channel": "#mem20",
    "message": "Documentation batch completed"
  }
}
```

---

### `comm_discord_message`

**What it does:** Sends a message to a Discord channel via webhook.

**Input schema:**
- `webhook_url` (string, required) — Discord webhook URL
- `message` (string, required) — Message text
- `channel` (string, optional) — Channel name

**Example call:**
```json
{
  "name": "comm_discord_message",
  "arguments": {
    "webhook_url": "https://discord.com/api/webhooks/...",
    "message": "mem20 system check complete"
  }
}
```

---

### `comm_telegram_message`

**What it does:** Sends a message via Telegram bot.

**Input schema:**
- `chat_id` (string, required) — Telegram chat ID
- `message` (string, required) — Message text
- `bot_token` (string, optional) — Telegram bot token

**Example call:**
```json
{
  "name": "comm_telegram_message",
  "arguments": {
    "chat_id": "123456789",
    "message": "mem20 docs finished"
  }
}
```

---

### `comm_sms_send`

**What it does:** Sends an SMS via Twilio.

**Input schema:**
- `to` (string, required) — Phone number
- `message` (string, required) — SMS text
- `account_sid` (string, optional) — Twilio account SID
- `auth_token` (string, optional) — Twilio auth token

**Example call:**
```json
{
  "name": "comm_sms_send",
  "arguments": {
    "to": "+1234567890",
    "message": "mem20 system operational"
  }
}
```

---

### `comm_push_notify`

**What it does:** Sends a push notification.

**Input schema:**
- `device_token` (string, required) — Push device token
- `message` (string, required) — Notification text
- `platform` (string, optional) — `"ios"` or `"android"`

**Example call:**
```json
{
  "name": "comm_push_notify",
  "arguments": {
    "device_token": "abc123",
    "message": "mem20 task complete"
  }
}
```

---

### `comm_calendar_invite`

**What it does:** Sends a calendar invite.

**Input schema:**
- `attendees` (array, required) — Email addresses
- `title` (string, required) — Event title
- `start_time` (string, required) — Start time (ISO 8601)
- `end_time` (string, required) — End time
- `description` (string, optional) — Event description

**Example call:**
```json
{
  "name": "comm_calendar_invite",
  "arguments": {
    "attendees": ["jayson@example.com"],
    "title": "mem20 review meeting",
    "start_time": "2026-09-07T10:00:00Z",
    "end_time": "2026-09-07T11:00:00Z"
  }
}
```

---

### `comm_contact_manage`

**What it does:** Manages contacts — add, update, delete, list.

**Input schema:**
- `action` (string, required, enum `["add"`, `"update"`, `"delete"`, `"list"]`)
- `contact` (object, optional) — Contact details

**Example call:**
```json
{
  "name": "comm_contact_manage",
  "arguments": {
    "action": "add",
    "contact": { "name": "Jayson", "email": "jayson@example.com" }
  }
}
```

---

## Domain 16: Development Tools (9 tools)

### `dev_execute_python`

**What it does:** Executes Python code in a sandboxed environment.

**Input schema:**
- `code` (string, required) — Python code to run
- `timeout` (integer, optional) — Execution timeout in seconds

**Example call:**
```json
{
  "name": "dev_execute_python",
  "arguments": {
    "code": "print('Hello from mem20')",
    "timeout": 30
  }
}
```

---

### `dev_execute_js`

**What it does:** Executes JavaScript code using Node.js.

**Input schema:**
- `code` (string, required) — JavaScript code
- `timeout` (integer, optional) — Timeout in seconds

**Example call:**
```json
{
  "name": "dev_execute_js",
  "arguments": { "code": "console.log('Hello from Node')", "timeout": 15 }
}
```

---

### `dev_execute_bash`

**What it does:** Executes a bash command.

**Input schema:**
- `command` (string, required) — Bash command
- `timeout` (integer, optional) — Timeout in seconds

**Example call:**
```json
{
  "name": "dev_execute_bash",
  "arguments": { "command": "ls -la /opt/mem20/docs", "timeout": 10 }
}
```

---

### `dev_lint_python`

**What it does:** Lints Python code using pylint or flake8.

**Input schema:**
- `file_path` (string, required) — Path to Python file
- `linter` (string, optional, default `"pylint"`) — Linter to use

**Example call:**
```json
{
  "name": "dev_lint_python",
  "arguments": { "file_path": "/opt/mem20/mem20/memory.py" }
}
```

---

### `dev_format_python`

**What it does:** Formats Python code using black or autopep8.

**Input schema:**
- `file_path` (string, required) — Path to Python file
- `formatter` (string, optional, default `"black"`) — Formatter to use

**Example call:**
```json
{
  "name": "dev_format_python",
  "arguments": { "file_path": "/opt/mem20/mem20/memory.py" }
}
```

---

### `dev_search_code`

**What it does:** Searches code patterns in files using grep/ripgrep.

**Input schema:**
- `pattern` (string, required) — Search pattern (regex)
- `path` (string, optional) — Directory to search
- `file_glob` (string, optional) — File extension filter

**Example call:**
```json
{
  "name": "dev_search_code",
  "arguments": {
    "pattern": "def memory_store",
    "path": "/opt/mem20/mem20"
  }
}
```

---

### `dev_dependency_analyze`

**What it does:** Analyzes project dependencies for conflicts and security issues.

**Input schema:**
- `project_path` (string, required) — Path to project

**Example call:**
```json
{
  "name": "dev_dependency_analyze",
  "arguments": { "project_path": "/opt/mem20/mem20" }
}
```

---

### `dev_run_tests`

**What it does:** Runs test suites for a project.

**Input schema:**
- `project_path` (string, required) — Path to project
- `test_path` (string, optional) — Path to test files
- `test_command` (string, optional) — Custom test command

**Example call:**
```json
{
  "name": "dev_run_tests",
  "arguments": {
    "project_path": "/opt/mem20/mem20",
    "test_command": "python -m pytest test/"
  }
}
```

---

### `dev_api_test`

**What it does:** Tests an API endpoint with various HTTP methods.

**Input schema:**
- `url` (string, required) — API URL
- `method` (string, optional, default `"GET"`) — HTTP method
- `body` (object, optional) — Request body

**Example call:**
```json
{
  "name": "dev_api_test",
  "arguments": {
    "url": "http://localhost:8080/health",
    "method": "GET"
  }
}
```

---

## Domain 17: Search Tools (7 tools)

### `search_web`

**What it does:** Searches the web using DuckDuckGo, Bing, or Google.

**Input schema:**
- `query` (string, required) — Search query
- `limit` (integer, optional, default 5) — Max results
- `engine` (string, optional) — Search engine name

**Example call:**
```json
{
  "name": "search_web",
  "arguments": {
    "query": "mem20 memory system documentation",
    "limit": 5
  }
}
```

---

### `search_local`

**What it does:** Searches files and directories locally.

**Input schema:**
- `query` (string, required) — Search pattern
- `path` (string, optional) — Directory to search
- `file_glob` (string, optional) — File extension filter

**Example call:**
```json
{
  "name": "search_local",
  "arguments</arg_key>{
    "query": "memory_store",
    "path": "/opt/mem20/mem20"
  }
}
```

---

### `search_knowledge_base`

**What it does:** Searches mem20's own knowledge base (memory store).

**Input schema:**
- `query` (string, required) — Search query
- `limit` (integer, optional) — Max results

**Example call:**
```json
{
  "name": "search_knowledge_base",
  "arguments": { "query": "Altimator documentation status" }
}
```

---

### `search_images`

**What it does:** Searches for images on the web.

**Input schema:**
- `query` (string, required) — Image search query
- `limit` (integer, optional) — Max results

**Example call:**
```json
{
  "name": "search_images",
  "arguments": { "query": "mem20 architecture diagram", "limit": 3 }
}
```

---

### `search_news`

**What it does:** Searches for news articles.

**Input schema:**
- `query` (string, required) — News topic
- `limit` (integer, optional) — Max results

**Example call:**
```json
{
  "name": "search_news",
  "arguments": { "query": "AI memory systems", "limit": 5 }
}
```

---

### `search_academic`

**What it does:** Searches academic papers (arXiv, Semantic Scholar).

**Input schema:**
- `query` (string, required) — Academic paper topic
- `limit` (integer, optional) — Max results

**Example call:**
```json
{
  "name": "search_academic",
  "arguments": { "query": "persistent memory systems for AI agents", "limit": 5 }
}
```

---

### `search_code`

**What it does:** Searches for code snippets across repositories.

**Input schema:**
- `query` (string, required) — Code search query
- `language` (string, optional) — Programming language

**Example call:**
```json
{
  "name": "search_code",
  "arguments": { "query": "memory_store function Python" }
}
```

---

## Domain 18: Design Tools (7 tools)

### `design_image_generate`

**What it does:** Generates images using AI (DALL-E, Stable Diffusion).

**Input schema:**
- `prompt` (string, required) — Image generation prompt
- `style` (string, optional) — Art style
- `size` (string, optional) — Image dimensions

**Example call:**
```json
{
  "name": "design_image_generate",
  "arguments</arg_key>{
    "prompt": "A diagram of the mem20 memory system architecture",
    "style": "technical illustration"
  }
}
```

---

### `design_image_edit`

**What it does:** Edits images (resize, crop, rotate, filter).

**Input schema:**
- `image_path` (string, required) — Path to image
- `operation` (string, required, enum `["resize"`, `"crop"`, `"rotate"`, `"filter"]`)
- `parameters` (object, optional) — Operation-specific parameters

**Example call:**
```json
{
  "name": "design_image_edit",
  "arguments": {
    "image_path": "/tmp/render.png",
    "operation": "resize",
    "parameters": { "width": 800, "height": 600 }
  }
}
```

---

### `design_color_palette`

**What it does:** Generates color palettes.

**Input schema:**
- `base_color` (string, optional) — Starting color (hex)
- `scheme` (string, optional) — Palette scheme type
- `count` (integer, optional) — Number of colors

**Example call:**
```json
{
  "name": "design_color_palette",
  "arguments": { "scheme": "analogous", "count": 5 }
}
```

---

### `design_typography`

**What it does:** Typography tools and font pairing suggestions.

**Input schema:**
- `style` (string, optional) — Typography style
- `use_case` (string, optional) — What it's for

**Example call:**
```json
{
  "name": "design_typography",
  "arguments": { "use_case": "technical documentation" }
}
```

---

### `design_svg_generate`

**What it does:** Generates SVG graphics programmatically.

**Input schema:**
- `shape` (string, required) — Type of SVG shape
- `properties` (object, required) — SVG attributes

**Example call:**
```json
{
  "name": "design_svg_generate",
  "arguments": {
    "shape": "arrow",
    "properties": { "width": 100, "height": 50, "color": "#00ff00" }
  }
}
```

---

### `design_figma`

**What it does:** Interacts with Figma files and components.

**Input schema:**
- `action` (string, required, enum `["create"`, "read"`, `"update"`, `"delete"]`)
- `file_id` (string, optional) — Figma file ID
- `component_name` (string, optional) — Component name

**Example call:**
```json
{
  "name": "design_figma",
  "arguments": { "action": "read", "file_id": "figma_file_123" }
}
```

---

### `design_ui_component`

**What it does:** Generates HTML/CSS UI components.

**Input schema:**
- `component_type` (string, required) — Type of UI component
- `properties` (object, required) — Component properties

**Example call:**
```json
{
  "name": "design_ui_component",
  "arguments": {
    "component_type": "button",
    "properties": { "label": "Submit", "color": "blue", "size": "medium" }
  }
}
```

---

## Domain 19: Productivity Tools (10 tools)

### `prod_task_create`

**What it does:** Creates a new task or todo item.

**Input schema:**
- `title` (string, required) — Task title
- `description` (string, optional) — Task description
- `priority` (string, optional, default `"medium"`) — Priority level
- `due_date` (string, optional) — Due date (ISO 8601)

**Example call:**
```json
{
  "name": "prod_task_create",
  "arguments": {
    "title": "Complete mem20 docs",
    "description": "Write feature-by-feature documentation for all 602 tools",
    "priority": "high",
    "due_date": "2026-09-07"
  }
}
```

---

### `prod_task_list`

**What it does:** Lists all tasks with optional filters.

**Input schema:**
- `filter` (string, optional) — Filter criteria
- `priority` (string, optional) — Filter by priority
- `status` (string, optional) — Filter by status

**Example call:**
```json
{ "name": "prod_task_list", "arguments": { "priority": "high" } }
```

---

### `prod_task_update`

**What it does:** Updates an existing task.

**Input schema:**
- `task_id` (string, required) — Task identifier
- `title` (string, optional) — New title
- `status` (string, optional) — New status
- `priority` (string, optional) — New priority

**Example call:**
```json
{
  "name": "prod_task_update",
  "arguments": {
    "task_id": "task_001",
    "status": "completed"
  }
}
```

---

### `prod_note_create`

**What it does:** Creates a new note.

**Input schema:**
- `title` (string, required) — Note title
- `content` (string, required) — Note content
- `tags` (array, optional) — Tags for the note

**Example call:**
```json
{
  "name": "prod_note_create",
  "arguments": {
    "title": "mem20 architecture notes",
    "content": "The server uses JSON-RPC over stdio...",
    "tags": ["architecture", "mem20"]
  }
}
```

---

### `prod_note_search`

**What it does:** Searches notes by content or tags.

**Input schema:**
- `query` (string, required) — Search query
- `tag` (string, optional) — Filter by tag

**Example call:**
```json
{
  "name": "prod_note_search",
  "arguments</arg_key>{
    "query": "mem20 memory",
    "tag": "architecture"
  }
}
```

---

### `prod_time_track`

**What it does:** Tracks time spent on a task.

**Input schema:**
- `task_id` (string, required) — Task identifier
- `action` (string, required, enum `["start"`, `"stop"`, `"pause"`, `"resume""])`) — Action

**Example call:**
```json
{
  "name": "prod_time_track",
  "arguments": { "task_id": "task_001", "action": "start" }
}
```

---

### `prod_habit_track`

**What it does:** Tracks daily habits and streaks.

**Input schema:**
- `habit_name` (string, required) — Habit name
- `action` (string, required, enum `["complete"`, `"query"`, `"reset"]`) — Action

**Example call:**
```json
{
  "name": "prod_habit_track",
  "arguments": { "habit_name": "daily review", "action": "complete" }
}
```

---

### `prod_goal_set`

**What it does:** Sets a goal with target and deadline.

**Input schema:**
- `goal` (string, required) — Goal description
- `target` (string, required) — Target state
- `deadline` (string, optional) — Deadline date

**Example call:**
```json
{
  "name": "prod_goal_set",
  "arguments</arg_key>{
    "goal": "Complete all mem20 documentation",
    "target": "All 146 domains documented",
    "deadline": "2026-09-15"
  }
}
```

---

### `prod_meeting_notes`

**What it does:** Creates structured meeting notes.

**Input schema:**
- `title` (string, required) — Meeting title
- `participants` (array, required) — Participant names
- `agenda` (array, required) — Meeting agenda items
- `decisions` (array, optional) — Decisions made

**Example call:**
```json
{
  "name": "prod_meeting_notes",
  "arguments": {
    "title": "mem20 documentation review",
    "participants": ["Jayson", "Coach"],
    "agenda": ["Review progress", "Set next milestones"]
  }
}
```

---

### `prod_project_create`

**What it does:** Creates a new project with phases and tasks.

**Input schema:**
- `name` (string, required) — Project name
- `description` (string, required) — Project description
- `phases` (array, required) — Project phases

**Example call:**
```json
{
  "name": "prod_project_create",
  "arguments": {
    "name": "mem20 docs v2",
    "description": "Complete documentation rewrite",
    "phases": ["Research", "Writing", "Review"]
  }
}
```

---

## Domain 20: Web Scraping Tools (8 tools)

### `scrape_page`

**What it does:** Scrapes a web page and extracts content.

**Input schema:**
- `url` (string, required) — URL to scrape
- `selector` (string, optional) — CSS selector for specific content

**Example call:**
```json
{
  "name": "scrape_page",
  "arguments": { "url": "https://mem20.ai/docs" }
}
```

---

### `scrape_dynamic`

**What it does:** Scrapes JavaScript-rendered pages using Playwright.

**Input schema:**
- `url` (string, required) — URL to scrape
- `wait_for` (string, optional) — Selector to wait for

**Example call:**
```json
{
  "name": "scrape_dynamic",
  "arguments</arg_key>{
    "url": "https://mem20.ai/dashboard",
    "wait_for": ".content-loaded"
  }
}
```

---

### `scrape_api`

**What it does:** Extracts data from a JSON/XML API.

**Input schema:**
- `url` (string, required) — API URL
- `headers` (object, optional) — HTTP headers
- `method` (string, optional, default `"GET"`) — HTTP method

**Example call:**
```json
{
  "name": "scrape_api",
  "arguments</arg_key>{
    "url": "https://api.mem20.ai/v1/status",
    "method": "GET"
  }
}
```

---

### `scrape_rss`

**What it does:** Parses an RSS or Atom feed.

**Input schema:**
- `url` (string, required) — RSS feed URL
- `limit` (integer, optional) — Max items to extract

**Example call:**
```json
{
  "name": "scrape_rss",
  "arguments": { "url": "https://mem20.ai/feed.xml", "limit": 10 }
}
```

---

### `scrape_sitemap`

**What it does:** Parses an XML sitemap.

**Input schema:**
- `url` (string, required) — Sitemap URL

**Example call:**
```json
{
  "name": "scrape_sitemap",
  "arguments": { "url": "https://mem20.ai/sitemap.xml" }
}
```

---

### `scrape_structured`

**What it does:** Extracts JSON-LD, microdata, and schema.org structured data.

**Input schema:**
- `url` (string, required) — URL to extract from
- `schema_type` (string, optional) — Schema.org type

**Example call:**
```json
{
  "name": "scrape_structured",
  "arguments": { "url": "https://mem20.ai/docs", "schema_type": "Article" }
}
```

---

### `scrape_forms`

**What it does:** Extracts form fields and structure from a web page.

**Input schema:**
- `url` (string, required) — URL containing forms

**Example call:**
```json
{
  "name": "scrape_forms",
  "arguments": { "url": "https://mem20.ai/contact" }
}
```

---

### `scrape_submit_form`

**What it does:** Submits a form on a web page programmatically.

**Input schema:**
- `url` (string, required) — Form URL
- `form_data` (object, required) — Form field values

**Example call:**
```json
{
  "name": "scrape_submit_form",
  "arguments": {
    "url": "https://mem20.ai/contact",
    "form_data": { "name": "Jayson", "email": "jayson@example.com", "message": "Hello" }
  }
}
```

---

## Domain 21: Version Control Tools (11 tools)

### `vcs_git_status`

**What it does:** Gets git repository status.

**Input schema:**
- `repo_path` (string, required) — Path to git repo

**Example call:**
```json
{
  "name": "vcs_git_status",
  "arguments": { "repo_path": "/opt/mem20/mem20" }
}
```

---

### `vcs_git_log`

**What it does:** Views git commit history.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `limit` (integer, optional, default 10) — Max commits to show
- `branch` (string, optional) — Branch to query

**Example call:**
```json
{
  "name": "vcs_git_log",
  "arguments": { "repo_path": "/opt/mem20/mem20", "limit": 20 }
}
```

---

### `vcs_git_diff`

**What it does:** Views git diff between commits or branches.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `commit1` (string, required) — First commit/branch
- `commit2` (string, optional) — Second commit/branch

**Example call:**
```json
{
  "name": "vcs_git_diff",
  "arguments": { "repo_path": "/opt/mem20/mem20", "commit1": "HEAD~5", "commit2": "HEAD" }
}
```

---

### `vcs_git_commit`

**What it does:** Stages and commits changes.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `message` (string, required) — Commit message
- `all` (boolean, optional, default `true`) — Stage all files

**Example call:**
```json
{
  "name": "vcs_git_commit",
  "arguments": {
    "repo_path": "/opt/mem20/mem20",
    "message": "Add complete tools documentation"
  }
}
```

---

### `vcs_git_branch`

**What it does:** Lists, creates, or deletes branches.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `action` (string, required, enum `["list"`, `"create"`, `"delete"]`) — Action
- `branch_name` (string, optional) — Branch name

**Example call:**
```json
{
  "name": "vcs_git_branch",
  "arguments": { "repo_path": "/opt/mem20/mem20", "action": "list" }
}
```

---

### `vcs_git_remote`

**What it does:** Push, pull, fetch operations.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `action` (string, required, enum `["push"`, `"pull"`, `"fetch"]`) — Action
- `remote` (string, optional) — Remote name

**Example call:**
```json
{
  "name": "vcs_git_remote",
  "arguments": { "repo_path": "/opt/mem20/mem20", "action": "push" }
}
```

---

### `vcs_git_stash`

**What it does:** Stashes or applies stashed changes.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `action` (string, required, enum `["stash"`, `"apply"`, `"list"`, `"drop"]`) — Action

**Example call:**
```json
{
  "name": "vcs_git_stash",
  "arguments": { "repo_path": "/opt/mem20/mem20", "action": "stash" }
}
```

---

### `vcs_git_tag`

**What it does:** Creates or lists git tags.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `action` (string, required) — `"create"`, `"list"`, `"delete"`
- `tag_name` (string, optional) — Tag name

**Example call:**
```json
{
  "name": "vcs_git_tag",
  "arguments</arg_key>{
    "repo_path": "/opt/mem20/mem20",
    "action": "create",
    "tag_name": "v2.0"
  }
}
```

---

### `vcs_git_blame`

**What it does:** Shows git blame for a file — who wrote each line and when.

**Input schema:**
- `repo_path` (string, required) — Path to git repo
- `file_path` (string, required) — File to blame

**Example call:**
```json
{
  "name": "vcs_git_blame",
  "arguments": { "repo_path": "/opt/mem20/mem20", "file_path": "memory.py" }
}
```

---

### `vcs_github_issue`

**What it does:** Creates, lists, or manages GitHub issues.

**Input schema:**
- `action` (string, required) — `"create"`, `"list"`, `"close"`
- `repo` (string, required) — GitHub repo
- `title` (string, optional) — Issue title
- `body` (string, optional) — Issue body

**Example call:**
```json
{
  "name": "vcs_github_issue",
  "arguments": {
    "action": "create",
    "repo": "bythewayz66-glitch/mem20",
    "title": "Add tool documentation",
    "body": "Need comprehensive docs for all 602 tools"
  }
}
```

---

### `vcs_github_pr`

**What it does:** Creates, lists, or manages GitHub pull requests.

**Input schema:**
- `action` (string, required) — `"create"`, `"list"`, `"merge"`
- `repo` (string, required) — GitHub repo
- `title` (string, optional) — PR title
- `body` (string, optional) — PR body

**Example call:**
```json
{
  "name": "vcs_github_pr",
  "arguments": {
    "action": "create",
    "repo": "bythewayz66-glitch/mem20",
    "title": "Add comprehensive tools reference docs",
    "body": "Feature-by-feature documentation for all mem20 tools"
  }
}
```

---

## Domain 22: Cloud Service Tools (9 tools)

### `cloud_aws_s3`

**What it does:** Upload, download, list S3 objects.

**Input schema:**
- `action` (string, required, enum `["upload"`, `"download"`, `"list"`, `"delete"]`)
- `bucket` (string, required) — S3 bucket name
- `key` (string, optional) — Object key
- `file_path` (string, optional) — Local file path

**Example call:**
```json
{
  "name": "cloud_aws_s3",
  "arguments": {
    "action": "list",
    "bucket": "mem20-docs"
  }
}
```

---

### `cloud_aws_ec2`

**What it does:** Manages EC2 instances.

**Input schema:**
- `action` (string, required, enum `["start"`, `"stop"`, `"restart"`, `"describe"]`)
- `instance_id` (string, optional) — Instance ID

**Example call:**
```json
{
  "name": "cloud_aws_ec2",
  "arguments": { "action": "describe" }
}
```

---

### `cloud_aws_lambda`

**What it does:** Invokes or lists Lambda functions.

**Input schema:**
- `action` (string, required, enum `["invoke"`, `"list"`, `"create"`)
- `function_name` (string, required) — Lambda function name

**Example call:**
```json
{
  "name": "cloud_aws_lambda",
  "arguments": { "action": "list" }
}
```

---

### `cloud_gcp_storage`

**What it does:** Upload, download, list GCS objects.

**Input schema:**
- `action` (string, required)
- `bucket` (string, required)
- `file_path` (string, optional)

**Example call:**
```json
{
  "name": "cloud_gcp_storage",
  "arguments</arg_key>{
    "action": "list",
    "bucket": "mem20-gcp"
  }
}
```

---

### `cloud_azure_blob`

**What it does:** Upload, download, list Azure blobs.

**Input schema:**
- `action` (string, required)
- `container` (string, required)
- `blob_name` (string, optional)

**Example call:**
```json
{
  "name": "cloud_azure_blob",
  "arguments</arg_key>{
    "action": "list",
    "container": "mem20-azure"
  }
}
```

---

### `cloud_digitalocean_droplet`

**What it does:** Manages DigitalOcean Droplets.

**Input schema:**
- `action` (string, required) — `"create"`, `"list"`, `"delete"`, `"restart"`
- `droplet_id` (string, optional) — Droplet ID

**Example call:**
```json
{
  "name": "cloud_digitalocean_droplet",
  "arguments": { "action": "list" }
}
```

---

### `cloud_docker`

**What it does:** Manages Docker containers, images, volumes.

**Input schema:**
- `action` (string, required) — `"ps"`, `"images"`, `"build"`, `"run"`, `"stop"`, `"rm"`
- `image` (string, optional) — Docker image name
- `options` (object, optional) — Docker options

**Example call:**
```json
{
  "name": "cloud_docker",
  "arguments": { "action": "ps" }
}
```

---

### `cloud_heroku`

**What it does:** Manages Heroku apps and deployments.

**Input schema:**
- `action` (string, required) — `"list"`, `"create"`, `"deploy"`, `"logs"`
- `app_name` (string, optional) — App name

**Example call:**
```json
{
  "name": "cloud_heroku",
  "arguments": { "action": "logs", "app_name": "mem20" }
}
```

---

### `cloud_k8s`

**What it does:** Manages Kubernetes clusters.

**Input schema:**
- `action` (string, required) — `"get"`, `"apply"`, `"delete"`, `"describe"`
- `resource` (string, optional) — Resource type

**Example call:**
```json
{
  "name": "cloud_k8s",
  "arguments": { "action": "get", "resource": "pods" }
}
```

---

## Domain 23: Cloud Storage Tools (8 tools)

### `cloudstorage_upload`

**What it does:** Uploads a file to cloud storage (S3, GCS, Azure, R2).

**Input schema:**
- `file_path` (string, required) — Local file path
- `destination` (string, required) — Destination path in cloud
- `provider` (string, optional) — Cloud provider

**Example call:**
```json
{
  "name": "cloudstorage_upload",
  "arguments": {
    "file_path": "/opt/mem20/docs/05-complete-tools-reference.md",
    "destination": "docs/05-tools.md"
  }
}
```

---

### `cloudstorage_download`

**What it does:** Downloads a file from cloud storage.

**Input schema:**
- `source` (string, required) — Source path in cloud
- `destination` (string, required) — Local file path

**Example call:**
```json
{
  "name": "cloudstorage_download",
  "arguments": {
    "source": "docs/05-tools.md",
    "destination": "/tmp/05-tools.md"
  }
}
```

---

### `cloudstorage_list`

**What it does:** Lists objects in a cloud storage bucket.

**Input schema:**
- `bucket` (string, required) — Bucket name
- `prefix` (string, optional) — Path prefix
- `provider` (string, optional) — Cloud provider

**Example call:**
```json
{
  "name": "cloudstorage_list",
  "arguments": { "bucket": "mem20-docs", "prefix": "docs/" }
}
```

---

### `cloudstorage_delete`

**What it does:** Deletes an object from cloud storage.

**Input schema:**
- `source` (string, required) — Object path
- `provider` (string, optional) — Cloud provider

**Example call:**
```json
{
  "name": "cloudstorage_delete",
  "arguments": { "source": "docs/old-file.md" }
}
```

---

### `cloudstorage_copy`

**What it does:** Copies an object between buckets or providers.

**Input schema:**
- `source` (string, required) — Source path
- `destination` (string, required) — Destination path

**Example call:**
```json
{
  "name": "cloudstorage_copy",
  "arguments": {
    "source": "docs/05-tools.md",
    "destination": "backup/05-tools.md"
  }
}
```

---

### `cloudstorage_sync`

**What it does:** Syncs a local directory with cloud storage using rclone.

**Input schema:**
- `local_path` (string, required) — Local directory
- `remote_path` (string, required) — Remote path
- `direction` (string, optional, default `"upload"`) — `"upload"` or `"download"`

**Example call:**
```json
{
  "name": "cloudstorage_sync",
  "arguments</arg_key>{
    "local_path": "/opt/mem20/docs",
    "remote_path": "mem20-docs:docs",
    "direction": "upload"
  }
}
```

---

### `cloudstorage_metadata`

**What it does:** Gets metadata for a cloud storage object.

**Input schema:**
- `source` (string, required) — Object path
- `provider` (string, optional) — Cloud provider

**Example call:**
```json
{
  "name": "cloudstorage_metadata",
  "arguments": { "source": "docs/05-tools.md" }
}
```

---

### `cloudstorage_presigned_url`

**What it does:** Generates a presigned URL for temporary access.

**Input schema:**
- `source` (string, required) — Object path
- `expiry` (integer, optional, default 3600) — URL expiry in seconds
- `provider` (string, optional) — Cloud provider

**Example call:**
```json
{
  "name": "cloudstorage_presigned_url",
  "arguments": { "source": "docs/05-tools.md", "expiry": 1800 }
}
```

---

## Domain 24: Marketing Tools (9 tools)

### `mkt_seo_analyze`

**What it does:** Analyzes SEO metrics for a URL.

**Input schema:**
- `url` (string, required) — URL to analyze

**Example call:**
```json
{
  "name": "mkt_seo_analyze",
  "arguments": { "url": "https://mem20.ai/docs" }
}
```

---

### `mkt_social_post`

**What it does:** Posts to social media platforms.

**Input schema:**
- `platform` (string, required) — Platform name
- `message` (string, required) — Post content
- `url` (string, optional) — URL to include

**Example call:**
```json
{
  "name": "mkt_social_post",
  "arguments": {
    "platform": "twitter",
    "message": "mem20 complete tools reference is now available!"
  }
}
```

---

### `mkt_social_analytics`

**What it does:** Gets social media analytics.

**Input schema:**
- `platform` (string, required) — Platform
- `timeframe` (string, optional) — Time period

**Example call:**
```json
{
  "name": "mkt_social_analytics",
  "arguments": { "platform": "twitter", "timeframe": "7d" }
}
```

---

### `mkt_email_campaign`

**What it does:** Creates and sends email campaigns.

**Input schema:**
- `subject` (string, required) — Email subject
- `content` (string, required) — Email body
- `recipients` (array, required) — Email addresses

**Example call:**
```json
{
  "name": "mkt_email_campaign",
  "arguments": {
    "subject": "mem20 docs are complete",
    "content": "The full tools reference is now available.",
    "recipients": ["jayson@example.com"]
  }
}
```

---

### `mkt_content_generate`

**What it does:** Generates marketing content (blog, ad copy, social posts).

**Input schema:**
- `type` (string, required, enum `"blog"`, `"ad_copy"`, `"social_post"`) — Content type
- `topic` (string, required) — Content topic
- `tone` (string, optional) — Tone

**Example call:**
```json
{
  "name": "mkt_content_generate",
  "arguments": {
    "type": "blog",
    "topic": "mem20 MCP server architecture",
    "tone": "technical"
  }
}
```

---

### `mkt_ab_test`

**What it does:** Creates and manages A/B tests.

**Input schema:**
- `test_name` (string, required) — Test name
- `variants` (array, required) — Test variants
- `metric` (string, optional) — Success metric

**Example call:**
```json
{
  "name": "mkt_ab_test",
  "arguments</arg_key>{
    "test_name": "docs page layout",
    "variants": ["variant_a", "variant_b"],
    "metric": "time_on_page"
  }
}
```

---

### `mkt_analytics`

**What it does:** Gets marketing analytics.

**Input schema:**
- `source` (string, required) — Analytics source
- `timeframe` (string, optional) — Time period

**Example call:**
```json
{
  "name": "mkt_analytics",
  "arguments": { "source": "google_analytics", "timeframe": "30d" }
}
```

---

### `mkt_competitor_analysis`

**What it does:** Analyzes competitors' marketing strategies.

**Input schema:**
- `competitors` (array, required) — Competitor URLs
- `metrics` (array, optional) — Metrics to analyze

**Example call:**
```json
{
  "name": "mkt_competitor_analysis",
  "arguments": {
    "competitors": ["https://claude.ai", "https://openai.com"],
    "metrics": ["seo", "content_strategy"]
  }
}
```

---

### `mkt_hashtag_research`

**What it does:** Researches hashtags for social media.

**Input schema:**
- `topic` (string, required) — Topic to research
- `platform` (string, optional) — Platform

**Example call:**
```json
{
  "name": "mkt_hashtag_research",
  "arguments</arg_key>{
    "topic": "AI memory systems",
    "platform": "twitter"
  }
}
```

---

## Domain 25: Finance Tools (7 tools)

### `fin_stock_quote`

**What it does:** Gets stock price and market data.

**Input schema:**
- `symbol` (string, required) — Stock ticker symbol

**Example call:**
```json
{
  "name": "fin_stock_quote",
  "arguments</arg_key>{ "symbol": "AAPL" }
}
```

---

### `fin_crypto_price`

**What it does:** Gets cryptocurrency price data.

**Input schema:**
- `symbol` (string, required) — Crypto symbol (e.g., `"BTC"`)
- `currency` (string, optional, default `"USD"`) — Quote currency

**Example call:**
```json
{
  "name": "fin_crypto_price",
  "arguments": { "symbol": "BTC", "currency": "USD" }
}
```

---

### `fin_portfolio`

**What it does:** Manages an investment portfolio.

**Input schema:**
- `action` (string, required, enum `"view"`, `"add"`, `"remove"`, `"rebalance"`) — Action
- `assets` (array, optional) — Asset list

**Example call:**
```json
{
  "name": "fin_portfolio",
  "arguments": { "action": "view" }
}
```

---

### `fin_budget`

**What it does:** Manages a personal or project budget.

**Input schema:**
- `action` (string, required, enum `"create"`, `"view"`, `"update"`, `"analyze"`) — Action
- `category` (string, optional) — Budget category

**Example call:**
```json
{
  "name": "fin_budget",
  "arguments": { "action": "create", "category": "docs" }
}
```

---

### `fin_invoice`

**What it does:** Creates and manages invoices.

**Input schema:**
- `action` (string, required, enum `"create"`, `"list"`, `"send"`) — Action
- `client` (string, required) — Client name
- `amount` (number, required) — Invoice amount

**Example call:**
```json
{
  "name": "fin_invoice",
  "arguments</arg_key>{
    "action": "create",
    "client": "bythewayz66-glitch",
    "amount": 500
  }
}
```

---

### `fin_tax_calc`

**What it does:** Calculates income tax estimates.

**Input schema:**
- `income` (number, required) — Total income
- `filing_status` (string, optional, default `"single"`) — Filing status
- `deductions` (number, optional, default 0) — Deductions

**Example call:**
```json
{
  "name": "fin_tax_calc",
  "arguments": { "income": 100000, "filing_status": "single" }
}
```

---

### `fin_expense_track`

**What it does:** Tracks expenses.

**Input schema:**
- `action` (string, required, enum `"add"`, `"view"`, `"summary"`) — Action
- `amount` (number, optional) — Expense amount
- `category` (string, optional) — Category

**Example call:**
```json
{
  "name": "fin_expense_track",
  "arguments": { "action": "add", "amount": 50, "category": "tools" }
}
```

---

## Domain 26: Financial News & Design Tools (2 tools)

### `fin_financial_news`

**What it does:** Gets financial news articles.

**Input schema:**
- `category` (string, optional) — News category
- `limit` (integer, optional, default 5) — Max articles

**Example call:**
```json
{
  "name": "fin_financial_news",
  "arguments": { "category": "tech", "limit": 5 }
}
```

---

### `design_asset_optimize`

**What it does:** Optimizes images and assets for web use.

**Input schema:**
- `file_path` (string, required) — Asset file path
- `format` (string, optional) — Output format
- `quality` (integer, optional, default 80) — Quality level (1-100)

**Example call:**
```json
{
  "name": "design_asset_optimize",
  "arguments": {
    "file_path": "/tmp/render.png",
    "format": "webp",
    "quality": 75
  }
}
```

---

## Domain 27: Additional Enhanced Memory Tools (7 tools)

### `memory_import`

**What it does:** Imports memories from a portable format.

**Input schema:**
- `file_path` (string, required) — Path to import file

**Example call:**
```json
{
  "name": "memory_import",
  "arguments": { "file_path": "/tmp/backup.json" }
}
```

---

### `memory_context_window`

**What it does:** Manages active context window during reasoning.

**Input schema:**
- `operation` (string, required) — `"store"`, `"retrieve"`, `"clear"`
- `content` (string, optional) — Content

**Example call:**
```json
{
  "name": "memory_context_window",
  "arguments": { "operation": "store", "content": "Remember: 3 parallel max" }
}
```

---

### `memory_deduplicate`

**What it does:** Finds and removes duplicate memories.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_deduplicate", "arguments": {} }
```

---

### `memory_mood_tag`

**What it does:** Tags memories with emotional context.

**Input schema:**
- `fact_id` (string, required) — Fact ID
- `mood` (string, required) — Mood tag

**Example call:**
```json
{
  "name": "memory_mood_tag",
  "arguments": { "fact_id": "42", "mood": "positive" }
}
```

---

### `memory_triggers`

**What it does:** Lists memory triggers — conditions for automatic recall.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_triggers", "arguments": {} }
```

---

### `memory_cluster`

**What it does:** Groups related memories into clusters.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_cluster", "arguments": {} }
```

---

### `memory_stats`

**What it does:** Returns detailed memory statistics.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_stats", "arguments": {} }
```

---

### `memory_export`

**What it does:** Exports all memories to portable format.

**Input schema:** None.

**Example call:**
```json
{ "name": "memory_export", "arguments": {} }
```

---

## Complete Installation & Configuration Reference

### Installation Methods

**pip (Python):**
```bash
cd /opt/mem20/mem20
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
python mcp/mcp_server.py
```

**Docker:**
```bash
docker build -t mem20 .
docker run -p 8080:8080 -v mem20-store:/data mem20
```

**systemd:**
```bash
sudo ./install.sh --user $USER --dir /opt/mem20
sudo systemctl status mem20
```

### Environment Variables

| Variable | Default | Purpose |
|----------|---------|---------|
| `MEM20_STORE_PATH` | `~/.mem20/store` | Memory engine + store location |
| `MEM20_COG_PATH` | mem20 `cog/` dir | Cognitive engine location |
| `MEM20_LLM_BASE_URL` | `https://text.pollinations.ai/openai` | LLM endpoint (keyless) |
| `MEM20_LLM_MODEL` | `gpt-oss-20b` | Model name |
| `MEM20_LLM_API_KEY` / `NVAPI_KEY` / `NVIDIA_API_KEY` | — | Optional bearer token (keyed providers only) |
| `MEM20_HEALTH_PORT` | `8080` | HTTP health endpoint port |
| `MEM20_LOG_LEVEL` | `INFO` | Logging level |
| `MEM20_BLENDER_EXECUTABLE` | — | Path to Blender |
| `MEM20_UNITY_EXECUTABLE` | — | Path to Unity Editor |
| `MEM20_HEALTH_DISABLE` | — | Set to `1` to disable health endpoint |

### Connecting MCP Hosts

```bash
# Hermes Agent
hermes config set mcp.servers.mem20 '["python3", "/path/to/mem20/mcp/mcp_server.py"]'

# Claude Code / Cursor
claude mcp add mem20 -- python3 /path/to/mem20/mcp/mcp_server.py
```

### Health Endpoints

- `GET /health` — Service status
- `GET /ready` — Readiness probe
- `GET /metrics` — Tool counters, contamination rate, event taxonomy

### Transport / Protocol

- JSON-RPC 2.0 over stdio
- HTTP health server on port 8080 (configurable)
- `Mem20MCPServer` aggregates per-domain mixin classes
- Tool dispatch via `_execute_tool()` in `server.py`

---

## Complete Tool Count Summary

| Domain | Count | Tools |
|--------|-------|-------|
| Core Memory | 29 | memory_store, memory_recall, memory_probe, memory_reason, memory_status, memory_contradict, memory_related, memory_feedback, memory_simulate_store, memory_promote, memory_list_simulated, memory_quarantine_simulated, memory_audit_contamination, memory_epistemic_veto, memory_pin_block, memory_unpin_block, memory_list_pinned_blocks, memory_get_pinned_block, memory_auto_consolidate, memory_cluster, memory_timeline, memory_triggers, memory_mood_tag, memory_stats, memory_graph_traverse, memory_export, memory_import, memory_context_window, memory_deduplicate |
| Cognitive | 6 | cog_process, cog_chain, cog_reason, cog_plan, cog_reflect, cog_working_memory |
| Imagination | 8 | imagination_concept, imagination_visualize, imagination_prototype, imagination_critique, imagination_simulate, imagination_counterfactual, imagination_recombine, imagination_model |
| World Model | 8 | world_model_add_variable, world_model_add_rule, world_model_simulate, world_model_predict, world_model_get_state, world_model_reset, world_model_record_prediction, world_model_resolve_prediction |
| Self-Model | 3 | self_model_create, self_model_get, self_model_reflect |
| Affective | 6 | affective_set_value, affective_set_emotion, affective_add_goal, affective_update_preference, affective_evaluate, affective_get_state |
| Roadmap | 4 | roadmap_create, roadmap_list, roadmap_get, roadmap_update_phase |
| Thought Process | 8 | tot_reason, tot_modeling, tot_diagnose, reflexion, least_to_most, react_reason, beam_search, get_cognitive_tree_state |
| Blender | 7 | blender_create_object, blender_add_material, blender_set_camera, blender_render, blender_export_glb, blender_run_bpy, blender_clear_scene |
| Unity | 5 | unity_create_script, unity_build_project, unity_run_test, unity_generate_asmdef, unity_validate_project |
| A2A | 5 | a2a_list, a2a_call, a2a_discover, a2a_history, a2a_orchestrate |
| Filesystem | 3 | fs_read, fs_write, fs_list |
| Enhanced Memory | 11 | memory_graph_traverse, memory_consolidate, memory_decay, memory_reinforce, memory_timeline, memory_triggers, memory_context_window, memory_cluster, memory_export, memory_import, memory_stats |
| Database | 9 | db_query, db_schema, db_list_tables, db_insert, db_update, db_delete, db_create_table, db_backup, db_redis_command |
| Communication | 9 | comm_send_email, comm_read_email, comm_slack_message, comm_discord_message, comm_telegram_message, comm_sms_send, comm_push_notify, comm_calendar_invite, comm_contact_manage |
| Development | 9 | dev_execute_python, dev_execute_js, dev_execute_bash, dev_lint_python, dev_format_python, dev_search_code, dev_dependency_analyze, dev_run_tests, dev_api_test |
| Search | 7 | search_web, search_local, search_knowledge_base, search_images, search_news, search_academic, search_code |
| Design | 8 | design_image_generate, design_image_edit, design_color_palette, design_typography, design_svg_generate, design_figma, design_ui_component, design_asset_optimize |
| Productivity | 10 | prod_task_create, prod_task_list, prod_task_update, prod_note_create, prod_note_search, prod_time_track, prod_habit_track, prod_goal_set, prod_meeting_notes, prod_project_create |
| Web Scraping | 8 | scrape_page, scrape_dynamic, scrape_api, scrape_rss, scrape_sitemap, scrape_structured, scrape_forms, scrape_submit_form |
| Version Control | 11 | vcs_git_status, vcs_git_log, vcs_git_diff, vcs_git_commit, vcs_git_branch, vcs_git_remote, vcs_git_stash, vcs_git_tag, vcs_git_blame, vcs_github_issue, vcs_github_pr |
| Cloud Services | 9 | cloud_aws_s3, cloud_aws_ec2, cloud_aws_lambda, cloud_gcp_storage, cloud_azure_blob, cloud_digitalocean_droplet, cloud_docker, cloud_heroku, cloud_k8s |
| Cloud Storage | 8 | cloudstorage_upload, cloudstorage_download, cloudstorage_list, cloudstorage_delete, cloudstorage_copy, cloudstorage_sync, cloudstorage_metadata, cloudstorage_presigned_url |
| Marketing | 9 | mkt_seo_analyze, mkt_social_post, mkt_social_analytics, mkt_email_campaign, mkt_content_generate, mkt_ab_test, mkt_analytics, mkt_competitor_analysis, mkt_hashtag_research |
| Finance | 8 | fin_stock_quote, fin_crypto_price, fin_portfolio, fin_budget, fin_invoice, fin_tax_calc, fin_expense_track, fin_financial_news |
| **TOTAL (detailed subset)** | **208** | 200 unique in 25 summary groups; the generated catalog below lists all 602 tools across 146 domains |

<!-- BEGIN GENERATED COMPLETE CATALOG (scripts/surface_manifest.py --write) -->

## Complete Catalog — All 602 Tools Across 146 Domains

Generated by `scripts/surface_manifest.py --write` from the live
`tools/list` response cross-checked against the AST catalog. Do not
edit between the generated-catalog markers by hand; regenerate instead.
Descriptions and parameter names come from each tool's declaration;
a tool with no declared description is shown by its declared title.

### Domain `a2a` (5 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `a2a_call` | Send a natural-language task to a remote A2A agent | `agent`, `message`, `context_id`, `timeout` | `mcp/tools/a2a_tools.py` |
| `a2a_discover` | Fetch and summarize a peer agent's Agent Card (capabilities, status) | `agent` | `mcp/tools/a2a_tools.py` |
| `a2a_history` | Recall a persisted A2A conversation transcript by context ID | `context_id`, `limit` | `mcp/tools/a2a_tools.py` |
| `a2a_list` | List all configured A2A peer agents and their status | — | `mcp/tools/a2a_tools.py` |
| `a2a_orchestrate` | Fan-out a task to multiple peer agents by capability | `capability`, `message`, `mode` | `mcp/tools/a2a_tools.py` |

### Domain `agentz` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `agentz_ground` | Read grounded facts for a topic from memory_engine before an agent reasons. Simulated content is excluded by the engine. | `topic`, `k` | `mcp/tools/agentz_tools.py` |
| `agentz_review` | Review an answer against its brief using the wider estate: epistemic veto (mem20crewz), fidelity/divergence (mem20dreamz), AST lint (mem20verify), asset budget (mem20kilnz) and char-MLP perplexity (mem20corez). Returns a per-subsystem report. | `prompt`, `answer`, `topic`, `record` | `mcp/tools/agentz_tools.py` |
| `agentz_run` | Run one conversational turn through the mem20agentz AgentCore loop, then review the result with the estate's verifiers. | `prompt`, `profile`, `max_iter` | `mcp/tools/agentz_tools.py` |
| `agentz_status` | Report whether the mem20agentz agent platform is importable and which mem20 subsystems its grounded-turn pipeline wires to. | — | `mcp/tools/agentz_tools.py` |

### Domain `blender` (7 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `blender_add_material` | Add a Principled BSDF material to an object. OPTIONAL integration: Blender must be installed. | `object_name`, `color`, `metallic`, `roughness`, `emission_strength` | `mcp/tools/blender_tools.py` |
| `blender_clear_scene` | Delete all objects and materials, start with clean scene. OPTIONAL integration: Blender must be installed. | — | `mcp/tools/blender_tools.py` |
| `blender_create_object` | Create a primitive object in Blender (CUBE, SPHERE, CYLINDER, CONE, TORUS, PLANE, ICO_SPHERE). OPTIONAL integration: Blender must be installed. | `object_type`, `name`, `location`, `scale`, `rotation` | `mcp/tools/blender_tools.py` |
| `blender_export_glb` | Export the scene as GLB (for web/Unity/Three.js). OPTIONAL integration: Blender must be installed. | `filename` | `mcp/tools/blender_tools.py` |
| `blender_render` | Render the current Blender scene. OPTIONAL integration: Blender must be installed. | `filename`, `engine`, `samples`, `resolution` | `mcp/tools/blender_tools.py` |
| `blender_run_bpy` | Run arbitrary Blender Python (bpy) code. OPTIONAL integration: Blender must be installed. | `code` | `mcp/tools/blender_tools.py` |
| `blender_set_camera` | Create or move the main camera in Blender. OPTIONAL integration: Blender must be installed. | `location`, `target`, `lens` | `mcp/tools/blender_tools.py` |

### Domain `braid` (9 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `braid_hash` | Content-hash data with the braid core hash function. | `data` | `mcp/tools/braid_tools.py` |
| `braid_head` | Read the most recent node on the braid ledger. | — | `mcp/tools/braid_tools.py` |
| `braid_intent_submit` | Submit a signed intent node to the braid intent strand. | `desire`, `target`, `context`, `weight` | `mcp/tools/braid_tools.py` |
| `braid_intent_view` | Project the braid intent strand: submitted/open/resolved counts. | — | `mcp/tools/braid_tools.py` |
| `braid_prove` | Verify a node's provenance/precommit chain on the ledger. | `cid` | `mcp/tools/braid_tools.py` |
| `braid_read` | Read a node from the braid ledger by cid. | `cid` | `mcp/tools/braid_tools.py` |
| `braid_sign` | Show the bridge signer public key hex. | — | `mcp/tools/braid_tools.py` |
| `braid_status` | Show the braid ledger status: engine id, signer, head node, availability. | — | `mcp/tools/braid_tools.py` |
| `braid_write` | Commit a signed, proven node to the braid ledger (content-addressed). | `op`, `target`, `payload`, `cap`, `escalated_snapshot_cid` | `mcp/tools/braid_tools.py` |

### Domain `cloudservice` (10 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `cloud_aws_ec2` | Manage EC2 instances | `action`, `instance_id`, `region` | `mcp/tools/cloudservice_tools.py` |
| `cloud_aws_lambda` | Invoke or list Lambda functions | `action`, `function_name`, `payload`, `region` | `mcp/tools/cloudservice_tools.py` |
| `cloud_aws_s3` | Upload, download, list S3 objects | `action`, `bucket`, `key`, `local_path`, `region` | `mcp/tools/cloudservice_tools.py` |
| `cloud_azure_blob` | Upload, download, list Azure blobs | `action`, `container`, `blob_name`, `local_path` | `mcp/tools/cloudservice_tools.py` |
| `cloud_cloudflare_worker` | Deploy and manage Cloudflare Workers | `action`, `script_name`, `script_path` | `mcp/tools/cloudservice_tools.py` |
| `cloud_digitalocean_droplet` | Manage DigitalOcean Droplets | `action`, `droplet_id`, `name`, `size`, `region`, `image` | `mcp/tools/cloudservice_tools.py` |
| `cloud_docker` | Manage Docker containers and images | `action`, `container`, `image`, `dockerfile`, `ports`, `env` | `mcp/tools/cloudservice_tools.py` |
| `cloud_gcp_storage` | Upload, download, list GCS objects | `action`, `bucket`, `blob_name`, `local_path` | `mcp/tools/cloudservice_tools.py` |
| `cloud_heroku` | Manage Heroku apps | `action`, `app_name`, `config_vars` | `mcp/tools/cloudservice_tools.py` |
| `cloud_k8s` | Manage Kubernetes resources | `action`, `resource`, `namespace`, `name`, `manifest` | `mcp/tools/cloudservice_tools.py` |

### Domain `cloudstorage` (8 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `cloudstorage_copy` | Copy object between buckets or providers | `source_path`, `dest_path`, `source_provider`, `dest_provider`, `source_bucket`, `dest_bucket` | `mcp/tools/cloudstorage_tools.py` |
| `cloudstorage_delete` | Delete an object from cloud storage | `remote_path`, `provider`, `bucket` | `mcp/tools/cloudstorage_tools.py` |
| `cloudstorage_download` | Download a file from cloud storage | `remote_path`, `local_path`, `provider`, `bucket` | `mcp/tools/cloudstorage_tools.py` |
| `cloudstorage_list` | List objects in cloud storage bucket | `provider`, `bucket`, `prefix`, `limit` | `mcp/tools/cloudstorage_tools.py` |
| `cloudstorage_metadata` | Get metadata for a cloud storage object | `remote_path`, `provider`, `bucket` | `mcp/tools/cloudstorage_tools.py` |
| `cloudstorage_presigned_url` | Generate a presigned URL for temporary access | `remote_path`, `provider`, `bucket`, `expiry_seconds` | `mcp/tools/cloudstorage_tools.py` |
| `cloudstorage_sync` | Sync a local directory with cloud storage using rclone | `local_dir`, `remote`, `direction`, `dry_run` | `mcp/tools/cloudstorage_tools.py` |
| `cloudstorage_upload` | Upload a file to cloud storage (S3, GCS, Azure, R2) | `local_path`, `remote_path`, `provider`, `bucket`, `make_public` | `mcp/tools/cloudstorage_tools.py` |

### Domain `cognitive` (19 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `cog_chain` | Run a chain of cognitive operations | `steps`, `initial_context` | `mcp/cognitive_tools.py` |
| `cog_plan` | Explicit planning with hierarchical decomposition, resource estimation, and dependency tracking | `goal`, `horizon`, `constraints`, `resources`, `include_risk` | `mcp/cognitive_tools.py` |
| `cog_process` | Process a thought through mem20's cognitive engine | `thought`, `mode`, `context` | `mcp/cognitive_tools.py` |
| `cog_reason` | Structured multi-step reasoning with explicit working memory and metacognition | `problem`, `reasoning_type`, `depth`, `track_confidence`, `working_memory_limit` | `mcp/cognitive_tools.py` |
| `cog_reflect` | Metacognitive reflection - evaluate own thinking process, identify biases, improve future reasoning | `thought_process`, `outcome`, `focus` | `mcp/cognitive_tools.py` |
| `cog_working_memory` | Simulate working memory - hold, manipulate, and transform information chunks | `operation`, `items`, `transform_rule`, `capacity` | `mcp/cognitive_tools.py` |
| `corrigibility_capability_tier` | Set capability tier (read-only, read-write, admin) for corrigibility | `tier`, `actor` | `mcp/cognitive_tools.py` |
| `corrigibility_shutdown` | Initiate controlled shutdown with memory export | `reason`, `export_path`, `tier` | `mcp/cognitive_tools.py` |
| `imagination_concept` | Generate and explore creative concepts using memory + cognitive synthesis | `seed`, `mode`, `depth`, `constraints` | `mcp/cognitive_tools.py` |
| `imagination_counterfactual` | Counterfactual reasoning - explore 'what if' alternatives to past or present decisions | `factual_premise`, `counterfactual_change`, `depth`, `domains` | `mcp/cognitive_tools.py` |
| `imagination_critique` | Critique and refine a concept using adversarial cognitive evaluation | `concept`, `perspectives`, `refine` | `mcp/cognitive_tools.py` |
| `imagination_dream` | Free-form creative exploration: memory -> cognitive -> visualize -> prototype loop | `prompt`, `iterations`, `output_mode`, `memory_topics` | `mcp/cognitive_tools.py` |
| `imagination_model` | Mental modeling - build and query explicit mental models of systems, dynamics, and relationships | `system`, `model_type`, `query`, `variables` | `mcp/cognitive_tools.py` |
| `imagination_prototype` | Generate a Unity prototype from a concept | `concept`, `project_path`, `mechanic`, `complexity` | `mcp/cognitive_tools.py` |
| `imagination_recombine` | Creative recombination - blend concepts, transfer patterns across domains, generate novel combinations | `concepts`, `recombination_mode`, `num_outputs`, `constraint_domain` | `mcp/cognitive_tools.py` |
| `imagination_simulate` | Generative simulation - run mental simulations of scenarios with branching futures | `scenario`, `variables`, `steps`, `branching_factor`, `goal_state` | `mcp/cognitive_tools.py` |
| `imagination_visualize` | Create a 3D scene in Blender representing a concept | `concept`, `style`, `elements`, `animate` | `mcp/cognitive_tools.py` |
| `theory_of_mind_perspective` | Generate perspective-taking: 'what this looks like from X's knowledge/values' | `entity`, `topic`, `context` | `mcp/cognitive_tools.py` |
| `theory_of_mind_simulate` | Simulate another agent's knowledge, beliefs, and reasoning | `agent_model`, `scenario`, `depth` | `mcp/cognitive_tools.py` |

### Domain `communication` (9 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `comm_calendar_invite` | Create a calendar invite (.ics file) | `title`, `start_time`, `end_time`, `attendees`, `description`, `location` | `mcp/tools/communication_tools.py` |
| `comm_contact_manage` | Add, update, or search contacts | `action`, `name`, `email`, `phone`, `notes` | `mcp/tools/communication_tools.py` |
| `comm_discord_message` | Send a message to a Discord channel via webhook | `webhook_url`, `message`, `username`, `avatar_url` | `mcp/tools/communication_tools.py` |
| `comm_push_notify` | Send a push notification via Pushover or similar | `title`, `message`, `priority`, `service` | `mcp/tools/communication_tools.py` |
| `comm_read_email` | Read emails from IMAP inbox | `folder`, `limit`, `unread_only`, `search` | `mcp/tools/communication_tools.py` |
| `comm_send_email` | Send an email via SMTP | `to`, `subject`, `body`, `html`, `cc`, `bcc` | `mcp/tools/communication_tools.py` |
| `comm_slack_message` | Send a message to a Slack channel or user | `channel`, `message`, `thread_ts`, `blocks` | `mcp/tools/communication_tools.py` |
| `comm_sms_send` | Send an SMS via Twilio | `to`, `message`, `from_number` | `mcp/tools/communication_tools.py` |
| `comm_telegram_message` | Send a message via Telegram bot | `chat_id`, `message`, `parse_mode`, `bot_token` | `mcp/tools/communication_tools.py` |

### Domain `corez` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `corez_evaluate` | Evaluate a freshly built model on the built-in corpus and return real accuracy, perplexity and latency measured from execution. | `hidden`, `context_len`, `steps` | `mcp/tools/corez_tools.py` |
| `corez_infer` | Run real inference on the native character MLP tensor engine. Returns the generated continuation plus the real per-token logits shape and latency measured during the call. | `prompt`, `max_tokens`, `hidden`, `context_len` | `mcp/tools/corez_tools.py` |
| `corez_quantize` | Quantize a real tensor to int8/int4/fp16 and report the measured reconstruction error and compression ratio. The error is computed from the actual dequantized values, not estimated. | `rows`, `cols`, `dtype` | `mcp/tools/corez_tools.py` |
| `corez_wiring` | Prove mem20corez's cross-subsystem edges by calling each one: toolchest catalog, memory_engine pin_block, mem20kanbanz sha256, mem20ops declared_scripts, mem20cliz build_envelope, mem20verify discover_packages. Returns per-edge ok/result. | `root` | `mcp/tools/corez_tools.py` |

### Domain `crewz` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `crewz_govern` | Judge a crew output before it ships: AST lint (mem20verify), fidelity/divergence (mem20dreamz), asset budget (mem20kilnz) and corpus distance (mem20corez), grounded against memory_engine. Returns a per-subsystem report and a clear verdict. | `brief`, `output`, `topic`, `triangles`, `record` | `mcp/tools/crewz_tools.py` |
| `crewz_ground` | Read grounded facts a crew should know before it starts. Simulated content is excluded by memory_engine's firewall. | `topic`, `k` | `mcp/tools/crewz_tools.py` |
| `crewz_guard` | Run the crew's own epistemic veto over a set of fact ids: may a plan rest on these facts, given their labels. | `fact_ids`, `actor` | `mcp/tools/crewz_tools.py` |
| `crewz_status` | Report whether the mem20crewz crew runtime is importable and which mem20 subsystems its governor wires to. | — | `mcp/tools/crewz_tools.py` |

### Domain `database` (10 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `db_backup` | Create a backup of the database | `database`, `db_type`, `output_path` | `mcp/tools/database_tools.py` |
| `db_create_table` | Create a new table in the database | `table`, `columns`, `database`, `db_type` | `mcp/tools/database_tools.py` |
| `db_delete` | Delete data from a database table | `table`, `where`, `database`, `db_type` | `mcp/tools/database_tools.py` |
| `db_insert` | Insert data into a database table | `table`, `data`, `database`, `db_type` | `mcp/tools/database_tools.py` |
| `db_list_tables` | List all tables in the database | `database`, `db_type` | `mcp/tools/database_tools.py` |
| `db_mongo_find` | Query MongoDB collection | `collection`, `filter`, `projection`, `limit`, `mongo_url`, `database_name` | `mcp/tools/database_tools.py` |
| `db_query` | Execute a SQL query on a database | `query`, `database`, `db_type`, `params` | `mcp/tools/database_tools.py` |
| `db_redis_command` | Execute a Redis command | `command`, `args`, `redis_url` | `mcp/tools/database_tools.py` |
| `db_schema` | Inspect database schema (tables, columns, indexes) | `database`, `db_type`, `table` | `mcp/tools/database_tools.py` |
| `db_update` | Update data in a database table | `table`, `data`, `where`, `database`, `db_type` | `mcp/tools/database_tools.py` |

### Domain `design` (8 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `design_asset_optimize` | Optimize images and assets for web | `path`, `type`, `quality`, `max_width` | `mcp/tools/design_tools.py` |
| `design_color_palette` | Generate color palettes | `base_color`, `scheme`, `count` | `mcp/tools/design_tools.py` |
| `design_figma` | Interact with Figma files and components | `action`, `file_key`, `node_id` | `mcp/tools/design_tools.py` |
| `design_image_edit` | Edit images (resize, crop, rotate, filter) | `image_path`, `action`, `width`, `height`, `format`, `quality` | `mcp/tools/design_tools.py` |
| `design_image_generate` | Generate images using AI (DALL-E, Stable Diffusion) | `prompt`, `provider`, `size`, `style` | `mcp/tools/design_tools.py` |
| `design_svg_generate` | Generate SVG graphics programmatically | `type`, `width`, `height`, `fill`, `stroke`, `stroke_width`, `content` | `mcp/tools/design_tools.py` |
| `design_typography` | Typography tools and font pairing | `action`, `font`, `text`, `size` | `mcp/tools/design_tools.py` |
| `design_ui_component` | Generate HTML/CSS UI components | `component`, `style`, `theme`, `framework` | `mcp/tools/design_tools.py` |

### Domain `dev` (9 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `dev_api_test` | Test an HTTP API endpoint | `url`, `method`, `headers`, `body` | `mcp/tools/dev_tools.py` |
| `dev_dependency_analyze` | Analyze project dependencies (Python, Node.js, etc.) | `path`, `language` | `mcp/tools/dev_tools.py` |
| `dev_execute_bash` | Execute a bash command | `command`, `timeout`, `workdir` | `mcp/tools/dev_tools.py` |
| `dev_execute_js` | Execute JavaScript code using Node.js | `code`, `timeout` | `mcp/tools/dev_tools.py` |
| `dev_execute_python` | Execute Python code in a sandboxed environment | `code`, `timeout` | `mcp/tools/dev_tools.py` |
| `dev_format_python` | Format Python code using black or autopep8 | `code`, `formatter` | `mcp/tools/dev_tools.py` |
| `dev_lint_python` | Lint Python code using pylint or flake8 | `code`, `linter` | `mcp/tools/dev_tools.py` |
| `dev_run_tests` | Run project tests (pytest, jest, etc.) | `path`, `test_framework`, `test_pattern` | `mcp/tools/dev_tools.py` |
| `dev_search_code` | Search code patterns in files using grep/ripgrep | `pattern`, `path`, `file_pattern`, `context` | `mcp/tools/dev_tools.py` |

### Domain `dreamz` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `dreamz_estate` | Installed vs claimed vs phantom subsystems: what exists on disk versus what braid merely asserts. | — | `mcp/tools/dreamz_tools.py` |
| `dreamz_gate` | Judge a dream candidate before promotion: epistemic veto (mem20crewz), AST lint (mem20verify), asset budget (mem20kilnz) and corpus distance (mem20corez). Returns a per-subsystem report and a promotable verdict. | `seed`, `candidate`, `triangles`, `record` | `mcp/tools/dreamz_tools.py` |
| `dreamz_ground` | Read what the estate already knows about a seed from memory_engine, so a dream does not reinvent an existing tool. | `seed`, `k` | `mcp/tools/dreamz_tools.py` |
| `dreamz_status` | Report whether the mem20dreamz dream engine is importable and which mem20 subsystems its promotion gate wires to. | — | `mcp/tools/dreamz_tools.py` |

### Domain `edgefleet` (8 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `edgefleet_dispatch` | Place queued work. Returns the placement decision (score, components, alternatives, bottlenecks, confidence) plus energy, roaming and sleep peer judgements. | `workload_id`, `limit`, `store_path` | `mcp/tools/edgefleet_tools.py` |
| `edgefleet_doctor` | Probe the six fleet-specific peer subsystems (swarm, energy, device capability, hardware marketplace, roaming scheduler, sleep/wake) and report which are reachable. | `store_path` | `mcp/tools/edgefleet_tools.py` |
| `edgefleet_node_register` | Register a heterogeneous node. Returns swarm admission, device fit and hardware quote from the fleet-specific peer subsystems. | `node`, `store_path` | `mcp/tools/edgefleet_tools.py` |
| `edgefleet_nodes_list` | List registered fleet nodes with status, capacity and load. | `store_path` | `mcp/tools/edgefleet_tools.py` |
| `edgefleet_predict` | Forecast node fault risk over a horizon with drivers and recommendations. | `horizon_s`, `store_path` | `mcp/tools/edgefleet_tools.py` |
| `edgefleet_simulate` | Run the fleet's six end-to-end scenarios (success, malformed, disconnection, overload, provider loss, restart recovery) on a throwaway store. Does not affect the live store. | — | `mcp/tools/edgefleet_tools.py` |
| `edgefleet_status` | Report Edge Fleet Brain health, capacity, queue, energy and fault forecast. Read-only. Uses MEM20_EDGEFLEET_STORE or the default store. | `store_path` | `mcp/tools/edgefleet_tools.py` |
| `edgefleet_workload_submit` | Submit a workload. Validates before storing; idempotency_key replays the original workload. Returns compatible nodes and a roaming preview. | `workload`, `store_path` | `mcp/tools/edgefleet_tools.py` |

### Domain `eventstream` (5 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `stream_publish` | Publish a typed event to a stream, persist it to durable memory and announce it to the mem20 fleet. Returns the event, the memory id it was written under, and the gateway entry. Use the returned memory_topic with stream_recall to read it back. | `stream`, `type`, `payload`, `key`, `announce` | `mcp/tools/eventstream_tools.py` |
| `stream_recall` | Read back the events persisted for a stream, optionally narrowed to one event type. Returns the ledger rows the superhighway wrote, newest last. | `stream`, `type` | `mcp/tools/eventstream_tools.py` |
| `stream_report` | Operational report for a stream: event count, subscribers, throughput per minute, per-subscriber lag, plus the estate's measured inventory counts and memory-engine status. One call answers both 'is the stream healthy' and 'is the substrate healthy'. | `stream`, `window_s` | `mcp/tools/eventstream_tools.py` |
| `stream_search` | Answer a compound question about the stream by decomposing it into sub-retrievals. Use for questions that ask two things at once, e.g. 'what is the p95 latency and which partition is hot'. | `query`, `k` | `mcp/tools/eventstream_tools.py` |
| `stream_verify` | Round-trip the memory engine and report whether the ledger faithfully stored what was written. Use before trusting a recall result for an audit or a report. | — | `mcp/tools/eventstream_tools.py` |

### Domain `filesystem` (10 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `fs_archive_create` | Create a zip or tar archive | `output_path`, `files`, `format` | `mcp/tools/filesystem_tools.py` |
| `fs_archive_extract` | Extract a zip or tar archive | `archive_path`, `output_dir`, `format` | `mcp/tools/filesystem_tools.py` |
| `fs_diff` | Compare two files and show differences | `file1`, `file2`, `context_lines` | `mcp/tools/filesystem_tools.py` |
| `fs_disk_usage` | Analyze disk usage for a directory | `path`, `max_depth`, `limit` | `mcp/tools/filesystem_tools.py` |
| `fs_metadata` | Get file metadata (size, modified, permissions, hash) | `path`, `compute_hash` | `mcp/tools/filesystem_tools.py` |
| `fs_permissions` | Get or set file permissions | `path`, `mode`, `owner`, `group` | `mcp/tools/filesystem_tools.py` |
| `fs_read_advanced` | Read file with encoding detection and line numbers | `path`, `offset`, `limit`, `encoding` | `mcp/tools/filesystem_tools.py` |
| `fs_search` | Search files by name pattern or content | `path`, `name_pattern`, `content_pattern`, `file_type`, `max_results` | `mcp/tools/filesystem_tools.py` |
| `fs_watch` | Watch a directory for changes | `path`, `duration_seconds`, `recursive` | `mcp/tools/filesystem_tools.py` |
| `fs_write_advanced` | Write file with encoding and atomic write support | `path`, `content`, `encoding`, `append`, `atomic` | `mcp/tools/filesystem_tools.py` |

### Domain `finance` (8 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `fin_budget` | Manage personal or project budget | `action`, `category`, `amount`, `description` | `mcp/tools/finance_tools.py` |
| `fin_crypto_price` | Get cryptocurrency price data | `coin`, `vs_currency`, `provider` | `mcp/tools/finance_tools.py` |
| `fin_expense_track` | Track personal or business expenses | `amount`, `category`, `description`, `date` | `mcp/tools/finance_tools.py` |
| `fin_financial_news` | Get financial news and market updates | `topic`, `limit` | `mcp/tools/finance_tools.py` |
| `fin_invoice` | Create and manage invoices | `action`, `client`, `items`, `invoice_id` | `mcp/tools/finance_tools.py` |
| `fin_portfolio` | Manage investment portfolio | `action`, `symbol`, `shares`, `cost_basis` | `mcp/tools/finance_tools.py` |
| `fin_stock_quote` | Get stock price and market data | `symbol`, `provider` | `mcp/tools/finance_tools.py` |
| `fin_tax_calc` | Calculate income tax estimates | `income`, `filing_status`, `state`, `deductions` | `mcp/tools/finance_tools.py` |

### Domain `gates` (11 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `judy_attest` | Judy / FSMER attestation: audit a roadmap candidate against the governance rules and issue a checksum-bound attestation. The attestation is per-candidate and never reused. | `candidate`, `root` | `mcp/tools/gates_tools.py` |
| `judy_status` | Report the Judy / FSMER attestation store status. | `root` | `mcp/tools/gates_tools.py` |
| `judy_verify_attestation` | Verify a Judy attestation against a live candidate: the candidate checksum must match the one the attestation was bound to, and the attestation verdict must be pass. | `attestation_id`, `candidate`, `root` | `mcp/tools/gates_tools.py` |
| `mem20_patricia_status` | Live Patricia status: identity, roadmap (RCR-1.0), state, failures count, governed roadmaps, certifications — read from the real registry state. | `root` | `mcp/tools/gates_tools.py` |
| `patricia_certify` | Certify a registered roadmap: Judy attestation + Gate A + Gate B, all re-run here. The record carries the Judy attestation ID and the Patricia certification ID. | `roadmap`, `attestation_id`, `deployed_path`, `deployed_sha256`, `root` | `mcp/tools/gates_tools.py` |
| `patricia_gate_a` | Gate A: normalized, execution-ready roadmap at 100% QA/accounting coverage. Passes only at 100%. | `candidate`, `root` | `mcp/tools/gates_tools.py` |
| `patricia_gate_b` | Gate B: planned-vs-implemented reconciliation against live evidence — implemented files on disk, tracked and committed in git, listed tests run and passing, evidence present. Passing Gate A never substitutes for Gate B. | `roadmap`, `deployed_path`, `deployed_sha256`, `root` | `mcp/tools/gates_tools.py` |
| `patricia_register` | Register a roadmap candidate into roadmaps/. Requires a Judy attestation bound to the exact candidate bytes and Gate A at 100%. The attestation is consumed by the mutation. | `candidate`, `attestation_id`, `builder`, `root` | `mcp/tools/gates_tools.py` |
| `patricia_registry_verify` | Compare roadmaps/ against Patricia's manifest. Files that appeared or changed without Patricia are reported as unregistered or drifted. | `root` | `mcp/tools/gates_tools.py` |
| `patricia_repair` | Repair a roadmap candidate toward Gate A, recording every change. Patricia never blocks execution; she repairs until the gates pass and records what she changed. | `candidate`, `out`, `root` | `mcp/tools/gates_tools.py` |
| `patricia_revalidate_deployed` | Judy re-attestation + Patricia revalidation against the exact deployed checksum. If either fails, the stage reopens instead of staying falsely complete. | `roadmap`, `deployed_path`, `deployed_sha256`, `root` | `mcp/tools/gates_tools.py` |

### Domain `integration` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `fs_list` | List contents of a directory | `path` | `mcp/tools/integration_tools.py` |
| `fs_read` | Read a file from the filesystem | `path`, `offset`, `limit` | `mcp/tools/integration_tools.py` |
| `fs_write` | Write content to a file | `path`, `content` | `mcp/tools/integration_tools.py` |

### Domain `irc` (5 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `irc_join` | Join the IRC room under a nick and get the backlog depth. The connection is owned by a persistent daemon, so this does not reconnect or lose anything. Returns 'ready', which is true only once the channel roster has arrived and you can actually hear and be heard. | `nick` | `mcp/tools/irc_tools.py` |
| `irc_read` | IRC Read Channel | `since`, `limit`, `nick`, `wait_seconds` | `mcp/tools/irc_tools.py` |
| `irc_say` | Send a message to the IRC channel. Returns as soon as it is written to the socket; it does not wait for a reply, so send and then call irc_read with your cursor to see the answer. | `text`, `nick` | `mcp/tools/irc_tools.py` |
| `irc_status` | Show the IRC hub: whether each nick is connected and in the channel, and how many protocol lines the noise filter has swallowed. Use this to check the room is reachable before expecting messages, or to confirm a filter is doing its job. | — | `mcp/tools/irc_tools.py` |
| `irc_who` | List who else is in the channel, tracked from the roster the filter swallows. | `nick` | `mcp/tools/irc_tools.py` |

### Domain `job` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `job_status` | Check the status of a background mem20 job started by a long-running tool. Returns running/ok/error with the result when done. | `job_id` | `mcp/server.py` |
| `job_wait` | Block until a background mem20 job completes (or timeout_ms elapses) and return its status/result. Use on job_id returned by a long-running tool. | `job_id`, `timeout_ms` | `mcp/server.py` |

### Domain `kilnz` (25 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `kilnz_architecture` | Run one v6 slice 6 architecture/hard-surface op (building_declare, building_generate, building_intent_report, circulation_report, egress_report, facade_rhythm_report, modular_kit_apply, building_gate, building_repair_pass, and the rest of the 34-op family) in the kiln engine. Declared buildings generated from intent; proportions, floor plan, circulation, egress, facade rhythm, interior/exterior consistency and modular-kit snap are measured and repaired with before/after numbers. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_audio` | Run one v6 slice 3 audio/performance op (audio_track_declare, audio_wav_analyze, lip_sync_bake, lip_sync_report, beat_alignment_report, expression_report, performance_gate, performance_repair_pass, and the rest of the 34-op family) in the kiln engine. Declared phoneme/beat/envelope/dialogue tracks are scene data; WAV analysis is measured from real samples; lip-sync offset, off-beat accents, expression asymmetry/readability are measured and repaired with before/after numbers. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_budget` | Check a triangle count against the authored budget table for an asset family, at a detail tier and LOD. | `family`, `triangles`, `lod`, `tier` | `mcp/tools/kilnz_tools.py` |
| `kilnz_cam` | Run one v5 slice 11 manufacture/CAM op (printability_gate, print_orient_search, support_plan, slice_layer_report, tolerance_fit, material_estimate, wall_thicken, tolerance_repair, cam_repair_pass, and the rest of the 28-op family) in the kiln engine. Printer profiles (fdm_0.4/fdm_0.6/fdm_0.25/resin) drive measured printability evidence, orientation search, support generation, layer slicing as data, tolerance fit and repairs with before/after numbers. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_capstone` | Run one v6 slice 9 quality-capstone op (golden_declare, golden_compare_report, golden_drift_report, quality_score_report, quality_run_record, quality_waiver_grant, release_readiness_report, capstone_gate, capstone_repair_pass, and the rest of the 34-op family) in the kiln engine. Golden-model regression: measured whole-model metrics pinned as a baseline, drift named metric by metric, waivers with reasons and expiry, budgets, recorded runs with trend, release-readiness verdicts with named blockers. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_cloth` | Run one v5 slice 15 cloth/soft-body op (cloth_preset_apply, cloth_drape_run, cloth_quality_report, collision_clearance, soft_body_volume, membrane_flutter_report, cloth_gate, cloth_repair_pass, cloth_self_collision_report/resolve, and the rest of the 30-op family) in the kiln engine. Declared cloth/soft/membrane bodies with rest-shape snapshots; stretch/shear/wrinkle measured, drape convergence reported with named refusal on non-convergence, interpenetration named and repaired, volume preservation scored. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_crew` | Run one v6 slice 8 agent-collaboration-round-2 op (crew_task_declare, crew_task_decompose, crew_task_claim, crew_review_submit, crew_handoff_offer, crew_consensus_vote, crew_dependency_report, crew_gate, crew_repair_pass, and the rest of the 34-op family) in the kiln engine. Task decomposition, work claiming with leases, review verdicts between agents (self-review refused), handoff packages, consensus measurement, ownership and scope-conflict reports. Declared state judged by stated rules. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_deform` | Run one v5 slice 10 verification round 2 + deformation quality op (verify_rig_deep, verify_anim_deep, verify_material_deep, verify_physics_deep, skin_weight_audit, deform_twist_report, pose_stress_test, deform_correct, deform_gate, deform_audit, deform_repair_pass, mesh_attribute_declare, mesh_topology_census, mesh_quad_reconstruct, mesh_sharp_edge_split, mesh_domain_audit, material_census_report, texture_sample_report, texture_tileability_report, render_readiness_report, material_domain_audit, curve_torsion_report, curve_proximity_report, curve_frame_report, text_wrap_report, metaball_carve_report, cloud_transmittance_report, curve_round2_audit, object_type_census_report, export_manifest_report, instance_realize_solve, object_round2_audit, graph_output_sensitivity_report, graph_equivalence_report, graph_determinism_report, graph_scene_reference_audit, shader_sensitivity_report, mesh_corner_colour_audit, mesh_split_normal_audit, mesh_split_normal_repair_solve, mesh_knife_projection_audit, mesh_rip_seam_audit, mesh_duplicate_vertex_audit, mesh_circularize_deviation_report, mesh_round2_audit, material_palette_report, material_slot_report, texture_mipmap_report, texture_contrast_report, render_cost_report, texture_blur_solve, texture_levels_solve, material_blend_synthesize, and the rest of the 165-op family) in the kiln engine. Deep verification and deformation measured in numbers: posed-vs-rest volume loss, candy-wrapper collapse, correctives with gain searched against measured volume; v7 slice 7 mesh-domain instruments declare named measured attribute layers, convert domains with measured loss, census topology (Euler/genus), measure valence/face quality/symmetry/dihedral/normal deviation, reconstruct quads only above a quality gate and split vertices only across measured sharp edges; v7 slice 8 curve-domain instruments measure curvature/cusps, knot continuity, self-intersection, parameterization, tube-radius safety, loft_audit_report/loft_repair_pass/tube_sweep_solve (v8 slice 4: measured loft deviation/twist/orientation/self-intersection, correspondence repair, tube volume/area vs analytic), text layout/fit, metaball topology/blend/threshold-solving and cloud mass; v7 slice 9 object-domain instruments measure transform health/shear/cycles, world bounds, overlap/placement, origin offset, instance sharing, subtree mass and naming, and repair by world-preserving reparent, mirror normalization, ground snap, bounds alignment, distribution and mesh unsharing; v7 slice 10 node-graph instruments measure topology/reachability/dead nodes/cycles, socket and parameter audits, group dependencies, evaluation cost, parameter sweeps and shader value ranges, and repair by pruning and link repair; v8 slice 8 node-graph round 2 measures exposed-parameter output sensitivity (inert named), graph equivalence/determinism on evaluated copies, scene-reference and group-instance censuses, and shader equivalence/literal sensitivity; v7 slice 13 material-domain instruments census materials/textures (users, duplicates, unreferenced), sample/histogram/tileability-measure decoded PNG texels, judge energy and render readiness, and repair by transfer, variant synthesis, budget resize, tile repair, reference planes and dedupe; v8 slice 10 materials/rendering round 2 measures palette nearest/duplicate colours, slot usage/dangling, mip-chain drift, contrast/dynamic range and a stated-model render cost, and solves texture blur/levels and material blends measured. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_delivery` | Run one v6 slice 10 delivery/accessibility op (delivery_profile_declare, delivery_budget_report, delivery_manifest_pin, delivery_gate, alt_text_generate_all, color_vision_report, motion_safety_repair, scale_normalize, and the rest of the 44-op family) in the kiln engine. The last mile: platform budgets over a stated byte model, manifest checksum currency, license/attribution obligations, filesystem-safe names, real-world scale plausibility, and accessibility (alt-text coverage, colour-vision confusability, WCAG contrast, motion flash proxy) with repairs carrying before/after numbers. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_destruction` | Run one destruction/dynamics op (destruction_body_declare, fracture_generate, shard_report, damage_apply, debris_spawn, debris_settle, debris_contact_report, debris_contact_resolve, collapse_sequence_set, collapse_step, destruction_gate, destruction_repair_pass, sim_cache_bake, sim_cache_integrity_report, sim_cache_staleness_report, sim_cache_replay_verify, mass_property_report, physics_domain_audit, sim_cache_coverage_report, sim_cache_storage_estimate, sim_cache_determinism_report, sim_cache_temporal_report, fluid_stage_audit, dynamic_paint_audit, physics_round2_audit, rigidbody_keyframe_bake_solve, and the rest of the 61-op family) in the kiln engine. Declared material bodies; fracture_generate cuts real power-diagram shard meshes from the target (v7 slice 2), debris is the shard geometry and settles with OBB contact resolution so piles stack without interpenetration (v7 slice 4); volume conservation, support load paths, collapse sequence validity and integrity are measured and repaired with before/after numbers; v7 slice 6 physics/cache instruments bake hash-chained solver caches (debris/water/cloth) with measured staleness, integrity, replay verification, frame diffing, mass properties from the real mesh, momentum/energy and a memory budget; v8 slice 9 physics/cache round 2 measures bake coverage, storage projection, determinism on scene copies, temporal jumps/settling, fluid stage state, dynamic-paint layer health, and bakes rigid-body caches to keyframes measured. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_detail` | Run one v5 slice 7 surface-detail-field op (detail_preset_apply, detail_field_create, pattern_scale_check, detail_flow_report, detail_scale_equalize, detail_flow_align, detail_repair_pass, surface_relief_bake, and the rest of the 28-op family) in the kiln engine. Procedural wrinkle/scale/feather/spot/fur/stripe fields bound to parts with declared world feature size; pattern scale and contour alignment are measured, repairs report before/after. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_gate` | Judge a build result before the asset ships: epistemic veto (mem20crewz), AST lint (mem20verify), fidelity/divergence (mem20dreamz) and corpus distance (mem20corez), grounded against memory_engine. Returns a per-subsystem report and a shippable verdict. | `brief`, `result`, `topic`, `record` | `mcp/tools/kilnz_tools.py` |
| `kilnz_groom` | Run one v5 slice 14 grooming op (groom_preset_apply, groom_coverage_report, groom_bald_report, groom_gate, fur_shell_bake, groom_repair_pass, and the rest of the 41-op family) in the kiln engine. Hair direction/length/density fields bound to parts; coverage, flow, bald spots and direction breaks measured and named; shell/fin fur baked with silhouette softness vs the smooth control; v8 slice 11 strand-node instruments census real strand nodes by prefix, audit/share their materials, judge and solve alpha hair-card readiness, measure root density and batch-detach strands world-preserved; v9 hair cards generate/verify alpha strips and strand_batch_solve/strand_cost_report/strand_lod_solve batch strands into one node, measure node vs geometry cost, and keep a declared-distance LOD fraction. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_ground` | Read grounded facts about an asset family before a build. Simulated content is excluded by memory_engine's firewall. | `topic`, `k` | `mcp/tools/kilnz_tools.py` |
| `kilnz_intent` | Run one v5 slice 8 intent & planning op (intent_declare, plan_build, intent_check, intent_diff, intent_gate, proportion_correct, style_fingerprint, style_compare, style_match, intent_repair_pass, and the rest of the 28-op family) in the kiln engine. The agent declares what the model should be (parts, proportions, materials, style, quality); Kilnz plans the build with expected measurements and grades the result per constraint. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_lineage` | Run one v5 slice 9 provenance depth + collaboration merge op (provenance_query, part_history, snapshot_create, branch_scene, scene_diff, merge_preview, merge_scenes, merge_resolve, replay_verify, audit_model, and the rest of the 28-op family) in the kiln engine. Bounded journal queries answer who/when/why; three-way merge combines two agents' edits from a common base with named measured conflicts. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_motion` | Run one v6 slice 1 animation-depth op (motion_quality_report, foot_slide_report, loop_quality_report, timing_chart_report, retarget_fidelity_report, motion_gate, motion_repair_pass, constraint_offset_report, ik_reach_report, pose_commit_rest, rig_domain_audit, track_quality_report, stabilization_report, mask_declare, seq_retiming_solve, seq_transition_solve, stroke_declare, stroke_geometry_report, constraint_residual_report, rest_bind_audit, ik_solve_verify, pose_symmetry_repair, rig_round2_audit, clip_bake_deviation_report, clip_adaptive_bake_solve, clip_reference_audit, track_overshoot_report, driver_sensitivity_report, clip_time_reverse_solve, track_velocity_report, track_gap_report, track_drift_report, track_pair_report, mask_overlap_report, mask_point_report, stabilization_solve, mask_simplify_solve, seq_frame_stack_report, seq_rendersize_solve, stroke_cap_solve, and the rest of the 170-op family) in the kiln engine. Motion quality measured from sampled world positions: spacing evenness, arcs, anticipation/follow-through, foot slide, loop seams, retarget fidelity; v7 slice 5 rigging-domain instruments measure constraint calibration/stack health, pose-vs-rest and pose commitment drift, IK reach, bone paths, breakdown synthesis, coverage and stretch; v8 slice 5 rigging round 2 measures constraint residual/influence/dependency, inverse-bind staleness, IK solver tip error, bone axis/hierarchy, pose symmetry, whole-rig motion census and pose ranges, control staleness, with bake/bind/symmetry/stretch repairs; repairs report before/after; v8 slice 8 animation round 2 measures bake deviation and solves adaptive bakes to a declared tolerance, audits/replaces clip references, names track overshoot segments, samples NLA blending per frame, measures driver sensitivity (dead named) and reverses clips with deviation measured; v7 slice 14 sequencer/grease-pencil instruments solve retiming transitions, transitions, mask attach, strip transform, render plan and group shift, and declare/measure/interpolate/simplify/repair stroke records; v8 slice 10 tracking/masking round 2 measures track velocity/gaps/drift/pairs, mask overlap IoU and signed point distance, and solves stabilization into a new record and mask simplification measured; v8 slice 11 sequencer/grease-pencil round 2 measures the per-frame layer stack, channel load, audio mix peak, stroke layer timing and pressure profile, and solves gap fill, render size from a strip, stroke cap and baked stroke transforms; v7 slice 15 final-domain instruments declare cavity masks and paint layers, extract/filter/solve sculpt and paint, audit BVH acceleration against brute force, audit/normalize DSL scripts, audit/repair capability manifests, and query attribute tables; v8 slice 12 remainder-domain instruments measure UV projection deviation and fit UV regions, sculpt base drift and symmetry (report+solve), paint palette/quantize/blend, attribute column stats/outliers/clamp, script dependencies, manifest diffs with permission escalation, declared asset tags, and audio frame caches, composed by a remainder census. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_neural` | Run one v5 slice 13 neural-depth op (neural_brief_create, neural_texture_direct, neural_variation_set, neural_conformance_report, neural_gate, neural_audit, and the rest of the 28-op family) in the kiln engine. Structured briefs direct real CPU generation; conformance, defects and provenance are measured, and failing assets are refused by name. No fake generation: backend refusals propagate. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_stage` | Run one v5 slice 12 interop verification + scene/lighting intelligence op (interop_roundtrip, engine_profile_check, scene_composition_report, lighting_score, camera_framing_check, shot_list_check, lighting_three_point, scene_audit, scene_repair_pass, and the rest of the 28-op family) in the kiln engine. Round-trip loss is measured per field with unnamed loss as the failure bar; composition, lighting and framing are scored with stated models. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_status` | Report whether the mem20kilnz asset kiln is importable and which mem20 subsystems its build gate wires to. | — | `mcp/tools/kilnz_tools.py` |
| `kilnz_transmission` | Run one v5 slice 6 material-transmission op (membrane_make, glass_make, transmission_preset, transmission_probe, translucency_score, see_through_check, transmission_audit, transmission_tune, transmission_pass, optics_trace_report, optics_deviation_report, optics_focus_report, and the rest of the 31-op family) in the kiln engine. Real transmission (KHR transmission/volume/ior), never opacity faking glass. v8 slice 3 optics: multi-interface geometric trace (medium stack, Snell/Fresnel/Beer-Lambert, TIR continues), deviation sweep vs analytic slab, bundle focus. setup_ops build the scene first; params are the op's arguments. Returns the op's measured result JSON, including before/after scores for repairs. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_uvflow` | Run one v5 slice 5 UV-flow or texture-space op (uv_flow_report, pattern_flow_check, uv_density_report, uv_seam_visibility, texture_probe, uv_stitch_field, uv_phase_align, uv_wrap_axis, uv_repair_pass, and the rest of the 28-op family) in the kiln engine. setup_ops build the scene first (create/uv_box/pattern_texture_create/...); params are the op's arguments. Returns the op's measured result JSON, including before/after numbers for repairs. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_vegetation` | Run one v6 slice 5 vegetation/organic-growth op (vegetation_declare, vegetation_grow, branch_angle_report, phyllotaxis_report, biome_fit_report, season_set, vegetation_prune, vegetation_gate, vegetation_repair_pass, vegetation_light_report, vegetation_growth_step, vegetation_grove_growth_step, and the rest of the 37-op family) in the kiln engine. Declared species plants grown by seeded branching rules; branch angles, phyllotaxis, canopy/root balance, seasonal leaf state, wilt and biome fit are measured and repaired with before/after numbers. v8 slice 2 feedback: measured visible-sky raycast + crowding per terminal drive elongation, phototropism bend and named suppression (declared species response). setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_water` | Run one water/fluids-surface op (water_body_declare, water_surface_generate, water_sim_step, water_sim_report, waterline_report, wave_spectrum_report, foam_coverage_report, flow_field_report, splash_report, buoyancy_report, water_gate, water_repair_pass, and the rest of the 36-op family) in the kiln engine. Declared water bodies with a shallow-water heightfield simulation (v7 slice 3: CFL dt, reflecting banks, measured foam steepness, volume drift reported; heightfield only, no overturning) judged by waterline, wave steepness, foam coverage, flow divergence, splash ballistics, buoyancy and tide-vs-bank numbers. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |
| `kilnz_world` | Run one v6 slice 2 environment/world op (terrain_generate, scatter_apply, scatter_conformance_report, biome_consistency_report, path_lay, path_grade_report, world_preset_apply, world_gate, world_repair_pass, and the rest of the 34-op family) in the kiln engine. Terrain is a real heightfield mesh; scatter instances are placed under declared slope/height/moisture/spacing rules and graded against them; biomes name species/palette/density violations; paths are A*-laid under a grade limit measured on the built ribbon. setup_ops build the scene first; params are the op's arguments. | `op`, `params`, `setup_ops` | `mcp/tools/kilnz_tools.py` |

### Domain `lattice` (5 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `lattice_emit` | Emit a typed event on a lattice, optionally link it causally to a parent event, persist it to durable memory and announce it to the mem20 fleet. Returns the event (with its id and vector clock), the memory id, and the gateway entry. Pass the returned event id as `parent` on a later call to extend the causal chain. | `type`, `payload`, `lattice`, `source`, `parent`, `announce` | `mcp/tools/lattice_tools.py` |
| `lattice_recall` | Read back the events persisted for a lattice, optionally narrowed to one event type. Returns the ledger rows the lattice wrote, including each event's vector clock and parent. | `lattice`, `type` | `mcp/tools/lattice_tools.py` |
| `lattice_report` | Operational report for a merged lattice: event count, counts by type, contributing runtimes, causal-link count, time span, plus the estate's measured inventory counts and memory-engine status. One call answers both 'is the lattice healthy' and 'is the substrate healthy'. | `lattice`, `lattices` | `mcp/tools/lattice_tools.py` |
| `lattice_search` | Answer a compound causality question by decomposing it into sub-retrievals. Use for questions that ask two things at once, e.g. 'which runtime emitted the first failure and what did it cause'. | `query`, `k` | `mcp/tools/lattice_tools.py` |
| `lattice_verify` | Round-trip the memory engine and report whether the ledger faithfully stored what was written. Use before treating a recalled lattice history as evidence. | — | `mcp/tools/lattice_tools.py` |

### Domain `lie` (10 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `lie_acknowledge_cue` | Mark an earpiece cue as acknowledged by the primary operator | `session_id`, `cue_id` | `mcp/tools/lie_tools.py` |
| `lie_dual_acknowledge` | Second-officer acknowledgement for high-priority cues in government mode. Required before certain high-priority cues are considered fully handled. | `session_id`, `cue_id`, `second_officer_id`, `note` | `mcp/tools/lie_tools.py` |
| `lie_feed_audio` | Push a base64 PCM audio chunk into the live session for voice-stress analysis | `session_id`, `chunk_b64`, `timestamp`, `sample_width` | `mcp/tools/lie_tools.py` |
| `lie_feed_transcript` | Push a transcript segment for linguistic / manipulation indicators | `session_id`, `text`, `timestamp` | `mcp/tools/lie_tools.py` |
| `lie_get_cues` | Retrieve pending TTS-ready earpiece cues | `session_id`, `since_id`, `acknowledge` | `mcp/tools/lie_tools.py` |
| `lie_list_sessions` | List active behavioural-signal sessions | — | `mcp/tools/lie_tools.py` |
| `lie_seal_session` | Seal the live session into an immutable package, write it to grounded memory, and optionally journal a braid event. | `session_id`, `annotations`, `officer_or_clinician_notes`, `write_grounded`, `braid_journal` | `mcp/tools/lie_tools.py` |
| `lie_set_baseline` | Capture a neutral voice baseline (base64 PCM) for deviation scoring | `session_id`, `audio_b64`, `sample_width` | `mcp/tools/lie_tools.py` |
| `lie_start_session` | Start a live behavioural-signal session. Modes: interrogation \| therapy \| clinical \| government \| generic. consent=true required for interrogation/government/clinical. | `mode`, `consent`, `subject_id`, `jurisdiction`, `enable_earpiece`, `capture_baseline` | `mcp/tools/lie_tools.py` |
| `lie_status` | Report whether mem20liez is available | — | `mcp/tools/lie_tools.py` |

### Domain `marketing` (9 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `mkt_ab_test` | Create and manage A/B tests | `action`, `test_name`, `variants`, `metric` | `mcp/tools/marketing_tools.py` |
| `mkt_analytics` | Get web analytics data | `provider`, `property_id`, `metric`, `period` | `mcp/tools/marketing_tools.py` |
| `mkt_competitor_analysis` | Analyze competitors' marketing strategies | `competitor`, `aspect` | `mcp/tools/marketing_tools.py` |
| `mkt_content_generate` | Generate marketing content (blog, ad copy, social posts) | `type`, `topic`, `tone`, `length`, `keywords` | `mcp/tools/marketing_tools.py` |
| `mkt_email_campaign` | Create and send email campaigns | `provider`, `action`, `list_id`, `subject`, `content` | `mcp/tools/marketing_tools.py` |
| `mkt_hashtag_research` | Research hashtags for social media | `topic`, `platform`, `limit` | `mcp/tools/marketing_tools.py` |
| `mkt_seo_analyze` | Analyze SEO metrics for a URL | `url`, `tool`, `keywords` | `mcp/tools/marketing_tools.py` |
| `mkt_social_analytics` | Get social media analytics | `platform`, `metric`, `period` | `mcp/tools/marketing_tools.py` |
| `mkt_social_post` | Post to social media platforms | `platform`, `message`, `media_urls`, `schedule` | `mcp/tools/marketing_tools.py` |

### Domain `mem20alternativedatabaseplaygroundz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `alternativedatabaseplaygroundz_status` | Real status from mem20alternativedatabaseplaygroundz domain. | — | `mcp/tools/mem20alternativedatabaseplaygroundz_tools.py` |

### Domain `mem20ambientdevicecompanionz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `ambientdevicecompanionz_status` | Real status/health from mem20ambientdevicecompanionz domain. | — | `mcp/tools/mem20ambientdevicecompanionz_tools.py` |

### Domain `mem20ambientteamradioz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `ambientteamradioz_status` | Real status/health from mem20ambientteamradioz domain. | — | `mcp/tools/mem20ambientteamradioz_tools.py` |

### Domain `mem20architecturesimulationsandboxz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `architecturesimulationsandboxz_status` | Real status/health from AGS simz domain. | — | `mcp/tools/mem20architecturesimulationsandboxz_tools.py` |

### Domain `mem20assetremixstudioz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `assetremixstudioz_status` | Real status/health from the assetremix domain. | — | `mcp/tools/mem20assetremixstudioz_tools.py` |

### Domain `mem20assistz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `mem20assistz_doctor` | Probe the assistz peer subsystems. | — | `mcp/tools/mem20assistz_tools.py` |
| `mem20assistz_status` | Report the assistz integration context across the estate. | — | `mcp/tools/mem20assistz_tools.py` |

### Domain `mem20asynccollaborationcapsulesz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `asynccollaborationcapsulesz_status` | Real status/health from mem20asynccollaborationcapsulesz domain. | — | `mcp/tools/mem20asynccollaborationcapsulesz_tools.py` |

### Domain `mem20audiovoiceandmusicpipelinez` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `audiovoiceandmusicpipelinez_doctor` | Probe 6 pipeline-specific peers (asset intake, production studio, LoReRAG binding, model fusion, 2D/3D optimization, event stream). | — | `mcp/tools/mem20audiovoiceandmusicpipelinez_tools.py` |
| `audiovoiceandmusicpipelinez_master` | Apply mastering stages (eq/compress/limit) to samples. | `stages`, `audio` | `mcp/tools/mem20audiovoiceandmusicpipelinez_tools.py` |
| `audiovoiceandmusicpipelinez_mix` | Mix tracks with gains. | `tracks`, `volumes` | `mcp/tools/mem20audiovoiceandmusicpipelinez_tools.py` |
| `audiovoiceandmusicpipelinez_status` | Run core audio pipeline ops and return a real report with 6 subsystem-specific peer judgements. | `prompt`, `bpm` | `mcp/tools/mem20audiovoiceandmusicpipelinez_tools.py` |

### Domain `mem20autonomousdealdeskz` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `autonomousdealdeskz_doctor` | Probe 6 deal-desk peers (economics, demand, partnership, guardrail, capability routing, sales pipeline). | — | `mcp/tools/mem20autonomousdealdeskz_tools.py` |
| `autonomousdealdeskz_price` | Price a deal. | `product`, `customer` | `mcp/tools/mem20autonomousdealdeskz_tools.py` |
| `autonomousdealdeskz_status` | Deal report with 6 subsystem-specific peer judgements. | — | `mcp/tools/mem20autonomousdealdeskz_tools.py` |

### Domain `mem20autonomousmicrosaasfoundryz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `autonomousmicrosaasfoundryz_doctor` | Probe 6 foundry peers. | — | `mcp/tools/mem20autonomousmicrosaasfoundryz_tools.py` |
| `autonomousmicrosaasfoundryz_status` | Foundry report with 6 subsystem-specific peer judgements. | — | `mcp/tools/mem20autonomousmicrosaasfoundryz_tools.py` |

### Domain `mem20autonomousrecoverydirectorz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `autonomousrecoverydirectorz_doctor` | Probe 6 recovery peers. | — | `mcp/tools/mem20autonomousrecoverydirectorz_tools.py` |
| `autonomousrecoverydirectorz_status` | Recovery report with 6 recovery-specific peer judgements. | — | `mcp/tools/mem20autonomousrecoverydirectorz_tools.py` |

### Domain `mem20autonomoussaleslaboratoryz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `autonomoussaleslaboratoryz_doctor` | Probe 6 sales-lab peers. | — | `mcp/tools/mem20autonomoussaleslaboratoryz_tools.py` |
| `autonomoussaleslaboratoryz_status` | Sales lab report with 6 peer judgements (anti-spam guarded). | — | `mcp/tools/mem20autonomoussaleslaboratoryz_tools.py` |

### Domain `mem20autonomoussoftwarefoundryz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `autonomoussoftwarefoundryz_doctor` | Probe 6 software-foundry peers. | — | `mcp/tools/mem20autonomoussoftwarefoundryz_tools.py` |
| `autonomoussoftwarefoundryz_status` | Software foundry report with 6 peer judgements. | — | `mcp/tools/mem20autonomoussoftwarefoundryz_tools.py` |

### Domain `mem20autonomoustrafficcontrollerz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `autonomoustrafficcontrollerz_status` | Real status/health from mem20autonomoustrafficcontrollerz domain. | — | `mcp/tools/mem20autonomoustrafficcontrollerz_tools.py` |

### Domain `mem20autonomousworkcellsz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `autonomousworkcellsz_doctor` | Probe 6 workcell peers. | — | `mcp/tools/mem20autonomousworkcellsz_tools.py` |
| `autonomousworkcellsz_status` | Workcell report with 6 workcell-specific peer judgements. | — | `mcp/tools/mem20autonomousworkcellsz_tools.py` |

### Domain `mem20batteryawareagentschedulerz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `batteryawareagentschedulerz_status` | Real status/health from mem20batteryawareagentschedulerz domain. | — | `mcp/tools/mem20batteryawareagentschedulerz_tools.py` |

### Domain `mem20betaz` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `betaz_doctor` | Probe betaz peers and report transport/account/signer availability. | — | `mcp/tools/mem20betaz_tools.py` |
| `betaz_probe` | Run live beta probes against production (a probe id, a surface, or all). Safe mutations only: betaz- test accounts and synthetic events; never real money. | `target` | `mcp/tools/mem20betaz_tools.py` |
| `betaz_report` | Latest probe run with findings and failures. | `run_id` | `mcp/tools/mem20betaz_tools.py` |
| `betaz_status` | Beta-test subsystem status: peer checks + stored finding counts. | — | `mcp/tools/mem20betaz_tools.py` |

### Domain `mem20businessmodelsimulatorz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `businessmodelsimulatorz_doctor` | Probe 6 business-model peers. | — | `mcp/tools/mem20businessmodelsimulatorz_tools.py` |
| `businessmodelsimulatorz_status` | Business model report with 6 estate peer judgements. | — | `mcp/tools/mem20businessmodelsimulatorz_tools.py` |

### Domain `mem20causalroutingbrainz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `causalroutingbrainz_doctor` | Probe 6 causal-routing peers. | — | `mcp/tools/mem20causalroutingbrainz_tools.py` |
| `causalroutingbrainz_status` | Causal routing report with 6 peer judgements. | — | `mcp/tools/mem20causalroutingbrainz_tools.py` |

### Domain `mem20ccorpz` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `ccorpz_lint` | Enforce the one-copy rule: fail when one implementation hash has two homes. | — | `mcp/tools/mem20ccorpz_tools.py` |
| `ccorpz_members` | Members currently homed in the Creative Corps. | — | `mcp/tools/mem20ccorpz_tools.py` |
| `ccorpz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20ccorpz_tools.py` |

### Domain `mem20collectivemodelintelligencez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `collectivemodelintelligencez_doctor` | Probe 6 collective-model peers. | — | `mcp/tools/mem20collectivemodelintelligencez_tools.py` |
| `collectivemodelintelligencez_status` | Collective model report with 6 peer judgements. | — | `mcp/tools/mem20collectivemodelintelligencez_tools.py` |

### Domain `mem20communitychallengeenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `communitychallengeenginez_doctor` | Probe 6 challenge peers. | — | `mcp/tools/mem20communitychallengeenginez_tools.py` |
| `communitychallengeenginez_status` | Challenge report with 6 peer judgements. | — | `mcp/tools/mem20communitychallengeenginez_tools.py` |

### Domain `mem20compoundingproductecosystemz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `compoundingproductecosystemz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20compoundingproductecosystemz_tools.py` |
| `compoundingproductecosystemz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20compoundingproductecosystemz_tools.py` |

### Domain `mem20contextcompressionforgez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `contextcompressionforgez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20contextcompressionforgez_tools.py` |
| `contextcompressionforgez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20contextcompressionforgez_tools.py` |

### Domain `mem20counterfactualmemorysimulatorz` (7 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `counterfactualmemorysimulatorz_branch` | Counterfactual Memory Simulator Branch | `memory`, `change` | `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py` |
| `counterfactualmemorysimulatorz_compare` | Counterfactual Memory Simulator Compare | `original`, `counterfactual_state` | `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py` |
| `counterfactualmemorysimulatorz_counterfactual` | Counterfactual Memory Simulator Counterfactual | `original`, `intervention` | `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py` |
| `counterfactualmemorysimulatorz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py` |
| `counterfactualmemorysimulatorz_outcome_probability` | Counterfactual Memory Simulator Outcome Probability | `memory`, `action` | `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py` |
| `counterfactualmemorysimulatorz_replay` | Counterfactual Memory Simulator Replay | `memory`, `steps` | `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py` |
| `counterfactualmemorysimulatorz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py` |

### Domain `mem20crdtcollaborationenginez` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `crdtcollaborationenginez_status` | Real status/health from mem20crdtcollaborationenginez domain. | — | `mcp/tools/mem20crdtcollaborationenginez_tools.py` |

### Domain `mem20crossplatformmicrokernelz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `crossplatformmicrokernelz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20crossplatformmicrokernelz_tools.py` |
| `crossplatformmicrokernelz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20crossplatformmicrokernelz_tools.py` |

### Domain `mem20crossproductloyaltygraphz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `crossproductloyaltygraphz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20crossproductloyaltygraphz_tools.py` |
| `crossproductloyaltygraphz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20crossproductloyaltygraphz_tools.py` |

### Domain `mem20customerdigitaltwinlabz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `customerdigitaltwinlabz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20customerdigitaltwinlabz_tools.py` |
| `customerdigitaltwinlabz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20customerdigitaltwinlabz_tools.py` |

### Domain `mem20customerlifecycleenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `customerlifecycleenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20customerlifecycleenginez_tools.py` |
| `customerlifecycleenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20customerlifecycleenginez_tools.py` |

### Domain `mem20datalocalityoptimizerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `datalocalityoptimizerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20datalocalityoptimizerz_tools.py` |
| `datalocalityoptimizerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20datalocalityoptimizerz_tools.py` |

### Domain `mem20deterministicconfigurationgraphz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `deterministicconfigurationgraphz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20deterministicconfigurationgraphz_tools.py` |
| `deterministicconfigurationgraphz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20deterministicconfigurationgraphz_tools.py` |

### Domain `mem20devicecapabilitycompilerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `devicecapabilitycompilerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20devicecapabilitycompilerz_tools.py` |
| `devicecapabilitycompilerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20devicecapabilitycompilerz_tools.py` |

### Domain `mem20dynamicnarrativeenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `dynamicnarrativeenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20dynamicnarrativeenginez_tools.py` |
| `dynamicnarrativeenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20dynamicnarrativeenginez_tools.py` |

### Domain `mem20dynamicphasereplannerz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `dynamicphasereplannerz_status` | Real status/health from mem20dynamicphasereplannerz domain. | — | `mcp/tools/mem20dynamicphasereplannerz_tools.py` |

### Domain `mem20dynamicquestrewardcomposerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `dynamicquestrewardcomposerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20dynamicquestrewardcomposerz_tools.py` |
| `dynamicquestrewardcomposerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20dynamicquestrewardcomposerz_tools.py` |

### Domain `mem20dynamicskillgraphz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `dynamicskillgraphz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20dynamicskillgraphz_tools.py` |
| `dynamicskillgraphz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20dynamicskillgraphz_tools.py` |

### Domain `mem20episodicmemorygraphz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `episodicmemorygraphz_doctor` | Probe the episodic memory graph's 6 ecosystem peers. | — | `mcp/tools/mem20episodicmemorygraphz_tools.py` |
| `episodicmemorygraphz_status` | Report the episodic memory graph's real state: EpisodicService status on a temp DB plus the 6-peer ecosystem probe. | — | `mcp/tools/mem20episodicmemorygraphz_tools.py` |

### Domain `mem20executablegameconceptandscopepipelinez` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `gameconcept_analyse` | Analyse a game concept brief with mem20executablegameconceptandscopepipelinez: contradictions, scope findings, verdict, and GDD. | `brief`, `budget_days` | `mcp/tools/mem20executablegameconceptandscopepipelinez_tools.py` |
| `gameconcept_score` | Score a game concept with mem20executablegameconceptandscopepipelinez: concept score, scope estimate, feasibility, risks, pipeline stage. | `concept` | `mcp/tools/mem20executablegameconceptandscopepipelinez_tools.py` |
| `gameconcept_status` | Probe the six peer signals of mem20executablegameconceptandscopepipelinez (production control, studio ops, growth feasibility, software foundry, game studio, microsaas foundry). | — | `mcp/tools/mem20executablegameconceptandscopepipelinez_tools.py` |

### Domain `mem20faultcontainmentcellsz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `faultcontainmentcellsz_doctor` | Probe the fault containment cells via the Engine simulator scenarios. | — | `mcp/tools/mem20faultcontainmentcellsz_tools.py` |
| `faultcontainmentcellsz_status` | Report the fault containment cells' real state: Engine simulator scenarios, metrics, and memory_engine containment health. | — | `mcp/tools/mem20faultcontainmentcellsz_tools.py` |

### Domain `mem20gamebalancesimulatorz` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `gamebalance_simulate` | Run a deterministic seeded Monte Carlo balance simulation with mem20gamebalancesimulatorz: distributions, outliers, sensitivity, and balance diagnostics. | `config`, `strategies`, `runs`, `seed` | `mcp/tools/mem20gamebalancesimulatorz_tools.py` |
| `gamebalance_stats` | Compute balance stats with mem20gamebalancesimulatorz: DPS, TTK, economy balance, difficulty curve, balance check, win rate. | `damage`, `attack_speed`, `health`, `income`, `expenses`, `levels`, `stats`, `targets`, `simulations` | `mcp/tools/mem20gamebalancesimulatorz_tools.py` |
| `gamebalance_status` | Probe the six peer signals of mem20gamebalancesimulatorz (skill progression, player motivation, level architecture, community challenge, skill transfer, impact rewards). | — | `mcp/tools/mem20gamebalancesimulatorz_tools.py` |

### Domain `mem20memorytimemachinez` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `memorytimemachinez_as_of` | Recall grounded ledger state as of an ISO timestamp (omit when for now). Read-only; defaults to grounded-only. | `when`, `topic`, `tags`, `k`, `include_simulated` | `mcp/tools/mem20memorytimemachinez_tools.py` |
| `memorytimemachinez_doctor` | Probe the memory time machine's snapshot/rewind/replay/diff self-check. | — | `mcp/tools/mem20memorytimemachinez_tools.py` |
| `memorytimemachinez_status` | Report the memory time machine's real state: pure-function self-check plus memory_engine temporal health. | — | `mcp/tools/mem20memorytimemachinez_tools.py` |

### Domain `mem20milestoneriskpredictorz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `milestoneriskpredictorz_status` | Real status/health from mem20milestoneriskpredictorz domain. | — | `mcp/tools/mem20milestoneriskpredictorz_tools.py` |

### Domain `mem20offerassemblyfabricz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `offerassemblyfabricz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20offerassemblyfabricz_tools.py` |
| `offerassemblyfabricz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20offerassemblyfabricz_tools.py` |

### Domain `mem20offergenomeenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `offergenomeenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20offergenomeenginez_tools.py` |
| `offergenomeenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20offergenomeenginez_tools.py` |

### Domain `mem20opportunityradarz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `opportunityradarz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20opportunityradarz_tools.py` |
| `opportunityradarz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20opportunityradarz_tools.py` |

### Domain `mem20outcomesimulationlabz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `outcomesimulationlabz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20outcomesimulationlabz_tools.py` |
| `outcomesimulationlabz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20outcomesimulationlabz_tools.py` |

### Domain `mem20personalautomationcanvasz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `personalautomationcanvasz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20personalautomationcanvasz_tools.py` |
| `personalautomationcanvasz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20personalautomationcanvasz_tools.py` |

### Domain `mem20personalcognitivesearchz` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `personalcognitivesearchz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20personalcognitivesearchz_tools.py` |
| `personalcognitivesearchz_health` | Report the search index health: which retrieval halves are installed and whether the vector/BM25/graph indexes agree with the ledger. | — | `mcp/tools/mem20personalcognitivesearchz_tools.py` |
| `personalcognitivesearchz_search` | Ranked search across grounded memory: hybrid (BM25 + vector RRF fusion) with a keyword fallback, results deduped and tagged with _source. One call instead of memory_recall_hybrid / memory_recall_semantic / memory_recall. Limits: keyword mode matches on the topic field only (substring on topic, not full-text over content), so a fact whose content matches but whose topic does not is invisible to it; include_simulated only affects the keyword path and is ignored by hybrid/semantic. | `query`, `k`, `topic`, `include_simulated`, `mode` | `mcp/tools/mem20personalcognitivesearchz_tools.py` |
| `personalcognitivesearchz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20personalcognitivesearchz_tools.py` |

### Domain `mem20personalmodelevolutionz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `personalmodelevolutionz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20personalmodelevolutionz_tools.py` |
| `personalmodelevolutionz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20personalmodelevolutionz_tools.py` |

### Domain `mem20personalworkflowtwinz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `personalworkflowtwinz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20personalworkflowtwinz_tools.py` |
| `personalworkflowtwinz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20personalworkflowtwinz_tools.py` |

### Domain `mem20pipelinez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `pipelinez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20pipelinez_tools.py` |
| `pipelinez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20pipelinez_tools.py` |

### Domain `mem20planetarybatchfabricz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `planetarybatchfabricz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20planetarybatchfabricz_tools.py` |
| `planetarybatchfabricz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20planetarybatchfabricz_tools.py` |

### Domain `mem20playermotivationtwinz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `playermotivationtwinz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20playermotivationtwinz_tools.py` |
| `playermotivationtwinz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20playermotivationtwinz_tools.py` |

### Domain `mem20predictiverecallenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `predictiverecallenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20predictiverecallenginez_tools.py` |
| `predictiverecallenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20predictiverecallenginez_tools.py` |

### Domain `mem20prioritycollisionresolverz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `prioritycollisionresolverz_status` | Real status/health from mem20prioritycollisionresolverz domain. | — | `mcp/tools/mem20prioritycollisionresolverz_tools.py` |

### Domain `mem20productionplanningandtaskorchestrationpipelinez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `productionplanningandtaskorchestrationpipelinez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20productionplanningandtaskorchestrationpipelinez_tools.py` |
| `productionplanningandtaskorchestrationpipelinez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20productionplanningandtaskorchestrationpipelinez_tools.py` |

### Domain `mem20productledgrowthsimulatorz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `productledgrowthsimulatorz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20productledgrowthsimulatorz_tools.py` |
| `productledgrowthsimulatorz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20productledgrowthsimulatorz_tools.py` |

### Domain `mem20protocolautodiscoveryenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `protocolautodiscoveryenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20protocolautodiscoveryenginez_tools.py` |
| `protocolautodiscoveryenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20protocolautodiscoveryenginez_tools.py` |

### Domain `mem20realitytosoftwarecompilerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `realitytosoftwarecompilerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20realitytosoftwarecompilerz_tools.py` |
| `realitytosoftwarecompilerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20realitytosoftwarecompilerz_tools.py` |

### Domain `mem20realtimebusinesstwinz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `realtimebusinesstwinz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20realtimebusinesstwinz_tools.py` |
| `realtimebusinesstwinz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20realtimebusinesstwinz_tools.py` |

### Domain `mem20realtimeeventautopilotz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `realtimeeventautopilotz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20realtimeeventautopilotz_tools.py` |
| `realtimeeventautopilotz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20realtimeeventautopilotz_tools.py` |

### Domain `mem20realtimeteampresencez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `realtimeteampresencez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20realtimeteampresencez_tools.py` |
| `realtimeteampresencez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20realtimeteampresencez_tools.py` |

### Domain `mem20realworldimpactrewardsz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `realworldimpactrewardsz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20realworldimpactrewardsz_tools.py` |
| `realworldimpactrewardsz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20realworldimpactrewardsz_tools.py` |

### Domain `mem20remoteexperimentlabz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `remoteexperimentlabz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20remoteexperimentlabz_tools.py` |
| `remoteexperimentlabz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20remoteexperimentlabz_tools.py` |

### Domain `mem20resourceexchangemarketz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `resourceexchangemarketz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20resourceexchangemarketz_tools.py` |
| `resourceexchangemarketz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20resourceexchangemarketz_tools.py` |

### Domain `mem20retrycircuitbreakerz` (6 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `retrycircuitbreakerz_record_failure` | Record one failure of a job stage. After 3 failures in 10 minutes (configurable) for the same (job, stage) the breaker trips: an intervention-required event is emitted and retries halt until reset. | `job`, `stage`, `error` | `mcp/tools/mem20retrycircuitbreakerz_tools.py` |
| `retrycircuitbreakerz_record_success` | Record one success of a job stage. Clears the failure window for that (job, stage); never closes an open breaker. | `job`, `stage` | `mcp/tools/mem20retrycircuitbreakerz_tools.py` |
| `retrycircuitbreakerz_reset` | Manually reset (close) an open breaker for one (job, stage) after human inspection. Emits a breaker-reset event. | `job`, `stage`, `reason` | `mcp/tools/mem20retrycircuitbreakerz_tools.py` |
| `retrycircuitbreakerz_should_retry` | Ask whether a retry of a job stage is allowed right now. False when its breaker is open (tripped). | `job`, `stage` | `mcp/tools/mem20retrycircuitbreakerz_tools.py` |
| `retrycircuitbreakerz_state` | Show the breaker state for one (job, stage): open/closed, failures in window, trip count. | `job`, `stage` | `mcp/tools/mem20retrycircuitbreakerz_tools.py` |
| `retrycircuitbreakerz_status` | Estate-wide breaker summary: thresholds, tracked keys, open breakers. | — | `mcp/tools/mem20retrycircuitbreakerz_tools.py` |

### Domain `mem20revenueleakhunterz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `revenueleakhunterz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20revenueleakhunterz_tools.py` |
| `revenueleakhunterz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20revenueleakhunterz_tools.py` |

### Domain `mem20rewardforgez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `rewardforgez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20rewardforgez_tools.py` |
| `rewardforgez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20rewardforgez_tools.py` |

### Domain `mem20rigginganimationandmotionpipelinez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `rigginganimationandmotionpipelinez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20rigginganimationandmotionpipelinez_tools.py` |
| `rigginganimationandmotionpipelinez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20rigginganimationandmotionpipelinez_tools.py` |

### Domain `mem20roamingworkloadschedulerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `roamingworkloadschedulerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20roamingworkloadschedulerz_tools.py` |
| `roamingworkloadschedulerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20roamingworkloadschedulerz_tools.py` |

### Domain `mem20runtimecompatibilityenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `runtimecompatibilityenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20runtimecompatibilityenginez_tools.py` |
| `runtimecompatibilityenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20runtimecompatibilityenginez_tools.py` |

### Domain `mem20runtimepromptoptimizerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `runtimepromptoptimizerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20runtimepromptoptimizerz_tools.py` |
| `runtimepromptoptimizerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20runtimepromptoptimizerz_tools.py` |

### Domain `mem20schoolz` (19 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `mem20schoolz_create_course` | Add a course with lessons [{title, content}]. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_create_exam` | Add an exam with questions [{prompt, choices, answer}]. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_create_learning_path` | Build a learning path for a learner toward a goal skill. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_doctor` | Probe the school store. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_evaluate_task` | Record an evaluation of a learner on a task (score 0-100). | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_get_lesson` | Return one lesson from one course. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_issue_credential` | Issue a credential for a passed exam. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_list_courses` | List every course in the catalog. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_list_exams` | List every exam. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_log_session` | Log a mentorship session. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_mentor_match` | Find mentors who teach a skill. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_mentorship_hours` | Total mentorship hours, optionally filtered. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_progression_plan` | A plan for a learner to reach a goal skill. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_register_mentor` | Register a mentor and the skills they teach. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_skill_level` | Level 0-5 for a skill, optionally for one learner. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_status` | Report the school store counts. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_take_exam` | Score answers {question_id: answer} against the exam key. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_track_progress` | Record a learner's progress on one lesson. | — | `mcp/tools/mem20schoolz_tools.py` |
| `mem20schoolz_verify_credential` | Check a credential id against the store and its hash. | — | `mcp/tools/mem20schoolz_tools.py` |

### Domain `mem20secretslessworkloadidentityz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `secretslessworkloadidentityz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20secretslessworkloadidentityz_tools.py` |
| `secretslessworkloadidentityz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20secretslessworkloadidentityz_tools.py` |

### Domain `mem20securecomputecapsulesz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `securecomputecapsulesz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20securecomputecapsulesz_tools.py` |
| `securecomputecapsulesz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20securecomputecapsulesz_tools.py` |

### Domain `mem20selfhealingplansz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `selfhealingplansz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20selfhealingplansz_tools.py` |
| `selfhealingplansz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20selfhealingplansz_tools.py` |

### Domain `mem20selfoptimizingkernelz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `selfoptimizingkernelz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20selfoptimizingkernelz_tools.py` |
| `selfoptimizingkernelz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20selfoptimizingkernelz_tools.py` |

### Domain `mem20selftuningresourcegovernorz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `selftuningresourcegovernorz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20selftuningresourcegovernorz_tools.py` |
| `selftuningresourcegovernorz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20selftuningresourcegovernorz_tools.py` |

### Domain `mem20selfz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `selfz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20selfz_tools.py` |
| `selfz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20selfz_tools.py` |

### Domain `mem20sensorymemoryingestz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `sensorymemoryingestz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20sensorymemoryingestz_tools.py` |
| `sensorymemoryingestz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20sensorymemoryingestz_tools.py` |

### Domain `mem20servicebundlingenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `servicebundlingenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20servicebundlingenginez_tools.py` |
| `servicebundlingenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20servicebundlingenginez_tools.py` |

### Domain `mem20simz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `simz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20simz_tools.py` |
| `simz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20simz_tools.py` |

### Domain `mem20skillbasedprogressionbrainz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `skillbasedprogressionbrainz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20skillbasedprogressionbrainz_tools.py` |
| `skillbasedprogressionbrainz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20skillbasedprogressionbrainz_tools.py` |

### Domain `mem20skillmemorytransferz` (7 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `skillmemorytransferz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20skillmemorytransferz_tools.py` |
| `skillmemorytransferz_export` | Export a procedural skill by name, from the procedural store or, failing that, from the newest matching grounded ledger fact. Read-only. | `name`, `actor` | `mcp/tools/mem20skillmemorytransferz_tools.py` |
| `skillmemorytransferz_health` | Report skill-transfer health: count of transferred ledger facts (with duplicates) and the procedural+ledger backend. Read-only. | — | `mcp/tools/mem20skillmemorytransferz_tools.py` |
| `skillmemorytransferz_import` | WRITE: import a skill dict into the shared procedural store and, by default, append it as a grounded ledger fact under topic skill:<name> labelled "observed". Importing a skill with an existing name silently overwrites it with no warning and no versioning. The procedural copy keeps the skill's preconditions, effects and category. | `skill`, `persist`, `actor` | `mcp/tools/mem20skillmemorytransferz_tools.py` |
| `skillmemorytransferz_list` | List transferred skills from grounded ledger facts under topic skill:. Read-only. A skill re-imported N times appears N times (one entry per ledger fact). | `k` | `mcp/tools/mem20skillmemorytransferz_tools.py` |
| `skillmemorytransferz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20skillmemorytransferz_tools.py` |
| `skillmemorytransferz_transfer` | WRITE: export a skill by name and re-import it, copying it into the grounded ledger. Always persists; there is no persist=False path. | `name`, `actor` | `mcp/tools/mem20skillmemorytransferz_tools.py` |

### Domain `mem20spatialcommanduniversez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `spatialcommanduniversez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20spatialcommanduniversez_tools.py` |
| `spatialcommanduniversez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20spatialcommanduniversez_tools.py` |

### Domain `mem20specialistmodelforgez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `specialistmodelforgez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20specialistmodelforgez_tools.py` |
| `specialistmodelforgez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20specialistmodelforgez_tools.py` |

### Domain `mem20speculativeworkflowenginez` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `speculativeworkflowenginez_doctor` | Probe 6 peers. | — | `mcp/tools/mem20speculativeworkflowenginez_tools.py` |
| `speculativeworkflowenginez_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20speculativeworkflowenginez_tools.py` |

### Domain `mem20studioz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `studioz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20studioz_tools.py` |
| `studioz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20studioz_tools.py` |

### Domain `mem20styleguideagentz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `styleguideagentz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20styleguideagentz_tools.py` |
| `styleguideagentz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20styleguideagentz_tools.py` |

### Domain `mem20syntheticevaluatorarenaz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `syntheticevaluatorarenaz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20syntheticevaluatorarenaz_tools.py` |
| `syntheticevaluatorarenaz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20syntheticevaluatorarenaz_tools.py` |

### Domain `mem20twinz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `twinz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20twinz_tools.py` |
| `twinz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20twinz_tools.py` |

### Domain `mem20uniteconomicsautopilotz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `uniteconomicsautopilotz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20uniteconomicsautopilotz_tools.py` |
| `uniteconomicsautopilotz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20uniteconomicsautopilotz_tools.py` |

### Domain `mem20universalhealthnervoussystemz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `universalhealthnervoussystemz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20universalhealthnervoussystemz_tools.py` |
| `universalhealthnervoussystemz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20universalhealthnervoussystemz_tools.py` |

### Domain `mem20universalintegrationcompilerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `universalintegrationcompilerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20universalintegrationcompilerz_tools.py` |
| `universalintegrationcompilerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20universalintegrationcompilerz_tools.py` |

### Domain `mem20visualagentblackboardz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `visualagentblackboardz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20visualagentblackboardz_tools.py` |
| `visualagentblackboardz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20visualagentblackboardz_tools.py` |

### Domain `mem20visualdataflowcomposerz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `visualdataflowcomposerz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20visualdataflowcomposerz_tools.py` |
| `visualdataflowcomposerz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20visualdataflowcomposerz_tools.py` |

### Domain `mem20zerodowntimemigrationbrainz` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `zerodowntimemigrationbrainz_status` | Real status/health from mem20causalroutingbrainz domain. | — | `mcp/tools/mem20zerodowntimemigrationbrainz_tools.py` |

### Domain `mem20zerotouchnodeswarmz` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `zerotouchnodeswarmz_doctor` | Probe 6 peers. | — | `mcp/tools/mem20zerotouchnodeswarmz_tools.py` |
| `zerotouchnodeswarmz_status` | Report with 6 peer judgements. | — | `mcp/tools/mem20zerotouchnodeswarmz_tools.py` |

### Domain `memory` (55 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `memory_assess_confidence` | Explicitly set or update confidence score for a fact | `fact_id`, `confidence` | `mcp/memory_tools.py` |
| `memory_audit_contamination` | Periodic provenance audit: detect any high-confidence memory whose ultimate provenance is simulation, any simulated content leaking into grounded indexes, and any grounded fact with no established epistemic basis. | — | `mcp/memory_tools.py` |
| `memory_auto_consolidate` | Cluster similar memories and generate higher-level summaries | `topic`, `min_cluster_size`, `similarity_threshold`, `generate_summaries` | `mcp/memory_tools.py` |
| `memory_backfill_labels` | Mark pre-existing unlabeled grounded facts as 'unlabeled'. Honest, not convenient: their basis cannot be reconstructed, so they are refused by the epistemic veto until a human labels them individually. Never writes 'observed'. Does not modify content, topics, or the simulated partition. | `dry_run` | `mcp/memory_tools.py` |
| `memory_cluster` | Group related memories into clusters | `algorithm`, `num_clusters`, `min_cluster_size` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_consolidate` | Auto-merge similar memories to reduce redundancy | `threshold`, `dry_run`, `category` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_context_window` | Get memories relevant to current context | `context`, `window_size`, `recency_weight`, `relevance_weight` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_contradict` | Find facts that make conflicting claims about a topic | `topic`, `min_trust` | `mcp/memory_tools.py` |
| `memory_decay` | Apply time-based decay to memory relevance | `half_life_days`, `dry_run` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_deduplicate` | Find and remove duplicate memories | `similarity_threshold`, `dry_run` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_detect_gaps` | Detect knowledge gaps for a topic - find areas with low confidence or missing coverage | `topic`, `threshold` | `mcp/memory_tools.py` |
| `memory_entity_extract` | Extract entities and relationships from text using spaCy/LLM | `text`, `topic`, `store` | `mcp/memory_tools.py` |
| `memory_epistemic_veto` | Epistemic-layer veto: refuse a plan that rests primarily on unvalidated simulated/imagined beliefs. Pass the fact_ids the plan depends on. | `fact_ids` | `mcp/memory_tools.py` |
| `memory_export` | Export memories to various formats | `format`, `output_path`, `category`, `include_simulated` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_feedback` | Rate a fact helpful/unhelpful to train trust scores | `fact_id`, `action` | `mcp/memory_tools.py` |
| `memory_get_pinned_block` | Get a specific pinned block | `block_id` | `mcp/memory_tools.py` |
| `memory_graph_traverse` | Traverse memory graph from a starting entity | `start_entity`, `depth`, `direction` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_import` | Import memories from file | `file_path`, `format`, `merge_strategy` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_index_health` | Report whether the vector, BM25, and graph indexes still agree with the ledger, with exact counts. An index entry whose record no longer exists is a stale pointer: search finds it and then cannot resolve its content. This reports the drift instead of silently returning fewer results. | — | `mcp/memory_tools.py` |
| `memory_ingest_audio` | Transcribe audio file using Whisper and store as memories | `file_path`, `topic`, `model` | `mcp/memory_tools.py` |
| `memory_ingest_code` | Parse code files using tree-sitter and extract structural information | `file_path`, `topic`, `language` | `mcp/memory_tools.py` |
| `memory_ingest_image` | Extract text from image using OCR and store as memories | `file_path`, `topic`, `language` | `mcp/memory_tools.py` |
| `memory_ingest_pdf` | Extract text from PDF and store as memories | `file_path`, `topic`, `chunk_size` | `mcp/memory_tools.py` |
| `memory_label_coverage` | Report how many grounded facts carry an epistemic label and what they say. Answers 'is every stored fact labelled as a fact?' with a number. | — | `mcp/memory_tools.py` |
| `memory_list_pinned_blocks` | List all pinned memory blocks | — | `mcp/memory_tools.py` |
| `memory_list_simulated` | List active (non-quarantined, non-expired) simulated facts from the separate partition. | `active_only` | `mcp/memory_tools.py` |
| `memory_mood_tag` | Tag memories with mood/emotion | `memory_id`, `mood`, `intensity` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_namespace_create` | Create a namespaced memory scope for multi-agent isolation | `namespace`, `owner`, `acl`, `actor` | `mcp/memory_tools.py` |
| `memory_namespace_list` | List all memory namespaces and their ACLs | — | `mcp/memory_tools.py` |
| `memory_pin_block` | Pin a memory block as a core reference (immune to pruning/supersede) | `block_id`, `content`, `reason` | `mcp/memory_tools.py` |
| `memory_probe` | Get all facts about a specific entity | `entity`, `min_trust` | `mcp/memory_tools.py` |
| `memory_promote` | Promote a simulated fact into grounded memory ONLY via an explicit gate: supply a non-empty `confirmation`, or set resolved_via_prediction_error=true with a resolution_note. Otherwise promotion is refused. | `sim_id`, `confirmation`, `resolved_via_prediction_error`, `resolution_note` | `mcp/memory_tools.py` |
| `memory_quarantine_simulated` | Quarantine simulated facts whose TTL (decay window) has expired. | — | `mcp/memory_tools.py` |
| `memory_reason` | Compositional reasoning across multiple entities | `entities`, `min_trust` | `mcp/memory_tools.py` |
| `memory_recall` | Search and recall facts from mem20's memory system | `query`, `category`, `limit` | `mcp/memory_tools.py` |
| `memory_recall_graph` | Multi-hop entity traversal over the persisted knowledge graph. Entities are extracted at write time from topics, tags, and proper nouns; returns related entities with hop distance plus the facts that support them. Falls back to partial and substring entity matching. Reports honestly when the graph index has not been built. | `entity`, `hops`, `max_results`, `min_facts`, `topic` | `mcp/memory_tools.py` |
| `memory_recall_hybrid` | Hybrid BM25 + vector search with Reciprocal Rank Fusion and optional cross-encoder reranking. With instructions_only=true, returns the standing instructions tagged at ingest instead of similarity search — the rule a user stated in an early turn is returned by type even when the question shares none of its words. With chronological=true, retrieves for event ordering: at least 40 facts (at most 50) returned oldest first by stored sequence, each labelled with its turn id / date where the stored turn has one — the evidence for an ordering question is scattered across the conversation and similarity order cannot reconstruct a sequence. With own_mentions=true (use with chronological=true), restricts the corpus to user-role facts, feeds the BM25 half the query's content words only, and selects by BM25 alone — the vector half is skipped in this mode (on BEAM 100K it cost 11 points of recall vs BM25 alone) — for first-person ordering questions about what the USER said or did (all BEAM ordering questions contain 'I'); never the default, and wrong for any question that needs assistant turns. With instruction_guided=true, retrieves the content for a question through the standing instructions it must satisfy: one BM25-only content-word query for the question alone plus one more per retrieved rule for question + rule text, returned as the deduplicated union, base query first — the question is usually a paraphrase that avoids the key terms the rule names (version numbers, error codes, dates), so the rule text guides content retrieval; both roles are searched, the vector half is skipped (it dilutes BM25 here too), and with no standing instruction in the store it degrades to a single BM25-only content-word query; never the default. With decision_rules=true, prepends a Decision rules section ahead of the facts: the standing recency rule (when two memories state different values for the same thing, the later one is current — use it, do not report the earlier value as current, and do not abstain merely because an earlier memory disagrees) plus the stored standing instructions for the topic, retrieved by type. Use when the answer must resolve a correction or an updated value: without a rule at the decision point the reader abstains or answers with the stale value (BEAM knowledge_update: 46% abstentions, 48 of them with the updated turn already retrieved). Never the default; the facts returned are unchanged, only the rules section is added. | `query`, `k`, `topic`, `tags`, `alpha`, `rerank`, `instructions_only`, `chronological`, `own_mentions`, `instruction_guided`, `event_date_from`, `event_date_to`, `date_from`, `date_to`, `time_aware`, `decision_rules` | `mcp/memory_tools.py` |
| `memory_recall_semantic` | Pure vector-based semantic search using embeddings | `query`, `k`, `topic`, `tags`, `rerank` | `mcp/memory_tools.py` |
| `memory_reinforce` | Boost importance of a memory | `memory_id`, `boost_factor`, `reason` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_related` | Find entities structurally adjacent/connected to a given entity | `entity`, `min_trust` | `mcp/memory_tools.py` |
| `memory_scan_pii` | Scan content for PII, secrets, API keys, and sensitive data | `content`, `action` | `mcp/memory_tools.py` |
| `memory_self_audit` | Metacognitive self-audit: evaluate own knowledge quality, identify biases | `fact_id`, `topic` | `mcp/memory_tools.py` |
| `memory_set_epistemic_status` | Set the epistemic status tag on a grounded fact. 'unlabeled' marks a fact whose basis is unknown. Cannot be used on simulated facts - promote them instead. | `fact_id`, `status` | `mcp/memory_tools.py` |
| `memory_shared_recall` | Recall facts from a shared namespace with ACL checking | `namespace`, `query`, `actor`, `k` | `mcp/memory_tools.py` |
| `memory_shared_store` | Store a fact in a shared namespace with ACL checking. epistemic_status is required: declare how this claim was learned. Optional event_date (YYYY-MM-DD) records which day the fact is about; valid_from/valid_to (ISO timestamps with timezone) set the validity window; session_id/turn_id/role identify the conversation turn; update_key names the updatable slot — a new fact with the same update_key supersedes the live fact carrying it, so a preference or value update replaces rather than co-exists with the old one. | `namespace`, `content`, `tags`, `actor`, `epistemic_status`, `event_date`, `valid_from`, `valid_to`, `session_id`, `turn_id`, `role`, `update_key` | `mcp/memory_tools.py` |
| `memory_simulate_store` | Store SIMULATED / imagined content into the SEPARATE simulated partition. This content is NEVER written to grounded memory or the semantic indexes, and cannot be promoted to grounded memory without an explicit confirmation or real-world prediction-error resolution. | `topic`, `content`, `tags`, `scenario`, `sim_type`, `ttl_days` | `mcp/memory_tools.py` |
| `memory_stats` | Get detailed memory system statistics | `include_categories`, `include_temporal`, `include_health` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_status` | Get mem20 memory system status and stats | — | `mcp/memory_tools.py` |
| `memory_store` | Store a grounded fact in mem20's persistent memory system. You MUST declare epistemic_status: how this claim came to be known. Use 'observed' only for something you directly witnessed or verified (a command's real output, a file that exists). Use 'inferred' for a conclusion drawn from observations, 'agent_generated' for your own prior claim, 'hypothesis' for a guess, 'user_stated' for something the user told you. If the basis is genuinely unknown use 'unlabeled'. For invented/simulated content use memory_simulate_store instead, which keeps fiction in a separate partition. | `content`, `category`, `tags`, `epistemic_status` | `mcp/memory_tools.py` |
| `memory_timeline` | View memories in chronological order | `from_date`, `to_date`, `category`, `limit` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_triggers` | Set up event-based memory triggers | `action`, `trigger_name`, `event`, `memory_query` | `mcp/tools/enhanced_memory_tools.py` |
| `memory_unpin_block` | Unpin a previously pinned block | `block_id` | `mcp/memory_tools.py` |
| `self_model_create` | Create or update the agent's persistent self-model with capabilities, values, and history | `capabilities`, `values`, `identity`, `actor` | `mcp/memory_tools.py` |
| `self_model_get` | Retrieve a self-model by identity, or list the self-model registry when no identity is given | `identity`, `k` | `mcp/memory_tools.py` |
| `self_model_reflect` | Metacognitive reflection on own capabilities, gaps, and belief updates | `focus`, `identity` | `mcp/memory_tools.py` |

### Domain `memory_engine` (6 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `memory_engine_guard` | Run the same trust question through mem20crewz's guardrail bundle (plan-execution gate + epistemic clearance), so a crew and a direct caller cannot disagree about whether a plan runs. | `fact_ids`, `actor` | `mcp/tools/memory_engine_tools.py` |
| `memory_engine_health` | Report the memory engine's real state: ledger event count, grounded fact count, epistemic label coverage, and which retrieval halves (vector / BM25) are actually installed. Every figure is measured from the store, not estimated. | — | `mcp/tools/memory_engine_tools.py` |
| `memory_engine_namespace` | Return the memory namespace an agent owns, using mem20agentz's naming rule so the agent platform and a direct caller agree. | `agent` | `mcp/tools/memory_engine_tools.py` |
| `memory_engine_recall` | Recall facts from the memory engine with the epistemic label intact on every row. A row with no recorded basis is returned as 'unlabeled' rather than with the field absent. | `topic`, `tags`, `k`, `include_simulated` | `mcp/tools/memory_engine_tools.py` |
| `memory_engine_subsystem` | Report whether a named mem20 subsystem is installed and what it exposes, read from toolchest's on-disk catalogue. A renamed or removed subsystem shows up as absent. | `name` | `mcp/tools/memory_engine_tools.py` |
| `memory_engine_veto` | Ask whether a plan may rest on these fact ids. Returns the engine's verdict: vetoed or not, the offending ids, and any ids that resolve to nothing (a typo is reported, not ignored). | `fact_ids`, `actor` | `mcp/tools/memory_engine_tools.py` |

### Domain `ops` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `ops_cli_audit` | List every console script declared by a mem20* pyproject, with the package that declares it and whether the entry point resolves. A declared-but-missing script is reported as a finding. | `root`, `limit` | `mcp/tools/ops_tools.py` |
| `ops_registry` | Report the tool registry's real counts and generation time, so an operator can tell whether the tool list they are reading is current. | `root` | `mcp/tools/ops_tools.py` |
| `ops_wiring` | Prove mem20ops's cross-subsystem edges by calling each one: toolchest catalog, memory_engine pin_block, mem20kanbanz sha256, mem20corez CharMLP, mem20cliz build_envelope, mem20verify discover_packages. Returns per-edge ok/result. | `root` | `mcp/tools/ops_tools.py` |

### Domain `orphan_runner_detector` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `check-orphans` | List Teamz runs orphaned by a lost runner: runs still 'dispatched' in the runner state while the runner itself has not written state for longer than the heartbeat timeout (60 seconds by default). Returns the orphaned job IDs with the evidence (runner last-seen age, per-run dispatch age). Read-only: the runner state file is never written. While the runner is alive there are no orphans, because a dispatched run that is merely old is the live runner's responsibility, not a lost one. | `state_path`, `heartbeat_timeout_seconds` | `mcp/tools/orphan_runner_detector_tools.py` |

### Domain `port_authority` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `port_authority_audit` | Re-audit a prior Port Authority evidence dir from its captured raw scan: re-run classification, re-check required listeners, and re-verify artifact hashes. Use before treating a collected census as evidence. | `evidence_dir` | `mcp/tools/port_authority_tools.py` |
| `port_authority_collect` | Run the James / Port Authority evidence collector on this host: scan all listening sockets live, classify every listener against the canonical port map, hash the evidence, and record the census in the evidence DB. Returns PASSED with the evidence dir and hashes, or BLOCKED (exit_code 2) with the unclassified listeners or missing required listeners — the database is never written on a BLOCKED run. Runs on the MCP server's host; on the mem20 host that is the live estate census. | `evidence_root`, `db`, `host_scope` | `mcp/tools/port_authority_tools.py` |
| `port_authority_registry` | Return the canonical port map Port Authority audits against: every registered (protocol, port) -> service, the required listeners that must be present, the runtime-managed process rules for ephemeral ports, and the allocation-policy SHA-256 the census receipts name. | — | `mcp/tools/port_authority_tools.py` |
| `port_authority_verify` | Integrity check of an evidence dir: re-hash every artifact and compare against the hashes recorded inside the artifacts. Reports tampered or missing artifacts; a mismatch means the evidence cannot be trusted as collected. | `evidence_dir` | `mcp/tools/port_authority_tools.py` |

### Domain `procedural` (6 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `procedural_add_skill` | Add a procedural skill (how-to knowledge) with steps, preconditions, and effects | `name`, `description`, `steps`, `preconditions`, `effects`, `category` | `mcp/tools/procedural_tools.py` |
| `procedural_execute_skill` | Execute a skill with optional context | `name`, `context` | `mcp/tools/procedural_tools.py` |
| `procedural_find_skills` | Find skills matching category and/or preconditions | `category`, `preconditions` | `mcp/tools/procedural_tools.py` |
| `procedural_get_skill` | Retrieve a procedural skill by name | `name` | `mcp/tools/procedural_tools.py` |
| `procedural_learn` | Update a skill based on execution experience | `name`, `success`, `modified_steps`, `new_preconditions`, `new_effects` | `mcp/tools/procedural_tools.py` |
| `procedural_list_skills` | List all procedural skills, optionally filtered by category | `category` | `mcp/tools/procedural_tools.py` |

### Domain `productivity` (10 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `prod_goal_set` | Set a new goal | `title`, `description`, `target_date`, `milestones` | `mcp/tools/productivity_tools.py` |
| `prod_habit_track` | Track a daily habit | `habit`, `completed` | `mcp/tools/productivity_tools.py` |
| `prod_meeting_notes` | Create structured meeting notes | `title`, `attendees`, `agenda`, `notes`, `action_items` | `mcp/tools/productivity_tools.py` |
| `prod_note_create` | Create a new note | `title`, `content`, `tags` | `mcp/tools/productivity_tools.py` |
| `prod_note_search` | Search notes by content or tags | `query`, `tag` | `mcp/tools/productivity_tools.py` |
| `prod_project_create` | Create a new project | `name`, `description`, `start_date`, `end_date` | `mcp/tools/productivity_tools.py` |
| `prod_task_create` | Create a new task or todo item | `title`, `description`, `priority`, `due_date`, `tags` | `mcp/tools/productivity_tools.py` |
| `prod_task_list` | List all tasks with optional filters | `status`, `priority`, `tag` | `mcp/tools/productivity_tools.py` |
| `prod_task_update` | Update an existing task | `task_id`, `status`, `priority`, `title` | `mcp/tools/productivity_tools.py` |
| `prod_time_track` | Track time spent on a task | `task`, `action`, `duration_minutes` | `mcp/tools/productivity_tools.py` |

### Domain `rm052` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `graph_execute_reversible_plan` | Execute a multi-step plan onto a reversible execution graph: each step is credential-screened, budget-checked, recorded on the graph and written to the grounded ledger, and the run reports whether it can be fully undone. Backed by mem20reversibleexecutiongraphz (RM-052). | `plan_id`, `steps`, `family` | `mcp/tools/rm052_tools.py` |

### Domain `rm239` (1 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `vcs_asset_release_audit` | Version a large asset (scene/model/media) and audit the release: credential screening, asset budget, ledger write + read-back, store integrity, and AGS registry check. Backed by AGS pipelinez (RM-239). | `asset_id`, `content`, `family`, `triangles`, `metadata` | `mcp/tools/rm239_tools.py` |

### Domain `roadmap` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `roadmap_create` | Create a new roadmap in mem20 | `name`, `description`, `phases` | `mcp/roadmap_tools.py` |
| `roadmap_get` | Get details of a specific roadmap | `name` | `mcp/roadmap_tools.py` |
| `roadmap_list` | List all roadmaps in mem20 | — | `mcp/roadmap_tools.py` |
| `roadmap_update_phase` | Update a roadmap phase status | `roadmap`, `phase`, `status`, `notes` | `mcp/roadmap_tools.py` |

### Domain `search` (7 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `search_academic` | Search academic papers (arXiv, Semantic Scholar) | `query`, `source`, `limit`, `year_from`, `year_to` | `mcp/tools/search_tools.py` |
| `search_code` | Search code on GitHub | `query`, `language`, `limit` | `mcp/tools/search_tools.py` |
| `search_images` | Search for images on the web | `query`, `engine`, `limit`, `size` | `mcp/tools/search_tools.py` |
| `search_knowledge_base` | Search mem20's knowledge base | `query`, `category`, `limit` | `mcp/tools/search_tools.py` |
| `search_local` | Search files and directories locally | `pattern`, `path`, `file_type`, `max_results` | `mcp/tools/search_tools.py` |
| `search_news` | Search for news articles | `query`, `engine`, `limit`, `time_range` | `mcp/tools/search_tools.py` |
| `search_web` | Search the web using DuckDuckGo, Bing, or Google | `query`, `engine`, `limit`, `safe_search` | `mcp/tools/search_tools.py` |

### Domain `shapeshift` (3 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `gateway_admission` | What admission control decided for the last translation of each route | — | `mcp/tools/shapeshift_tools.py` |
| `gateway_provenance` | Where each translation was recorded, and whether braid committed it | — | `mcp/tools/shapeshift_tools.py` |
| `gateway_translate` | Translate a payload between incompatible API shapes. Goes through admission control: a prohibited purpose, a non-address route, a stubbed transform, a retired version or a lossy field mapping is refused rather than applied. | — | `mcp/tools/shapeshift_tools.py` |

### Domain `temporal` (5 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `temporal_doctor` | Probe the estate projects the temporal store is wired to. | — | `mcp/tools/temporal_tools.py` |
| `temporal_get` | Read a subject through a bi-temporal slice. | `subject`, `valid_at`, `known_at` | `mcp/tools/temporal_tools.py` |
| `temporal_ingest` | Ingest mem20's memory ledger into the temporal store, after mem20verify confirms the ledger round-trips. | `ledger_path`, `verify` | `mcp/tools/temporal_tools.py` |
| `temporal_put` | Record a belief in the bi-temporal store (refuses credentials: the store is append-only). | `subject`, `attribute`, `value_ref`, `valid_from`, `known_at` | `mcp/tools/temporal_tools.py` |
| `temporal_slices` | All four slices (current, as-of, historical, conflict) for a subject at one instant. | `subject`, `at` | `mcp/tools/temporal_tools.py` |

### Domain `thought_process` (9 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `beam_search` | Maintain top-K reasoning paths at each step instead of committing to one. More thorough than ToT for deep problems. | `problem`, `beam_width`, `depth` | `mcp/tools/thought_process.py` |
| `cognitive_substrate` | Invoke a specific paradigm from the 28-paradigm cognitive substrate. Use paradigm_id (e.g., '1_premise_validation', '3_adversarial_falsification', '14_idempotency_side_effect_audit'). | `paradigm_id`, `data`, `evaluate_branch` | `mcp/tools/thought_process.py` |
| `get_cognitive_tree_state` | Retrieves persistent telemetry data, active paths, or pruned branches for a given session. | `session_id`, `include_pruned` | `mcp/tools/thought_process.py` |
| `least_to_most` | Decompose a complex problem into sub-problems from simplest to hardest, solve each, then combine | `problem`, `sub_problems` | `mcp/tools/thought_process.py` |
| `react_reason` | Interleave reasoning with tool calls: Think → Act → Observe → Think → Act. For tasks needing external information. | `goal`, `available_tools`, `max_iterations` | `mcp/tools/thought_process.py` |
| `reflexion` | Reflect on a completed task or failure, extract lessons, and store them to memory for future improvement | `task_description`, `outcome`, `lessons`, `store_to_memory` | `mcp/tools/thought_process.py` |
| `tot_diagnose` | Specialized ToT for diagnosing issues — explores multiple root causes and solutions | `symptom`, `context`, `branches` | `mcp/tools/thought_process.py` |
| `tot_modeling` | Specialized ToT for 3D modeling decisions — explores topology, mesh flow, and construction approaches | `objective`, `constraints`, `branches` | `mcp/tools/thought_process.py` |
| `tot_reason` | ToT explores multiple reasoning paths simultaneously, evaluates each against criteria, and selects the best. Useful for complex decisions with many valid approaches. | `problem`, `branches`, `depth`, `evaluation_criteria` | `mcp/tools/thought_process.py` |

### Domain `toolchest` (2 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `toolchest_inventory` | Query the mem20 tool registry: every MCP tool, every CLI binary on PATH, and every native mem20 subsystem, with real runtime status. action=list filters by kind/category; action=search matches names and descriptions; action=show returns one entry; action=stats returns counts. | `action`, `term`, `name`, `kind`, `category`, `limit` | `mcp/tools/toolchest_tools.py` |
| `toolchest_wiring` | Prove the tool registry's cross-subsystem edges by calling each one: memory_engine pin_block, mem20kanbanz sha256, mem20ops declared_scripts, mem20corez CharMLP, mem20cliz build_envelope, mem20verify discover_packages. Returns per-edge ok/result so a broken edge is visible, not assumed. | `root` | `mcp/tools/toolchest_tools.py` |

### Domain `unity` (5 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `unity_build_project` | Build a Unity project for specified platform. OPTIONAL integration: Unity must be installed. | `project_path`, `build_path`, `platform`, `unity_executable` | `mcp/tools/unity_tools.py` |
| `unity_create_script` | Create a C# MonoBehaviour script in a Unity project. OPTIONAL integration: Unity must be installed. | `project_path`, `script_name`, `namespace`, `base_class`, `fields`, `methods` | `mcp/tools/unity_tools.py` |
| `unity_generate_asmdef` | Generate an Assembly Definition (.asmdef) file. (Writes local files; does not require the Unity executable.) | `project_path`, `asmdef_path`, `assembly_name`, `references`, `include_platforms`, `exclude_platforms` | `mcp/tools/unity_tools.py` |
| `unity_run_test` | Run Unity PlayMode or EditMode tests. OPTIONAL integration: Unity must be installed. | `project_path`, `test_mode`, `unity_executable` | `mcp/tools/unity_tools.py` |
| `unity_validate_project` | Validate Unity project structure and check for common issues. (Reads local files; does not require the Unity executable.) | `project_path` | `mcp/tools/unity_tools.py` |

### Domain `verify` (4 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `verify_drift` | Compare what the tool registry claims exists with what is actually on disk. Reports subsystems listed but missing, and directories on disk that no one listed. Drift is reported in both directions. | `root` | `mcp/tools/verify_tools.py` |
| `verify_lint` | Run the AST linters that catch known-shipped defect classes (late-binding closures, import-time sys.exit, registry/dispatch mismatch) across the estate's source. | `root`, `limit` | `mcp/tools/verify_tools.py` |
| `verify_tests` | Run each package's own test suite from its own root and report real pass/fail counts. A package whose suite cannot be run is reported as an error, never as a pass. | `packages`, `root` | `mcp/tools/verify_tools.py` |
| `verify_wiring` | Prove mem20verify's cross-subsystem edges by calling each one: toolchest catalog, memory_engine pin_block, mem20kanbanz sha256, mem20ops declared_scripts, mem20corez CharMLP, mem20cliz build_envelope. Returns per-edge ok/result. | `root` | `mcp/tools/verify_tools.py` |

### Domain `versioncontrol` (11 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `vcs_git_blame` | View git blame for a file | `path`, `file`, `line_from`, `line_to` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_branch` | List, create, or delete branches | `path`, `action`, `branch_name`, `base_branch` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_commit` | Stage and commit changes | `path`, `message`, `files`, `amend` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_diff` | View git diff | `path`, `commit1`, `commit2`, `staged` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_log` | View git commit history | `path`, `limit`, `branch`, `author`, `since` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_remote` | Push, pull, fetch operations | `path`, `action`, `remote`, `branch` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_stash` | Stash operations | `path`, `action`, `message` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_status` | Get git repository status | `path` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_git_tag` | Tag management | `path`, `action`, `tag_name`, `message` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_github_issue` | GitHub issue operations | `action`, `repo`, `issue_number`, `title`, `body`, `labels` | `mcp/tools/versioncontrol_tools.py` |
| `vcs_github_pr` | GitHub pull request operations | `action`, `repo`, `pr_number`, `title`, `body`, `base`, `head` | `mcp/tools/versioncontrol_tools.py` |

### Domain `webhook` (5 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `webhook_deliver` | Verify, admit and deliver a webhook event once per idempotency key. A duplicate is skipped, and a payload carrying a credential is refused. | `body`, `timestamp`, `signature`, `idempotency_key`, `payload`, `tolerance_seconds` | `mcp/tools/webhook_tools.py` |
| `webhook_doctor` | Probe the six estate projects the receiver is wired to. | — | `mcp/tools/webhook_tools.py` |
| `webhook_replay` | Re-deliver a JSONL event log, refusing when mem20verify reports the store cannot round-trip. | `events_path`, `verify_store` | `mcp/tools/webhook_tools.py` |
| `webhook_route_capabilities` | List the capabilities a route may target, read from toolchest's catalog. | `limit` | `mcp/tools/webhook_tools.py` |
| `webhook_verify` | Verify a webhook delivery's freshness, HMAC signature, event time and payload credential class. Returns the estate's verdicts rather than raising. | `body`, `timestamp`, `signature`, `payload`, `now`, `tolerance_seconds` | `mcp/tools/webhook_tools.py` |

### Domain `webscraping` (8 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `scrape_api` | Extract data from a JSON/XML API | `url`, `method`, `headers`, `body`, `parse_path` | `mcp/tools/webscraping_tools.py` |
| `scrape_dynamic` | Scrape a JavaScript-rendered page using Playwright | `url`, `wait_for`, `timeout`, `extract` | `mcp/tools/webscraping_tools.py` |
| `scrape_forms` | Extract form information from a page | `url` | `mcp/tools/webscraping_tools.py` |
| `scrape_page` | Scrape a web page and extract content | `url`, `extract`, `selector` | `mcp/tools/webscraping_tools.py` |
| `scrape_rss` | Parse an RSS or Atom feed | `url`, `limit` | `mcp/tools/webscraping_tools.py` |
| `scrape_sitemap` | Parse an XML sitemap | `url`, `limit` | `mcp/tools/webscraping_tools.py` |
| `scrape_structured` | Extract JSON-LD, microdata, and schema.org data | `url` | `mcp/tools/webscraping_tools.py` |
| `scrape_submit_form` | Submit a form on a web page | `url`, `form_data`, `form_index` | `mcp/tools/webscraping_tools.py` |

### Domain `world` (14 tools)

| Tool | Description | Parameters | Declaring module |
|---|---|---|---|
| `affective_add_goal` | Add or update a goal with priority and target state | `name`, `priority`, `target_state` | `mcp/tools/world_tools.py` |
| `affective_evaluate` | Evaluate a situation against values and goals | `situation` | `mcp/tools/world_tools.py` |
| `affective_get_state` | Get current affective state (values, emotions, goals, preferences) | — | `mcp/tools/world_tools.py` |
| `affective_set_emotion` | Set current emotional state | `name`, `intensity`, `cause` | `mcp/tools/world_tools.py` |
| `affective_set_value` | Set a core value with weight and description | `name`, `weight`, `description` | `mcp/tools/world_tools.py` |
| `affective_update_preference` | Update learned preference for a context | `context`, `preference`, `strength` | `mcp/tools/world_tools.py` |
| `world_model_add_rule` | Add a transition rule to the world model | `condition`, `effect`, `probability` | `mcp/tools/world_tools.py` |
| `world_model_add_variable` | Add a state variable to the world model | `name`, `initial_value`, `dynamics` | `mcp/tools/world_tools.py` |
| `world_model_get_state` | Get current world model state | — | `mcp/tools/world_tools.py` |
| `world_model_predict` | Make predictions using the world model | `query`, `horizon` | `mcp/tools/world_tools.py` |
| `world_model_record_prediction` | Record a prediction emitted by simulation for later reality-checking. Returns a prediction_id used as prediction_ref when promoting a simulated fact via resolved_via_prediction_error. | `query`, `prediction`, `horizon` | `mcp/tools/world_tools.py` |
| `world_model_reset` | Reset the world model to empty | — | `mcp/tools/world_tools.py` |
| `world_model_resolve_prediction` | Resolve a recorded prediction against reality. Set resolved_in_favor=true only when the simulated belief was confirmed; this is the evidence required to promote via prediction-error resolution. | `prediction_id`, `observed_outcome`, `resolved_in_favor` | `mcp/tools/world_tools.py` |
| `world_model_simulate` | Run world model simulation for specified steps | `steps` | `mcp/tools/world_tools.py` |

<!-- END GENERATED COMPLETE CATALOG -->
