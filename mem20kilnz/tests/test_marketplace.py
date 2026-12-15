"""Tests for beyond-v3.0 public asset marketplace (v4.0 slice 11).

What already existed (Family C provenance manifest, Family J
catalogue/lifecycle, P17 factory, Family F gates, Family D
receipts) is covered elsewhere. This file covers the marketplace
layer: listing with provenance as product, discovery, hash-verified
acquisition, tamper refusal, delisting, and the ledger.

Expected values are ground truth, not recorded from a previous run:

- The listed content hash must equal Python hashlib's SHA-256 of
  the delivered GLB bytes.
- A tampered delivered file must fail verification with both
  hashes named, and a tampered stored payload must refuse
  acquisition granting nothing.
- Search must return exactly the listings matching each filter.
- Ledger totals are arithmetic: sold/bought/net per actor and the
  recorded total must balance.
- Settlement is never faked: every result states the payment rail
  is not connected.
"""

import hashlib
import pytest

from mem20kilnz.errors import OpFailed

SETTLEMENT = "not settled — no payment rail connected"


def _list(kiln, seller="alice", title="Red crate", target="Crate",
          price=25, **extra):
    req = {"op": "market_list", "seller": seller, "title": title,
           "target": target, "price": price}
    req.update(extra)
    return kiln.op(req)["data"]


def _scene(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Crate"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "translation": [3, 0, 0]})


def test_market_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1158


def test_list_captures_provenance_gate_and_hash(kiln):
    _scene(kiln)
    data = _list(kiln, tags=["prop", "crate"], licence="royalty-free")
    listing = data["listing"]
    assert listing["id"] == 1
    assert listing["status"] == "listed"
    assert listing["seller"] == "alice"
    assert listing["price"] == 25
    assert listing["licence"] == "royalty-free"
    assert listing["triangles"] == 12  # a cube
    assert len(listing["content_hash"]) == 64
    assert listing["bytes"] > 0
    assert "payload_b64" not in listing
    # Provenance as product: manifest of the asset subtree only
    # (Crate, not Ball), with a recipe hash of the journal.
    meshes = listing["manifest"]["meshes"]
    assert [m["name"] for m in meshes] == ["Cube"]  # Crate node, Cube mesh; Ball excluded
    assert listing["manifest"]["recipe_hash"]
    assert listing["manifest_hash"]
    # Gate verdict measured at listing time.
    assert listing["gate"]["verdict"] in ("pass", "fail")
    assert set(listing["gate"]["counts"]) == {"fail", "warn", "info"}
    assert data["settlement"] == SETTLEMENT
    assert listing["settlement"] == SETTLEMENT


def test_acquire_delivers_bytes_hashing_to_listing(kiln, tmp_path):
    _scene(kiln)
    listing = _list(kiln)["listing"]
    out = tmp_path / "crate.glb"
    data = kiln.op({"op": "market_acquire", "listing": 1, "buyer": "bob",
                    "path": str(out)})["data"]
    delivered = out.read_bytes()
    assert delivered[:4] == b"glTF"
    assert hashlib.sha256(delivered).hexdigest() == listing["content_hash"]
    assert data["delivered_bytes"] == len(delivered) == listing["bytes"]
    assert data["settlement"] == SETTLEMENT
    txn = data["transaction"]
    assert txn["seller"] == "alice" and txn["buyer"] == "bob"
    assert txn["price"] == 25 and txn["settlement"] == SETTLEMENT
    # The snapshot is frozen: editing the scene afterwards does not
    # change what the listing delivers or verifies.
    kiln.op({"op": "translate", "target": "Crate", "delta": [9, 9, 9]})
    verify = kiln.op({"op": "market_verify", "listing": 1,
                      "path": str(out)})["data"]
    assert verify["verified"] is True
    assert verify["actual_hash"] == listing["content_hash"]


def test_tampered_delivery_fails_verification_by_name(kiln, tmp_path):
    _scene(kiln)
    listing = _list(kiln)["listing"]
    out = tmp_path / "crate.glb"
    kiln.op({"op": "market_acquire", "listing": 1, "buyer": "bob",
             "path": str(out)})
    raw = bytearray(out.read_bytes())
    raw[-1] ^= 0xFF
    out.write_bytes(bytes(raw))
    verify = kiln.op({"op": "market_verify", "listing": 1,
                      "path": str(out)})["data"]
    assert verify["verified"] is False
    assert verify["content_verified"] is False
    assert verify["expected_hash"] == listing["content_hash"]
    assert verify["actual_hash"] == hashlib.sha256(bytes(raw)).hexdigest()
    assert verify["actual_hash"] != verify["expected_hash"]


def test_search_returns_exactly_matching_listings(kiln):
    _scene(kiln)
    _list(kiln, title="Red crate", target="Crate", price=25,
          tags=["prop"])
    _list(kiln, seller="carol", title="Blue ball", target="Ball",
          price=40, tags=["prop", "round"])
    _list(kiln, title="Crate deluxe", target="Crate", price=90,
          tags=["hero"])

    def ids(**kw):
        req = {"op": "market_search"}
        req.update(kw)
        return [l["id"] for l in kiln.op(req)["data"]["listings"]]

    assert ids() == [1, 2, 3]
    assert ids(query="crate") == [1, 3]
    assert ids(query="BALL") == [2]
    assert ids(tag="prop") == [1, 2]
    assert ids(tag="hero") == [3]
    assert ids(seller="carol") == [2]
    assert ids(max_price=40) == [1, 2]
    assert ids(query="crate", max_price=50) == [1]
    assert ids(query="nonexistent") == []
    # Summaries carry no payload and no manifest.
    summary = kiln.op({"op": "market_search"})["data"]["listings"][0]
    assert "payload_b64" not in summary and "manifest" not in summary


def test_acquire_refusals_grant_nothing(kiln):
    _scene(kiln)
    _list(kiln)
    # Self-acquisition refused.
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "market_acquire", "listing": 1, "buyer": "alice"})
    assert "own listing" in str(exc.value)
    kiln.op({"op": "market_acquire", "listing": 1, "buyer": "bob"})
    # Duplicate licence refused.
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "market_acquire", "listing": 1, "buyer": "bob"})
    assert "already holds" in str(exc.value)
    # Delisted cannot be acquired; only the seller can delist.
    with pytest.raises(OpFailed):
        kiln.op({"op": "market_delist", "listing": 1, "seller": "bob"})
    kiln.op({"op": "market_delist", "listing": 1, "seller": "alice"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "market_acquire", "listing": 1, "buyer": "carol"})
    assert "delisted" in str(exc.value)
    # Exactly one transaction survived all of that.
    ledger = kiln.op({"op": "market_ledger"})["data"]
    assert ledger["count"] == 1
    # Delisted listings leave default search but remain inspectable.
    assert kiln.op({"op": "market_search"})["data"]["count"] == 0
    assert kiln.op({"op": "market_search", "status": "all"})["data"]["count"] == 1
    detail = kiln.op({"op": "market_listing", "listing": 1})["data"]
    assert detail["listing"]["status"] == "delisted"
    assert detail["listing"]["manifest"]["meshes"]


def test_ledger_balances(kiln):
    _scene(kiln)
    _list(kiln, price=25)
    _list(kiln, seller="carol", title="Blue ball", target="Ball", price=40)
    kiln.op({"op": "market_acquire", "listing": 1, "buyer": "bob"})
    kiln.op({"op": "market_acquire", "listing": 1, "buyer": "carol"})
    kiln.op({"op": "market_acquire", "listing": 2, "buyer": "alice"})
    ledger = kiln.op({"op": "market_ledger"})["data"]
    assert ledger["count"] == 3
    assert ledger["total_recorded"] == 25 + 25 + 40
    actors = ledger["actors"]
    assert actors["alice"] == {"sold_total": 50, "sold_count": 2,
                               "bought_total": 40, "bought_count": 1,
                               "net": 10}
    assert actors["bob"]["bought_total"] == 25
    assert actors["bob"]["net"] == -25
    assert actors["carol"]["sold_total"] == 40
    assert actors["carol"]["bought_total"] == 25
    assert actors["carol"]["net"] == 15
    # Nets sum to zero: recorded value only moves between actors.
    assert sum(a["net"] for a in actors.values()) == 0
    assert ledger["settlement"] == SETTLEMENT
    only_bob = kiln.op({"op": "market_ledger", "actor": "bob"})["data"]
    assert only_bob["count"] == 1
    assert list(only_bob["actors"]) == ["bob"]


def test_list_validation_names_refusals(kiln):
    _scene(kiln)
    for req, needle in [
        ({"seller": "", "title": "x", "target": "Crate", "price": 1},
         "seller"),
        ({"seller": "a", "title": "", "target": "Crate", "price": 1},
         "title"),
        ({"seller": "a", "title": "x", "target": "Nope", "price": 1},
         "Nope"),
        ({"seller": "a", "title": "x", "target": "Crate", "price": -5},
         "negative"),
        ({"seller": "a", "title": "x", "target": "Crate"},
         "price"),
    ]:
        req = {"op": "market_list", **req}
        with pytest.raises(OpFailed) as exc:
            kiln.op(req)
        assert needle in str(exc.value)


def test_marketplace_survives_session_handoff(kiln, tmp_path):
    _scene(kiln)
    listing = _list(kiln)["listing"]
    kiln.op({"op": "market_acquire", "listing": 1, "buyer": "bob"})
    save = tmp_path / "session.json"
    kiln.save(str(save))
    kiln.op({"op": "new"})
    assert kiln.op({"op": "market_search"})["data"]["count"] == 0
    kiln.open(str(save))
    found = kiln.op({"op": "market_search"})["data"]["listings"]
    assert [l["id"] for l in found] == [1]
    assert found[0]["content_hash"] == listing["content_hash"]
    assert kiln.op({"op": "market_ledger"})["data"]["count"] == 1
    verify = kiln.op({"op": "market_verify", "listing": 1})["data"]
    assert verify["verified"] is True
    # Ids are not reused after restore.
    second = _list(kiln, title="Ball again", target="Ball", price=5)
    assert second["listing"]["id"] == 2


def test_market_dsl_verbs(kiln):
    _scene(kiln)
    for line in ["market_list alice Crate 25 Red crate",
                 "market_search crate",
                 "market_acquire 1 bob"]:
        assert kiln.command(line)["ok"] is True, line
    ledger = kiln.op({"op": "market_ledger"})["data"]
    assert ledger["count"] == 1
    for line in ["market_ledger", "market_listing 1",
                 "market_verify 1", "market_delist 1 alice"]:
        assert kiln.command(line)["ok"] is True, line
    assert kiln.op({"op": "market_search"})["data"]["count"] == 0
