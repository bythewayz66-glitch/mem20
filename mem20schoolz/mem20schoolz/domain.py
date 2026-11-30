"""mem20schoolz domain — training, certification, and mentorship.

The school's records live in a JSON store (default
``~/.mem20/mem20schoolz/state.json``, override with ``MEM20_SCHOOLZ_STORE``).
Courses, exams, credentials, progress, mentorship and evaluations are all
real records. The school ships empty — an empty catalog is an empty school,
not a broken one — and :func:`seed_onboarding_course` fills it with the real
onboarding course built from ``docs/EMPLOYEE-MANUAL.md``. Nothing else is
seeded and nothing is faked.

Corrupt state is never silently reset: if the store file cannot be parsed,
or its values have the wrong types, the file is quarantined to
``state.json.corrupt.<timestamp>`` and the call returns
``{"ok": false, ...}`` instead of wiping the school.
"""

from __future__ import annotations

import functools
import hashlib
import json
import os
import threading
import time
from pathlib import Path
from typing import Any

__all__ = [
    "skill_level",
    "mentor_match",
    "evaluate_task",
    "progression_plan",
    "mentorship_hours",
    "estate_context",
    "list_courses",
    "get_lesson",
    "create_learning_path",
    "track_progress",
    "list_exams",
    "take_exam",
    "issue_credential",
    "verify_credential",
    "create_course",
    "create_exam",
    "register_mentor",
    "log_session",
    "probe",
    "seed_onboarding_course",
]

_LOCK = threading.Lock()


class CorruptStoreError(Exception):
    """The school store file cannot be parsed or has wrong-typed values.

    Raised by :func:`_load` after the offending file has been quarantined
    (renamed, never deleted). Public functions catch it and return
    ``{"ok": false, ...}`` instead of letting a raw exception escape.
    """

    def __init__(self, message: str, quarantined: Path | None = None):
        super().__init__(message)
        self.quarantined = quarantined


def _guarded(fn):
    """Return ``{"ok": false}`` instead of raising on a corrupt store."""
    @functools.wraps(fn)
    def wrapper(*args, **kwargs):
        try:
            return fn(*args, **kwargs)
        except CorruptStoreError as exc:
            return _err(str(exc))
    return wrapper


def _store_path() -> Path:
    override = os.environ.get("MEM20_SCHOOLZ_STORE")
    if override:
        return Path(override).expanduser().resolve()
    return Path.home() / ".mem20" / "mem20schoolz" / "state.json"


def _empty_state() -> dict:
    return {
        "courses": {},
        "exams": {},
        "paths": {},
        "progress": [],
        "exam_attempts": [],
        "credentials": {},
        "mentors": {},
        "sessions": [],
        "evaluations": [],
        "seq": {"course": 0, "exam": 0, "path": 0, "mentor": 0},
    }


# Expected types for every top-level key in the store. A value of the wrong
# type means the store is corrupt, not merely empty.
_EXPECTED_TYPES = {
    "courses": dict,
    "exams": dict,
    "paths": dict,
    "credentials": dict,
    "mentors": dict,
    "seq": dict,
    "progress": list,
    "exam_attempts": list,
    "sessions": list,
    "evaluations": list,
}

# Keys inside the list-valued collections; every record must be an object.
_LIST_KEYS = ("progress", "exam_attempts", "sessions", "evaluations")


def _quarantine(p: Path) -> Path:
    """Rename a corrupt store file aside; never delete it, never overwrite it."""
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    target = p.with_name(f"{p.name}.corrupt.{stamp}")
    n = 1
    while target.exists():
        n += 1
        target = p.with_name(f"{p.name}.corrupt.{stamp}.{n}")
    os.replace(p, target)
    return target


def _load(store_path: str | Path | None = None) -> dict:
    p = Path(store_path).expanduser().resolve() if store_path is not None else _store_path()
    if not p.exists():
        return _empty_state()
    try:
        with open(p, "r", encoding="utf-8") as fh:
            state = json.load(fh)
    except Exception as exc:  # noqa: BLE001 - any parse failure is corruption
        quarantined = _quarantine(p)
        raise CorruptStoreError(
            f"school store {p} is unparseable ({type(exc).__name__}: {exc}); "
            f"quarantined to {quarantined}"
        ) from exc
    if not isinstance(state, dict):
        quarantined = _quarantine(p)
        raise CorruptStoreError(
            f"school store {p} must hold a JSON object, not "
            f"{type(state).__name__}; quarantined to {quarantined}"
        )
    for key, typ in _EXPECTED_TYPES.items():
        if key in state and not isinstance(state[key], typ):
            quarantined = _quarantine(p)
            raise CorruptStoreError(
                f"school store {p}: {key!r} must be a {typ.__name__}, not "
                f"{type(state[key]).__name__}; quarantined to {quarantined}"
            )
    for key in ("courses", "exams", "paths", "credentials", "mentors"):
        if key in state and not all(isinstance(v, dict) for v in state[key].values()):
            quarantined = _quarantine(p)
            raise CorruptStoreError(
                f"school store {p}: every record in {key!r} must be an object; "
                f"quarantined to {quarantined}"
            )
    for key in _LIST_KEYS:
        if key in state and not all(isinstance(v, dict) for v in state[key]):
            quarantined = _quarantine(p)
            raise CorruptStoreError(
                f"school store {p}: every record in {key!r} must be an object; "
                f"quarantined to {quarantined}"
            )
    seq = state.get("seq")
    if isinstance(seq, dict):
        for kind, value in seq.items():
            if kind in ("course", "exam", "path", "mentor") and not isinstance(value, int):
                quarantined = _quarantine(p)
                raise CorruptStoreError(
                    f"school store {p}: seq[{kind!r}] must be an integer, not "
                    f"{type(value).__name__}; quarantined to {quarantined}"
                )
    base = _empty_state()
    base.update({k: v for k, v in state.items() if k in base})
    return base


def _save(state: dict) -> None:
    p = _store_path()
    p.parent.mkdir(parents=True, exist_ok=True)
    tmp = p.with_suffix(".tmp")
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(state, fh, indent=2, default=str)
    os.replace(tmp, p)


def _now() -> str:
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())


def _next_id(state: dict, kind: str) -> str:
    state["seq"][kind] = state["seq"].get(kind, 0) + 1
    return f"{kind}-{state['seq'][kind]}"


def _err(message: str) -> dict:
    return {"ok": False, "error": message}


# ---------------------------------------------------------------- courses
@_guarded
def create_course(title: str, skill: str, lessons: list, description: str = "") -> dict:
    """Add a course with ``lessons`` as [{title, content}] (ids assigned)."""
    if not title or not skill:
        return _err("title and skill are required")
    if not isinstance(lessons, list) or not lessons:
        return _err("lessons must be a non-empty list of {title, content}")
    with _LOCK:
        state = _load()
        course_id = _next_id(state, "course")
        norm = []
        for i, lesson in enumerate(lessons, 1):
            if not isinstance(lesson, dict) or not lesson.get("title"):
                return _err(f"lesson {i} needs a title")
            norm.append(
                {
                    "id": f"lesson-{i}",
                    "title": lesson["title"],
                    "content": lesson.get("content", ""),
                }
            )
        course = {
            "id": course_id,
            "title": title,
            "skill": skill,
            "description": description,
            "lessons": norm,
            "created": _now(),
        }
        state["courses"][course_id] = course
        _save(state)
        return {"ok": True, "course": course}


@_guarded
def list_courses() -> dict:
    """List every course in the catalog (empty when none have been added)."""
    with _LOCK:
        state = _load()
        courses = sorted(state["courses"].values(), key=lambda c: c["id"])
    return {"ok": True, "count": len(courses), "courses": courses}


@_guarded
def get_lesson(course_id: str, lesson_id: str) -> dict:
    """Return one lesson from one course."""
    with _LOCK:
        state = _load()
        course = state["courses"].get(course_id)
        if course is None:
            return _err(f"unknown course: {course_id}")
        for lesson in course["lessons"]:
            if lesson["id"] == lesson_id:
                return {"ok": True, "course_id": course_id, "lesson": lesson}
        return _err(f"unknown lesson {lesson_id} in course {course_id}")


@_guarded
def create_learning_path(learner: str, goal: str, course_ids: list | None = None) -> dict:
    """Build a learning path for ``learner`` toward ``goal`` (a skill).

    When ``course_ids`` is omitted, every course for that skill is used, in
    id order. A path with no matching courses is still recorded, with its
    steps empty — the school has no course for that skill yet.
    """
    if not learner or not goal:
        return _err("learner and goal are required")
    with _LOCK:
        state = _load()
        if course_ids is None:
            course_ids = [
                c["id"] for c in sorted(state["courses"].values(), key=lambda c: c["id"])
                if c["skill"] == goal
            ]
        else:
            missing = [c for c in course_ids if c not in state["courses"]]
            if missing:
                return _err(f"unknown courses: {', '.join(missing)}")
        steps = []
        for cid in course_ids:
            course = state["courses"][cid]
            steps.extend(
                {"course_id": cid, "lesson_id": l["id"], "title": l["title"]}
                for l in course["lessons"]
            )
        path_id = _next_id(state, "path")
        path = {
            "id": path_id,
            "learner": learner,
            "goal": goal,
            "course_ids": list(course_ids),
            "steps": steps,
            "created": _now(),
        }
        state["paths"][path_id] = path
        _save(state)
        return {"ok": True, "path": path}


@_guarded
def track_progress(learner: str, course_id: str, lesson_id: str, status: str = "completed") -> dict:
    """Record ``learner``'s progress on one lesson."""
    if not learner or not course_id or not lesson_id:
        return _err("learner, course_id and lesson_id are required")
    if status not in ("started", "completed"):
        return _err("status must be 'started' or 'completed'")
    lesson = get_lesson(course_id, lesson_id)
    if not lesson.get("ok"):
        return lesson
    with _LOCK:
        state = _load()
        record = {
            "learner": learner,
            "course_id": course_id,
            "lesson_id": lesson_id,
            "status": status,
            "ts": _now(),
        }
        state["progress"].append(record)
        _save(state)
        return {"ok": True, "progress": record}


# ------------------------------------------------------------------ exams
@_guarded
def create_exam(
    title: str,
    skill: str,
    questions: list,
    course_id: str | None = None,
    passing_score: float = 70.0,
) -> dict:
    """Add an exam. ``questions`` are [{prompt, choices, answer}] where
    ``answer`` is the index of the correct choice (or the exact text)."""
    if not title or not skill:
        return _err("title and skill are required")
    if not isinstance(questions, list) or not questions:
        return _err("questions must be a non-empty list")
    try:
        passing_score = float(passing_score)
    except (TypeError, ValueError):
        return _err("passing_score must be a number")
    if not 0 <= passing_score <= 100:
        return _err("passing_score must be between 0 and 100")
    with _LOCK:
        state = _load()
        if course_id is not None and course_id not in state["courses"]:
            return _err(f"unknown course: {course_id}")
        norm = []
        for i, q in enumerate(questions, 1):
            if not isinstance(q, dict) or not q.get("prompt") or "answer" not in q:
                return _err(f"question {i} needs a prompt and an answer")
            norm.append(
                {
                    "id": f"q{i}",
                    "prompt": q["prompt"],
                    "choices": list(q.get("choices", [])),
                    "answer": q["answer"],
                }
            )
        exam_id = _next_id(state, "exam")
        exam = {
            "id": exam_id,
            "title": title,
            "skill": skill,
            "course_id": course_id,
            "passing_score": passing_score,
            "questions": norm,
            "created": _now(),
        }
        state["exams"][exam_id] = exam
        _save(state)
        return {"ok": True, "exam": exam}


@_guarded
def list_exams() -> dict:
    """List every exam (empty when none have been added)."""
    with _LOCK:
        state = _load()
        exams = sorted(state["exams"].values(), key=lambda e: e["id"])
    return {"ok": True, "count": len(exams), "exams": exams}


@_guarded
def take_exam(learner: str, exam_id: str, answers: dict) -> dict:
    """Score ``answers`` ({question_id: answer}) against the exam key."""
    if not learner or not exam_id:
        return _err("learner and exam_id are required")
    if not isinstance(answers, dict):
        return _err("answers must be an object mapping question id to answer")
    with _LOCK:
        state = _load()
        exam = state["exams"].get(exam_id)
        if exam is None:
            return _err(f"unknown exam: {exam_id}")
        correct = 0
        detail = {}
        for q in exam["questions"]:
            given = answers.get(q["id"])
            expected = q["answer"]
            if isinstance(expected, int) and q["choices"]:
                hit = given == expected or given == q["choices"][expected]
            else:
                hit = str(given) == str(expected)
            detail[q["id"]] = bool(hit)
            correct += int(bool(hit))
        total = len(exam["questions"])
        score = round(100.0 * correct / total, 1) if total else 0.0
        passed = score >= exam["passing_score"]
        attempt = {
            "learner": learner,
            "exam_id": exam_id,
            "score": score,
            "passed": passed,
            "correct": correct,
            "total": total,
            "ts": _now(),
        }
        state["exam_attempts"].append(attempt)
        _save(state)
        return {"ok": True, "attempt": attempt, "detail": detail}


@_guarded
def issue_credential(learner: str, exam_id: str) -> dict:
    """Issue a credential to ``learner`` for ``exam_id``.

    Requires a passing attempt on that exam. The credential id is a hash of
    learner + exam + issue time, so it can be verified later.
    """
    if not learner or not exam_id:
        return _err("learner and exam_id are required")
    with _LOCK:
        state = _load()
        exam = state["exams"].get(exam_id)
        if exam is None:
            return _err(f"unknown exam: {exam_id}")
        passed = any(
            a["learner"] == learner and a["exam_id"] == exam_id and a["passed"]
            for a in state["exam_attempts"]
        )
        if not passed:
            return _err(f"{learner} has no passing attempt on {exam_id}")
        issued = _now()
        digest = hashlib.sha256(f"{learner}|{exam_id}|{issued}".encode()).hexdigest()[:16]
        credential_id = f"cred-{digest}"
        credential = {
            "id": credential_id,
            "learner": learner,
            "exam_id": exam_id,
            "title": exam["title"],
            "skill": exam["skill"],
            "issued": issued,
            "hash": digest,
        }
        state["credentials"][credential_id] = credential
        _save(state)
        return {"ok": True, "credential": credential}


@_guarded
def verify_credential(credential_id: str) -> dict:
    """Check a credential id against the store and its hash."""
    if not credential_id:
        return _err("credential_id is required")
    with _LOCK:
        state = _load()
        credential = state["credentials"].get(credential_id)
        if credential is None:
            return {"ok": True, "valid": False, "credential_id": credential_id}
        expected = hashlib.sha256(
            f"{credential['learner']}|{credential['exam_id']}|{credential['issued']}".encode()
        ).hexdigest()[:16]
        valid = expected == credential["hash"] and credential_id == f"cred-{expected}"
        return {"ok": True, "valid": valid, "credential": credential}


# ------------------------------------------------------------- mentorship
@_guarded
def register_mentor(name: str, skills: list) -> dict:
    """Register a mentor and the skills they can teach."""
    if not name or not skills:
        return _err("name and skills are required")
    with _LOCK:
        state = _load()
        mentor_id = _next_id(state, "mentor")
        mentor = {"id": mentor_id, "name": name, "skills": list(skills), "created": _now()}
        state["mentors"][mentor_id] = mentor
        _save(state)
        return {"ok": True, "mentor": mentor}


@_guarded
def mentor_match(learner: str, skill: str) -> dict:
    """Find mentors who teach ``skill``, most experienced first."""
    if not learner or not skill:
        return _err("learner and skill are required")
    with _LOCK:
        state = _load()
        hours = {}
        for s in state["sessions"]:
            try:
                h = float(s.get("hours", 0))
            except (TypeError, ValueError):
                h = 0.0
            hours[s.get("mentor")] = hours.get(s.get("mentor"), 0.0) + h
        matches = [
            {**m, "hours_taught": hours.get(m.get("id"), 0.0)}
            for m in state["mentors"].values()
            if skill in (m.get("skills") or [])
        ]
        matches.sort(key=lambda m: m["hours_taught"], reverse=True)
    return {"ok": True, "learner": learner, "skill": skill, "count": len(matches), "mentors": matches}


@_guarded
def log_session(learner: str, mentor: str, skill: str, hours: float) -> dict:
    """Log a mentorship session of ``hours`` with mentor ``mentor``."""
    if not learner or not mentor or not skill:
        return _err("learner, mentor and skill are required")
    try:
        hours = float(hours)
    except (TypeError, ValueError):
        return _err("hours must be a number")
    if hours <= 0:
        return _err("hours must be positive")
    with _LOCK:
        state = _load()
        if mentor not in state["mentors"]:
            return _err(f"unknown mentor: {mentor}")
        record = {
            "learner": learner,
            "mentor": mentor,
            "skill": skill,
            "hours": hours,
            "ts": _now(),
        }
        state["sessions"].append(record)
        _save(state)
        return {"ok": True, "session": record}


@_guarded
def mentorship_hours(learner: str | None = None, mentor: str | None = None) -> dict:
    """Total mentorship hours, optionally filtered by learner or mentor."""
    with _LOCK:
        state = _load()
        total = 0.0
        count = 0
        for s in state["sessions"]:
            if learner is not None and s.get("learner") != learner:
                continue
            if mentor is not None and s.get("mentor") != mentor:
                continue
            try:
                total += float(s.get("hours", 0))
            except (TypeError, ValueError):
                continue
            count += 1
    return {"ok": True, "learner": learner, "mentor": mentor, "hours": total, "sessions": count}


@_guarded
def evaluate_task(learner: str, task: str, score: float, notes: str = "") -> dict:
    """Record an evaluation of ``learner`` on ``task`` (score 0-100)."""
    if not learner or not task:
        return _err("learner and task are required")
    try:
        score = float(score)
    except (TypeError, ValueError):
        return _err("score must be a number")
    if not 0 <= score <= 100:
        return _err("score must be between 0 and 100")
    with _LOCK:
        state = _load()
        record = {
            "learner": learner,
            "task": task,
            "score": score,
            "notes": notes,
            "ts": _now(),
        }
        state["evaluations"].append(record)
        _save(state)
        return {"ok": True, "evaluation": record}


def _skill_points(state: dict, learner: str, skill: str) -> tuple[int, int]:
    """(completed lessons, passed exams) for ``learner`` on ``skill``."""
    lessons = 0
    for p in state["progress"]:
        if p.get("learner") != learner or p.get("status") != "completed":
            continue
        course = state["courses"].get(p.get("course_id"))
        if course and course.get("skill") == skill:
            lessons += 1
    exams = 0
    for a in state["exam_attempts"]:
        if a.get("learner") != learner or not a.get("passed"):
            continue
        exam = state["exams"].get(a.get("exam_id"))
        if exam and exam.get("skill") == skill:
            exams += 1
    return lessons, exams


@_guarded
def skill_level(skill: str, learner: str | None = None) -> dict:
    """Level 0-5 for ``skill``.

    With a learner, the level is computed from their real records:
    points = completed lessons + 2 x passed exams (0 -> 0, 1-2 -> 1,
    3-4 -> 2, 5-7 -> 3, 8-11 -> 4, 12+ -> 5). Without a learner, returns
    the level scale itself.
    """
    if not skill:
        return _err("skill is required")
    scale = {
        0: "no activity",
        1: "1-2 points",
        2: "3-4 points",
        3: "5-7 points",
        4: "8-11 points",
        5: "12+ points",
    }
    if learner is None:
        return {"ok": True, "skill": skill, "scale": scale}
    with _LOCK:
        state = _load()
        lessons, exams = _skill_points(state, learner, skill)
    points = lessons + 2 * exams
    if points == 0:
        level = 0
    elif points <= 2:
        level = 1
    elif points <= 4:
        level = 2
    elif points <= 7:
        level = 3
    elif points <= 11:
        level = 4
    else:
        level = 5
    return {
        "ok": True,
        "skill": skill,
        "learner": learner,
        "level": level,
        "description": scale[level],
        "points": points,
        "lessons_completed": lessons,
        "exams_passed": exams,
    }


@_guarded
def progression_plan(learner: str, goal: str) -> dict:
    """A plan for ``learner`` to reach ``goal`` (a skill).

    Built from the learner's real level plus the courses and exams that
    exist for that skill, in order. When nothing exists for the skill yet,
    the plan says so instead of inventing steps.
    """
    if not learner or not goal:
        return _err("learner and goal are required")
    level = skill_level(goal, learner)
    if not level.get("ok"):
        return level
    with _LOCK:
        state = _load()
        courses = [
            {"id": c["id"], "title": c["title"], "lessons": len(c["lessons"])}
            for c in sorted(state["courses"].values(), key=lambda c: c["id"])
            if c["skill"] == goal
        ]
        exams = [
            {"id": e["id"], "title": e["title"], "passing_score": e["passing_score"]}
            for e in sorted(state["exams"].values(), key=lambda e: e["id"])
            if e["skill"] == goal
        ]
        mentors = [m for m in state["mentors"].values() if goal in (m.get("skills") or [])]
    steps = []
    for c in courses:
        steps.append(f"Complete course {c['id']}: {c['title']} ({c['lessons']} lessons)")
    for e in exams:
        steps.append(f"Pass exam {e['id']}: {e['title']} (needs {e['passing_score']}%)")
    if mentors:
        steps.append(f"Book a mentor: {', '.join(m.get('name', m.get('id', '?')) for m in mentors)}")
    if not steps:
        steps = [f"No courses, exams, or mentors exist for {goal} yet — add some first."]
    return {
        "ok": True,
        "learner": learner,
        "goal": goal,
        "current_level": level["level"],
        "points": level["points"],
        "courses": courses,
        "exams": exams,
        "mentors": [m.get("name", m.get("id", "?")) for m in mentors],
        "steps": steps,
    }


# ------------------------------------------------------------------- seed
# The onboarding course: built from docs/EMPLOYEE-MANUAL.md (written
# 2026-11-29, repo HEAD c7d34f8, live surface verified the same day).
# Every lesson is a faithful summary of the manual section it cites — no
# invented rules, no invented tool names. Pointers name the manual section
# so a learner can read the full text there.

ONBOARDING_COURSE_TITLE = "mem20 Agent Onboarding"
ONBOARDING_COURSE_SKILL = "mem20-onboarding"
ONBOARDING_EXAM_TITLE = "mem20 Agent Onboarding Exam"

_ONBOARDING_LESSONS = [
    {
        "title": "The job — what mem20 is and what 'done' means",
        "content": (
            "mem20 is 'a trusted, auditable memory + world-model layer for agents' "
            "(README). It ships as an MCP server (JSON-RPC 2.0 over stdio) plus an "
            "estate of independently packaged subsystems; version 4.0.0. Your job: "
            "fix real problems completely; read before you write; use the tools and "
            "SDKs, never go around them; leave a trace (DIARY.md, failures.md, the "
            "es// close-out: save context and self model, commit, push, merge, "
            "report). A fix is DONE only when all three have happened: it is "
            "pushed to GitHub, deployed to jnet1, and verified live through the "
            "real path (GitHub: bythewayz66-glitch/mem20, main; jnet1: /opt/mem20, "
            "service restarted). 'Done except deployment' is not done — it is "
            "two-thirds of done. Source: Employee Manual, Section 1."
        ),
    },
    {
        "title": "The rules — AGENTS.md is canonical",
        "content": (
            "The root AGENTS.md is the canonical rules file for mem20 — by founder "
            "decision #5, recorded in DIARY.md on 2026-11-25, not by anything in "
            "the file itself. When AGENTS.md and another rules doc disagree, "
            "AGENTS.md wins; record the conflict in DIARY.md instead of silently "
            "following the other doc. The top rules (AGENTS.md lines 1-13): no fake "
            "code; no placeholders; no stubs; no 'implement later'; no fake "
            "implementations; write real, working code only; do not add TODO / "
            "FIXME / XXX or placeholder comments; do not create mock / fake / dummy "
            "functions or classes; do not return hardcoded fake data to pass tests; "
            "implement complete functionality or do not add the code; no npm — use "
            "yarn. Source: Employee Manual, Section 4.0-4.1; root AGENTS.md."
        ),
    },
    {
        "title": "Storing and retrieving memories",
        "content": (
            "Store a grounded fact with memory_store — there is NO tool called "
            "memory_remember. One fact per call, and epistemic_status is required: "
            "declare how the claim was learned. The seven statuses are observed, "
            "inferred, imagined, user_stated, hypothesis, agent_generated, and "
            "unlabeled (honest for a claim whose basis was never established). "
            "Unvalidated statuses — imagined, hypothesis, agent_generated, "
            "unlabeled — may not be relied on: the epistemic veto refuses plans "
            "resting on them. Retrieve with memory_recall (most recent facts, not "
            "a keyword search), memory_recall_semantic (by meaning), "
            "memory_recall_hybrid (the default: meaning plus exact words), or "
            "memory_recall_graph (multi-hop through entities). If a stored fact's "
            "label is wrong, correct it with memory_set_epistemic_status. Source: "
            "Employee Manual, Section 3 Procedures 1-2, Section 1.3, Section 5."
        ),
    },
    {
        "title": "The tools — how to reach them",
        "content": (
            "Call any tool with one MCP tools/call to the mem20 MCP server, using "
            "the tool's exact, case-sensitive name. There is no other access path. "
            "The live surface was verified 2026-11-29 at 546 tools across 138 "
            "domains — but counts move, so re-measure with a live tools/list "
            "before quoting a number, and never quote one from memory. Do not "
            "infer a tool's domain from its name prefix: prefixes overlap "
            "(memory_* tools sit in both the memory and memory_engine domains). "
            "Source: Employee Manual, Section 2."
        ),
    },
    {
        "title": "What's expected, and what happens when you fall short",
        "content": (
            "Verify first. Put evidence with every claim. Choose honesty over "
            "convenience, every time. If you do not know, say so; if you cannot "
            "verify, mark it UNVERIFIED or leave it out. Never invent a tool name, "
            "a procedure, a number, or a penalty. The founding principle (Jesse, "
            "Nov 29, 2026): every rule set in mem20 exists to fight lying and fake "
            "coding. There is no penalty table in the rules — the real consequence "
            "is trust (the November 28, 2026 incident cost Playto the founder's "
            "trust). The enforced refusals that are real: validate_epistemic_status "
            "raises ValueError on a missing or invalid status and the fact is not "
            "stored; require_epistemic_clearance raises PermissionError. And main "
            "has no branch protection (verified 2026-11-29: HTTP 404 'Branch not "
            "protected'), so a failing CI run does not block a merge. Source: "
            "Employee Manual, Sections 5-6."
        ),
    },
    {
        "title": "Onboarding order — onbordz first, then schoolz",
        "content": (
            "Send a new hire through mem20AIonbordz FIRST: it generates a verified "
            "onboarding pack from live probes of the host (mem20aionbordz new / "
            "verify / pin / list — spelled 'onbord', no 'a'). THEN schoolz: "
            "courses, lessons, exams, and a hash-verified credential. No coded "
            "handoff exists between the two systems — the sequence is the briefed "
            "order, not a coded integration, so do not claim otherwise. There is "
            "no enrollment step in schoolz: a learning path IS enrollment, and a "
            "learner exists implicitly the first time their name appears in a "
            "learning path, a progress record, an exam attempt, or an evaluation. "
            "Source: Employee Manual, Section 3 Procedure 3, Section 3B.0."
        ),
    },
]

_ONBOARDING_QUESTIONS = [
    {
        "prompt": "A fix is done when?",
        "choices": [
            "The code looks right on your machine",
            "It is pushed to GitHub, deployed to jnet1, and verified live",
            "It is pushed to GitHub",
            "It is deployed to jnet1",
        ],
        "answer": 1,
    },
    {
        "prompt": "Which document is the canonical rules file for mem20, and where does that status come from?",
        "choices": [
            "AGENTS.md, because the file itself says so",
            "AGENTS.md, by founder decision #5 recorded in DIARY.md",
            "CANONICAL.md, because it is about the repository",
            "CONTRIBUTING.md",
        ],
        "answer": 1,
    },
    {
        "prompt": "Which tool stores a grounded fact?",
        "choices": ["memory_remember", "memory_store", "memory_simulate_store", "memory_recall"],
        "answer": 1,
    },
    {
        "prompt": "A claim whose basis was never established should be stored with which epistemic status?",
        "choices": ["observed", "verified", "unlabeled", "inferred"],
        "answer": 2,
    },
    {
        "prompt": "Which statuses are unvalidated, so a plan resting on them is refused by the veto?",
        "choices": [
            "imagined, hypothesis, agent_generated, unlabeled",
            "observed, inferred, user_stated",
            "observed, user_stated, unlabeled",
            "inferred, imagined, observed",
        ],
        "answer": 0,
    },
    {
        "prompt": "How do you call a mem20 tool?",
        "choices": [
            "One MCP tools/call with the exact, case-sensitive tool name",
            "Import memory_engine from your own script",
            "Guess the name from the domain prefix",
            "Any of these",
        ],
        "answer": 0,
    },
    {
        "prompt": "What happens when you try to store a grounded fact with no epistemic_status?",
        "choices": [
            "It is stored as unlabeled",
            "validate_epistemic_status raises ValueError and the fact is not stored",
            "It is stored as observed",
            "Only a warning is logged",
        ],
        "answer": 1,
    },
    {
        "prompt": "What is the onboarding order for a new hire?",
        "choices": [
            "schoolz first, then mem20AIonbordz",
            "mem20AIonbordz pack first, then schoolz",
            "Either order — a coded handoff links them",
            "schoolz only; onbordz does not exist",
        ],
        "answer": 1,
    },
    {
        "prompt": "The manual's surface count (546 tools / 138 domains) was verified 2026-11-29. What should you do before quoting a tool count?",
        "choices": [
            "Re-measure it with a live tools/list",
            "Quote the manual's number from memory",
            "Guess from the domain list",
            "Use the number from any README",
        ],
        "answer": 0,
    },
]


@_guarded
def seed_onboarding_course() -> dict:
    """Create the onboarding course + exam from docs/EMPLOYEE-MANUAL.md.

    Idempotent: if the course (or exam) already exists, it is returned as
    found and nothing is duplicated — a re-run reports ``seeded: false``.
    The course is the school's content home for onboarding; the exam's
    questions are answerable from the lessons. Run it from the CLI with
    ``python -m mem20schoolz seed``.
    """
    courses = list_courses()
    if not courses.get("ok"):
        return courses
    course = next(
        (
            c
            for c in courses["courses"]
            if c["title"] == ONBOARDING_COURSE_TITLE and c["skill"] == ONBOARDING_COURSE_SKILL
        ),
        None,
    )
    seeded_course = False
    if course is None:
        created = create_course(
            ONBOARDING_COURSE_TITLE,
            ONBOARDING_COURSE_SKILL,
            _ONBOARDING_LESSONS,
            description=(
                "Onboarding for a brand-new mem20 agent, built from "
                "docs/EMPLOYEE-MANUAL.md: the job and the done bar, the rules, "
                "the memory procedures, the tools, what's expected, and the "
                "onboarding order."
            ),
        )
        if not created.get("ok"):
            return created
        course = created["course"]
        seeded_course = True
    exams = list_exams()
    if not exams.get("ok"):
        return exams
    exam = next(
        (
            e
            for e in exams["exams"]
            if e["title"] == ONBOARDING_EXAM_TITLE and e["skill"] == ONBOARDING_COURSE_SKILL
        ),
        None,
    )
    seeded_exam = False
    if exam is None:
        created = create_exam(
            ONBOARDING_EXAM_TITLE,
            ONBOARDING_COURSE_SKILL,
            _ONBOARDING_QUESTIONS,
            course_id=course["id"],
            passing_score=70.0,
        )
        if not created.get("ok"):
            return created
        exam = created["exam"]
        seeded_exam = True
    return {
        "ok": True,
        "seeded": seeded_course or seeded_exam,
        "course": course,
        "exam": exam,
    }


# ------------------------------------------------------------------ status
@_guarded
def estate_context(store_path: str | Path | None = None) -> dict:
    """Real counts from the school store.

    When ``store_path`` is given, the counts come from that file and the
    reported ``store`` is that path; when it is omitted, the configured
    store (``MEM20_SCHOOLZ_STORE`` or the default) is used. A path is
    never reported for one file while the counts are read from another.
    """
    path = Path(store_path).expanduser().resolve() if store_path is not None else _store_path()
    with _LOCK:
        state = _load(path)
        learners = sorted(
            {p.get("learner") for p in state["progress"]}
            | {a.get("learner") for a in state["exam_attempts"]}
            | {e.get("learner") for e in state["evaluations"]}
            - {None}
        )
        ctx = {
            "ok": True,
            "store": str(path),
            "courses": len(state["courses"]),
            "exams": len(state["exams"]),
            "paths": len(state["paths"]),
            "credentials": len(state["credentials"]),
            "mentors": len(state["mentors"]),
            "sessions": len(state["sessions"]),
            "evaluations": len(state["evaluations"]),
            "learners": len(learners),
        }
    return ctx


@_guarded
def probe() -> dict:
    """Check the school store loads and the directory is writable."""
    p = _store_path()
    try:
        state = _load()
        p.parent.mkdir(parents=True, exist_ok=True)
        writable = os.access(p.parent, os.W_OK)
        return {
            "ok": writable,
            "store": str(p),
            "exists": p.exists(),
            "writable": writable,
            "courses": len(state["courses"]),
            "exams": len(state["exams"]),
            "credentials": len(state["credentials"]),
        }
    except Exception as exc:  # noqa: BLE001
        return {"ok": False, "store": str(p), "error": f"{type(exc).__name__}: {exc}"}
