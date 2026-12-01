# slides/ — mem20 Investor & Board Deck source

Thirteen self-contained 1920x1080 HTML documents, one per slide. No build
step, no external assets beyond Google Fonts. Open any file directly in a
browser, or view the live copies listed in `../PERMANENT_URL.md`.

Every figure on every slide was read at
`be8e502478ccdb3f4c45646d8eccfe1c6d7c792e` - not at `main`, and not from
memory. Slide footers carry the source for each claim; slide 13 is the
full register.

The pinned baseline is where these numbers were read, and it is not where the
tree stands now. `VERSION` at `be8e502` is **4.0.0**; the licence is
**Apache-2.0** (the `MIT` on the previous cut's cover came from the stale
`docs/finance/inputs.json` repo snapshot, captured 2026-10-14; the repo's
own `LICENSE` file and `pyproject.toml` both say Apache-2.0). The surface
figure is **546 tools across 138 domains** at the baseline
(`docs/surface.json`, live `tools/list`, cross-checked against the AST
catalog with 0 symmetric difference) - up from 487 / 129 at the
`2ea44922` cut. Any asset that reads a slide's version line aloud must
say which commit it came from, or it is quoting a past release as the
present one.

| File | Slide | Source cited on-slide |
|---|---|---|
| slide_01.html | Cover: the four verified numbers | git ls-files / VERSION / verify_mcp.py:5 / docs/finance/inputs.json |
| slide_02.html | The baseline, pinned + disclosed drift | GITHUB_GET_A_BRANCH / roster §1 |
| slide_03.html | What mem20 is (trust axis) | benchmarks/results/latest.md |
| slide_04.html | 546 tools / 138 domains, four assertions | docs/surface.json, docs/TOOL-DOMAINS.md, verify_mcp.py:5, inputs.json |
| slide_05.html | TAM/SAM/SOM funnel | docs/finance/inputs.json, README.md:17-19/:80-82 |
| slide_06.html | SOM arithmetic, ramp, model inputs | docs/finance/inputs.json, README.md:133/:138 |
| slide_07.html | $14,000 blend + untested tier ladder | docs/finance/inputs.json -> tier_ladder |
| slide_08.html | Full retrieval table, adversarial n=60 shown | benchmarks/results/latest.md |
| slide_09.html | What the rerank inversion means and costs | benchmarks/results/latest.md |
| slide_10.html | Six self-checks, corpus scale, external benchmarks landed | benchmarks/results/latest.md, docs/benchmarks/*-2026-11-2*.md |
| slide_11.html | Our own audit findings, two fixed and three open | inputs.json / latest.md / requirements.txt:13 |
| slide_12.html | The ask: four decisions, each tied to a number | inputs.json / latest.md / latest.json |
| slide_13.html | Source register: slide to claim to source | the register itself |
