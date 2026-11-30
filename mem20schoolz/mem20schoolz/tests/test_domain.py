"""Tests for mem20schoolz.

Every test runs against a temporary MEM20_SCHOOLZ_STORE, so nothing here
touches the real school store. Coverage: the empty school, a full round
trip (course -> learning path -> progress -> skill level -> exam ->
credential -> verify), the exact passing-score boundary, the seeded
onboarding course (idempotent, exam questions grounded in the lessons),
corrupt-state quarantine (never a silent reset), wrong-typed state,
bad passing_score input, estate_context with a passed path, the package
re-exports, the CLI, and a mentorship round trip.
"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

import mem20schoolz
from mem20schoolz import domain
from mem20schoolz import runtime


@pytest.fixture()
def store(monkeypatch, tmp_path):
    """Point the school store at a fresh temp file."""
    path = tmp_path / "state.json"
    monkeypatch.setenv("MEM20_SCHOOLZ_STORE", str(path))
    return path


def _correct_answers(exam):
    return {q["id"]: q["answer"] for q in exam["questions"]}


# ------------------------------------------------------------------- empty

def test_empty_school_reports_zero_counts(store):
    ctx = domain.estate_context()
    assert ctx == {
        "ok": True,
        "store": str(store),
        "courses": 0,
        "exams": 0,
        "paths": 0,
        "credentials": 0,
        "mentors": 0,
        "sessions": 0,
        "evaluations": 0,
        "learners": 0,
    }
    assert domain.list_courses() == {"ok": True, "count": 0, "courses": []}
    assert domain.list_exams() == {"ok": True, "count": 0, "exams": []}
    assert domain.probe()["ok"] is True


def test_single_course_single_lesson_round_trip(store):
    created = domain.create_course(
        "One lesson", "solo", [{"title": "Only lesson", "content": "Do the thing."}]
    )
    assert created["ok"] is True
    course = created["course"]
    assert course["id"] == "course-1"
    assert [lesson["id"] for lesson in course["lessons"]] == ["lesson-1"]
    lesson = domain.get_lesson("course-1", "lesson-1")
    assert lesson["ok"] is True
    assert lesson["lesson"]["title"] == "Only lesson"
    assert domain.get_lesson("course-1", "lesson-9")["ok"] is False
    assert domain.get_lesson("course-9", "lesson-1")["ok"] is False


# --------------------------------------------------------------- round trip

def test_round_trip_course_exam_credential(store):
    course = domain.create_course(
        "Memory tools",
        "memory-tools",
        [
            {"title": "Storing a memory", "content": "Call memory_store."},
            {"title": "Recalling a memory", "content": "Call memory_recall_hybrid."},
        ],
    )["course"]
    path = domain.create_learning_path("Nova", "memory-tools")["path"]
    assert path["id"] == "path-1"
    assert len(path["steps"]) == 2
    for step in path["steps"]:
        assert domain.track_progress("Nova", step["course_id"], step["lesson_id"])["ok"] is True
    level = domain.skill_level("memory-tools", "Nova")
    assert level["level"] == 1 and level["points"] == 2
    exam = domain.create_exam(
        "Memory tools exam",
        "memory-tools",
        [
            {
                "prompt": "Which tool stores a grounded fact?",
                "choices": ["memory_store", "memory_simulate_store"],
                "answer": 0,
            }
        ],
        course_id=course["id"],
    )["exam"]
    attempt = domain.take_exam("Nova", exam["id"], {"q1": 0})
    assert attempt["attempt"] == {
        "learner": "Nova",
        "exam_id": exam["id"],
        "score": 100.0,
        "passed": True,
        "correct": 1,
        "total": 1,
        "ts": attempt["attempt"]["ts"],
    }
    credential = domain.issue_credential("Nova", exam["id"])["credential"]
    assert credential["id"].startswith("cred-")
    assert credential["learner"] == "Nova"
    verified = domain.verify_credential(credential["id"])
    assert verified == {"ok": True, "valid": True, "credential": credential}
    assert domain.verify_credential("cred-0000000000000000") == {
        "ok": True,
        "valid": False,
        "credential_id": "cred-0000000000000000",
    }


def test_failing_attempt_cannot_be_credentialed(store):
    exam = domain.create_exam(
        "Hard exam",
        "hard",
        [{"prompt": "Pick one.", "choices": ["a", "b"], "answer": 1}],
    )["exam"]
    attempt = domain.take_exam("Nova", exam["id"], {"q1": 0})
    assert attempt["attempt"]["passed"] is False
    assert attempt["attempt"]["score"] == 0.0
    issued = domain.issue_credential("Nova", exam["id"])
    assert issued == {"ok": False, "error": "Nova has no passing attempt on exam-1"}


def test_passing_score_boundary_is_exact(store):
    # The exact passing-score boundary: 7/10 is 70.0 and passes; 6/10 is
    # 60.0 and fails. The threshold itself is inclusive (score >= passing).
    questions = [
        {"prompt": f"Question {i}", "choices": ["yes", "no"], "answer": 0}
        for i in range(1, 11)
    ]
    exam = domain.create_exam("Ten", "ten", questions, passing_score=70.0)["exam"]
    passing = domain.take_exam("Nova", exam["id"], {f"q{i}": 0 for i in range(1, 8)})
    assert passing["attempt"]["score"] == 70.0
    assert passing["attempt"]["passed"] is True
    failing = domain.take_exam("Nova", exam["id"], {f"q{i}": 0 for i in range(1, 7)})
    assert failing["attempt"]["score"] == 60.0
    assert failing["attempt"]["passed"] is False


def test_create_exam_rejects_bad_passing_score(store):
    questions = [{"prompt": "Pick one.", "choices": ["a", "b"], "answer": 0}]
    assert domain.create_exam("E", "s", questions, passing_score="abc") == {
        "ok": False,
        "error": "passing_score must be a number",
    }
    assert domain.create_exam("E", "s", questions, passing_score=150) == {
        "ok": False,
        "error": "passing_score must be between 0 and 100",
    }
    assert domain.create_exam("E", "s", questions, passing_score=None) == {
        "ok": False,
        "error": "passing_score must be a number",
    }


# --------------------------------------------------------------------- seed

def test_seed_onboarding_course_twice_is_idempotent(store):
    # Seeding twice must not duplicate the course or the exam.
    first = domain.seed_onboarding_course()
    assert first["ok"] is True and first["seeded"] is True
    assert first["course"]["id"] == "course-1"
    assert len(first["course"]["lessons"]) == 6
    assert first["exam"]["id"] == "exam-1"
    assert first["exam"]["course_id"] == "course-1"
    assert len(first["exam"]["questions"]) == 9
    second = domain.seed_onboarding_course()
    assert second["ok"] is True and second["seeded"] is False
    assert second["course"]["id"] == "course-1"
    assert second["exam"]["id"] == "exam-1"
    assert domain.list_courses()["count"] == 1
    assert domain.list_exams()["count"] == 1


# One grounding phrase per exam question; each must appear verbatim in the
# lesson content, so every question is answerable from the lessons.
_QUESTION_EVIDENCE = {
    "q1": "pushed to GitHub, deployed to jnet1, and verified live",
    "q2": "founder decision #5",
    "q3": "memory_store",
    "q4": "unlabeled",
    "q5": "imagined, hypothesis, agent_generated, unlabeled",
    "q6": "exact, case-sensitive name",
    "q7": "validate_epistemic_status raises ValueError",
    "q8": "mem20AIonbordz FIRST",
    "q9": "re-measure with a live tools/list",
}


def test_seed_exam_questions_grounded_in_lessons(store):
    seeded = domain.seed_onboarding_course()
    lessons_text = " ".join(
        lesson["content"] for lesson in seeded["course"]["lessons"]
    )
    for question in seeded["exam"]["questions"]:
        evidence = _QUESTION_EVIDENCE[question["id"]]
        assert evidence in lessons_text, question["id"]


def test_seed_exam_round_trip_issues_credential(store):
    seeded = domain.seed_onboarding_course()
    exam = seeded["exam"]
    for lesson in seeded["course"]["lessons"]:
        assert domain.track_progress(
            "Nova", seeded["course"]["id"], lesson["id"]
        )["ok"] is True
    attempt = domain.take_exam("Nova", exam["id"], _correct_answers(exam))
    assert attempt["attempt"]["score"] == 100.0
    assert attempt["attempt"]["passed"] is True
    credential = domain.issue_credential("Nova", exam["id"])
    assert credential["ok"] is True
    assert domain.verify_credential(credential["credential"]["id"])["valid"] is True
    assert domain.skill_level("mem20-onboarding", "Nova")["points"] == 8


# ------------------------------------------------------------ corrupt state

def test_corrupt_state_is_quarantined_not_silently_reset(store):
    store.write_text("{not json", encoding="utf-8")
    result = domain.list_courses()
    assert result["ok"] is False
    assert "quarantined to" in result["error"]
    assert not store.exists()
    quarantined = list(store.parent.glob("state.json.corrupt.*"))
    assert len(quarantined) == 1
    assert quarantined[0].read_text(encoding="utf-8") == "{not json"


def test_corrupt_state_survives_later_writes(store):
    store.write_text("{not json", encoding="utf-8")
    assert domain.list_courses()["ok"] is False
    quarantined = list(store.parent.glob("state.json.corrupt.*"))
    assert len(quarantined) == 1
    # A later write rebuilds the store from empty; the quarantine is untouched.
    assert domain.create_course("Fresh", "fresh", [{"title": "L", "content": "c"}])["ok"] is True
    assert quarantined[0].read_text(encoding="utf-8") == "{not json"
    assert domain.list_courses()["count"] == 1


@pytest.mark.parametrize(
    "bad_state",
    [
        {"courses": "not-a-dict"},
        {"courses": {"course-1": "not-a-record"}},
        {"progress": {"learner": "Nova"}},
        {"progress": ["not-a-record"]},
        {"seq": {"course": "not-an-int"}},
        ["not-an-object"],
    ],
)
def test_wrong_typed_state_is_quarantined(store, bad_state):
    store.write_text(json.dumps(bad_state), encoding="utf-8")
    result = domain.list_courses()
    assert result["ok"] is False
    assert "quarantined to" in result["error"]
    assert len(list(store.parent.glob("state.json.corrupt.*"))) == 1


# ------------------------------------------------------------ estate_context

def test_estate_context_uses_passed_path(store, tmp_path):
    domain.seed_onboarding_course()
    other = tmp_path / "other.json"
    ctx = domain.estate_context(store_path=str(other))
    assert ctx["ok"] is True
    assert ctx["store"] == str(other)
    assert ctx["courses"] == 0
    assert ctx["exams"] == 0
    own = domain.estate_context()
    assert own["store"] == str(store)
    assert own["courses"] == 1
    assert own["exams"] == 1


# ------------------------------------------------------------------ exports

def test_package_exports_all_domain_functions():
    for name in domain.__all__:
        assert hasattr(mem20schoolz, name), f"mem20schoolz missing {name}"
    for name in (
        "create_course",
        "create_exam",
        "register_mentor",
        "log_session",
        "probe",
        "seed_onboarding_course",
    ):
        assert name in mem20schoolz.__all__, f"__all__ missing {name}"


# ---------------------------------------------------------------------- CLI

def test_runtime_cli_status_doctor_seed(store, capsys):
    assert runtime.main(["status"]) == 0
    status = json.loads(capsys.readouterr().out)
    assert status["ok"] is True and status["courses"] == 0
    assert runtime.main(["seed"]) == 0
    seeded = json.loads(capsys.readouterr().out)
    assert seeded["ok"] is True and seeded["seeded"] is True
    assert runtime.main(["doctor"]) == 0
    doctor = json.loads(capsys.readouterr().out)
    assert doctor["ok"] is True and doctor["courses"] == 1
    assert runtime.main([]) == 0
    assert "mem20schoolz" in capsys.readouterr().out
    with pytest.raises(SystemExit) as exc:
        runtime.main(["--help"])
    assert exc.value.code == 0


# ----------------------------------------------------------------- mentorship

def test_mentorship_round_trip(store):
    mentor = domain.register_mentor("Ada", ["memory-tools"])["mentor"]
    assert mentor["id"] == "mentor-1"
    assert domain.mentor_match("Nova", "memory-tools")["mentors"][0]["id"] == "mentor-1"
    assert domain.mentor_match("Nova", "nope")["count"] == 0
    session = domain.log_session("Nova", "mentor-1", "memory-tools", 1.5)["session"]
    assert session["hours"] == 1.5
    assert domain.log_session("Nova", "mentor-9", "memory-tools", 1)["ok"] is False
    assert domain.log_session("Nova", "mentor-1", "memory-tools", -1)["ok"] is False
    hours = domain.mentorship_hours(learner="Nova")
    assert hours == {"ok": True, "learner": "Nova", "mentor": None, "hours": 1.5, "sessions": 1}
    assert domain.evaluate_task("Nova", "First fix", 90)["ok"] is True
    assert domain.evaluate_task("Nova", "First fix", 101)["ok"] is False
    plan = domain.progression_plan("Nova", "memory-tools")
    assert plan["ok"] is True
    assert plan["mentors"] == ["Ada"]
    assert domain.skill_level("memory-tools")["scale"][0] == "no activity"
