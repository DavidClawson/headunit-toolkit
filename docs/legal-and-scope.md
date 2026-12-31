# Legal & scope

Not legal advice. This is the project's self-imposed scope so contributors
stay on defensible ground. For anything you publish, have a lawyer review the
specific firmware EULA and your distribution model.

## The hard lines

1. **Do not redistribute vendor firmware** — not the `LTTF133.img`, not any
   `*.fex` partition, not extracted blobs. Tools operate on an image the user
   supplies. (`.gitignore` enforces this for the repo.)

2. **Do not redistribute the proprietary modules** — `carplay.mod`,
   `auto.mod`, `wireless.mod`, their license data, or anything derived from
   them. They are licensed middleware (CarPlay ultimately under Apple MFi).
   You have a *copy*; you do not own the copyright and cannot relicense it.

3. **No trademarks** — don't name the project or its features "CarPlay" /
   "Android Auto" or use their logos. Use neutral terms.

## The safer model (what this repo is)

Ship **code + knowledge**: format specs, reverse-engineering notes, parsers,
patch tools, and how-to guides. Any proprietary bytes stay on the user's own
machine/unit and are never committed or distributed. This mirrors how Android
custom ROMs handle vendor blobs: ship extraction/recombination tooling, not the
blobs.

## Still-grey areas to check before publishing

- **The firmware EULA** may forbid reverse engineering, modification, or use
  outside the original device — a contract question separate from copyright.
- **DMCA §1201 / anti-circumvention** if any step bypasses a technical
  protection measure. (This image has only a plain checksum — no crypto — which
  helps, but is not a clearance.)
- A **"blob-reuse" helper** (extract the user's own `carplay.mod` + license
  from their own firmware and splice into their own modded Melis build, all
  locally) is the LineageOS-style pattern and is plausibly OK — but it depends
  on the EULA, and such a helper must *never* ship the blobs itself.
- **The boot0 header record** (`docs/boot0-handoff.md`). Stock Melis checks
  an 8-byte record that stock boot0 hands it, compared against the chip's ID
  fuses. Our own boot0 (`tools/fel/boot0`) has to hand over the same bytes for
  stock to keep running on the unit it came with. The repository doesn't carry
  them: `mkrecord.py` takes them from the user's own backup or image at build
  time. Whether a *published* stick image may contain them (they're 8 bytes of
  configuration, the same on every unit, and the check exists to tie the
  software to the chip it already runs on) is open, and the main question to
  settle before publishing a ready-made install image. **The supported route
  (decided 2026-12-08):** the user gets `LTTF133.img` from the manufacturer
  (who has been responsive about sending it), and
  `tools/webflash/mkinstall.py` builds the stick on their own computer, taking
  the record from their copy. We publish no install image.
  **Update 2026-12-30:** our boot0 now derives the record itself, but it links the
  vendor's DRAM code, and `mkinstall.py`'s default is the user's own stock boot0
  with our patch. Either way the image contains vendor code, so the conclusion
  stands: built and kept on the user's computer, not published.

## What this means for goals

- **Open OS** → no native CarPlay/AA (Apple/Google license to certified
  product makers, not to flashable third-party OSes; the stacks are
  confidential, so open-source + licensee are mutually exclusive).
- **Keep CarPlay/AA** → stay on stock Melis for this hardware and mod around
  it. This is the supported direction of the project.
