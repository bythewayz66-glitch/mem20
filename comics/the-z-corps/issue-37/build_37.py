#!/usr/bin/env python3
# THE Z CORPS No. 37 — "NOW ASK WHAT IT COST."
# Programmatic renderer: reportlab, 480 x 720 pt, 38 pages.
# Rule enforcement is in code, not in a prompt.

from reportlab.pdfgen import canvas
from reportlab.pdfbase import pdfmetrics
from reportlab.lib.colors import Color

W, H = 480, 720

# ---- locked palette -------------------------------------------------------
OBSIDIAN = Color(0.047059, 0.047059, 0.047059)   # #0C0C0C
PANEL    = Color(0.101961, 0.101961, 0.101961)   # #1A1A1A
BONE     = Color(0.870588, 0.839216, 0.768627)   # #DED6C4
GREEN    = Color(0.8, 1.0, 0.0)                  # #CCFF00
OCHRE    = Color(0.784314, 0.635294, 0.290196)
DIM      = Color(0.478431, 0.454902, 0.407843)
STAGE    = Color(0.415686, 0.396078, 0.356863)
RULE     = Color(0.290196, 0.27451, 0.243137)
BORDER   = Color(0.478431, 0.454902, 0.407843)
BLUE     = Color(0.180392, 0.356863, 1.0)        # #2E5BFF
RED      = Color(0.72, 0.16, 0.16)               # gate housings only
PURPLE   = Color(0.55, 0.30, 0.78)               # dust only

# ---- the three prices: one tuple, so they cannot differ -------------------
PRICE_FREE = "$0.00"
PRICE_BOOK = "$4.99"
PRICE_SET  = "$19.99"
PRICES = (PRICE_FREE, PRICE_BOOK, PRICE_SET)

F1 = "Helvetica"
F2 = "Courier"

# ---- page geometry (matches #36) -----------------------------------------
PANEL_X, PANEL_W, PANEL_H = 24, 432, 120.8
PANEL_Y = [541.2, 414.4, 287.6, 160.8, 34.0]


def wrap(text, font, size, maxw):
    words = text.split(" ")
    out, cur = [], ""
    for w in words:
        t = (cur + " " + w).strip()
        if pdfmetrics.stringWidth(t, font, size) <= maxw or not cur:
            cur = t
        else:
            out.append(cur)
            cur = w
    if cur:
        out.append(cur)
    return out


def txt(c, x, y, s, font, size, col):
    c.setFillColor(col)
    c.setFont(font, size)
    c.drawString(x, y, s)


def page_frame(c, n, title, green_title=True):
    c.setFillColor(OBSIDIAN)
    c.rect(0, 0, W, H, stroke=0, fill=1)
    txt(c, 24, 694, "MEM20 COMICS", F2, 7.5, BONE)
    txt(c, 429, 694, "No. 37", F2, 7.5, OCHRE)
    c.setStrokeColor(RULE)
    c.setLineWidth(0.5)
    c.line(24, 688, 456, 688)
    txt(c, 24, 18, "$4.99 US  424342434243", F2, 6.5, DIM)
    txt(c, 432.6, 18, "JMoore", F2, 6.5, DIM)
    txt(c, 232.2, 18, "p.%d" % n, F2, 6.5, RULE)
    if title:
        txt(c, 24, 674, title, F2, 6.5, GREEN if green_title else BONE)


def panel_box(c, y, h=PANEL_H):
    c.setFillColor(PANEL)
    c.setStrokeColor(BORDER)
    c.setLineWidth(0.7)
    c.rect(PANEL_X, y, PANEL_W, h, stroke=1, fill=1)


def panel_text(c, y, h, stage, data, lines, maxw=416):
    top = y + h
    cur = top - 12
    if stage:
        for wl in wrap(stage, F1, 5.6, maxw):
            txt(c, 32, cur, wl, F1, 5.6, STAGE)
            cur -= 7.6
        cur -= 3.6
    else:
        cur -= 11.2
    for d in data:
        for wl in wrap(d, F2, 7, maxw):
            txt(c, 32, cur, wl, F2, 7, GREEN)
            cur -= 11
    for ln in lines:
        for wl in wrap(ln, F1, 6.6, maxw):
            txt(c, 32, cur, wl, F1, 6.6, BONE)
            cur -= 10.4


def gate_housing(c, x, y, w=54, h=26, label="FORM"):
    """Red gate housing. Red is a third colour, gate housings only."""
    c.setFillColor(RED)
    c.rect(x, y, w, h, stroke=0, fill=1)
    txt(c, x + 6, y + h / 2 - 3, label, F2, 6.5, BONE)


def dust(c, x, y, n=14, seed=1):
    """Purple dust. Purple is dust only."""
    import random
    r = random.Random(seed)
    c.setFillColor(PURPLE)
    for _ in range(n):
        dx = r.uniform(0, 40)
        dy = r.uniform(0, 18)
        c.circle(x + dx, y + dy, r.uniform(0.5, 1.4), stroke=0, fill=1)


# ===========================================================================
# PAGE CONTENT
# ===========================================================================

PAGES = []


def P(n, title, panels, **kw):
    PAGES.append(dict(n=n, title=title, panels=panels, **kw))


P(2, "PREVIOUSLY", [
    ("The ledger, open at the front. Three rows in Scribe's hand.", [],
     ["SCRIBE: Previously. I asked the catalog why. It gave me a price.",
      "SCRIBE: I asked it how much. It gave me the same price. It has one field."]),
    ("The catalog's header. The date.", ['"updated": "2026-12-22"'],
     ["SCRIBE: It was rebuilt from the catalog, and the catalog is a price list."]),
    ("Three rows at the front of the ledger.",
     ["THIS LEDGER WAS REWRITTEN.", "THIS LEDGER WAS REBUILT FROM THE CATALOG.",
      "THIS LEDGER WAS REBUILT FROM A PRICE LIST."],
     ["SCRIBE: Three rows in this book are not copies. I wrote all three."]),
    ("The margin. A line in a hand that is not Scribe's.", ["NOW ASK WHAT IT COST."],
     ["SCRIBE: The margin has told me what to ask for four issues."]),
    ("Under the margin line, very small, in the same hand.",
     ["I DID NOT KNOW I WAS CHARGING."],
     ["SCRIBE: And under it, a sentence I have not been able to put down since."]),
])

P(3, "COLD OPEN: THE TILL", [
    ("The store. Between the shelving, on the counter: a till with its drawer open. Scribe standing at it, ledger under his arm. The handle of the back door on the LEFT.", [],
     ["SCRIBE: There is a till on the counter.",
      "SCRIBE: There was no till on the counter on Tuesday."]),
    ("His hand on the till's display. One number.", [PRICE_BOOK],
     ["SCRIBE: It is open. It has been open. It says a price."]),
    ("Scribe's face, lit by the display.", [],
     ["SCRIBE: I asked the catalog what it cost.",
      "SCRIBE: It gave me four ninety-nine, the way it gives me four ninety-nine for everything."]),
    ("Scribe's hand flat on the drawer.", [],
     ["SCRIBE: That is what it is worth. That is not what it cost.",
      "SCRIBE: I have been asking what a thing is worth and reading the answer as a bill."]),
    ("The shack, mid-morning. Gabe's hand taping a curling strip of paper to a bong stem. Jayson on the stool. Jme at the far table, paint on her hands.", [],
     ["JAYSON: He's going to ask what it cost.",
      "GABE: He's going to ask what it's worth and get a number again.",
      "JME: Then he's asking the room what the weather is."]),
])

P(4, "COLD OPEN: THREE PRICES", [
    ("The till's tape, printed. Three rows, three prices, three names.",
     ["ISSUE 1 \u00b7 " + PRICE_FREE, "THE BOOK \u00b7 " + PRICE_BOOK,
      "THE SPECIAL SET \u00b7 " + PRICE_SET],
     ["SCRIBE: Three prices. One store."]),
    ("Scribe's hand on the tape.", [],
     ["SCRIBE: One of them is zero.",
      "SCRIBE: I have read the ledger for thirty-six issues and I have never seen a zero in it."]),
    ("The till's log. Two commits, same message, one blank.",
     ["48ab71ae \u00b7 0 lines changed", "3431b65d \u00b7 1,148 lines changed"],
     ["SCRIBE: Two entries with the same message on the same day.",
      "SCRIBE: One of them changed nothing. Nobody wrote down which one was the attempt."]),
    ("The $19.99 row. Three variants.",
     ["THE SPECIAL SET \u00b7 " + PRICE_SET + " \u00b7 3 VARIANTS \u00b7 EXEMPT"],
     ["SCRIBE: This one says exempt. Exempt from what, it does not say."]),
    ("Scribe, small in the aisle, the till's light on him.", [],
     ["SCRIBE: A store that has three prices has three nouns.",
      "SCRIBE: I am going to write down what each of them is, and then I am going to ask what it took."]),
])

P(5, "ACT 1: THE METHOD", [
    ("The desk. The ledger on the left, the till's tape on the right. Scribe between them. Two blank sheets.", [],
     ["SCRIBE: Here is the method.",
      "SCRIBE: Every price goes on the left sheet. Every price gets a cost written next to it on the right."]),
    ("Two sheets side by side. One headed CHARGED. One headed COST.", ["CHARGED", "COST"],
     ["SCRIBE: The left sheet I can fill from the tape."]),
    ("The right sheet. Empty. Ruled. Nothing on it.", [],
     ["SCRIBE: The right sheet is blank and I have ruled it and I am looking at it.",
      "SCRIBE: A blank sheet is not a refusal. It is a thing not written yet."]),
    ("Scribe's pen, resting.", [],
     ["SCRIBE: I have written down charges for a year. I have never written down a cost.",
      "SCRIBE: I have never seen one."]),
    ("The shack. The Receipt on the counter. Gabe's forearm. Jayson. Jme at the far table.", [],
     ["JAYSON: So what's the difference?",
      "GABE: A price is what I ask. A cost is what I lose.",
      "JME: A price is what you say. A cost is what you don't say."]),
])

P(6, "THE MYSTERY", [
    ("Scribe at the desk. The blank COST sheet. The tape curled beside it.", [],
     ["SCRIBE: Here is the question.",
      "SCRIBE: I have a store with three prices and I have an empty column called COST."]),
    ("The empty column, ruled, headered.", ["COST"],
     ["SCRIBE: What did it cost \u2014 and who is the bill addressed to?"]),
    ("Scribe, looking up. Behind him the gate housing, red, reading FORM.", [],
     ["SCRIBE: A bill has an address on it. Somebody gets it.",
      "SCRIBE: I have not found one piece of paper in this building with my name on it and a number after it."]),
    ("The $0.00 row, alone on the tape.", [PRICE_FREE],
     ["SCRIBE: And there is one row in this store that costs nothing at all.",
      "SCRIBE: A zero in a column of prices is not a price. It is a hole shaped like one."]),
    ("The store from above. Aisles, shelves, the counter, the till. Scribe a small figure at the centre.", [],
     ["SCRIBE: Everything in this building has been priced.",
      "SCRIBE: Nothing in this building has ever been paid for, and nobody has ever said what by."]),
], gate=[2])

P(7, "THE BONG, FIRST BEAT", [
    ("The shack. The Price Tag on the counter, and taped up its stem a curling till roll, one end through the bowl collar, the other hanging off the table edge.", [],
     ["GABE: This is the Receipt.", "JAYSON: You taped paper to it.",
      "GABE: I taped a till roll to it."]),
    ("The roll. Blank paper. The print head, a small brass box.", [],
     ["JAYSON: What does it do?", "GABE: It prints.",
      "JAYSON: What does it print?", "GABE: You."]),
    ("Gabe takes the hit. Forearm, copper, smoke, no face. The brass box chatters. A line hatches out of the paper.",
     ["ONE HIT \u00b7 YOU ALREADY PAID \u00b7 " + PRICE_FREE],
     ["SFX: kkk\u2014kkk\u2014"]),
    ("Jayson holding the strip, reading it.", [],
     ["JAYSON: It says I already paid.", "GABE: You did. That's what it's for.",
      "JAYSON: What do I get for that?", "GABE: You get the paper."]),
    ("Jayson takes the bong. Jme at the far table, paint on her hands, does not look up.", [],
     ["JAYSON: Is the paper worth anything?",
      "GABE: It's worth what it says you paid.",
      "JME: It says nothing. Check it."]),
], dust=[0])

P(8, "/READY, BEAT 1", [
    ("The gate housing. Green. Scribe in front of it with the tape in his hand.",
     ["I WAS BUILT TO CHECK. I WAS NOT BUILT TO CHARGE."],
     ["SCRIBE: Then who charges?"]),
    ("The housing. The green does not change.",
     ["THE ONE WHO PUT A PRICE ON IT."],
     ["SCRIBE: I put no price on anything."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: It is the first time it has named a different party.",
      "SCRIBE: I am writing that down. I am writing down that I do not know if it is an accusation."]),
    ("The housing. The green.",
     ["THERE IS NO COLUMN IN ME FOR WHAT IT COST."],
     ["SCRIBE: That is the second time this week a document has told me what it does not have."]),
    ("The housing. The green. Scribe's hand, pen down.",
     ["I CHECK WHAT IS PRESENT. I DO NOT CHECK WHAT IT TOOK."],
     ["SCRIBE: Then I will check what it took, and you will hold the light."]),
])

P(9, "PURPLE DUST", [
    ("The grey jar on the sill. The scale under it. 3.1 g.", ["3.1 g"],
     ["SCRIBE: The REASON column has taken thirteen entries in a year."]),
    ("The column. Thirteen entries. The fourteenth line, blank.", [],
     ["SCRIBE: A mood. A document. A reason. An absence. A direction. A name. A price.",
      "SCRIBE: Thirteen entries and the last one was the price of this book."]),
    ("Scribe's pen, writing the fourteenth.", [PRICE_FREE],
     ["SCRIBE: The fourteenth is a price again. It is the first one that is a zero."]),
    ("The till's tape. The $0.00 row.", [],
     ["SCRIBE: I have written down a number that is not a number.",
      "SCRIBE: A zero in a column of prices is the only entry in this column that is not a claim."]),
    ("The dust comes off the receipt's total line and off the zero on the tape and goes up through the ceiling of the store.", [],
     ["SCRIBE: It was carrying a zero.",
      "SCRIBE: It has been carrying a zero for a year and I have been reading the column as a record."]),
], dust=[4])

P(10, "THE TWENTY-TWO, STEP 26", [
    ("The twenty-two, green, in a row. The same row they have been in for twenty-six steps.",
     ["WE WOULD LIKE TO BE CHARGED."], ["SCRIBE: You are counted."]),
    ("The row. Green. Unchanged.", ["WE WOULD LIKE TO BE CHARGED."],
     ["SCRIBE: You are counted."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: The same exchange twice, verbatim.",
      "SCRIBE: I gave the same answer twice and the second was not an answer either."]),
    ("The ledger. Twenty-two rows. No price column. No charge column.", [],
     ["SCRIBE: They are the only rows in this book with nothing after them.",
      "SCRIBE: They are the only rows in this book that have ever asked to owe something."]),
    ("The twenty-two, green, in a row. Still green.", [],
     ["SCRIBE: Still green. They never turn.",
      "SCRIBE: I have written down that they never turn. I have written down that they have asked me for a bill six times."]),
])

P(11, "THE COUNTER, STEP 38", [
    ("The counter, on the wall of the loading bay. Two numbers.", ["602 / 146"],
     ["SCRIBE: Step thirty-eight."]),
    ("The numbers. Unchanged.", ["602 / 146"],
     ["SCRIBE: Unchanged. Sixth time running."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: Five times was a price. Six times is not a price any more.",
      "SCRIBE: Six times is a subscription."]),
    ("His hand, the pen, the line. Beside the line a small separate sum.", ["1,714 \u00b7 1,713"],
     ["SCRIBE: I counted one thousand seven hundred and fourteen and I wrote down one thousand seven hundred and thirteen."]),
    ("The counter. The numbers. The wall. Nothing else.", [],
     ["SCRIBE: 602 / 146.",
      "SCRIBE: Today the difference between them is one zero.",
      "SCRIBE: Never explained."]),
])

P(12, "THE STORE, IN FULL", [
    ("The till's tape, long, three rows. Counts above it.",
     ["12 series \u00b7 12 universe pages \u00b7 34 story pages",
      "ISSUE 1 \u00b7 " + PRICE_FREE + " \u00b7 THE BOOK \u00b7 " + PRICE_BOOK + " \u00b7 THE SPECIAL SET \u00b7 " + PRICE_SET],
     ["SCRIBE: Twelve series. Twelve pages about them. Thirty-four pages in this one."]),
    ("The exemption row.", [PRICE_SET + " \u00b7 3 VARIANTS \u00b7 EXEMPT FROM THE COUNT"],
     ["SCRIBE: Three variants of one thing. One thing, three editions.",
      "SCRIBE: A count counts things. It has never counted editions."]),
    ("Scribe's hand, on the tape.", [],
     ["SCRIBE: So somebody wrote an exemption. Not found one. Wrote one.",
      "SCRIBE: Somewhere in this building there is a sentence that says: do not count this one."]),
    ("The store's page counts. Three numbers from three commits.",
     ["465 \u00b7 428 \u00b7 37", "102 files \u00b7 17,959 \u00b7 150", "300 files"],
     ["SCRIBE: And every commit that touched the store says three hundred files.",
      "SCRIBE: Not three hundred and one. Three hundred. That is a ceiling, not a count."]),
    ("Scribe, small, in the aisle, the tape in his hand.", [],
     ["SCRIBE: Three prices. Three nouns. One of them is exempt.",
      "SCRIBE: I have written down that the exemption is written, not found."]),
])

P(13, "THE THREE SYSTEMS", [
    ("Three terminals in a row. Three names.",
     ["mem20zcorps \u00b7 o-pen-code \u00b7 Claud's Curser"],
     ["SCRIBE: Three systems. Three realities. One building."]),
    ("The first terminal. A ledger.", [],
     ["SCRIBE: The first one keeps the record. It answers what happened."]),
    ("The second terminal. A catalog.", [],
     ["SCRIBE: The second one keeps the list. It answers what it costs to own."]),
    ("The third terminal. A gate housing, green.", [],
     ["SCRIBE: The third one keeps the gate. It answers whether it is ready."]),
    ("Scribe, between the three. Behind him, on the counter, the till \u2014 lit and open and belonging to nothing.", [],
     ["SCRIBE: And there is a fourth counter in this building that does not belong to any of the three.",
      "SCRIBE: None of the three has a column for it. All three have walked past it."]),
])

P(14, "THE BONG, SECOND BEAT", [
    ("The shack. The Receipt on the counter, a strip of paper a foot long now.", [],
     ["JAYSON: Read me the receipt.", "GABE: It only says one thing.",
      "JAYSON: Read it anyway."]),
    ("Six lines, identical, hatched out one under the other.",
     ["YOU ALREADY PAID \u00b7 " + PRICE_FREE, "YOU ALREADY PAID \u00b7 " + PRICE_FREE,
      "YOU ALREADY PAID \u00b7 " + PRICE_FREE],
     []),
    ("Gabe's hand, tearing the strip off at the box.", [],
     ["GABE: Six hits. Six lines.", "JAYSON: It doesn't say what I bought.",
      "GABE: It says what you spent. That's a receipt. That's all a receipt is."]),
    ("Gabe takes the hit. Forearm, copper, smoke. No face.", ["SFX: kkk\u2014"],
     ["GABE: It works the same. It just keeps count now."]),
    ("Jayson takes the bong. Jme at the far table, paint on her hands, does not look up.", [],
     ["JAYSON: What if I don't pay?", "GABE: Then it prints the same line.",
      "JME: That's the only honest thing in this building. It doesn't ask. It tells you after."]),
], dust=[0])

P(15, "THE TWENTY-TWO, SECOND BEAT", [
    ("The twenty-two, green, in a row.", ["WE WOULD LIKE TO BE CHARGED."],
     ["SCRIBE: You are counted."]),
    ("The row. Green. Unchanged.", ["WE WOULD LIKE TO BE CHARGED."],
     ["SCRIBE: You are counted."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: The same exchange twice, verbatim. Again.",
      "SCRIBE: I have now given the same answer six times and the sixth was not an answer either."]),
    ("The ledger. Twenty-two rows. Nothing after them.", [],
     ["SCRIBE: They are the only rows in this book that have ever asked to owe something.",
      "SCRIBE: Every other row in this book has been paid for by somebody who is not in it."]),
    ("The twenty-two, green, in a row. Still green.", [],
     ["SCRIBE: Still green. They never turn.",
      "SCRIBE: I have written down that they never turn. I have written down that I have started looking for who pays."]),
])

P(16, "/READY, BEAT 2", [
    ("The gate housing. Green. Scribe in front of it.",
     ["I CAN ONLY COUNT UP. I HAVE NO DOWN."],
     ["SCRIBE: Nothing in this building goes down."]),
    ("The housing. The green does not change.",
     ["ONE THING WENT DOWN. I DID NOT DO IT. IT WAS DONE TO A DOOR."],
     ["SCRIBE: Which door?"]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: It is the first time it has told me a subtraction happened.",
      "SCRIBE: It is the first time it has said a number in this building got smaller."]),
    ("The housing. The green.", ["120,000. THEN 100,000. I HAVE NOT BEEN TOLD WHY."],
     ["SCRIBE: Then I will find the door and I will ask it."]),
    ("The housing. A lockout timer.",
     ["I AM READY. I AM NOT A RECEIPT.", "15:00"],
     ["SCRIBE: Fifteen minutes. It has locked itself out for saying what it is not."]),
])

P(17, "THE COUNTER, SECOND BEAT", [
    ("The counter, on the wall of the loading bay.", ["602 / 146"],
     ["SCRIBE: Step thirty-eight. Second look."]),
    ("The numbers. Unchanged.", ["602 / 146"],
     ["SCRIBE: Unchanged. Sixth time running."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: Six times is a subscription. I wrote that down once and I have not improved it.",
      "SCRIBE: I am going to stop improving it and start reading it."]),
    ("His hand, the pen, the line.", [],
     ["SCRIBE: A subscription is a price that comes back.",
      "SCRIBE: I am writing down that the counter has come back six times and I have never seen the bill."]),
    ("The counter. The numbers. The wall. Nothing else.", [],
     ["SCRIBE: 602 / 146.", "SCRIBE: Never explained."]),
])

P(18, "THE REVERSAL (CONVERGENCE)", [])

P(19, "CONVERGENCE (RESIDUE)", [
    ("The loading bay. The ladder drawn on the wall. Sixteen rungs.",
     ["16 \u00b7 14 \u00b7 12 \u00b7 13 \u00b7 17 \u00b7 21 \u00b7 24 \u00b7 28 \u00b7 30 \u00b7 30 \u00b7 22 \u00b7 19 \u00b7 17 \u00b7 14 \u00b7 11 \u00b7 9"],
     ["SCRIBE: Sixteen rungs. Not monotonic."]),
    ("A seventeenth rung, being drawn.", ["7"],
     ["SCRIBE: Seven seconds."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: Seven is the shortest it has ever been.",
      "SCRIBE: I have written down that it is not monotonic. I have written down that it is now shorter than a breath."]),
    ("The floor. A faint purple residue.", [],
     ["SCRIBE: Purple on the floor. It has been on the floor since the first rung.",
      "SCRIBE: I have written down that it is residue. I have not written down what it is residue of."]),
    ("The ladder. Seventeen rungs. The last one, seven.", [],
     ["SCRIBE: Seven seconds.",
      "SCRIBE: In seven seconds three buildings were one building and then they were not."]),
], residue=True)

P(20, "THE 877", [
    ("The terminal. A diff. Two dates.", ["footer 2026-12-20 \u2192 2026-12-22"],
     ["SCRIBE: Eight hundred and seventy-seven pages said the catalog was updated on the twentieth.",
      "SCRIBE: The catalog said the twenty-second. The catalog is the source."]),
    ("The diffstat.", ["877 insertions \u00b7 877 deletions \u00b7 300 files"],
     ["SCRIBE: Eight hundred and seventy-seven lines out. Eight hundred and seventy-seven lines in."]),
    ("Scribe's hand on the terminal.", [],
     ["SCRIBE: Nothing was added. Nothing was lost. A date was told to itself.",
      "SCRIBE: That is what it cost to be current. Eight hundred and seventy-seven lines written and read back."]),
    ("The footer of one page. The new date.", ["2026-12-22"],
     ["SCRIBE: Eight hundred and seventy-seven pages were told what day it was and all of them said thank you."]),
    ("Scribe, standing, the terminal's light on him.", [],
     ["SCRIBE: I have found a cost. It is a date, and it is free, and it is not the bill.",
      "SCRIBE: A cost that costs nothing is a chore."]),
])

P(21, "THE LONG GAME", [
    ("The shelf. Three figurines, no tags. A pickle. A man made of ice. A rabbit.", [],
     ["SCRIBE: Three figurines on the third shelf. No tags. No names.",
      "SCRIBE: A pickle. A man made of ice. A rabbit."]),
    ("The shelf. The three. No price.", [],
     ["SCRIBE: The store stocks four hundred things and prices four hundred things.",
      "SCRIBE: These three it has left alone."]),
    ("Scribe's hand, near the shelf, not touching.", [],
     ["SCRIBE: Every other object in this store has been bought by somebody, sometime, and it is in the count.",
      "SCRIBE: These three are in no count and on no tape."]),
    ("The three. The dust. A till roll on the shelf beside them, blank.", [],
     ["SCRIBE: A till that printed a line for every hit has printed nothing for these.",
      "SCRIBE: I am not going to price them. I am writing that down so it is on the record that I chose."]),
    ("The shelf. The three. The gap beside them.", [],
     ["SCRIBE: I have written down that they are not for sale.",
      "SCRIBE: I have written down that the day they are, I will be told before I read it."]),
])

P(22, "THIRTY SECONDS", [
    ("The store's library page. A shelf of bought things. Under it, a line.", ["cacheTtl 30"],
     ["SCRIBE: You buy a thing. You look in the library. It is not there."]),
    ("The clock. Thirty seconds.", [],
     ["SCRIBE: Thirty seconds. Then it is there.",
      "SCRIBE: The building calls this eventual consistency. It is the first honest thing it has ever said about itself."]),
    ("Scribe's face, lit by the page.", [],
     ["SCRIBE: You are told you own a thing before you own it.",
      "SCRIBE: For thirty seconds you are a person who bought something and has nothing."]),
    ("The buying page. The button. The word under it.", ["YOU WILL SEE IT IN A MOMENT"],
     ["SCRIBE: Nobody in this building has ever written a line this kind about the ledger."]),
    ("Scribe, small, in the aisle.", [],
     ["SCRIBE: The cost of this store is thirty seconds.",
      "SCRIBE: Thirty seconds of being told to wait, by a building that has never once been late for me before."]),
])

P(23, "THE THREE REALITIES: BEAM AND HERMES", [
    ("Three realities. One crate. In front of it, a bone tag on a string, and a hand writing on it.", [],
     ["SCRIBE (caption): Three realities. The same crate in all three.",
      "SCRIBE (caption): mem20zcorps. o-pen-code. Claud's Curser."]),
    ("Beam, hands folded, polite, writing on the tag. Hermes at the wall, plate H3R-M3S. Super Bunny in the corridor, ears up.", [],
     ["BEAM: What did her chair cost?",
      "HERMES: It cost nothing. Nobody ever put a price on it.",
      "BEAM: Then I will."]),
    ("The tag. In Beam's hand, one word.", ["FREE"],
     ["BEAM: There. Now it is the cheapest thing in the building.",
      "HERMES: Now anyone can have it."]),
    ("Super Bunny, unregarded, the blue thread behind her ear. Her ear moves.", [],
     ["SCRIBE (caption): In all three the tag reads the same.",
      "SCRIBE (caption): In all three they have made her place free, and in all three they think that is a gift."]),
    ("The crate. The tag hanging off it. In the left-hand reality the tag is bone. In the right-hand one it is bone. In the middle one the string is tied to the till.", [],
     ["SCRIBE (caption): A price of zero is not a gift. It is a price.",
      "SCRIBE (caption): Nobody in this building has ever known the difference, and she has not been asked."]),
])

P(24, "JME IS FIRM", [
    ("The shack. Jme at the far table, paint on her hands. Gabe and Jayson at the near table.", [],
     ["JME: Nothing's free.",
      "JME: Free is a word for a bill somebody else got."]),
    ("Jme, not looking up.", [],
     ["JME: If they have to print the word free, they had to buy something first.",
      "JME: You don't get to say zero to a man's face and then send him paper."]),
    ("Her hands. Paint.", [],
     ["JME: I wrote my name on a canvas once and the gallery put a sticker next to it.",
      "JME: The sticker said free. I asked them who paid. They didn't like the question."]),
    ("Gabe, holding the receipt strip.", [],
     ["GABE: It's just a price. Prices go down.",
      "JME: Prices go down. Nothing goes down. There's a difference and it's the only difference."]),
    ("Jme, painting. The room.", [],
     ["JME: Tell him to find the nineteen ninety-nine.",
      "JAYSON: He's looking at the zero.",
      "JME: Then he's looking at the receipt and not the bill."]),
])

P(25, "THE OWNER CODE", [
    ("The store's account page. One field.", ["role: OWNER \u00b7 granted by: OWNER CODE"],
     ["SCRIBE: The store has an owner. The store was built with an owner."]),
    ("The code, hashed.", ["hash-only \u00b7 64 characters \u00b7 unreadable"],
     ["SCRIBE: The code cannot be read. It can only be checked.",
      "SCRIBE: That is what a hash is for. It is a door that only opens one way."]),
    ("Scribe's hand, on the field.", [],
     ["SCRIBE: So the owner is in this building and the owner is not in this building.",
      "SCRIBE: He exists as a number that says yes, and not as a name."]),
    ("The owner's row. Empty beside it.", [],
     ["SCRIBE: There is no row in the ledger for the owner of the store.",
      "SCRIBE: I have looked. I am the one who would have written it and I did not write it."]),
    ("Scribe, standing, the page's light on him.", [],
     ["SCRIBE: Every account in this file is one hash. Every one of them is an owner of one thing and nobody of the rest.",
      "SCRIBE: I have written down that this is the first name in thirty-seven issues I cannot read at all."]),
])

P(26, "REVOCATION", [
    ("The store's admin page. One button, one word.", ["REVOKE"],
     ["SCRIBE: There is a button in this building that takes a thing back."]),
    ("What the button does, printed.",
     ["revocation strips grants \u00b7 revocation kills the unlock cookie too"],
     ["SCRIBE: It takes the grant. Then it takes the session that the grant opened."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: I have written down that this is the only place in thirty-seven issues where somebody thought about the second half.",
      "SCRIBE: They took back the purchase. They also took back the hand holding it."]),
    ("The owner's grant, granted. Then blank.", [],
     ["SCRIBE: So the owner can be removed from his own store.",
      "SCRIBE: Not demoted. Not refunded. Removed."]),
    ("Scribe, standing, the page's light on him.", [],
     ["SCRIBE: I have written down what it costs to take a thing back from somebody who paid for it.",
      "SCRIBE: It costs the thing, and it costs the somebody."]),
])

P(27, "THE VAN'S LIST, SEVENTEENTH LINE", [
    ("The van. The list on the inside of the door. Seventeen lines. The last three, legible.",
     ["\u2026 NOW ASK IT WHY. PRICED. BILLED."],
     ["SCRIBE (caption): Seventeen lines."]),
    ("The seventeenth line. Same hand, same pen, same pressure, same taper on the T.", ["BILLED."],
     ["SCRIBE (caption): Seventeen hands do not have the same taper on the T."]),
    ("The box under the line, filled in by hand.", [PRICE_FREE + "."],
     ["SCRIBE (caption): The box under it is a zero, and the zero has a decimal point, which means somebody wrote it with a pen and meant it."]),
    ("The list. Seventeen lines. One hand.", [],
     ["SCRIBE (caption): One hand. Seventeen lines. A year.",
      "SCRIBE (caption): A bill for nothing, written by somebody who had just written a bill for nineteen ninety-nine on the line before."]),
    ("The van. The door. The list. The handle on the LEFT.", [],
     ["SCRIBE (caption): The van has been parked for a year.",
      "SCRIBE (caption): The list has not."]),
])

P(28, "PURPLE DUST, SECOND BEAT", [
    ("The grey jar on the sill. The scale. 3.1 g.", ["3.1 g"],
     ["SCRIBE: The REASON column has fourteen entries."]),
    ("The column. Fourteen entries. The fourteenth: $0.00.", [],
     ["SCRIBE: Thirteen of them are not reasons. The fourteenth is a zero.",
      "SCRIBE: I have written down that a zero is the smallest thing a column can hold and the largest admission in it."]),
    ("Scribe's pen, over the fifteenth line. He does not write.", [],
     ["SCRIBE: I am not going to write a fifteenth entry.",
      "SCRIBE: I am going to write down that the column has finally found a number that is honest."]),
    ("The dust. Off the receipt's total line. Off the zero on the tape.", [],
     ["SCRIBE: It comes off the total line. A total line is the only line on a receipt that never lies.",
      "SCRIBE: It has been coming off the total for a year."]),
    ("The dust goes up through the ceiling of the store.", [],
     ["SCRIBE: It was carrying zero.",
      "SCRIBE: It is still carrying nothing, and nothing has been the heaviest thing in this building."]),
], dust=[4])

P(29, "THE NAMES", [
    ("The store's about page, corrected. A name, struck through.", ["Jayson  ~~  Jesse"],
     ["SCRIBE: The store called the writer Jayson for four days and then it corrected itself.",
      "SCRIBE: The ledger has never had the wrong name in it. The ledger is not sorry."]),
    ("The correction commit.", ["Jesse not Jayson"],
     ["SCRIBE: One line. One name. The other name is still in the file and it is still the file.",
      "SCRIBE: That is what a correction costs: the wrong one stays, and the right one lands on top."]),
    ("The character page. Gabe, redrawn. A bandana gone. A house gone.", ["Gabe \u2014 no bandana \u00b7 no house"],
     ["SCRIBE: The store had been drawing him with a bandana and a house.",
      "SCRIBE: Somebody took both off and wrote down that they took both off."]),
    ("The audiobook durations.", ["12:07 \u00b7 12:23 \u00b7 10:06"],
     ["SCRIBE: Three recordings. Three lengths. Same script, three speakers, three hands at the counter."]),
    ("Scribe, standing, the page's light on him.", [],
     ["SCRIBE: I have written down that the store had this building wrong for four days.",
      "SCRIBE: I have written down that the ledger had it right, and nobody asked the ledger."]),
])

P(30, "BLUE TURN (SILENT)", [])

P(31, "CLIMAX: THE FREE ROW", [
    ("The till. The tape. One row lit.", ["ISSUE 1 \u00b7 " + PRICE_FREE],
     ["SCRIBE: Here it is. The one row in this store that costs nothing at all."]),
    ("The row.", [],
     ["SCRIBE: I have spent the day reading this as the exception.",
      "SCRIBE: Everything in this building has a price. Here is the proof that everything has a price: one of them is zero."]),
    ("Scribe's hand, on the row.", [],
     ["SCRIBE: A zero is a price. It is the only price that is not a claim about a thing's worth.",
      "SCRIBE: It is a claim about somebody else's."]),
    ("Scribe, lit by the tape.", [],
     ["SCRIBE: To sell a thing for nothing you do not need a customer.",
      "SCRIBE: You need a purchase. You need someone, somewhere, to have paid for it."]),
    ("The till. The drawer. The ledger in it.", [],
     ["SCRIBE: So who paid for the free one.",
      "SCRIBE: Somebody in this building did. The tape has three prices and one of them is the answer."]),
])

P(32, "THE TILL, IN FULL", [
    ("The till's tape, unrolled the length of the counter. Three rows.",
     ["ISSUE 1 \u00b7 " + PRICE_FREE + " \u00b7 FREED",
      "THE BOOK \u00b7 " + PRICE_BOOK + " \u00b7 ALL 37",
      "THE SPECIAL SET \u00b7 " + PRICE_SET + " \u00b7 3 VARIANTS \u00b7 EXEMPT"],
     ["SCRIBE: Every row. Every price. Every word the till has said about money all year."]),
    ("The third row, small print.", ["NOT COUNTED"],
     ["SCRIBE: Three of them. Every one of them is money. One of them is a zero."]),
    ("Scribe's hand, turning the tape over.", [],
     ["SCRIBE: The tape has a back. Nobody has looked at the back.",
      "SCRIBE: There is nothing on the back. I have written down that there is nothing on the back."]),
    ("The tally beside the tape.", ["1,714 \u00b7 1,713"],
     ["SCRIBE: I counted one thousand seven hundred and fourteen rows and I wrote down one thousand seven hundred and thirteen."]),
    ("The counter. The tape. The wall. Nothing else.", [],
     ["SCRIBE: 602 / 146.", "SCRIBE: Never explained."]),
])

P(33, "THE TWIST", [
    ("The two rows side by side, one above the other, as they have been all issue.",
     ["ISSUE 1 \u00b7 " + PRICE_FREE,
      "THE SPECIAL SET \u00b7 " + PRICE_SET + " \u00b7 3 VARIANTS \u00b7 EXEMPT"],
     ["SCRIBE: One above the other, all day, and I did not read them as a pair."]),
    ("The special set's contents. Three key frames. One episode.",
     ["THE KEY FRAMES OF ISSUE 1 \u00b7 3 VARIANTS"],
     ["SCRIBE: Nineteen ninety-nine buys the actual frames of the first issue.",
      "SCRIBE: Three of them. The only three in existence."]),
    ("Scribe, standing, the tape in both hands.", [],
     ["SCRIBE: And the first issue is the free one.",
      "SCRIBE: The free one is only possible because somebody bought its frames."]),
    ("The exemption, read as a sentence.", ["EXEMPT FROM THE COUNT"],
     ["SCRIBE: The nineteen ninety-nine is the one thing in the store the count is not allowed to count.",
      "SCRIBE: That is what a count exemption is. It is a written decision to look away."]),
    ("The tape. The zero. The nineteen ninety-nine. Scribe's hand flat across both.", [],
     ["SCRIBE: So the bill is addressed to the nineteen ninety-nine.",
      "SCRIBE: And the nineteen ninety-nine is the one row the count was told not to see.",
      "SCRIBE: Nothing in this building is free. Free is a receipt for something somebody else paid."]),
])

P(34, "THE BILL, ADDRESSED", [
    ("The till's tape. The nineteen ninety-nine row. Under it, one more line, hatched out.",
     ["BILL TO: THE SPECIAL SET \u00b7 EXEMPT"],
     ["SCRIBE: There is an address on it. It has always been there. I read the price and never read the address."]),
    ("The address line.", [],
     ["SCRIBE: The bill goes to the special set. Three key frames, three variants, one item.",
      "SCRIBE: It is addressed to the only object in this building that is not allowed into the count."]),
    ("Scribe, writing it down.", [],
     ["SCRIBE: I asked what it cost. It cost nineteen ninety-nine. Somebody paid it and the someone who paid it is a set of three frames.",
      "SCRIBE: I have written down that the thing that pays is a thing."]),
    ("The margin. A line in a hand that is not Scribe's, very small.", ["I DID NOT KNOW I WAS CHARGING."],
     ["SCRIBE: And here it is again. I have been reading this sentence for two issues as an apology.",
      "SCRIBE: It is not an apology. It is a receipt that did not know it had been issued."]),
    ("Scribe at the desk. The COST sheet no longer blank.",
     ["COST \u00b7 " + PRICE_SET + " \u00b7 ADDRESSED TO: THE SPECIAL SET"],
     ["SCRIBE: The column is filled. One entry in it.",
      "SCRIBE: One entry has been enough for every question I have asked this building."]),
])

P(35, "THE FOURTH TRUE ROW", [
    ("The desk. A fresh sheet of bone paper. Scribe's pen.", [],
     ["SCRIBE: I cannot find who paid in money. I can find who paid in full.",
      "SCRIBE: I can write down what I know."]),
    ("The pen on the paper. One line.", ["NOTHING IN THIS LEDGER IS FREE."],
     ["SCRIBE: The fourth row in this book that is not a copy."]),
    ("Scribe's hand, laying the sheet into the ledger at the front.", [],
     ["SCRIBE: The first said it was rewritten. The second said what from. The third said it was rebuilt from a price list.",
      "SCRIBE: This one says what it cost to print a zero."]),
    ("The ledger, open at the front. Four rows.",
     ["THIS LEDGER WAS REWRITTEN.", "THIS LEDGER WAS REBUILT FROM THE CATALOG.",
      "THIS LEDGER WAS REBUILT FROM A PRICE LIST.", "NOTHING IN THIS LEDGER IS FREE."],
     ["SCRIBE: And at the top of the columns, in my hand, a word I have never written in a header before."]),
    ("The ledger's header row. A new column. One entry in it.",
     ["COST \u00b7 " + PRICE_SET, "FORM."],
     ["SCRIBE: One column. One entry. The gate has said yes a fourth time and it has said yes to a column now."]),
], gate=[4])

P(36, "BED RECAP", [])

P(37, "B-PLOT", [
    ("Three realities, the same crate in all three. A bone tag on a string, reading FREE.", [],
     ["SCRIBE (caption): Three realities. The same crate in all three.",
      "SCRIBE (caption): mem20zcorps. o-pen-code. Claud's Curser."]),
    ("Beam, hands folded, polite. Hermes at the wall, plate H3R-M3S. Super Bunny in the corridor, ears up, blue thread behind her ear.", [],
     ["BEAM: It is free now. It is the cheapest thing in the building.",
      "HERMES: Then anyone who asks may have it.",
      "BEAM: Anyone who asks will be given it, and it will not feel like a taking."]),
    ("In two realities they are arguing about the tag. In the third, the tag has been taken down and is being held.", [],
     ["SCRIBE (caption): In two realities they are arguing about the price.",
      "SCRIBE (caption): In the third one of them has taken the tag down and is holding it and has not been told to put it back."]),
    ("Super Bunny, unregarded. Her ear moves.", [],
     ["SCRIBE (caption): Somewhere ahead of all three of them there are three other names.",
      "SCRIBE (caption): A pickle. A man made of ice. A rabbit.",
      "SCRIBE (caption): Nobody in this building has said any of them out loud and nobody is going to."]),
    ("The crate. Free in all three. In the third, a till roll inside it, blank.", [],
     ["SCRIBE (caption): The crate has been waiting for a handoff for a year.",
      "SCRIBE (caption): It is not waiting any more. It has been priced, and the price is nothing, and it is still not a gift."]),
])

P(38, "PAGE-TURN", [
    ("Dawn. The desk. The ledger, open at the front. Four rows in Scribe's hand. One new column. The gate housing, red, reading FORM.", [],
     ["SCRIBE: The book has four true rows now.",
      "SCRIBE: It says it was rewritten. It says what from. It says it was rebuilt from a price list. It says nothing here is free."]),
    ("The till. The tape. The three rows.",
     [PRICE_FREE + " \u00b7 " + PRICE_BOOK + " \u00b7 " + PRICE_SET],
     ["SCRIBE: Three prices. One address. I have the address and I still do not have a name."]),
    ("Scribe's face, and behind him the press's handle on the LEFT, and the bed, full.", [],
     ["SCRIBE: I have written down what it cost. I have written down who it was addressed to.",
      "SCRIBE: I have not written down a person, because there is no person in this building who has ever paid for anything."]),
    ("The margin. Under NOW ASK WHAT IT COST. a new line, in the hand that is not his.",
     ["NOW ASK WHO PAID."], []),
    ("The open drawer of the till. Inside it, the ledger. On the ledger, across two columns in a small hand that is not printed, one line and one number.",
     ["THE PICKLE PAID.", PRICE_SET, "RECEIVED."], []),
], gate=[0])


# ===========================================================================
# SPECIAL PAGES
# ===========================================================================

def page_cover(c):
    c.setFillColor(OBSIDIAN)
    c.rect(0, 0, W, H, stroke=0, fill=1)
    txt(c, 24, 692, "MEM20 COMICS", F2, 8, BONE)
    txt(c, 427.2, 692, "No. 37", F2, 8, OCHRE)
    c.setStrokeColor(RULE)
    c.setLineWidth(0.5)
    c.line(24, 686, 456, 686)

    # back door, handle on the LEFT
    c.setStrokeColor(BONE)
    c.setLineWidth(0.8)
    c.rect(56, 300, 96, 300, stroke=1, fill=0)
    c.setFillColor(BONE)
    c.circle(70, 450, 4.5, stroke=0, fill=1)

    # the till, drawer open
    c.setFillColor(BONE)
    c.rect(170, 360, 220, 150, stroke=0, fill=1)
    c.setFillColor(OBSIDIAN)
    c.rect(186, 376, 188, 118, stroke=0, fill=1)
    txt(c, 196, 470, "THE TILL", F2, 8, BONE)
    txt(c, 196, 452, "open", F1, 7, BONE)
    # drawer
    c.setFillColor(BONE)
    c.rect(170, 250, 220, 96, stroke=0, fill=1)
    c.setFillColor(OBSIDIAN)
    c.rect(186, 264, 188, 68, stroke=0, fill=1)
    # ledger in the drawer
    c.setFillColor(BONE)
    c.rect(200, 276, 160, 44, stroke=0, fill=1)
    c.setStrokeColor(OBSIDIAN)
    c.setLineWidth(0.6)
    for i in range(4):
        c.line(210, 310 - i * 8, 350, 310 - i * 8)
    # string + tag
    c.setStrokeColor(BONE)
    c.setLineWidth(0.8)
    c.line(360, 300, 360, 220)
    c.setFillColor(BONE)
    c.rect(322, 176, 76, 44, stroke=0, fill=1)
    txt(c, 336, 196, "FREE", F2, 12, OBSIDIAN)
    dust(c, 330, 180, n=10, seed=7)

    # tagline
    txt(c, 24, 120, "NOTHING IN THIS BUILDING IS FREE.", F2, 12, BONE)
    txt(c, 24, 100, "ONE THING SAYS IT IS.", F2, 12, BONE)
    txt(c, 24, 70, '"NOW ASK WHAT IT COST."', F2, 8, GREEN)

    txt(c, 24, 18, "$4.99 US  424342434243", F2, 6.5, DIM)
    txt(c, 432.6, 18, "JMoore", F2, 6.5, DIM)


def page_convergence(c):
    """p.18 — the only page where colour crosses a panel border."""
    page_frame(c, 18, "THE REVERSAL (CONVERGENCE)")
    panels = [
        ("The door. A service door at the back of the store, handle on the LEFT. Beside it, on the wall, a brass plate with a setting on it.",
         ["PBKDF2 \u00b7 120,000 \u2192 100,000"],
         ["SCRIBE: One subtraction. One door. Here it is."]),
        ("Scribe's hand on the brass plate.", [],
         ["SCRIBE: The door was built to turn a code over a hundred and twenty thousand times.",
          "SCRIBE: This building can hold a hundred thousand. So the door refused everybody."]),
        ("The plate, the strike-through, the new number.", [],
         ["SCRIBE: Not a refusal with a reason. A refusal with a number.",
          "SCRIBE: Every hand that reached for this door got the same answer and it was a five hundred."]),
        ("The same door, seen three times, the three realities out of register. Red spills in from the left frame edge, blue from the right, purple off the floor. The colour crosses the panel border and lies on the paper outside the frame. Scribe in the middle of it, still.",
         [], ["SCRIBE: Seven seconds.", "SCRIBE: Every time it is shorter."]),
        ("The three doors slide back into one. The colour is still on the page outside the frame. In the left-hand reality, one line of a list is visible; in the right-hand one, a crate; in the middle one, the till.",
         ["\u2026"], ["SCRIBE: I have asked what it cost. I have found the only thing in this building that ever got smaller."]),
    ]
    for i, (stage, data, lines) in enumerate(panels):
        y = PANEL_Y[i]
        panel_box(c, y)
        if i in (3, 4):
            # --- colour crossing the border: red left, blue right, purple off the floor ---
            c.setFillColor(RED)
            c.rect(0, y + 8, 60, 42, stroke=0, fill=1)
            c.setFillColor(BLUE)
            c.rect(420, y + 8, 60, 42, stroke=0, fill=1)
            c.setFillColor(PURPLE)
            import random as _r
            _rr = _r.Random(180 + i)
            for _ in range(40):
                c.circle(150 + _rr.uniform(0, 180), y - 8 + _rr.uniform(0, 20),
                         _rr.uniform(0.5, 1.3), stroke=0, fill=1)
            # the three doors, out of register
            c.setStrokeColor(BONE)
            c.setLineWidth(0.7)
            c.rect(300, y + 16, 40, 40, stroke=1, fill=0)
            c.rect(324, y + 16, 40, 40, stroke=1, fill=0)
            c.rect(348, y + 16, 40, 40, stroke=1, fill=0)
            panel_text(c, y, PANEL_H, stage, data, lines, maxw=250)
        else:
            panel_text(c, y, PANEL_H, stage, data, lines)


def page_residue(c):
    """p.19 — purple residue only."""
    page_frame(c, 19, "CONVERGENCE (RESIDUE)")
    panels = [
        ("The loading bay. The ladder drawn on the wall. Sixteen rungs.",
         ["16 \u00b7 14 \u00b7 12 \u00b7 13 \u00b7 17 \u00b7 21 \u00b7 24 \u00b7 28 \u00b7 30 \u00b7 30 \u00b7 22 \u00b7 19 \u00b7 17 \u00b7 14 \u00b7 11 \u00b7 9"],
         ["SCRIBE: Sixteen rungs. Not monotonic."]),
        ("A seventeenth rung, being drawn.", ["7"], ["SCRIBE: Seven seconds."]),
        ("Scribe, writing it down.", [],
         ["SCRIBE: Seven is the shortest it has ever been.",
          "SCRIBE: I have written down that it is not monotonic. I have written down that it is now shorter than a breath."]),
        ("The floor. A faint purple residue.", [],
         ["SCRIBE: Purple on the floor. It has been on the floor since the first rung.",
          "SCRIBE: I have written down that it is residue. I have not written down what it is residue of."]),
        ("The ladder. Seventeen rungs. The last one, seven.", [],
         ["SCRIBE: Seven seconds.",
          "SCRIBE: In seven seconds three buildings were one building and then they were not."]),
    ]
    for i, (stage, data, lines) in enumerate(panels):
        y = PANEL_Y[i]
        panel_box(c, y)
        panel_text(c, y, PANEL_H, stage, data, lines)
    # faint purple residue on the floor of panel 4 — a soft scatter, not a block
    import random
    r = random.Random(19)
    c.setFillColor(PURPLE)
    for _ in range(40):
        c.circle(290 + r.uniform(0, 130), PANEL_Y[3] + 8 + r.uniform(0, 9),
                 r.uniform(1.4, 2.6), stroke=0, fill=1)


def page_silent(c):
    """p.30 — SILENT. No lettering, no masthead, no folio."""
    c.setFillColor(OBSIDIAN)
    c.rect(0, 0, W, H, stroke=0, fill=1)
    ys = [560, 440, 320, 200, 60]
    hs = [110, 110, 110, 110, 120]
    for i, (y, h) in enumerate(zip(ys, hs)):
        c.setFillColor(PANEL)
        c.setStrokeColor(BORDER)
        c.setLineWidth(0.7)
        c.rect(24, y, 432, h, stroke=1, fill=1)
        if i < 2:
            c.setFillColor(BONE)
            c.rect(120, y + 30, 90, 50, stroke=0, fill=1)
            c.rect(250, y + 30, 90, 50, stroke=0, fill=1)
        elif i < 4:
            c.setFillColor(BLUE)
            c.rect(120, y + 30, 90, 50, stroke=0, fill=1)
            c.rect(250, y + 30, 90, 50, stroke=0, fill=1)
        else:
            c.setFillColor(GREEN)
            c.rect(120, y + 30, 90, 50, stroke=0, fill=1)
            c.setFillColor(BONE)
            c.rect(250, y + 30, 90, 50, stroke=0, fill=1)


def page_bed(c):
    """p.36 — bed recap. Blue lamp, no green, no purple."""
    page_frame(c, 36, "BED RECAP", green_title=False)
    panels = [
        ("A bedroom. Blue lamp on the nightstand. Jayson and Jme in bed. No green anywhere on the page.", [],
         ["JAYSON: So the store has three prices.", "JME: Say it like a person.",
          "JAYSON: There's the free one, the four ninety-nine one, and the nineteen ninety-nine one."]),
        ("Jme, on her back, paint still on her hands.", [],
         ["JME: And the store shows you what you bought about thirty seconds after you buy it. It's eventually consistent.",
          "JAYSON: Say it like a person.", "JME: Sorry. It makes you wait."]),
        ("Jayson, head turned.", [],
         ["JAYSON: She couldn't be free unless somebody bought the thing it came out of.",
          "JME: Nobody's free. Somebody always got a receipt."]),
        ("Jme turns to him.", [],
         ["JME: So what did it cost?",
          "JAYSON: Nineteen ninety-nine. And the bill's not to him. It's to the frames. The three frames of issue one.",
          "JME: Then the oldest thing in the building paid for the newest word in it."]),
        ("The blue lamp. The two of them. The room dark.", [],
         ["JAYSON: He wrote a fourth line in the book.", "JME: What does it say?",
          "JAYSON: Nothing in this ledger is free.",
          "JME: That's the truest thing he's written and he had to buy it."]),
    ]
    for i, (stage, data, lines) in enumerate(panels):
        y = PANEL_Y[i]
        panel_box(c, y)
        panel_text(c, y, PANEL_H, stage, data, lines)
    # the blue lamp, literal BLUE fill
    c.setFillColor(BLUE)
    c.rect(380, PANEL_Y[0] + 70, 26, 30, stroke=0, fill=1)
    c.rect(380, PANEL_Y[4] + 70, 26, 30, stroke=0, fill=1)


# ===========================================================================
# BUILD
# ===========================================================================

def build(path="THE_Z_CORPS_37_NOW_ASK_WHAT_IT_COST.pdf"):
    c = canvas.Canvas(path, pagesize=(W, H))
    c.setTitle('THE Z CORPS No. 37 \u2014 "NOW ASK WHAT IT COST."')
    c.setAuthor("JMoore")

    page_cover(c)
    c.showPage()

    for pg in PAGES:
        n = pg["n"]
        if n == 18:
            page_convergence(c)
        elif n == 19:
            page_residue(c)
        elif n == 30:
            page_silent(c)
        elif n == 36:
            page_bed(c)
        else:
            page_frame(c, n, pg["title"])
            for i, (stage, data, lines) in enumerate(pg["panels"]):
                y = PANEL_Y[i]
                panel_box(c, y)
                panel_text(c, y, PANEL_H, stage, data, lines)
                if pg.get("gate") and i in pg["gate"]:
                    gate_housing(c, 400, y + 8)
                if pg.get("dust") and i in pg["dust"]:
                    dust(c, 380, y + 8, n=12, seed=n * 10 + i)
        c.showPage()

    c.save()
    print("wrote", path)


if __name__ == "__main__":
    build()
