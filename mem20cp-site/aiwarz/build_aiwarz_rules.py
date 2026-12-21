#!/usr/bin/env python3
"""AiWarz rules downloads + catalog content.

Single source for the AiWarz page hype/how-to-play content and the
per-comic rules-sheet PDFs. Run from anywhere:

    python3 mem20cp-site/aiwarz/build_aiwarz_rules.py

It rewrites the aiwarz section additions in ../catalog.json and
regenerates rules/*.pdf next to this file. Stdlib only; the PDF writer
below is a minimal text PDF (Helvetica, wrapped lines, multi-page).
Design source: AiWarz game design, Jesse Dec 21, 2026 (cards + dice TCG;
Hero-led sigil decks, Ink banking, 5 Nights Held or 20 Survivors,
Sigil d20 / Ink d6 / Horde d8).
"""
import json
import textwrap
from pathlib import Path

HERE = Path(__file__).resolve().parent
SITE = HERE.parent
RULES = HERE / "rules"

CORE = {
    "slug": "core-rules",
    "title": "AiWarz Core Rules",
    "hype": "Every comic is a deck waiting to happen. Pick your universe, hold your safehouse, survive five nights.",
    "lines": [
        ("The game", "AiWarz is the mem20CP trading card game based out of the ZCorpse zombie game. La Jara is overrun, and characters from every mem20CP universe have been pulled into zombie survival: safehouses, scavenging, the horde at the fence. Build a deck that is your party, lead it with a Hero who levels up between games, spend Ink to field survivors and gear, roll dice when the night gets uncertain, and either hold your safehouse for 5 Nights or break the other camp's 20 Survivors."),
        ("Win", "Hold 5 Nights Held (earn them by winning clashes, resolving Outbreak Events, and Hero abilities) or reduce the opposing camp from 20 Survivors to 0. In co-op Party Night, win together at 5 Nights; lose if any camp hits 0."),
        ("Your Hero", "One named Hero leads your deck, face-up from the start. Class (Bruiser, Medic, Scout, Face, Tinker, Dreamer), four abilities (Muscle, Reflex, Wits, Heart), Presence/Heart for clashes. Heroes level 1-10 across campaign games: XP for nights held, events resolved, heroes saved. Scars mark the losses. Playto and Remainder guard every set."),
        ("Sigils", "Your Hero's universe is your sigil identity. Your deck may contain your sigil plus neutral cards (Safehouses, Gear, Playto/Remainder), or go Mixed cross-universe at a deckbuilding cost. Each universe plays differently, not just different art."),
        ("Ink", "Safehouses produce Ink each night; some Characters do too. Spend Ink to play cards. Unspent Ink banks up to 3 as Dried Ink - banking is a decision. Cheap survivors early, finishers late: the curve is the pacing."),
        ("One night (a turn)", "1. Dusk: ready exhausted cards, roll the Horde d8 Night Table, draw 1 (opening hand 6, one free mulligan). 2. Ink: Safehouses produce; bank cap 3. 3. Scavenge: play Characters, Safehouses, Gear, Events; take one Hero action (a d20 test). 4. Horde Clash: declare attackers at the fence, defender assigns blockers, Reaction window (last played resolves first), Presence vs Heart damage is simultaneous; unblocked attackers cost Survivors equal to Presence, capped 3 each. 5. Dawn: damage clears, hand limit 7, check the win, tally XP."),
        ("The dice - every die has a job", "Sigil d20: uncertainty. d20 + ability vs a target (Easy 8, Standard 12, Hard 16, Desperate 20). The sigil face (20) crits; a 1 fumbles and the horde notices. Edge/Exposed: roll two d20s, keep the higher or lower. Ink d6s: damage, healing, scavenge yield, and counters. Horde d8: rolled at Dusk on the Night Table, from Quiet Night to Full Moon; the player who is behind rolls it, so catch-up is built in. Dice decide moments; cards decide games."),
        ("Night Table (Horde d8)", "1 Quiet Night: draw a card. 2 Shamblers: each camp faces a 1/1 horde token. 3 Distant Sirens: Loud cards cost 1 less. 4 Surge: a 2/2 horde token attacks the camp with more Survivors. 5 Special Infected: roll Ink d6 for Spitter, Brute, or Screamer. 6 Blackout: Safehouses produce no Ink; Dried Ink still spends. 7 Rain: Quiet everywhere, scavenge rolls +1. 8 Full Moon: horde attacks twice, everyone Exposed, double XP."),
        ("Card types", "Hero, Character (Presence/Heart, traits, one ability), Safehouse (produces Ink, ongoing rule), Outbreak Event (one-shot; some are Reaction-speed), Survival Gear (attach to a Character, max 2 each), Night (rare accelerants naming a real issue). Zones: Deck, Hand, Street, Safehouse row, Turned pile, Lost, Hero zone, the Fence."),
        ("Keywords", "Asking, Ledger, Guardian, Aging, Barricaded (blocks two), Quiet (only blocked by Quiet), Loud (must be blocked if able), Pack (+1 Presence per other Pack attacker), Infected (may turn when it falls), Dreaming (phases out at Dawn), Shorter on Paper (costs 1 less if its issue is 35 pages or under), Reaction, Attune."),
        ("Modes", "First Night: 40-card teaching starters, dice layered in over three games. Street War: 60-card versus, max 3 copies, 10-card sideboard, best of three. Party Night: 2-4 players co-op against the Horde deck. Horde Master: one player runs the horde and narrates La Jara. Campaign: linked nights on the La Jara district map, Heroes level and scar, Issue Packs add districts as comics publish. Draft and Sealed from boosters."),
        ("Set 1 and prices", "Set 1 - First Chair / Open Shelf: 120 cards (48 Common, 36 Uncommon, 24 Rare, 9 Cover Rare, 3 Secret Proof Variant), every universe from day one. Starter deck $24.99, starter pair $44.99, booster $5.99 (10 cards, rarity odds on the pack), booster box $119.99, collector slipcase $149.99. Free print-and-play on creative.mem20.com/aiwarz - print it and play this week."),
    ],
}

# slug, title, sigil, hero, class, keyword, keyword text, how it plays,
# deckbuilding, dice use, sample card, hype
COMICS = [
    ("dreamz", "Dreamz", "Crescent moon over an open eye", "Dreamz, Keeper of the Dream", "Dreamer",
     "Asking / Aging", "Asking: when this enters, name a card type, reveal the top card of your deck; if it matches, draw it and gain 1 Ink. Aging: every 2 Nights you hold, +1/+1 and a new ability line.",
     "Slow, inevitable dream-logic control. You ask the deck questions, age into power, and outlast camps that spent everything early. Dreamz cards never carry plugs - exempt, unchanged.",
     "Dreamz sigil plus neutral. High Safehouse count, bank Dried Ink, protect the Keeper while stages build.",
     "Sigil d20 Wits tests with Edge while Dreaming; Ink d6s track Stage counters.",
     "First Sleep (Event, 2 Ink): all Characters are Dreaming until Dawn. Draw a card.",
     "The dream does not rush. It ages, and then it wins."),
    ("the-z-corps", "THE Z CORPS", "The chair", "The Chair-Bearer", "Bruiser",
     "Ledger", "When your Character survives a clash, gain a Ledger counter. Spend Ledger for effects - order rewards endurance.",
     "Endurance and order. Barricaded lines, survivors who refuse to fall, Ledger counters converted into Nights. Wins long games on paperwork and nerve.",
     "Z CORPS sigil plus neutral. Barricaded blockers, Shorter on Paper discounts, Ledger spenders as finishers.",
     "Ink d6s are your Ledger counters; Horde d8 surges break against the fence, not through it.",
     "The Empty Chair (Safehouse): produces 1 Ink. Spend 3 Ledger: gain 1 Night Held.",
     "Hold the chair. Hold the night. File the horde under handled."),
    ("hermes", "Hermes", "Winged road sign", "Hermes, Courier of the Dead Roads", "Scout",
     "Scavenger", "When this scavenges or attacks unopposed, draw a card.",
     "Speed. Extra draws, fast scavenging runs, fragile bodies that are never where the horde swings. You win by seeing more cards than anyone.",
     "Hermes sigil plus neutral. Low curve, many 1-2 Ink couriers, Gear that rewards moving.",
     "Reflex tests on the Sigil d20 with Edge; Ink d6 scavenge rolls are your engine.",
     "Hermes, Courier of the Dead Roads (3 Ink, 3/3): Scavenger. When this attacks unopposed, draw a card.",
     "The roads are dead. The deliveries are not."),
    ("kimi-and-grok", "Kimi & Grok", "Two speech bubbles, one argument", "Kimi and Grok, Duel of Models", "Face",
     "Argue / Copy", "When this enters, you may copy the last Event played this night, or argue: both players reveal a card, higher Ink cost wins the argument.",
     "Big swing turns and copying the best thing on the table - including your opponent's. Unpredictable, loud, brilliant when it lands.",
     "Kimi & Grok sigil plus neutral. Events worth copying, argument winners at high Ink cost, a plan B for every plan A.",
     "Sigil d20 argument tests; a crit copies twice. Fumbles are content too.",
     "Prompt War (Event, 3 Ink): copy target Event. If you argued this night, it costs 1 less.",
     "Two models enter. One prompt leaves."),
    ("longcat", "Longcat", "Rooftop silhouette", "Longcat, Rooftop Lookout", "Scout",
     "Quiet / Rooftop", "Quiet: can only be blocked by Quiet. Rooftop Characters cannot be blocked by ground horde.",
     "Evasion from above. Your camp is never quite reachable, your lookouts see every surge coming, and the horde claws at walls.",
     "Longcat sigil plus neutral. Quiet attackers, rooftop Safehouses, patience.",
     "Edge on Reflex tests from high ground; Horde d8 tokens cannot reach the roof.",
     "Longcat, Rooftop Lookout (2 Ink, 2/2): Scavenger. Cannot be blocked by Horde.",
     "The horde owns the street. Longcat owns everything above it."),
    ("muse-keeps-the-ledger", "Muse Keeps the Ledger", "Open ledger, perfect columns", "The Ledger-Keeper", "Tinker",
     "Counted", "Whenever a counter is placed anywhere, you may look at the top card of your deck. Perfect information is a weapon.",
     "Counting as combat. You know what is coming, yours and theirs, and every counter on the table pays you in information.",
     "Muse sigil plus neutral. Counter-heavy Characters, Ledger synergies, answers held with full knowledge.",
     "Ink d6 counters everywhere; Sigil d20 tests are rarely a surprise to you.",
     "Paper Auditor (Character, 2 Ink, 1/3): Counted. At Dawn, if three or more counters are in play, draw a card.",
     "Every night is accounted for. Especially yours."),
    ("slot-23", "Slot 23", "The white lever", "Mr. White of Slot 23", "Face",
     "Jackpot", "When you roll the Sigil d20, a result of exactly 23 with modifiers is a Jackpot: gain 2 Ink and draw two. The house remembers.",
     "Dice gambling as a deck. You bend every roll toward the number, win spectacularly or bust trying, and the table watches either way.",
     "Slot 23 sigil plus neutral. Roll enablers, modifier Gear, payoffs that scale with your nerve.",
     "The Sigil d20 is your whole deck. Edge is not luck, it is odds management.",
     "Pull the Lever (Event, 1 Ink): roll Sigil d20. 15+: gain 3 Ink. Jackpot: also gain a Night Held progress counter.",
     "One more pull. The horde can wait."),
    ("o-pen-code", "O-pen-code", "Open bracket, cartoon ink", "O-pen-code, Fork the Horde", "Tinker",
     "Fork", "When Gear you control is destroyed or its Character falls, Fork it: create a copy attached to another Character.",
     "Equipment recursion. Your Gear never really dies, it branches. A small kit becomes an arsenal by Night 3.",
     "O-pen-code sigil plus neutral. Gear-dense builds, attunement payoffs, Characters who carry two tools well.",
     "Ink d6s mark Fork copies; Wits tests to jury-rig with Edge.",
     "Commit Tokens (Gear, 2 Ink): attached Character gets +1/+1. Fork: when this would be lost, copy it instead.",
     "Fork the horde. Merge the survivors."),
    ("clauds-curser", "Claud's Curser", "The empty chair, deleted", "The Curser", "Dreamer",
     "Delete", "Delete target Character's ability until Dawn, or delete a counter from anything. What is removed stays removed.",
     "Removal and denial. Abilities vanish, counters evaporate, plans lose their key line. The empty chair is a threat, not a memorial.",
     "Claud's Curser sigil plus neutral. Delete effects, Reaction-speed answers, finishers that punish empty boards.",
     "Sigil d20 Wits tests to delete bigger targets; Exposed opponents delete easier.",
     "Delete Key (Reaction Event, 2 Ink): delete target ability or counter. Draw a card if it was a Night counter.",
     "Autocomplete the apocalypse. Then delete it."),
    ("gabes-night-out", "Gabe's Night Out", "Last-call neon", "Gabe, Last Call", "Face",
     "Last Call", "When you are outnumbered in a clash, your Characters get +1 Heart. Comebacks are a mechanic, not a hope.",
     "Morale and comebacks. Buffs when outnumbered, Heart tests nobody else passes, wins stolen at last call with one Survivor standing.",
     "Gabe sigil plus neutral. Wide boards, Heart-leaning Characters, Gear for the whole table.",
     "Heart tests on the Sigil d20 with Edge when behind; Ink d6 healing at Dawn.",
     "Bar Tab Duel (Event, 3 Ink): your Characters get +1/+2 until Dawn. If you have fewer Survivors, draw two.",
     "Last call is when Gabe's camp gets dangerous."),
    ("the-private-three", "The Private Three", "Three faces, no names", "The Private Three", "Scout",
     "Face-Down", "Play Characters face-down as 2/2 Strangers for 2 Ink. Turn them face-up any time you could play a Reaction, paying the difference.",
     "Hidden information. Nobody knows what your Strangers are until the fence is already breached. Bluff is a resource.",
     "Private Three sigil plus neutral. Face-down threats, Reaction reveals, names withheld on purpose.",
     "Sigil d20 bluff tests; opponents roll Exposed against face-down blockers.",
     "No Names (Event, 2 Ink): turn a face-down Character face-up. It gains Quiet until Dawn.",
     "No names. No warning. No survivors - theirs."),
    ("she-looks-back", "She Looks Back", "The turned head", "She Who Looks Back", "Dreamer",
     "Gaze", "When an opponent looks at your hand or deck, or attacks her, Gaze: they discard a card or their attacker is Exposed.",
     "Punishment for looking. Attackers hesitate, scouts regret scouting, and every glance costs the glancer.",
     "She Looks Back sigil plus neutral. Gaze payoffs, defensive lines, finishers that feed on hesitation.",
     "Opponents' Sigil d20 tests against you are Exposed; your Ink d6s count gazes.",
     "Don't Look Back (Reaction Event, 2 Ink): target attacker is Exposed and takes 2 damage. Draw a card.",
     "Look at her camp. Go on. She is already looking back."),
    ("the-zs", "the z's", "Lowercase z, rising", "The z's, Wake Up Turned", "Bruiser",
     "Turned", "When a Character falls in a clash with your z's, it may rise as a 2/2 Turned token under your control. The fallen join the lowercase.",
     "Horde numbers, but yours. Every clash feeds your board, every loss on either side is recruitment.",
     "the z's sigil plus neutral. Pack attackers, Infected enablers, token payoffs.",
     "Horde d8 Infected rolls favor you; Ink d6s count the risen.",
     "Wake Up Turned (Event, 4 Ink): return up to two fallen Characters as 2/2 Turned tokens with Pack.",
     "They fell as heroes. They rise as z's."),
    ("guardians-family", "Guardians / Family", "Paw over heart", "Playto and Remainder, Guardians", "Medic",
     "Guardian", "Once per clash, redirect damage from another Character to this one. Playto and Remainder watch over every set.",
     "Protection as identity. Your camp does not lose people while the guardians stand, and every save pays in Ink, Ledger, or cards.",
     "Guardians/Family sigil plus neutral - the most cross-universe-friendly identity. Protection, healing, family-wide buffs.",
     "Heart tests with Edge when protecting; Ink d6 healing and counters for saves.",
     "Playto, Guardian Witness (3 Ink, 2/4): Guardian. When damage is redirected to Playto, gain 1 Ink. In every set.",
     "Every set. Every night. Somebody is watching over your camp."),
    ("originals", "Originals", "Blank page, first line", "The Original", "Tinker",
     "First Draft", "The first card you play each night costs 1 less Ink. Blank pages become whatever the night needs.",
     "Flexibility and first moves. Discounts, wild sigil splashes, and decks that reinvent themselves between games.",
     "Originals sigil plus neutral, with the easiest Mixed splash in the game. Build the deck nobody has seen.",
     "Sigil d20 tests at Standard difficulty are your home turf; Ink d6s mark drafts.",
     "Blank Page (Safehouse): produces 1 Ink. Your first card each night costs 1 less.",
     "Start from a blank page. End with the only deck like yours."),
]


def esc_pdf(s):
    return s.replace("\\", "\\\\").replace("(", "\\(").replace(")", "\\)")


def make_pdf(path, title, subtitle, sections):
    """Minimal multi-page text PDF, stdlib only."""
    lines = [(title, 22, True), (subtitle, 12, False), ("", 12, False)]
    for head, body in sections:
        lines.append((head, 14, True))
        for para in body.split("\n"):
            for wrapped in textwrap.wrap(para, 92) or [""]:
                lines.append((wrapped, 11, False))
        lines.append(("", 11, False))
    lines.append(("creative.mem20.com/aiwarz - free print-and-play, starter decks, boosters.", 10, False))
    per_page, pages = 44, []
    for i in range(0, len(lines), per_page):
        chunk = lines[i:i + per_page]
        ops = ["BT 56 756 Td"]
        first = True
        for text, size, bold in chunk:
            font = "F2" if bold else "F1"
            if not first:
                ops.append(f"0 {-size - 6} Td")
            first = False
            if text:
                ops.append(f"/{font} {size} Tf ({esc_pdf(text)}) Tj")
        ops.append("ET")
        pages.append("\n".join(ops).encode("latin-1", "replace"))
    objs = []
    def add(b):
        objs.append(b if isinstance(b, bytes) else b.encode())
        return len(objs)
    font1 = add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")
    font2 = add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >>")
    page_ids = []
    content_ids = [add(b"<< /Length %d >>\nstream\n%s\nendstream" % (len(p), p)) for p in pages]
    pages_id = len(objs) + len(pages) + 1
    for cid in content_ids:
        page_ids.append(add(
            f"<< /Type /Page /Parent {pages_id} 0 R /MediaBox [0 0 612 792] "
            f"/Contents {cid} 0 R /Resources << /Font << /F1 {font1} 0 R /F2 {font2} 0 R >> >> >>"))
    kids = " ".join(f"{i} 0 R" for i in page_ids)
    add(f"<< /Type /Pages /Kids [{kids}] /Count {len(page_ids)} >>")
    catalog = add(f"<< /Type /Catalog /Pages {pages_id} 0 R >>")
    out = bytearray(b"%PDF-1.4\n")
    offsets = []
    for n, obj in enumerate(objs, 1):
        offsets.append(len(out))
        out += f"{n} 0 obj\n".encode() + obj + b"\nendobj\n"
    xref = len(out)
    out += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode()
    for off in offsets:
        out += f"{off:010d} 00000 n \n".encode()
    out += (f"trailer\n<< /Size {len(objs) + 1} /Root {catalog} 0 R >>\n"
            f"startxref\n{xref}\n%%EOF\n").encode()
    path.write_bytes(bytes(out))
    return len(out)


def main():
    RULES.mkdir(exist_ok=True)
    downloads = []
    core_path = RULES / "aiwarz-core-rules.pdf"
    size = make_pdf(core_path, "AiWarz - Core Rules",
                    "Cards + dice. Hold the safehouse. Survive five nights.",
                    CORE["lines"])
    downloads.append({"slug": CORE["slug"], "title": CORE["title"],
                      "hype": CORE["hype"], "url": "/aiwarz/rules/aiwarz-core-rules.pdf",
                      "kind": "core"})
    print(f"core {size} bytes")
    for (slug, title, sigil, hero, cls, keyword, kw_text, plays, deck,
         dice, sample, hype) in COMICS:
        sections = [
            ("Pick your universe", hype),
            ("Sigil", f"{sigil}. Your Hero's universe is your sigil identity: your deck may contain {title} cards plus neutral Safehouses, Gear, and Playto/Remainder, or go Mixed cross-universe at a deckbuilding cost."),
            ("Hero", f"{hero} - {cls}. Face-up from the start, levels 1-10 across campaign games, XP for nights held, events resolved, and heroes saved. Scars mark the losses."),
            (f"Keyword: {keyword}", kw_text),
            ("How this universe plays", plays),
            ("Deckbuilding identity", deck),
            ("Your dice", dice + " Every AiWarz player uses 2 Ink d6, 1 Sigil d20, and 1 Horde d8. Dice decide moments; cards decide games."),
            ("Sample card", sample),
            ("Win the night", "Hold 5 Nights Held or break the opposing camp's 20 Survivors. One night: Dusk (Horde d8, draw), Ink (Safehouses produce, bank up to 3 Dried Ink), Scavenge (play cards, one Hero d20 test), Horde Clash (attackers, blockers, Reaction window), Dawn (damage clears, check the win). Full rules in the AiWarz Core Rules download."),
            ("Get in the game", "Free print-and-play (60 cards + rules) at creative.mem20.com/aiwarz. Starter deck $24.99, starter pair $44.99, booster $5.99, booster box $119.99, collector slipcase $149.99. Every comic is a deck waiting to happen - this one is yours."),
        ]
        path = RULES / f"aiwarz-rules-{slug}.pdf"
        size = make_pdf(path, f"AiWarz - {title} Rules",
                        f"{sigil} - Hero: {hero} ({cls})", sections)
        downloads.append({"slug": slug, "title": title, "sigil": sigil,
                          "hero": hero, "hero_class": cls, "keyword": keyword,
                          "hype": hype, "url": f"/aiwarz/rules/aiwarz-rules-{slug}.pdf",
                          "kind": "comic"})
        print(f"{slug} {size} bytes")

    cat_path = SITE / "catalog.json"
    cat = json.loads(cat_path.read_text())
    a = cat["aiwarz"]
    a["badge"] = "Trading Card Game - Cards + Dice - Set 1 in prelaunch"
    a["lede"] = ("Hold the safehouse. Pick your universe. AiWarz is the mem20CP "
                 "cards-and-dice trading card game based out of the ZCorpse zombie "
                 "game: La Jara is overrun, every comic is a deck waiting to happen, "
                 "and your Hero levels up between games. Survive five nights, or "
                 "break the other camp's 20 Survivors.")
    a["hype"] = [
        "Every comic is a deck waiting to happen. Dreamz ages into inevitability, THE Z CORPS files the horde under handled, Slot 23 bets the night on one roll - fifteen universes, fifteen ways to hold the fence, one outbreak.",
        "Cards decide games. Dice decide moments. Roll the Sigil d20 when the night gets uncertain, bank your Ink when it does not, and pray the Horde d8 does not land on Full Moon.",
        "Start free tonight with the print-and-play, then take your Hero to campaign: levels, scars, districts of La Jara to claim, and a new Issue Pack with every comic. Your survivors remember what you did.",
    ]
    a["how_to_play"] = [
        {"step": "Pick your universe", "text": "Choose a Hero and sigil - Dreamz, THE Z CORPS, Hermes, and twelve more. Your deck is your party."},
        {"step": "Bank your Ink", "text": "Safehouses produce Ink each night. Spend it on survivors and gear, or bank up to 3 as Dried Ink for the big play."},
        {"step": "Roll when it matters", "text": "Sigil d20 tests for desperate moments, Ink d6s for damage and scavenging, Horde d8 at Dusk to see what kind of night it is."},
        {"step": "Hold the fence", "text": "Attackers clash with blockers, Reactions fly, unblocked horde costs Survivors. Win clashes, earn Nights Held."},
        {"step": "Survive five nights", "text": "5 Nights Held wins. So does breaking the other camp's 20 Survivors. Then level your Hero and go again."},
    ]
    a["dice"] = [
        {"name": "Sigil d20", "text": "The uncertainty die. d20 + ability vs a target. The sigil face crits; a 1 fumbles and the horde notices."},
        {"name": "Ink d6 x2", "text": "Damage, healing, scavenge yield, and counters - Ledger, Stage, and damage all ride on Ink dice."},
        {"name": "Horde d8", "text": "Rolled at Dusk on the Night Table, Quiet Night to Full Moon. The player who is behind rolls it - catch-up built in."},
        {"name": "Edge / Exposed", "text": "Roll two d20s, keep the higher or lower. One situational modifier, no +1 stacking, no math homework."},
    ]
    a["hero_classes"] = [
        {"name": "Bruiser", "text": "Holds the fence. Barricaded, Second Wind, Horde Breaker."},
        {"name": "Medic", "text": "Nobody falls on their watch. Triage saves a hero once a game."},
        {"name": "Scout", "text": "Sees the surge coming. Rooftop routes, early warning, light feet."},
        {"name": "Face", "text": "Talks camps out of Ink and into truces. Last-call comebacks."},
        {"name": "Tinker", "text": "Gear never dies, it forks. Barricades, traps, jury-rigged miracles."},
        {"name": "Dreamer", "text": "Asks the deck questions. Ages into the answer."},
    ]
    a["modes"] = [
        {"name": "First Night", "text": "40-card teaching starters. Dice layered in over three games. Print-and-play free."},
        {"name": "Street War", "text": "60-card versus, max 3 copies, sideboard, best of three. The competitive game."},
        {"name": "Party Night", "text": "2-4 players co-op against the Horde deck. Win together at 5 Nights."},
        {"name": "Horde Master", "text": "One player runs the horde and narrates La Jara. Campaigns live here."},
        {"name": "Campaign", "text": "Linked nights, district map, Heroes level and scar, Issue Packs as comics publish."},
        {"name": "Draft / Sealed", "text": "Build from boosters at the table. Your first pick anchors your sigil."},
    ]
    a["prices"] = [
        {"name": "Starter deck", "price": "$24.99", "text": "40 cards, Hero sheet, dice set, rulebook, comic download code."},
        {"name": "Starter pair", "price": "$44.99", "text": "Ledger Opens vs Open Shelf. Two camps, one table, tonight."},
        {"name": "Booster pack", "price": "$5.99", "text": "10 cards. Rarity odds printed on the pack. Draft it or crack it."},
        {"name": "Booster box", "price": "$119.99", "text": "24 boosters. Draft night for the whole camp."},
        {"name": "Collector slipcase", "price": "$149.99", "text": "The full 120-card Set 1 with issue PDFs."},
    ]
    a["store_url"] = "/store/aiwarz/"
    a["rules_downloads"] = downloads
    cat_path.write_text(json.dumps(cat, indent=2, ensure_ascii=False) + "\n")
    print(f"catalog updated: {len(downloads)} downloads")


if __name__ == "__main__":
    main()
