## 11. Judy and Patricia: a governance chain written from rules text

At 00:43Z on 5 December, `7486425e` landed the largest single commit of the window, and its first paragraph is a disclosure that most projects would have left out.

*"Fresh mem20-native implementation from the governance rules in Jesse's ChatGPT export (FreeStack, Jul-Aug 2026). No Judy or Patricia source code exists in that export — only rules text — so nothing here was harvested from code."*

That sentence is doing a lot of work. The repository has a harvest practice: when a block of prior work exists in the export, it is lifted and adapted, and the commit says which block. The port-authority commit two minutes later says exactly that — *"Harvest block 47 (0047_2026-08-07_Deploy_Context_Retrieval_bash.bash)"*. This commit says the opposite: there is no block to harvest, only prose describing what the system should do, so everything here was written from the description. The distinction matters because the two commits produce code of very different provenance, and a reader of the repository can tell which is which without asking.

What was built is a two-part governance chain. `mem20judyz` is the attestation layer: canon, phase shape, dependencies, human-gate placement, AI labelling, metadata — checksum-bound records that are never reused, with `verify` recomputing the candidate checksum rather than trusting the stored one. `mem20patriciaz` is the gate layer: Gate A for 100% QA and accounting coverage; Gate B for planned-versus-implemented against live git, file and pytest evidence plus a deployed checksum; repair-to-100% with a recorded change log and *honest gaps*; sole registry authority for `roadmaps/`, attestation-gated, with the attestation consumed per mutation and drift detected by `registry-verify`; certification carrying both Judy and Patricia IDs; and deployed revalidation that reopens the stage on a checksum mismatch.

Eleven MCP tools: `judy_attest`, `judy_verify_attestation`, `judy_status`, `mem20_patricia_status`, `patricia_gate_a`, `patricia_gate_b`, `patricia_repair`, `patricia_register`, `patricia_certify`, `patricia_registry_verify`, `patricia_revalidate_deployed`. Server surface 566 → 577. Gateway entries for both subsystems, and `.governance/` gitignored.

The commit's own limits are stated in the same breath: 39 tests passed across the two suites including MCP handler tests; `tools_preflight.py` does not apply because there is no `domain.py` shape, same as `mem20verify`; and *"Nothing deployed; live verification pending Jesse's go-ahead."*

That last clause is the one that turns into a bug, and it turns into it within two hours.

At 02:46Z, `fb9f4042` fixed it: *"All 11 Judy/Patricia MCP tools registered and listed fine but failed on call with `ModuleNotFoundError: No module named 'mem20judyz.attest'`."*

The cause is a Python packaging subtlety that the tests could not see because the tests ran from a different working directory. With only the repository root on `sys.path` — which is how the live server runs — the outer project directories resolved as **namespace packages**, and their submodules did not exist. The inner package was importable; the outer directory was a namespace, and a namespace package has no `__init__.py` to re-export anything. So `mem20judyz.attest` resolved to nothing.

The fix is an outer `__init__.py` shim in each package that re-exports every submodule of the inner package — `attest`, `cli`, `model` for Judy; `cli`, `gates`, `registry`, `repair` for Patricia — and registers `sys.modules` aliases so the dotted imports the MCP tools use resolve to the same module objects rather than to copies. The verification is the part I want to record, because it is a control: *"Verified in the live layout (repo root only): all five tool imports succeed, the `_judyz`/`_patriciaz` loaders run, and the no-shim control fails with the exact live ImportError."* A no-shim control that reproduces the failure is the only way to know the shim is what fixed it.

Tests after: Judy and Patricia 39 passed, `mcp/tests` 235 passed, `surface_manifest --check` 581/147, `verify_mcp.py` PASS.

> **What broke.** Eleven tools registered, appeared in `tools/list`, and failed on every call with `ModuleNotFoundError`. The cause was that the outer project directory was a namespace package under the live server's `sys.path`, so the dotted submodule path did not resolve — and the test suite did not catch it because the tests imported through a path that made the outer directory a regular package. The symptom was a missing module; the cause was that the tests and the server resolved the same import differently.

> **What we learned.** This is the second time in this window that a tool registered and could not be called — `check-orphans` was the first, and it failed for a completely different reason. Two instances of the same *class* of defect in one day is a pattern, and the pattern is: registration and invocation are tested separately, and nothing tests them together. The rule: for every MCP tool, the test that matters is a call through the same dispatch path the server uses, from the same working directory the server runs in. A test that imports the handler directly proves the handler works; it does not prove the tool works. The commit's no-shim control is the right shape for that test, and it should be the default rather than a one-off.

---

