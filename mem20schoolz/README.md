# mem20schoolz — training, certification, and onboarding content home

mem20schoolz is the school: a tracker for courses, lessons, exams,
mentorship, skill levels, and hash-verified credentials — and the mem20
content home for onboarding. A new hire's path through the school is:
check the school, build a learning path, work the lessons, check the
skill level, pass the exam, get the credential. See
`docs/EMPLOYEE-MANUAL.md`, Section 3, Procedure 3 (§3B) for the full
procedure.

## History — read this before repeating the old claim

This subsystem was **built from scratch on November 25, 2026**
(commit `ba6a712`, 621 lines) as a replacement for planned subsystems
that never existed. It was **not** consolidated from
mem20apprenticeshipruntimez, mem20trainingz, or mem20certificationz:
none of the three exists — zero matches in the 555-name source-of-truth
list (`~/workspace/your_files/mem20-z-folders-scan.md`). There is also
no "apprenticeship" model in the code, only generic mentorship
(mentors, sessions, hours, evaluations). Do not repeat the old
consolidation claim; it was false.

## The store

Records live in a JSON store, by default
`~/.mem20/mem20schoolz/state.json`, overridable with the
`MEM20_SCHOOLZ_STORE` environment variable. The school ships empty —
an empty catalog is an empty school, not a broken one. Fill it with
`create_course` / `create_exam`, or seed the onboarding course (below).

**Corrupt state is never silently reset.** If the store file cannot be
parsed, or its values have the wrong types, the file is quarantined to
`state.json.corrupt.<timestamp>` (a second quarantine in the same
second gets a numeric suffix) and the call returns
`{"ok": false, "error": "..."}`. The quarantined file is never deleted
and never overwritten by later writes; a later write rebuilds the store
from empty. Every public function returns `{"ok": false, ...}` on bad
input instead of raising a raw exception.

## The onboarding course

`seed_onboarding_course()` (CLI: `python -m mem20schoolz seed`)
creates the real onboarding course from `docs/EMPLOYEE-MANUAL.md`:
**"mem20 Agent Onboarding"** (skill `mem20-onboarding`), 6 lessons, plus
the **"mem20 Agent Onboarding Exam"** (9 questions, passing score
70.0, linked to the course). The seed is idempotent — re-running it
returns the existing course and exam with `seeded: false` instead of
duplicating them — so a fresh machine reproduces the same school.

Lessons (each cites the manual section it summarizes — no invented
rules, no invented tool names):

1. The job — what mem20 is and what "done" means (Manual §1)
2. The rules — AGENTS.md is canonical (Manual §4.0–4.1)
3. Storing and retrieving memories (Manual §3 Procedures 1–2, §1.3)
4. The tools — how to reach them (Manual §2)
5. What's expected, and what happens when you fall short (Manual §5–6)
6. Onboarding order — onbordz first, then schoolz (Manual §3 Proc. 3)

## The 19 MCP tools

The MCP tools live in `mcp/tools/mem20schoolz_tools.py`
(`SchoolzToolsMixin`); each dispatches to the same-named function in
`mem20schoolz.domain`. The domain functions are also importable from
the `mem20schoolz` package (all 19 are re-exported, plus
`seed_onboarding_course`).

| MCP tool | Domain function | What it does |
|---|---|---|
| `mem20schoolz_status` | `estate_context` | Report store counts (courses, exams, paths, credentials, mentors, sessions, evaluations, learners). |
| `mem20schoolz_doctor` | `probe` | Probe the school store (loads, directory writable). |
| `mem20schoolz_list_courses` | `list_courses` | List every course in the catalog. |
| `mem20schoolz_get_lesson` | `get_lesson` | Return one lesson (`course_id`, `lesson_id`). |
| `mem20schoolz_create_course` | `create_course` | Add a course: `title`, `skill`, `lessons` (`[{title, content}]`), optional `description`. |
| `mem20schoolz_create_learning_path` | `create_learning_path` | Build a learning path for a `learner` toward a `goal` skill; optional `course_ids`. |
| `mem20schoolz_track_progress` | `track_progress` | Record a learner's progress on one lesson (`status` `"started"` or `"completed"`). |
| `mem20schoolz_skill_level` | `skill_level` | Level 0–5 for a `skill`, optionally for one `learner`. |
| `mem20schoolz_mentor_match` | `mentor_match` | Find mentors who teach a `skill`, most experienced first. |
| `mem20schoolz_evaluate_task` | `evaluate_task` | Record an evaluation (`learner`, `task`, `score` 0–100, optional `notes`). |
| `mem20schoolz_progression_plan` | `progression_plan` | A plan for a `learner` to reach a `goal` skill, from their real level and the courses/exams/mentors that exist. |
| `mem20schoolz_mentorship_hours` | `mentorship_hours` | Total mentorship hours, optionally filtered by `learner` and/or `mentor`. |
| `mem20schoolz_register_mentor` | `register_mentor` | Register a mentor and the `skills` they teach. |
| `mem20schoolz_log_session` | `log_session` | Log a mentorship session (`learner`, mentor id, `skill`, positive `hours`). |
| `mem20schoolz_list_exams` | `list_exams` | List every exam. |
| `mem20schoolz_create_exam` | `create_exam` | Add an exam: `title`, `skill`, `questions` (`[{prompt, choices, answer}]`), optional `course_id` and `passing_score` (default 70.0). |
| `mem20schoolz_take_exam` | `take_exam` | Score `answers` (`{question_id: answer}`) against the exam key. |
| `mem20schoolz_issue_credential` | `issue_credential` | Issue a credential for a passed exam (`learner`, `exam_id`). |
| `mem20schoolz_verify_credential` | `verify_credential` | Check a credential id against the store and its hash. |

IDs are assigned by a counter: courses `course-1`, `course-2`, …;
exams `exam-1`, …; paths `path-1`, …; mentors `mentor-1`, …; lessons
inside a course `lesson-1`, `lesson-2`, … in creation order; exam
questions `q1`, `q2`, … in creation order. Always use the IDs the
tools return; do not guess them.

## Skill levels

`points = completed lessons for the skill + 2 × passed exams for the
skill`. 0 points → level 0 ("no activity"); 1–2 → 1; 3–4 → 2; 5–7 →
3; 8–11 → 4; 12+ → 5. Mentorship hours and task evaluations do not
add points.

## No enrollment step

There is no enrollment tool, no learner registry, and no roster. A
learner exists implicitly the first time their name appears in a
learning path, a progress record, an exam attempt, or an evaluation.
"Enrolling" a new hire means: create a learning path for them. A path
built against an empty catalog is recorded with empty steps — create
the courses first.

## Usage

CLI (also the `mem20schoolz` console script; gateway entry is
`python -m mem20schoolz --help`):

```
python -m mem20schoolz status        # store counts
python -m mem20schoolz doctor        # probe the store
python -m mem20schoolz seed          # seed the onboarding course + exam
python -m mem20schoolz list-courses
python -m mem20schoolz list-exams
```

Every command prints one JSON object and exits 0 on `{"ok": true}`,
1 on `{"ok": false}`.

Worked example (new hire "Nova", goal skill "memory-tools" — Manual
§3B.10): `create_course` → `create_learning_path` (learner "Nova",
goal "memory-tools") → `get_lesson` + `track_progress` per step →
`skill_level` (2 completed lessons = 2 points = level 1) →
`create_exam` → `take_exam` (`{"q1": 0}` → score 100.0, passed) →
`issue_credential` → `verify_credential` (`valid: true`).

## Credential integrity — honor-system until Jesse decides

Credentials are **honor-system** as implemented; do not present them
as stronger than they are:

- `list_exams` returns the full answer key with the exam. Anyone who
  can list exams can read the answers.
- A credential id is `cred-<first 16 hex of
  sha256("<learner>|<exam_id>|<issued>")>`. The hash has no nonce, so
  a credential re-issued in the same second overwrites the first with
  the same id.
- Credentials have no expiry and no revocation.
- `verify_credential` only checks the id against the same school store
  it was issued from, recomputing the hash. `ok: true` only means the
  check ran — read the `valid` field.

These are known caveats (audit item, Nov 29, 2026), deliberately left
unchanged pending Jesse's call. Do not silently change them.

## Tests

`mem20schoolz/mem20schoolz/tests/test_domain.py` (21 tests, all
against a temporary `MEM20_SCHOOLZ_STORE`): empty school, single-lesson
round trip, full course→exam→credential round trip, the exact
passing-score boundary (70.0 passes, 60.0 fails), the seeded course
(idempotent, questions grounded in the lessons), corrupt-state
quarantine, wrong-typed state, bad `passing_score` input,
`estate_context` with a passed path, package re-exports, the CLI, and a
mentorship round trip. Run with `python3 -m pytest
mem20schoolz/mem20schoolz/tests/test_domain.py -q`, or
`python3 tools_preflight.py mem20schoolz` (G1–G5, currently 0 problems).
