"""#460: bulk ingest must not bypass the epistemic trust lock.

``_grounded_row`` used to default a missing ``epistemic_status`` to
``"observed"`` while writing grounded ledger envelopes directly, where
``remember()`` requires an explicit label and refuses unlabeled input.
"""
import json
import sys
from pathlib import Path

import pytest

pytestmark = pytest.mark.unit

_ROOT = Path(__file__).resolve().parent.parent.parent
for _p in (str(_ROOT / "mem20benchmarkz"), str(_ROOT)):
    if _p not in sys.path:
        sys.path.insert(0, _p)

from mem20benchmarkz.bulk_ingest import _grounded_row, ingest  # noqa: E402

TS = "2026-12-11T00:00:00+00:00"
REC = {"key": "k1", "topic": "t", "content": "a fact", "tags": []}


def test_missing_label_is_refused_not_defaulted_to_observed():
    with pytest.raises(ValueError, match="epistemic_status"):
        _grounded_row(dict(REC), TS)


def test_invalid_label_is_refused():
    with pytest.raises(ValueError, match="Invalid epistemic_status"):
        _grounded_row({**REC, "epistemic_status": "certain"}, TS)


@pytest.mark.parametrize("status", ["observed", "inferred", "user_stated",
                                    "hypothesis", "agent_generated",
                                    "imagined", "unlabeled"])
def test_explicit_label_is_carried_verbatim(status):
    row = _grounded_row({**REC, "epistemic_status": status}, TS)
    assert row["epistemic_status"] == status
    assert row["store"] == "grounded"


def test_ingest_refuses_unlabeled_corpus_without_partial_write(tmp_path):
    corpus = tmp_path / "corpus"
    corpus.mkdir()
    good = {**REC, "key": "good", "epistemic_status": "observed"}
    bad = {**REC, "key": "bad"}  # no label: must refuse the whole ingest
    (corpus / "grounded.jsonl").write_text(
        json.dumps(good) + "\n" + json.dumps(bad) + "\n")
    (corpus / "simulated.jsonl").write_text("")
    store = tmp_path / "store"
    with pytest.raises(ValueError, match="epistemic_status"):
        ingest(corpus, store, progress=False)
    ledger = store / "ledger.jsonl"
    assert not ledger.exists() or ledger.read_text() == ""
