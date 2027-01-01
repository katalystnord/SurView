# -*- coding: utf-8 -*-
"""Builds the SurView DIC manual, in both of the forms it is published in.
 
One content source, two outputs. The web version is a set of linked pages
under docs/manual/; the PDF is a single continuous document with a title page
and a printed table of contents. They are generated from the same chapter
bodies on purpose: a manual that is edited in two places drifts in two
directions, and the whole subject of Part III is not claiming more than can be
substantiated.
 
Usage:
    python3 tools/manual/build.py          # web pages, and the print document
    python3 tools/manual/build.py --pdf    # ...and run Chrome to make the PDF
 
The PDF step needs a Chrome or Chromium on PATH. Without one it writes the
print-ready HTML and says so, rather than failing: the web manual is the part
that must never be blocked on a browser being installed.
"""
import os
import re
import shutil
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# MANUAL_OUT=folder builds it somewhere else, to be looked at before it goes on the site.
OUT = os.environ.get("MANUAL_OUT", os.path.join(REPO, "docs", "manual")).rstrip(os.sep) + os.sep

# The manual carries SurView's own version, not a number of its own: it
# documents one state of one application, and two independent version numbers
# would only invite the question of which one a reader is holding.
VERSION = "0.9.0"
VERSION_DATE = "2026-12-31"

STYLE = """
:root {
  --bg: #fbfcfd;
  --surface: #ffffff;
  --text: #131a21;
  --text-dim: #55616d;
  --border: #e2e8ee;
  --accent: #1a6fb5;
  --accent-strong: #14568c;
  --accent-soft: #e8f1f9;
  --hot: #d9531e;
  --dark: #0f1720;
  --code-bg: #f2f5f8;
  --shadow: 0 1px 2px rgba(15,23,32,0.05), 0 8px 24px rgba(15,23,32,0.09);
}
:root[data-theme="dark"] {
  --bg: #10161c; --surface: #182028; --text: #eef3f7; --text-dim: #a7b4c0;
  --border: #26313b; --accent: #4aa3e0; --accent-strong: #8ccbf2;
  --accent-soft: rgba(74,163,224,0.14); --hot: #f0743c; --dark: #0b1116;
  --code-bg: #1d262f; --shadow: 0 1px 2px rgba(0,0,0,0.3), 0 8px 30px rgba(0,0,0,0.45);
}
@media (prefers-color-scheme: dark) {
  :root:not([data-theme="light"]) {
    --bg: #10161c; --surface: #182028; --text: #eef3f7; --text-dim: #a7b4c0;
    --border: #26313b; --accent: #4aa3e0; --accent-strong: #8ccbf2;
    --accent-soft: rgba(74,163,224,0.14); --hot: #f0743c; --dark: #0b1116;
    --code-bg: #1d262f; --shadow: 0 1px 2px rgba(0,0,0,0.3), 0 8px 30px rgba(0,0,0,0.45);
  }
}
* { box-sizing: border-box; }
html { scroll-behavior: smooth; }
body {
  margin: 0; background: var(--bg); color: var(--text);
  font-family: Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif;
  line-height: 1.62; -webkit-font-smoothing: antialiased;
}
a { color: var(--accent-strong); }
img { max-width: 100%; }
code, .mono { font-family: "SF Mono", Menlo, Consolas, monospace; font-size: 0.92em; }
code { background: var(--code-bg); padding: 0.1em 0.4em; border-radius: 4px; }

header.nav {
  position: sticky; top: 0; z-index: 20; background: var(--bg);
  border-bottom: 1px solid var(--border); display: flex; align-items: center;
  gap: 22px; padding: 12px 28px; flex-wrap: wrap;
}
header.nav .brand {
  display: flex; align-items: center; gap: 8px; font-weight: 800; font-size: 1.02rem;
  color: var(--text); text-decoration: none; margin-right: auto;
}
header.nav .brand svg { display: block; }
.nav-links { display: flex; gap: 18px; flex-wrap: wrap; font-size: 0.92rem; }
.nav-links a { color: var(--text-dim); text-decoration: none; font-weight: 600; }
.nav-links a:hover, .nav-links a.current { color: var(--accent-strong); }

.book-shell { display: grid; grid-template-columns: 1fr; max-width: 1180px; margin: 0 auto; }
@media (min-width: 980px) {
  .book-shell { grid-template-columns: 250px minmax(0,1fr); gap: 48px; padding: 0 28px; }
}
.book-toc {
  padding: 32px 20px 40px; font-size: 0.9rem;
}
@media (min-width: 980px) {
  .book-toc { position: sticky; top: 64px; align-self: start; max-height: calc(100vh - 90px); overflow-y: auto; padding: 32px 0 40px; }
}
.book-toc .toc-label { text-transform: uppercase; letter-spacing: 0.06em; font-size: 0.72rem; font-weight: 800; color: var(--text-dim); margin: 18px 0 8px; }
.book-toc .toc-label:first-child { margin-top: 0; }
.book-toc ol { list-style: none; margin: 0; padding: 0; }
.book-toc li { margin: 0; }
.book-toc a { display: block; padding: 5px 10px; border-radius: 6px; color: var(--text-dim); text-decoration: none; font-weight: 600; }
.book-toc a:hover { background: var(--accent-soft); color: var(--accent-strong); }
.book-toc a.current { background: var(--accent-soft); color: var(--accent-strong); }
.book-toc .part-link { color: var(--text); font-weight: 800; }
.book-toc .toc-label.current-part { color: var(--accent-strong); }

main.chapter { padding: 40px 20px 90px; max-width: 760px; }
main.chapter .kicker { color: var(--accent-strong); font-weight: 800; text-transform: uppercase; letter-spacing: 0.06em; font-size: 0.78rem; margin: 0 0 10px; }
main.chapter h1 { font-size: 2.1rem; letter-spacing: -0.01em; margin: 0 0 6px; }
main.chapter .lede { color: var(--text-dim); font-size: 1.12rem; margin: 0 0 36px; max-width: 60ch; }
main.chapter h2 { font-size: 1.42rem; margin: 46px 0 14px; letter-spacing: -0.005em; }
main.chapter h2:first-of-type { margin-top: 8px; }
main.chapter h3 { font-size: 1.1rem; margin: 30px 0 10px; }
main.chapter p { margin: 0 0 16px; max-width: 68ch; }
main.chapter ul, main.chapter ol { margin: 0 0 16px; padding-left: 22px; max-width: 66ch; }
main.chapter li { margin: 0 0 8px; }
main.chapter strong { color: var(--text); }

.callout {
  border-left: 3px solid var(--accent); background: var(--accent-soft);
  border-radius: 0 10px 10px 0; padding: 16px 20px; margin: 24px 0; max-width: 66ch;
}
.callout p:last-child { margin-bottom: 0; }
.callout .callout-label { font-weight: 800; font-size: 0.78rem; text-transform: uppercase; letter-spacing: 0.05em; color: var(--accent-strong); margin: 0 0 6px; }
.callout.warn { border-left-color: var(--hot); background: rgba(217,83,30,0.08); }
.callout.warn .callout-label { color: var(--hot); }

table.data { border-collapse: collapse; margin: 18px 0 28px; font-size: 0.92rem; width: 100%; max-width: 66ch; }
table.data th, table.data td { border: 1px solid var(--border); padding: 8px 12px; text-align: left; }
table.data th { background: var(--code-bg); font-weight: 700; }
table.data td.num, table.data th.num { text-align: right; font-family: "SF Mono", Menlo, Consolas, monospace; }

.chapter-nav { display: flex; justify-content: space-between; gap: 16px; margin-top: 56px; padding-top: 24px; border-top: 1px solid var(--border); max-width: 66ch; }
.chapter-nav a { text-decoration: none; color: var(--text); font-weight: 700; padding: 12px 16px; border: 1px solid var(--border); border-radius: 10px; background: var(--surface); box-shadow: var(--shadow); flex: 1; }
.chapter-nav a.next { text-align: right; }
.chapter-nav a small { display: block; color: var(--text-dim); font-weight: 600; font-size: 0.76rem; text-transform: uppercase; letter-spacing: 0.04em; margin-bottom: 3px; }
.chapter-nav a:hover { border-color: var(--accent); }

dl.glossary dt { font-weight: 800; margin-top: 18px; }
dl.glossary dd { margin: 4px 0 0; color: var(--text-dim); max-width: 62ch; }

.status-note { font-size: 0.9rem; color: var(--text-dim); border: 1px dashed var(--border); border-radius: 10px; padding: 14px 18px; margin: 24px 0; max-width: 66ch; }

figure.plate { margin: 26px 0 30px; max-width: 66ch; }
figure.plate img { display: block; width: 100%; border: 1px solid var(--border); border-radius: 10px; box-shadow: var(--shadow); background: var(--surface); }
figure.plate figcaption { font-size: 0.87rem; color: var(--text-dim); margin-top: 10px; line-height: 1.5; }
figure.plate figcaption b { color: var(--text); font-weight: 700; }
figure.plate.tight img { max-width: 420px; }

.version-chip { display: inline-block; font-size: 0.78rem; font-weight: 700; letter-spacing: 0.03em; color: var(--accent-strong); background: var(--accent-soft); border-radius: 999px; padding: 4px 12px; margin: 0 0 18px; }
.cite-box { border: 1px solid var(--border); background: var(--surface); border-radius: 10px; padding: 18px 20px; margin: 22px 0; max-width: 66ch; box-shadow: var(--shadow); }
.cite-box p { margin: 0 0 10px; }
.cite-box .cite-text { font-family: "SF Mono", Menlo, Consolas, monospace; font-size: 0.84rem; background: var(--code-bg); padding: 12px 14px; border-radius: 8px; line-height: 1.5; }
.pdf-link { display: inline-flex; align-items: center; gap: 8px; text-decoration: none; font-weight: 700; border: 1px solid var(--border); background: var(--surface); border-radius: 10px; padding: 11px 18px; box-shadow: var(--shadow); color: var(--text); }
.pdf-link:hover { border-color: var(--accent); }

footer { border-top: 1px solid var(--border); padding: 34px 28px 44px; text-align: center; color: var(--text-dim); font-size: 0.86rem; }
footer .footer-links { display: flex; gap: 18px; justify-content: center; flex-wrap: wrap; margin-bottom: 12px; }
footer a { color: var(--text-dim); text-decoration: none; font-weight: 600; }
footer a:hover { color: var(--accent-strong); }
"""

LOGO_SVG = """<svg width="24" height="24" viewBox="0 0 32 32" aria-hidden="true">
      <rect x="1" y="1" width="30" height="30" rx="7" fill="var(--dark)"/>
      <circle cx="9" cy="9" r="2" fill="#4aa3e0"/>
      <circle cx="16" cy="10" r="1.4" fill="#8fd3c8"/>
      <circle cx="23" cy="8" r="1.8" fill="#d9d94a"/>
      <circle cx="10" cy="17" r="1.5" fill="#2bb8a6"/>
      <circle cx="17" cy="18" r="2.2" fill="#e8b13c"/>
      <circle cx="24" cy="16" r="1.5" fill="#e8743c"/>
      <circle cx="8" cy="24" r="1.7" fill="#4aa3e0"/>
      <circle cx="16" cy="24" r="1.4" fill="#8fd3c8"/>
      <circle cx="24" cy="23" r="2" fill="#d9531e"/>
    </svg>"""

# (slug, short title for TOC, part label or None for standalone)
PARTS = [
    ("index", "Front matter", None),
    ("part-1-what-dic-measures", "Part I. What DIC measures", [
        ("the-idea", "1. Two photographs and a question"),
        ("displacement-and-strain", "2. Displacement is measured, strain is fitted"),
        ("absence-not-zero", "3. A rejected point is not a zero"),
        ("coordinate-frame", "4. One coordinate frame"),
    ]),
    ("part-2-running-a-measurement", "Part II. Running a measurement", [
        ("region-and-holes", "5. The region, and what a hole means"),
        ("sequences", "6. Sequences: order matters, reference matters"),
        ("reference-updating", "7. When the reference goes stale"),
        ("recovery", "8. Points that fail, and the pass that repairs them"),
    ]),
    ("part-3-how-much-to-trust-it", "Part III. How much to trust it", [
        ("two-questions", "9. Two questions, never one score"),
        ("reading-critically", "10. Reading a field critically"),
        ("known-answer", "11. Checking against a known answer"),
    ]),
    ("part-4-beyond-one-field", "Part IV. Beyond one field", [
        ("sequence-as-curve", "12. Reading a sequence as a curve"),
        ("leaving-the-application", "13. The field leaving the application"),
        ("separate-sessions", "14. A reference and a target from separate sessions"),
    ]),
    ("part-5-practice", "Part V. Practice", [
        ("speckling", "15. Speckling a specimen"),
        ("subset-and-step", "16. Choosing subset radius and grid step"),
        ("lighting-and-imaging", "17. Lighting and imaging"),
        ("calibrating-two-cameras", "18. Calibrating two cameras"),
        ("measuring-with-two-cameras", "19. Measuring with two cameras"),
        ("inside-a-specimen", "20. Measuring inside a specimen"),
        ("separate-marks", "21. Following separate marks"),
        ("one-camera-in-3d", "22. In 3D with one camera"),
        ("strain-from-radiographs", "23. Strain from two radiographs"),
    ]),
    ("appendix", "Appendix", None),
]

def toc_html(current_slug):
    # current_slug is a bare page slug ("index", "part-1-...", "appendix").
    # There is no per-chapter scrollspy here (no JS on these pages, and no
    # other page on the site uses one) -- so "current" marks the whole PART
    # a reader is on, every chapter link in it, which is the coarsest true
    # statement the sidebar can make without one.
    out = ['<div class="book-toc"><nav aria-label="Table of contents">']
    label_cur = ' class="toc-label current-part"' if current_slug == "index" else ' class="toc-label"'
    out.append(f'<div{label_cur}>Manual</div><ol>')
    cur = ' class="current"' if current_slug == "index" else ''
    out.append(f'<li><a href="index.html"{cur}>Front matter</a></li>')
    out.append('</ol>')
    for slug, label, chapters in PARTS:
        if chapters is None:
            continue
        on_this_part = (current_slug == slug)
        label_cur = ' class="toc-label current-part"' if on_this_part else ' class="toc-label"'
        out.append(f'<div{label_cur}>{label}</div><ol>')
        for csl, ctitle in chapters:
            cur = ' class="current"' if on_this_part else ''
            out.append(f'<li><a href="{slug}.html#{csl}"{cur}>{ctitle}</a></li>')
        out.append('</ol>')
    label_cur = ' class="toc-label current-part"' if current_slug == "appendix" else ' class="toc-label"'
    out.append(f'<div{label_cur}>Reference</div><ol>')
    cur = ' class="current"' if current_slug == "appendix" else ''
    out.append(f'<li><a href="appendix.html"{cur}>Appendix</a></li>')
    out.append('</ol>')
    out.append('</nav></div>')
    return "\n".join(out)

def page(title, description, current_slug, body_html, first_title=True):
    toc = toc_html(current_slug)
    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title>
<meta name="description" content="{description}">
<link rel="preconnect" href="https://fonts.googleapis.com">
<link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
<link href="https://fonts.googleapis.com/css2?family=Inter:wght@400;500;600;700;800&display=swap" rel="stylesheet">
<style>{STYLE}</style>
</head>
<body>

<header class="nav">
  <a class="brand" href="../index.html">
    {LOGO_SVG}
    SurView DIC
  </a>
  <nav class="nav-links">
    <a href="index.html">Manual</a>
    <a href="../index.html#get">Download</a>
    <a href="https://github.com/katalystnord/SurView">GitHub</a>
  </nav>
</header>

<div class="book-shell">
{toc}
{body_html}
</div>

<footer>
  <div class="footer-links">
    <a href="../index.html">SurView DIC</a>
    <a href="index.html">Manual contents</a>
    <a href="https://github.com/katalystnord/SurView/blob/main/ROADMAP.md">Roadmap</a>
    <a href="https://github.com/katalystnord/SurView">GitHub</a>
  </div>
  <p>The SurView DIC Manual, version {VERSION} ({VERSION_DATE}).<br>
  A Katalyst Nord project. Free and open source, LGPL-2.1-or-later.</p>
</footer>

</body>
</html>
"""

def chapter_nav(prev, nxt):
    parts = ['<div class="chapter-nav">']
    if prev:
        href, label = prev
        parts.append(f'<a class="prev" href="{href}"><small>Previous</small>{label}</a>')
    else:
        parts.append('<span></span>')
    if nxt:
        href, label = nxt
        parts.append(f'<a class="next" href="{href}"><small>Next</small>{label}</a>')
    else:
        parts.append('<span></span>')
    parts.append('</div>')
    return "\n".join(parts)

print("template ready")

# ============================================================ index.html ===
index_body = """
<main class="chapter">
  <p class="kicker">The SurView DIC Manual</p>
  <h1>Digital image correlation, measured carefully</h1>
  <p class="lede">
    What a DIC measurement actually is, what it can and cannot tell you, and
    how to run one that holds up. Written alongside SurView DIC, and grounded
    in it: every number and example here came from a real run, not an
    illustration invented for the page.
  </p>

  <p class="version-chip">Version VERSION_TOKEN &middot; VERSION_DATE_TOKEN</p>

  <p>
    <a class="pdf-link" href="surview-dic-manual.pdf">Download as PDF</a>
  </p>

  <div class="callout">
    <p class="callout-label">Newer than version 0.9.0</p>
    <p>
      These are described here and come with the next release: a map made ready for an article, a
      measurement goal planned in PatternFab, each side of a crack in a scan measured by itself, and a
      known length for two cameras that were knocked.
    </p>
  </div>

  <div class="callout warn">
    <p class="callout-label">Scope: movement on a surface</p>
    <p>
      Most of this manual is about <strong>2D DIC</strong>: one camera, a
      flat or nearly flat surface, and displacement measured in the plane of
      the image. <strong>Stereo ("3D") DIC</strong>, which adds out-of-plane
      movement using two calibrated cameras, is Chapters 18 and 19, and what
      the rest says about patterns, subsets, strain and trust holds for it
      too. <strong>Volumetric DVC</strong>, which correlates through the
      inside of a solid from tomography data, is Chapter 20. Following single
      dots and markers, where there is no pattern all over, is Chapter 21, and
      one camera carried around a specimen that stands still is Chapter 22.
      Strain from two radiographs of each visit to a CT scanner is Chapter 23.
      <a href="part-1-what-dic-measures.html#two-dimensional-and-three">Chapter 1
      explains the difference</a>, because it decides which questions a
      measurement can answer at all.
    </p>
  </div>

  <h2>Who this is for</h2>
  <p>
    Someone technical who has never used digital image correlation, and
    someone who has used it for years and wants to know exactly what a
    number on screen is claiming. Neither is talked down to. DIC has a
    handful of ideas that are easy to state and easy to get quietly wrong,
    and this manual exists to make the wrong ways visible rather than to
    simplify the right ones away.
  </p>

  <h2>How it is organized</h2>
  <p>
    Five parts, in the order a measurement actually happens. <strong>Part
    I</strong> is the physics: what a correlation measures, why strain is a
    different kind of quantity from displacement, and the coordinate frame
    everything else sits in. <strong>Part II</strong> is running a real
    measurement: the region, the sequence, the reference, and what happens
    when a point cannot be measured. <strong>Part III</strong> is trust: the
    two numbers that say how far a result can be relied on, and how to read
    a colored field without being misled by it. <strong>Part IV</strong> is
    what comes after one field: reading a whole test as a curve, and taking
    a result somewhere else. <strong>Part V</strong> is practice: speckling
    a specimen, choosing settings, lighting a rig.
  </p>
  <p>
    Each chapter stands alone reasonably well, but the ideas build: Part I
    is worth reading in order even by someone who already knows DIC,
    because SurView's specific commitments (never write zero for something
    unmeasured, report two numbers where one would be dishonest) run
    through everything after it.
  </p>

  <h2>What is not here yet</h2>
  <p>
    This manual describes only what the application does. Work that is
    planned is in
    <a href="https://github.com/katalystnord/SurView/blob/main/ROADMAP.md">ROADMAP.md</a>
    and is written up here as it lands
    (<a href="appendix.html#not-yet">what is not in this manual yet</a>).
  </p>

  <h2>How to cite this</h2>
  <p>
    The manual is documentation for the application rather than a separate
    work, so cite SurView itself, at the version you actually used. The
    repository carries a
    <a href="https://github.com/katalystnord/SurView/blob/main/CITATION.cff">CITATION.cff</a>
    that GitHub and reference managers read directly.
  </p>
  <div class="cite-box">
    <p class="cite-text">Sandquist, D. (2026). SurView DIC (version VERSION_TOKEN)<br>
    [Computer software]. Katalyst Nord.<br>
    https://github.com/katalystnord/SurView</p>
    <p style="margin-bottom:0; font-size:0.88rem; color:var(--text-dim);">
      State the version, because what a result means depends on it: the
      recovery pass, reference updating and the reliability figures each
      arrived in a specific version, and a reader reproducing your
      measurement needs to know which behavior they are matching.
    </p>
  </div>

  <div class="callout">
    <p class="callout-label">Where to start</p>
    <p>
      New to DIC: begin at Chapter 1 and read Part I straight through.
      Already know DIC and want SurView's specific behavior: start at
      Part II. Only want to know whether to trust a result you already
      have: go straight to Part III.
    </p>
  </div>

  {nav}
</main>
"""

# ================================================ part-1-what-dic-measures ===
part1_body = """
<main class="chapter">
  <p class="kicker">Part I &middot; What DIC measures</p>
  <h1 id="the-idea">1. Two photographs and a question</h1>
  <p class="lede">
    Digital image correlation answers one question: how did the surface in
    this photograph move, compared with this other one? Everything else in
    this manual is about what that question does and does not let you ask.
  </p>

  <h2>The reference and the target</h2>
  <p>
    Every measurement starts with two photographs of the same surface: a
    <strong>reference</strong>, taken before whatever you are studying
    happens, and a <strong>target</strong>, taken after. A test with several
    load steps has several targets, each compared against the reference in
    turn - Part II covers what "compared" means once there is more
    than one.
  </p>
  <p>
    The surface has to carry a random, high-contrast texture: a
    <strong>speckle pattern</strong>. This is not decoration. It is what
    makes the measurement possible at all. A patch of featureless gray has
    nothing distinguishing it from the patch next to it, so there is no way
    to say which pixel in the target corresponds to which pixel in the
    reference - the correspondence is genuinely ambiguous, not merely
    hard to compute. A patch of speckle is different every few pixels in
    every direction, so its match in the target is (with enough contrast
    and enough texture) unique. Part V returns to what makes a pattern good.
  </p>

  <h2>The subset, and the grid</h2>
  <p>
    DIC does not try to match single pixels. It lays a grid of points over
    the reference image, and around each point takes a small square patch
    of pixels called a <strong>subset</strong>. For each subset, it searches
    the target image for the patch of pixels whose pattern of light and
    dark most closely matches it - allowing that patch to have moved,
    stretched, rotated, or sheared slightly, since the surface genuinely did
    those things between the two photographs. The center of the best match
    is where that point of the surface now is. The distance between where
    it started and where it was found is the <strong>displacement</strong>
    at that point, in pixels.
  </p>
  <p>
    Do this at every point of the grid and the result is a
    <strong>displacement field</strong>: not one number, but a value at
    every measured point, which can be drawn as a picture - usually a
    color map, warm where the movement was large, cool where it was small.
  </p>

  <h2>How sure the match is</h2>
  <p>
    The search does not just report a best match; it reports how good that
    match was, as a <strong>correlation coefficient</strong>. A value close
    to its best possible score means the patch in the target looks almost
    identical to the patch in the reference, once the found deformation is
    accounted for. A poor score means no candidate patch looked convincingly
    like the original - the surface may have torn, gone out of focus,
    left the frame, or simply have too little texture in that subset to
    pin down at all.
  </p>
  <p>
    This number is a statement about pattern-matching confidence, not a
    statement about physical truth. A subset can match with high confidence
    while telling you nothing you actually want to know - a smooth,
    empty patch of background can correlate excellently against itself
    while genuinely reporting no useful information. Confidence in the
    match and meaningfulness of the answer are related but not the same
    question, and Part III is built entirely around keeping them separate.
  </p>

  <div class="callout">
    <p class="callout-label">In one sentence</p>
    <p>
      DIC follows small, uniquely textured patches of a photographed
      surface from a reference image to a target image, and reports how
      far each one moved and how confident it is in that answer.
    </p>
  </div>

  <h2 id="two-dimensional-and-three">Two-dimensional, stereo, and volumetric</h2>
  <p>
    "DIC" names a family of techniques rather than one, and they differ in
    what dimensions of movement they can see at all. The distinction
    matters before anything else in this manual, because it decides which
    questions a given measurement is even capable of answering.
  </p>

  <h3>Two-dimensional DIC: one camera, movement in the image plane</h3>
  <p>
    One camera looks squarely at a flat, or nearly flat, surface, and
    measures how that surface moves <em>parallel to the image plane</em>:
    two components of displacement, in-plane, at every point. This is what
    this manual describes unless a chapter says otherwise.
  </p>
  <p>
    Its limitation is exactly its definition: it cannot see movement
    <em>toward or away from</em> the camera. Worse, it cannot tell such
    movement apart from real in-plane strain. A specimen that bows
    slightly out of plane appears, to a single camera, to have stretched
    - because the part of it that moved closer genuinely does image
    larger. That is not an implementation flaw to be fixed; it is
    information a single viewpoint does not contain. It is why a 2D
    measurement wants a specimen that stays flat, and why out-of-plane
    motion belongs on the list of things a noise floor cannot warn you
    about (Chapter 9).
  </p>

  <h3>Stereo DIC: two cameras, movement in three directions</h3>
  <p>
    Two calibrated cameras viewing the same speckled surface from
    different angles can triangulate each point, and so measure all three
    components of its displacement, out-of-plane included. This is
    universally called "3D DIC," and the name slightly overstates it:
    what it measures is a <strong>surface</strong>, one depth per point of
    the master camera's view, carrying a fully three-dimensional
    displacement. The geometry is two-and-a-half dimensional; the
    displacement on it is genuinely 3D. It cannot see inside the
    material, only the face turned toward the cameras.
  </p>

  <h3>Volumetric DVC: correlation through the inside of a solid</h3>
  <p>
    Digital <em>volume</em> correlation applies the same idea to a
    three-dimensional image of a specimen's interior, usually from X-ray
    computed tomography: instead of subsets of pixels on a surface, it
    follows subsets of <em>voxels</em> through the volume, and reports
    displacement and strain inside the material rather than on its skin.
    Natural texture in the material's own microstructure - porosity,
    inclusions, grain contrast - takes the place of an applied speckle
    pattern, since nothing can be painted onto an interior.
  </p>

  <div class="callout">
    <p class="callout-label">Newer than version 0.9.0</p>
    <p>
      These are described here and come with the next release: a map made ready for an article, a
      measurement goal planned in PatternFab, each side of a crack in a scan measured by itself, and a
      known length for two cameras that were knocked.
    </p>
  </div>

  <div class="callout warn">
    <p class="callout-label">Which one this manual covers</p>
    <p>
      <strong>All three, but mostly the first.</strong> Two cameras are
      Chapters 18 and 19, volumes are Chapter 20, and single marks Chapter 21. Everything else is
      written for one camera: read anything there about displacement, strain,
      or reliability as in-plane unless it says otherwise.
    </p>
  </div>

  <figure class="plate">
    <img src="../assets/speckle-closeup.png" alt="A close view of a random speckle pattern: irregular black blobs of varying size scattered on a white background, with no repeating structure.">
    <figcaption>
      <b>A speckle pattern, closely cropped.</b> Random and non-periodic,
      with strong local contrast at every scale a subset might span. Every
      small window onto this pattern is different from every other one,
      which is what lets a correlation search find exactly one convincing
      match rather than several equally good ones.
    </figcaption>
  </figure>

  <h1 id="displacement-and-strain">2. Displacement is measured, strain is fitted</h1>
  <p class="lede">
    Displacement and strain are reported side by side and look like the
    same kind of number. They are not measured the same way, and treating
    them as though they were is the single most common way to misread a
    DIC result.
  </p>

  <h2>Displacement exists at a point</h2>
  <p>
    A correlation finds where one subset went. That answer belongs entirely
    to that one point: ask "how far did this point move" and the field has
    a direct answer, measured by comparing that point's own neighborhood
    in the reference against the target.
  </p>

  <h2>Strain does not</h2>
  <p>
    Strain is a measure of local stretching or shearing - how much a
    small patch of material deformed relative to its own neighbors, not
    how far it traveled. That is a <em>gradient</em> of displacement, and a
    gradient has no meaning at a single point on its own: it is a
    comparison between a point and the points around it. So strain is not
    measured directly at all. It is <strong>fitted</strong>: a plane (or a
    more general surface) is fitted through the displacements of every
    measured point inside a small neighborhood, and the slope of that fit
    is the strain reported at the center.
  </p>
  <p>
    This has real consequences, and each of them is easy to miss unless a
    tool goes out of its way to surface it.
  </p>

  <h3>A declined fit is not a strain of zero</h3>
  <p>
    A fit can fail to find enough well-correlated neighbors to fit through
    at all. When that happens, the honest answer is "not established here",
    and a tool that quietly reports zero in that case is lying in the most
    dangerous possible direction: zero looks like a real, specific,
    reassuring answer - "this region did not strain" - rather
    than "this region was never evaluated". SurView carries the distinction
    explicitly, as a flag alongside every strain value, and a strain map
    with holes in it means exactly what it looks like: places nothing was
    established, not places nothing happened.
  </p>

  <h3>Each side of a crack has its own strain</h3>
  <p>
    A plane laid over both sides of a crack shows the crack opening as strain,
    and it can be large: 5 per cent in a test where neither side was strained at
    all. So a point takes only those neighbors that are connected to it over the
    region you measure. Draw the crack as a cut, or two specimens as two shapes
    of the region, and each side is fitted for itself. The circle drawn over the
    picture marks the points that count. After a run with one camera or two, SurView
    looks for cracks you have not drawn: see <em>A cut can be a crack</em> in the chapter
    on holes.
  </p>

  <h3>Neighborhoods can be silently substituted</h3>
  <p>
    A fit needs a minimum number of neighboring points inside its
    subregion. If a subregion does not contain enough of them - near
    an edge of the measured area, or near a hole, or wherever the
    displacement field itself is sparse - some engines will quietly
    reach further out and borrow the nearest points available instead of
    refusing, and the result looks exactly as complete as a properly
    supported fit. The honest response is to say, live, how many points a
    given subregion setting will actually gather before a run is even
    started, so a setting that would trigger this silently is visible
    before it is used rather than discovered afterwards.
  </p>

  <h3>Only well-correlated points get to vote</h3>
  <p>
    A point that correlated poorly is not trustworthy evidence about its
    own displacement, and a strain fit that used it anyway would be
    building a gradient on top of noise. DIC engines typically exclude
    points below a correlation threshold (0.9 is a common default) from
    every fit they could otherwise contribute to. A consequence worth
    expecting rather than being alarmed by: a strain map is often visibly
    sparser than the displacement map sitting right next to it. That is
    the fit being conservative, not a fault.
  </p>

  <h3>The trap that is easiest to fall into: extrapolation dressed as measurement</h3>
  <p>
    Here is the one worth reading twice. A strain fit is centered on a
    point and built from that point's <em>neighbors</em>. Nothing stops
    the fit from succeeding at a center point whose own displacement was
    <em>rejected</em>: the center simply excludes itself from its own
    regression and still receives a strain value extrapolated entirely from
    points around it. That value describes a place the instrument never
    actually got a reading from, and on the screen it is completely
    indistinguishable from a value measured where the instrument really
    did succeed.
  </p>
  <p>
    This was found, not anticipated: a run reported <strong>"strain fitted
    at 1092 of the 1025 solved points"</strong> - more strain values
    than there were successful displacement measurements to fit them from,
    which is only possible if some of those strain values were sitting on
    points the instrument had already given up on. The fix is a rule that
    is nowhere in the correlation engine itself and has to be added on
    top: <strong>strain is reported only at a point whose own displacement
    was measured.</strong> A rejected center gets no strain value, however
    good its neighbors look, because a value there would be an
    extrapolation wearing the same color as a measurement.
  </p>

  <div class="callout warn">
    <p class="callout-label">What to check, every time</p>
    <p>
      Before reading a strain map as an answer, check: are unmeasured
      regions shown as gaps, or could they be reading as zero? Does the
      strain map extend anywhere the displacement map itself has holes? If
      a tool cannot answer either question, treat every value near a
      boundary or a hole with real suspicion.
    </p>
  </div>

  <h2>Two display choices that follow from this</h2>
  <p>
    Because strain and displacement are different kinds of quantity, they
    should not share a color convention. A strain field's scale is
    centered on zero, because zero strain is a real physical state (nothing
    stretched) and the sign either side of it is meaningful (tension
    against compression). A displacement field's scale is not centered,
    because a displacement of zero is only "wherever the reference frame
    happens to sit" - a specimen that simply translated across the
    frame would spend half its color range on values that cannot occur if
    the scale were forced to straddle zero.
  </p>

  <figure class="plate">
    <img src="../assets/strain-rotation.png" alt="A strain field over a speckled specimen that was rotated rather than deformed. The map is near-uniform on a diverging scale centered on zero, running from -0.000475 to 0.000107.">
    <figcaption>
      <b>A rotation is not a strain.</b> This specimen was turned, not
      stretched, and the correct answer is zero strain everywhere. The
      fitted field reads -0.000475 to 0.000107 across the whole specimen:
      zero, to within the method's own noise. A shape function that
      mistook rotation for strain would read around 0.017 here, the sine
      of the angle, and it would look entirely plausible on a color map.
    </figcaption>
  </figure>

  <h1 id="absence-not-zero">3. A rejected point is not a zero</h1>
  <p class="lede">
    One principle, showing up in every part of a DIC result: a place the
    instrument did not measure, and a place the instrument measured a
    value of zero, must never look the same. This chapter states the
    principle once so the rest of the manual does not have to keep
    re-arguing it.
  </p>

  <h2>Why zero is the dangerous default</h2>
  <p>
    Software defaults numeric fields to zero constantly, and it is usually
    harmless. In a measurement field it is not, because zero is never a
    neutral placeholder here - it is always <em>also</em> a
    legitimate, meaningful answer. Zero displacement means "this point did
    not move." Zero strain means "this material did not deform." A rejected
    point defaulting to zero is therefore not a blank; it is a false and
    entirely plausible-looking claim, and it looks exactly as confident as
    a real one.
  </p>
  <p>
    The fix is the same everywhere it applies: use a value that cannot be
    mistaken for a measurement - not-a-number, a missing entry, a
    hole in a color map - and carry a separate flag saying whether a
    value was actually established. "Nothing here" and "zero here" have to
    stay two different, unconfusable states, all the way from the engine
    to the screen to whatever file the result is exported into.
  </p>

  <h2>Where this shows up</h2>
  <ul>
    <li>
      <strong>A rejected point's displacement.</strong> The correlation
      failed, or the subset moved out of frame, or the match was too poor
      to trust. The point is marked as not converged, and reports no
      displacement value at all - not a displacement of zero.
    </li>
    <li>
      <strong>A declined strain fit</strong> (Chapter 2): the same rule,
      one derived quantity further out.
    </li>
    <li>
      <strong>An unestablished reliability figure</strong> (Part III):
      a noise floor or match-conditioning value that could not be
      computed is absent, never zero - zero would be the single
      most flattering, and therefore most misleading, reading either
      metric could give.
    </li>
    <li>
      <strong>A frame a sequence could not read</strong> (Part IV): missing
      from a curve as a visible break, never plotted as though the
      quantity had returned to zero.
    </li>
    <li>
      <strong>An exported field</strong> (Chapter 13): the same absence has
      to survive leaving the application. A viewer that assumes every cell
      holds a number, and a format that cannot represent "not established",
      quietly turn every one of the cases above back into a lie the moment
      the file is opened somewhere else.
    </li>
  </ul>

  <div class="callout">
    <p class="callout-label">A reading habit worth having</p>
    <p>
      When a field looks unusually smooth or unusually complete, ask what
      would have happened to a point the instrument could not measure. If
      the honest answer is "it would look identical to a real zero," the
      field is not to be trusted at face value, whichever tool produced it.
    </p>
  </div>

  <h1 id="coordinate-frame">4. One coordinate frame</h1>
  <p class="lede">
    Every number in a DIC result is a position or a displacement, and every
    position or displacement is meaningless without knowing which way the
    axes point. This is duller than the rest of Part I and just as capable
    of quietly ruining a result.
  </p>

  <h2>Image coordinates, not maths coordinates</h2>
  <p>
    A photograph is stored as rows of pixels, and the row order is a
    convention, not a law: some formats store the top row of the image
    first, others store the bottom row first. Screen and image coordinate
    systems follow the file: x increases to the right, and
    <strong>y increases downward</strong>, with the origin at the top-left
    pixel. That is the opposite of the y-axis convention used in ordinary
    graphing, where y increases upward - and a rendering system built
    for graphs (as most 3D and plotting toolkits are) will get this
    backwards unless it is deliberately told not to.
  </p>

  <h2>Why this has to be nailed down explicitly, once</h2>
  <p>
    Different image formats do not even agree with each other. Some readers
    honour a file's own stated orientation; others always deliver rows in
    one fixed order regardless of what the file says. Left alone, this
    produces a genuinely alarming failure mode: some image formats display
    correctly and others display <strong>vertically mirrored</strong>,
    silently, depending only on which file format happened to be used for
    that particular photograph - with nothing about the mirrored
    image looking obviously wrong at a glance, since a flipped photograph
    of a speckle pattern still looks like a perfectly plausible speckle
    pattern.
  </p>
  <p>
    The only reliable fix is to normalize every image, on the way in, to
    one stated row order, and to make every other coordinate in the system
    (a click on screen, a region's corners, a measured point, a rendered
    field) agree with that same order and with nothing else. Once that is
    true, a click on the picture, a point in the result, and a pixel in
    the exported file are all talking about the same place without any
    conversion between them anywhere in the pipeline - which is also
    what makes it safe to overlay a result directly on top of its own
    reference photograph and trust that they line up.
  </p>

  <h2>Why an exported file has to say so explicitly</h2>
  <p>
    A result rarely stays inside the tool that produced it. It gets opened
    in a general-purpose viewer that has its own, entirely reasonable,
    default assumption about which way is up - usually the graphing
    convention, not the image convention. If the file does not state its
    own coordinate frame, a viewer that assumes the wrong one draws the
    field <strong>mirrored</strong>, and there is no way to tell from
    looking, because a mirrored field of a real specimen still looks like
    a plausible field of some specimen. The one thing that catches it is
    laying the exported field directly back over the original photograph:
    a field that lines up is right, and a field that lines up perfectly
    except flipped is a coordinate-frame bug wearing the appearance of a
    correct result.
  </p>

  {nav}
</main>
"""

# ======================================== part-2-running-a-measurement ===
part2_body = """
<main class="chapter">
  <p class="kicker">Part II &middot; Running a measurement</p>
  <h1 id="region-and-holes">5. The region, and what a hole means</h1>
  <p class="lede">
    Most of the time a correlation does not need to measure the whole
    photograph - the specimen fills only part of the frame, and the
    background around it correlates against itself perfectly well while
    telling you nothing you want to know. Restricting where points are
    placed is not just an optimization; it changes what the result can
    honestly claim.
  </p>

  <h2>Without a region, everything in the picture is measured</h2>
  <p>
    With no region drawn, SurView places points over the whole image,
    and some of what is not the specimen will correlate and be counted as
    solved. On the shipped tension example a patch of glare off the
    background converges with a correlation close to 1 and a displacement
    of zero: a plausible reading, and nothing was measured there. No rule
    about the answers can reliably tell such a point from a real one,
    because its answer looks like a measurement. Leaving those places out
    can. So a field measured without a region says so beside the field, in
    the run report and on the Run button, and names
    <strong>Add to Region</strong> as the remedy.
  </p>

  <h2>A region is built from shapes, in order</h2>
  <p>
    A region is drawn as shapes - rectangles, ellipses and polygons -
    each either <strong>added</strong> to the region or
    <strong>cut</strong> from it, with the two buttons
    <strong>Add to Region</strong> and <strong>Cut from Region</strong>.
    A rectangle or an ellipse takes two clicks, one corner of its box and
    then the opposite one; a polygon is placed corner by corner. The
    shapes apply in the order they were drawn, as paint does: a cut
    removes what is under it from everything before it, and a shape added
    later puts back what it covers - so an island can stand inside a
    hole. The order is listed, numbered, in the project, where any shape
    can be selected and taken away again with Remove Shape. Additions are
    outlined in green and cuts in coral, so two overlapping outlines say
    which is which.
  </p>

  <h2>Drawn or detected, the region is honest about which</h2>
  <p>
    A region of interest can be drawn by hand, shape by shape, or
    proposed automatically by segmenting the image for wherever the
    speckle is strong enough to correlate well. The two are not the same
    kind of claim: a hand-drawn boundary is a person's judgment about
    where the specimen is, and a detected one is an algorithm's judgment
    about where the pattern is measurable, which are related but different
    questions. A result should carry which kind of boundary produced it,
    because a reader deciding how much to trust the edge of a field needs
    to know which question was actually asked there.
  </p>

  <h2>What a region actually restricts</h2>
  <p>
    A region decides where the <em>centers</em> of measurement points are
    allowed to sit. By itself it does not shrink the subset each point
    correlates over: a point near the edge of a region still looks at a
    full subset of pixels around it, some of which lie outside the
    region. So a boundary is softer than it looks, and points close to
    it are influenced by whatever sits just beyond it.
  </p>
  <p>
    That softness is not inevitable, though it is what most tools do.
    A correlation can instead be run on only the <em>valid</em> pixels of
    a subset that straddles a boundary, masking out the rest, at the cost
    of having fewer pixels to work with at exactly the places where the
    measurement is already hardest. Whether that trade is worth making
    depends on what lies outside the boundary: more specimen you simply
    chose not to measure is fairly harmless to include, and a hole showing
    the background behind the specimen is not. Ask of any tool which of
    the two it does, because a full subset near a boundary and a masked
    one produce different numbers there and neither is labeled.
  </p>

  <h2>A hole is not decoration</h2>
  <p>
    Many real specimens are not solid: a dogbone tension coupon drilled
    for a pin, a plate with a hole for a fastener, a bracket with slots cut
    into it. Where the material is genuinely absent, the camera sees
    whatever is behind the specimen instead - background, or a
    fixture, or empty space - and that background does
    <strong>not</strong> move the way the specimen does. A measurement
    point placed there correlates the background against itself
    perfectly well and reports, with complete confidence, that nothing
    moved.
  </p>
  <p>
    That is the worst possible place for a false reading to appear. A
    hole through a loaded part is exactly where stress concentrates, which
    is exactly where a strain map is most worth looking at closely -
    and a cold, confident, entirely wrong "no strain here" sitting right
    at that concentration is precisely the kind of error nobody thinks to
    double-check, because it looks like an answer rather than like a
    mistake.
  </p>
  <p>
    A region that can describe a hole - a shape with another cut out
    of it, excluded from measurement - fixes this by
    simply not placing points there at all. What is drawn is then a
    positive statement about the specimen's actual shape, not merely a
    rough outer boundary hoping nobody looks too closely at what is
    inside it.
  </p>

  <figure class="plate">
    <img src="../assets/region.png" alt="Region drawing mode: a bounded quadrilateral drawn over a speckled specimen, with an on-screen bar reading the number of corners placed, the pointer position in image pixels, and buttons to undo, close, or cancel.">
    <figcaption>
      <b>Drawing a region.</b> Corners are placed by clicking the image,
      and the mode states what it is doing, how many corners exist so far,
      and every way to finish or abandon it. A hole is drawn the same way,
      with Cut from Region, as a shape cut out of the region already in
      force.
    </figcaption>
  </figure>

  <h2>A subset can still reach into a hole it does not sit inside</h2>
  <p>
    The same softness that applies at the outer boundary applies at a
    hole's edge too, and for the same reason: a subset extends beyond the
    single point it is centered on. A point just outside a hole can still
    have a subset that reaches partway into it, picking up some pixels
    that are genuinely background and do not move with the specimen. That
    pulls its answer very slightly toward "did not move," in the same
    quiet, plausible-looking direction as a point placed fully inside the
    hole would be, just to a lesser degree.
  </p>
  <p>
    Measured on images with an exact answer and a 40 px hole through them,
    the points within 4 px of the hole's edge were wrong by about 0.7 px
    while correlating above 0.9, so nothing about them looked wrong. So by
    default SurView <strong>leaves the cut out</strong>: a subset beside a
    cut is correlated only on the ground clear of it. The same points then
    measure to within 0.01 px, the same as points far from any hole.
  </p>
  <p>
    Three details matter when reading the result:
  </p>
  <ul>
    <li>
      <strong>The ground is pulled back 2 px from every cut.</strong> The
      engine's gradient and interpolation reach about 2 px across an edge,
      so the pixels right at a cut still carry what is behind it. Pulled
      back, the error at the edge falls from 0.06 px to the far-field level.
    </li>
    <li>
      <strong>Only cuts are masked, not the region's outer edge.</strong> A
      subset reaching past the outer boundary keeps every pixel, as it
      always has. The Analysis panel says so beside the switch.
    </li>
    <li>
      <strong>A cut can be a crack.</strong> Draw it as a thin polygon, and each
      subset beside it uses the ground on its own side only. In a test with a
      crack 1 px open, points beside it were 0.25 to 0.5 px off when both sides
      were used, and 0.0005 px when one was.
    </li>
    <li>
      <strong>SurView looks for cracks itself</strong>, after each run on
      photographs. An orange line shows where the movement jumps, and the log says by how
      much. It can also be the edge between two things, such as a specimen and its
      grip. If it is a crack, choose <strong>Cut Along the Cracks Found</strong> in the
      Analysis menu and run again: nothing is cut until you do. The line is good to
      about 4 px. In tests, cracks 0.2 px open and more were found, and strain that
      only rises steeply was not taken for one. A crack is not found where there is no
      pattern along it, nor on a frame measured against an updated reference.
    </li>
    <li>
      <strong>A point measured on part of its subset says how much.</strong>
      Its readout shows the share, and both exported files carry it for every
      point as <code>measured_share</code>. Fewer pixels resolve less, and
      the noise floor at that point accounts for it. A point with less than
      25 per cent of its subset clear of the cuts is refused, saying so. The
      error grows steadily as the share falls, with no sharp limit, so the
      floor is a setting: <strong>Least of a subset clear of the
      cuts</strong>, beside the switch.
    </li>
  </ul>
  <p>
    Every solver the Analysis panel offers masks the same way. In a
    sequence that re-anchors, the cuts are drawn on the original reference
    but later frames are measured against a later one, where the hole has
    moved and deformed with the specimen. So the cuts are carried there by
    the movement measured around them, and pulled back the same 2 px. On a
    hole that moves and stretches, a frame measured this way is within
    0.004 px of the known answer beside the hole, against 0.13 to 0.19 px
    unmasked. If too few points around a cut are still measured to carry
    it, that frame is not masked and the run report names the cut. With the
    switch off, the run report counts the points whose subset reached a cut
    instead.
  </p>

  <h1 id="sequences">6. Sequences: order matters, reference matters</h1>
  <p class="lede">
    A DIC test is almost never one photograph compared against another. It
    is a loading series: a reference, and a run of targets taken as
    whatever is being studied happens over time. Two decisions that look
    like bookkeeping turn out to be about correctness.
  </p>

  <h2>Frame order is a correctness problem, not a presentation one</h2>
  <p>
    Sort a list of filenames the way a computer sorts text, and
    <code>frame_10</code> comes before <code>frame_2</code>, because
    <code>"1"</code> is a smaller character than <code>"2"</code> and the
    rest of the comparison never looks at the full number. A twelve-frame
    test sorted that way gets measured in the order 1, 10, 11, 12, 2, 3,
    and so on - and every individual frame still solves correctly,
    because the correlation itself has no idea what order it was asked to
    run in.
  </p>
  <p>
    The result is a field that is internally perfect and, taken as a
    series, complete nonsense: a specimen that appears to jump backward
    and forward instead of loading smoothly. Nothing about any one frame
    reveals the problem, because nothing is wrong with any one frame. The
    only fix is to sort frames the way a person reads them - as
    numbers, not as text - before anything is measured, so what is
    listed as the sequence is guaranteed to be what gets measured as the
    sequence.
  </p>
  <p>
    The same trap appears again on the way out. A results file numbered
    without leading zeros sorts the same wrong way in most viewers, so an
    exported frame 10 is grouped before frame 2 when a series is played
    back as an animation. Files need to be numbered so their names sort
    the same way their content is meant to play.
  </p>

  <h2>Every frame against the original reference, by default</h2>
  <p>
    The straightforward, and usual, meaning of a DIC sequence is that
    every target is compared against the <em>same</em> reference frame,
    not against the frame immediately before it. That keeps every
    reported displacement directly comparable across the whole test: frame
    5's displacement and frame 9's displacement both mean "how far has
    this point moved from where it started," and can be laid over one
    another or subtracted from one another meaningfully.
  </p>
  <p>
    The cost is that correlation quality degrades as the specimen deforms
    further from how it looked in that original photograph - the
    later the frame, the less it resembles the reference, and eventually
    subsets that correlated beautifully at the start start failing. The
    next chapter is about what to do when that happens.
  </p>

  <h2>Several photographs of each visit</h2>
  <p>
    A creep test that runs for months is visited, not filmed. The visit costs
    an hour and a photograph nothing, so take ten, <strong>the first time as
    well</strong>, and set <strong>Photographs of each visit</strong> in the
    Reference section of the Analysis panel to 10. SurView measures every
    photograph by itself, and reports each later visit's average less the first
    visit's.
  </p>
  <p>
    The first visit matters as much as the later ones. The reference
    photograph's noise is in every answer, the same each time: ten photographs
    of a later visit alone take away a quarter of the noise, ten of each visit
    two thirds. With four of each, noise of 0.024 px became 0.012.
  </p>
  <p>
    The report also says how far photographs of one moment differed. If that is
    much more than image noise explains, something else moves: the camera on its
    tripod, or warm air in front of it. The map <strong>Scatter between
    photographs</strong> shows where. At a single point it is rough when there are
    only a few photographs, so look for areas that stand out. What all photographs share, such as
    paint that came off or a camera that stood elsewhere, does not average out.
  </p>

  <h1 id="reference-updating">7. When the reference goes stale</h1>
  <p class="lede">
    A reference that no longer resembles the current state of the
    specimen makes correlation fail, not through any flaw in the method,
    but because the two images genuinely no longer look alike enough to
    match. Re-anchoring is the standard answer, and it trades one kind of
    correctness for another in a way worth understanding before switching
    it on.
  </p>

  <h2>What re-anchoring does</h2>
  <p>
    Once too little of the field still correlates well against the
    original reference, later frames are measured against the
    <em>current</em> frame instead of the original one. Each point's
    displacement since the original reference is banked - the new
    increment is added to whatever was already accumulated - so what
    is <strong>reported</strong> stays relative to the original reference
    throughout, even though what was actually <strong>measured</strong>
    on any individual frame after the switch was relative to a more
    recent one.
  </p>
  <p>
    This recovers correlation on a specimen that has deformed too far to
    compare directly against its starting photograph. It is not free: it
    abandons any point that could not be measured on the exact frame the
    re-anchor happens on, because there is no other way to know where
    that point went. That trade is explained wherever the setting is
    switched on, not buried in a default.
  </p>

  <h2>The rule that decides when to re-anchor has to count losses, not just successes</h2>
  <p>
    The obvious way to decide "has the reference gone stale" is to ask
    what share of points still correlate well. The obvious way to build
    that is to count the points that succeeded. That is backwards, and
    the reason is not obvious until you watch it fail: if only the points
    that are <em>still solving well</em> get a vote, then a field that has
    lost half its points to decorrelation but still correlates beautifully
    on the half that remains never triggers a re-anchor at all - the
    surviving half looks great and is the only half being asked.
  </p>
  <p>
    On a real synthetic tension sequence this was not a hypothetical: solved
    points fell from 97% of the field to 47% across five load steps, and a
    rule that counted only successes never re-anchored once. <strong>A
    point lost to decorrelation is the strongest evidence available that
    the reference has gone stale</strong>, and it has to count against the
    reference exactly because it dropped out, not despite it.
  </p>
  <p>
    There is one case where that rule has to bend the other way: a frame
    where <em>nothing</em> correlated must never trigger a re-anchor,
    because re-anchoring works by banking the increment just measured, and
    a frame with no increment to bank marks every point lost and ends the
    sequence's usefulness outright. A reference that is merely stale can
    recover on a later frame. A field that has lost every tracked point
    cannot.
  </p>

  <h2>The threshold is set by measurement, and moving it changes the outcome directly</h2>
  <p>
    A convenient-sounding default (borrowed from other tools' 75% share)
    turned out to be too permissive when tried against real data: at 75%,
    a tension sequence sat at 75.3% on its fourth load step - a hair
    above the line - held the reference one step too long, and
    arrived at the fifth step with less than half the field still solved.
    At 90%, the same sequence re-anchors one step earlier, and its final
    frame keeps far more of the field intact. The number is not a
    convention; it is a knob that visibly changes how much of a hard test
    survives to the end.
  </p>

  <h2>Two rules the bookkeeping has to get right, always</h2>
  <ul>
    <li>
      <strong>A frame is always reported on the original grid, relative
      to the original reference</strong> - whatever it was actually
      measured against. Otherwise the reported field drifts across the
      picture as the specimen itself does, and no two frames of the
      series, and no frame and the original photograph, can ever be laid
      over one another again.
    </li>
    <li>
      <strong>A point with no measurement on a re-anchor frame is lost,
      not frozen.</strong> Its position in the new reference is unknown
      the moment the anchor moves without it, so continuing to report its
      last known displacement forever would present a region that has
      genuinely stopped being tracked as though it had simply stopped
      moving - a measurement claim, sitting where there is none
      left to make.
    </li>
  </ul>

  <h1 id="recovery">8. Points that fail, and the pass that repairs them</h1>
  <p class="lede">
    Most points a correlation loses are not places where the surface is
    genuinely unmeasurable. They are places where the search started from
    a poor guess. A second pass that gives failed points a better starting
    guess, and re-solves them properly, recovers a substantial share of a
    field - if it is built so that it can never make anything worse.
  </p>

  <h2>Borrowing from the neighbors, then re-solving in full</h2>
  <p>
    A subset's correlation search has to start somewhere, and if that
    starting guess is far from the real answer, the search can fail to
    converge even though a perfectly good match exists nearby. A recovery
    pass fits a displacement field to the points around a failed one that
    <em>did</em> correlate well, uses that fit as a better starting guess
    at the failed point, and runs the full correlation search again from
    there.
  </p>
  <p>
    The result of the fit is never reported as a measurement on its own.
    It is only ever an initial guess, and the point is only accepted once
    it has been correlated properly from that guess - with its own,
    independently earned correlation score. Reporting the fitted value
    directly, without re-solving, would put an interpolation borrowed from
    a point's neighbors into the field wearing the same appearance as a
    real measurement, which is exactly the trap Chapter 2 describes for
    strain, one step further along the same idea.
  </p>

  <h2>The rule that makes this safe to leave switched on: it may never make anything worse</h2>
  <p>
    A recovery pass that only ever touches points that already failed can,
    at worst, do nothing. That is the entire argument for running it by
    default: an answer is accepted only if it converges <em>and</em>
    correlates better than whatever was there before - nothing, in
    the case of a point that had failed outright - so the pass can
    only add points to a field, never spoil ones that were already there.
  </p>
  <p>
    Recovery spreads in rounds: points recovered in one round become
    trustworthy neighbors for the next, so repair can work its way into
    the middle of a large failed patch that had no good neighbor at all
    on the very first attempt.
  </p>

  <h2>A recovered point is marked, everywhere it is reported</h2>
  <p>
    A recovered point is a genuine measurement - it converged, and
    it carries its own correlation score - and needs no apology on
    that account. But it reached its answer by a different route than the
    rest of the field, and that is exactly the kind of thing this manual
    has already argued should never be hidden: the mark travels with the
    point everywhere it is reported, so a reader can always ask where the
    repairs are concentrated. That question has a real answer worth
    asking - repairs clustered along one edge of a specimen usually
    mean something about the specimen; repairs scattered evenly usually
    mean something about the correlation settings.
  </p>

  <figure class="plate">
    <img src="../assets/repair-map.png" alt="A map showing which points a second pass repaired on a real dogbone specimen. Most of the field is one flat color for points measured on the first solve, with patches of a second color around the two holes, and along the edges.">
    <figcaption>
      <b>Where the repairs fell.</b> 982 of 6675 measured points on this
      real specimen were recovered by the second pass. The map answers what
      the count cannot: they cluster around the holes and along the edges,
      which is the specimen talking, rather than scattering evenly, which
      would point at the correlation settings instead. Two flat colors and
      no gradient between them, because the channel has exactly two states
      and a ramp would imply readings that cannot occur.
    </figcaption>
  </figure>

  <h2>What it actually buys, measured</h2>
  <p>
    On real specimens the effect is large. A hard frame of a real tension
    test with two holes through the gauge section went from
    <strong>5401 points measured to 8455</strong> once the pass was
    switched on. On a run that already measured most of its field, the
    same pass costs a modest amount of extra time and changes almost
    nothing - the effort scales to how much of the field was
    actually broken.
  </p>

  <table class="data">
    <thead><tr><th>pair</th><th class="num">before</th><th class="num">after</th></tr></thead>
    <tbody>
      <tr><td>synthetic large strain, first to last frame</td><td class="num">167</td><td class="num">8099</td></tr>
      <tr><td>synthetic rotation, first to a later frame</td><td class="num">2574</td><td class="num">10170</td></tr>
      <tr><td>real tension coupon without holes</td><td class="num">5401</td><td class="num">8455</td></tr>
      <tr><td>real tension coupon with holes</td><td class="num">6513</td><td class="num">9044</td></tr>
    </tbody>
  </table>

  {nav}
</main>
"""

# =================================== part-3-how-much-to-trust-it ===
part3_body = """
<main class="chapter">
  <p class="kicker">Part III &middot; How much to trust it</p>
  <h1 id="two-questions">9. Two questions, never one score</h1>
  <p class="lede">
    "How reliable is this measurement" sounds like one question. It is
    genuinely two, they have different answers, and collapsing them into a
    single quality score throws away exactly the information that would
    let you tell which kind of problem you are looking at.
  </p>

  <h2>Question one: how well could this ever have gone?</h2>
  <p>
    A speckle pattern has more or less texture, more or less contrast,
    in any given small patch. Some patches are naturally easier to lock
    onto than others, independent of anything that happens to them
    afterward - a patch with strong, varied local contrast can be
    located far more precisely than a smoother, weaker one, purely as a
    matter of how much information is in the pattern itself.
  </p>
  <p>
    A <strong>noise floor</strong> answers exactly this: given the
    pattern's own local contrast and the camera sensor's own noise level,
    what is the finest displacement this particular subset could ever
    resolve? It is computed from the reference image alone, comparing the
    subset's gradient strength against an estimate of the sensor's noise.
  </p>
  <div class="callout warn">
    <p class="callout-label">What it cannot see</p>
    <p>
      Because it never looks at the target image at all, a noise floor
      cannot see anything that goes wrong <em>during</em> the measurement:
      decorrelation, out-of-plane motion, focus drift, or a shape function
      too poor to represent the real deformation. It is a lower bound on
      how good a result could be, never a total error bar on how good the
      result actually was.
    </p>
  </div>
  <p>
    In practice it behaves like a map of speckle quality, expressed
    directly in the units that matter: pixels of displacement. On real
    measured data it typically sits in the range of a few thousandths of
    a pixel - small enough that reading the bare number in isolation
    is nearly meaningless. Chapter 10 covers how to read it usefully.
  </p>

  <h2>Question two: how confident is this particular answer?</h2>
  <p>
    <strong>Match conditioning</strong> asks a different question: around
    the specific solution this search actually converged to, how sharply
    does the matching cost rise as the candidate position moves away from
    it? A sharp, well-defined minimum means the search landed somewhere
    unambiguous. A shallow, flat-bottomed minimum means many nearby
    positions matched almost as well, so the reported position, while a
    genuine best answer, carries more uncertainty about exactly where the
    true match sits.
  </p>
  <p>
    Unlike the noise floor, this probes the actual match that was found,
    so it does respond to problems during the measurement. It is
    dimensionless and has no absolute scale of its own: it is only
    meaningful <em>within</em> one run, comparing one point against
    another in the same field, never across two different runs or two
    different specimens.
  </p>

  <h2 id="expected-error">Question three: how far off may it be?</h2>
  <p>
    The <strong>expected error</strong> is in pixels, one standard deviation, and it
    looks at both photographs. Each subset is cut in sixteen parts, or twenty-five for
    second-order subsets. The two pictures are laid over each other where the match was
    found, and each part shows how hard what is left there still pulls the answer
    away. Under camera noise the pulls cancel, and the expected error comes out near
    the noise floor: about the same for first-order subsets, twice that for second-order.
  </p>
  <p>
    Where the pattern itself changed, they do not cancel. Paint flakes off, a stain
    spreads, metal corrodes, a surface yellows under months of light. In simulated photographs with one
    speckle in twenty replaced, points were 0.085 pixels off on average. Their noise floor
    still said 0.005, and the expected error said 0.12. When it is four times the noise floor
    or more, the run report says so.
  </p>
  <p>
    <strong>Leave out where the pattern changed</strong>, in the Correlation section of the
    Analysis panel, does something about it. It is on unless you switch it off. Once the points are measured, SurView looks
    for places that no longer show what they did, and measures the subsets that reach them again
    without those places. In the same photographs the points then came within 0.008 pixels.
    In a simulated creep test of half a year, where a tenth of the speckles was lost in the
    end, the strain of single points was off by 0.0004 where it had been 0.004.
    The report says how much had changed, and both exported files give each point's share as
    <code>changed_share</code>. Where nothing changed, the answers are the same to the last digit.
    A point with less than the least share of its subset left keeps its first answer, and its
    expected error tells you how far to trust it. It works with one camera or two
    fixed ones. With one camera carried around it is off, since a pattern seen from the side always
    looks changed.
  </p>
  <p>
    With two cameras, a point whose subset changed so much that it could not be matched at all is
    tried again too, beginning from the nearest point that was. In a simulated creep test with two
    cameras and a tenth of the speckles lost, 99.8 per cent of the points were measured on the last
    day; without this it was 64.
  </p>
  <p>
    <strong>Follow light that changed within a subset</strong> is for changes without an edge: a stain that
    spreads, wood or plastic that bleaches or darkens, a shadow. Brightness is otherwise evened out over
    whole subsets only. SurView tells from the photographs how the light changed from place to place, gives the
    reference the same, and measures again. In a simulated creep test with stains that took
    half the light, the strain of single points was 81 microstrain off on the last day where it had been 452.
    It is on unless you switch it off, for one camera and for two fixed ones. The report says when it was used. The correlation
    shown is then with the reference in that light, so it is higher than it would have been. Neither photograph's file is changed.
  </p>
  <p>
    The expected error has limits too. It does not see out-of-plane motion or a lens that bends the
    picture, because those move the pattern without changing it. And where a single speckle is nearly
    as large as the subset, it comes out too small, by up to a half in our trials.
  </p>
  <p>
    With two cameras it is given in millimeters, along the specimen and out of it. A worn
    pattern looks the same to both cameras, so it shifts a point along the surface and hardly
    at all toward them, and the expected error says that too. Nothing of the calibration's
    own error is in it.
  </p>
  <p>
    <strong>The expected error of strain</strong> carries this on into the strain. Two points whose
    subsets overlap were measured on partly the same speckles, so their errors go together, and a denser
    grid does not make the strain surer. A wider strain radius does. In our simulated photographs
    the stated figure was 1.2 to 1.5 times the true error, with and without replaced
    speckles.
  </p>
  <p>
    <strong>A peak the fit flattened</strong> is not in that error. Where strain changes within
    the strain radius, as beside a hole, the fit averages over the peak and reports less than there was.
    SurView looks for this, in photographs and in scans, by fitting a curved surface to the same points. The
    report says at how many points the two differ by more than noise, by about how much, and how
    small a loss it could not have seen. The map <strong>Strain lost in the fit</strong> shows where, and the
    Point panel says it for the point you
    pick. In our simulated photographs it named nearly every point of a narrow band of strain, and
    stated 0.6 to 0.7 of what was lost; in simulated scans 0.4 to 0.5, and less the narrower the layer.
    Take it as a lower limit. An average of several photographs of a visit is not looked at. The remedy is a smaller
    strain radius, at the price of more noise.
  </p>

  <h2>And before any of them: did the camera record anything there?</h2>
  <p>
    Where the sensor ran out of range - glare off a shiny or wet surface,
    a shadow crushed to black - every pixel holds the same value and the
    speckle in it is gone. A subset made mostly of such pixels has
    nothing to correlate, and it can still converge: flat matches flat,
    with a high correlation and a displacement that means nothing in
    particular. The <strong>clipped share of subset</strong> states, for
    every point, how much of its reference subset sits at the darkest or
    brightest value the image actually holds. A few per cent is ordinary;
    more than half is a warning, said in the point readout and counted in
    the run report. Drawing a region keeps glare off the background out of
    the measurement; glare on the specimen itself it cannot, and this is
    what shows where it is.
  </p>

  <h2>Every caution at once, over the map you are reading</h2>
  <p>
    Each of these cautions is stated where it belongs - in the point
    readout, in the run report, on a map of its own - and none of them is
    visible on the displacement or strain map a reader is actually
    deciding from. The <strong>Cautions</strong> switch beside Arrows marks
    every measured point that carries one, on whichever map is showing:
    &times; more than half the subset clipped, &#9675; moved less than its
    own noise floor, &#9651; correlation below 0.9, &#9633; a match too
    flat to probe. Beside the marks it counts them, over the whole field
    or, once zoomed in, over what is in view, and says which.
  </p>
  <p>
    It is deliberately a <em>count</em>, not a confidence. Nothing here
    converts to a probability that a point is right, and a percentage
    labeled confidence would claim a calibration the instrument does not
    have. "154 of 160 measured points carry no caution; 6 do, 5 of them
    mostly clipped" says exactly what is known and where to look.
    Cautioned points are not removed: they stay in the field, marked.
  </p>

  <h2>All three read the opposite way from everything else</h2>
  <p>
    Every other quantity in a DIC result - displacement, strain
    - is read the ordinary way: a value simply is what it is,
    neither good nor bad on its own. The reliability figures are
    different: for all of them, <strong>a larger number is worse</strong>,
    the way a margin of error is worse the larger it gets. Reading them
    with the wrong habit - treating a large value as an interesting
    hotspot rather than a warning - is an easy mistake to carry over
    from every other channel, and it needs to be stated plainly wherever
    these numbers appear, not left to be inferred.
  </p>

  <h2>Zero is the most dangerous value they can show</h2>
  <p>
    Neither of the first two can honestly reach zero. A zero noise floor would claim
    a perfectly resolvable measurement; a zero match conditioning would
    claim a perfectly sharp, unambiguous cost minimum. Neither is
    physically reachable. So a value that is not strictly positive was
    never actually established - it is the same "absence, not zero"
    principle from Chapter 3, and it applies with particular force here,
    because zero looks like the <em>best</em> possible reading a reader
    could hope for, rather than an obviously suspicious one.
  </p>

  <h2>A bare number needs something to be measured against</h2>
  <p>
    A noise floor of a few thousandths of a pixel means nothing on its
    own - whether that is excellent or barely adequate depends
    entirely on how large the displacements being measured actually are.
    Putting it against the largest displacement the run actually measured
    turns it into a sentence that means something on its own: something
    like "at worst, one part in several hundred of the largest movement
    measured." That comparison uses only numbers the run already produced;
    it invents no external idea of what counts as a "good" noise floor,
    which would only be a threshold pulled from nowhere in particular.
  </p>

  <figure class="plate tight">
    <img src="../assets/point-readout.png" alt="A point readout panel listing the reference pixel, displacement, magnitude, correlation, noise floor, expected error, match conditioning and fitted strain for one measured point beside a hole, each with a sentence beneath it saying what it cannot tell you.">
    <figcaption>
      <b>One point, and what each of its numbers is not.</b> Every channel
      carries a sentence stating its own limits, next to the number rather
      than in documentation nobody has open. The noise floor says it is a
      lower bound and never examines the target image; the conditioning
      says it is comparable within this run and meaningless across runs.
    </figcaption>
  </figure>

  <h1 id="reading-critically">10. Reading a field critically</h1>
  <p class="lede">
    A color map is persuasive by nature - smooth gradients look
    authoritative whether or not they deserve to. This chapter is a
    checklist for looking at any DIC field, from any tool, without being
    talked into more confidence than the data actually earns.
  </p>

  <h2>Read the scale before reading the colors</h2>
  <p>
    What is the range, and what are the units? A field that runs from
    3.000000 to 3.000002 pixels is, for all practical purposes, uniform
    - and drawn with the same colors as a field that genuinely
    spans a wide range, it can look just as dramatic. The colors alone
    cannot distinguish real variation from noise sitting at the sixth
    decimal place; only the number on the scale can.
  </p>

  <h2>Is zero centered, or is it not?</h2>
  <p>
    A strain scale should be centered on zero, because zero strain is a
    real physical state and the sign either side of it means something
    (tension against compression). A displacement scale should not be,
    because a specimen that merely translated across the frame has no
    reason for its displacement to straddle zero at all. If a scale's
    centering does not match which kind of quantity is on screen, treat
    every color on it with suspicion until that is understood.
  </p>

  <h2>Which direction is "worse"?</h2>
  <p>
    For an ordinary measurement, a large value is just a large value. For
    a reliability channel (Chapter 9), a large value is a warning. The
    same warm-to-cool color ramp can be used for both, and nothing about
    the colors themselves tells you which reading applies - only
    the label does. Check what is actually being shown before deciding
    whether the red patch is the interesting result or the part to
    distrust.
  </p>

  <h2>Are the holes really holes?</h2>
  <p>
    Ask what an unmeasured point would look like on this particular map.
    If the honest answer is "identical to a genuine zero," as Chapter 3
    warns, then a smooth-looking field may be smooth because the tool
    filled in the gaps with the most reassuring possible value rather
    than because the specimen actually behaved smoothly. A field that is
    willing to show visible holes is, perhaps counterintuitively, more
    trustworthy in the parts that remain than one that never does.
  </p>

  <h2>Does the field extend further than the measurement that feeds it?</h2>
  <p>
    A strain map should never reach further than the displacement map it
    was fitted from (Chapter 2), and a repaired point (Chapter 8) should
    be visibly marked as one if that information is available at all. A
    field that looks suspiciously complete, with no trace of where the
    underlying measurement actually struggled, is a field worth asking
    harder questions about.
  </p>

  <h2>A map for an article</h2>
  <p>
    <em>File &gt; Picture for an Article</em> draws the map on screen again, as wide as it will be printed, with
    letters of a stated size, and shows it before it is saved. A PNG carries its dots per inch; in a PDF
    the letters stay letters. Frame, map, colors and scale are those of the main window, so a series
    of pictures on one scale is made by choosing <strong>Over All Frames</strong> there and going from
    frame to frame.
  </p>
  <p>
    The map hides the photograph under it unless you say otherwise: where the photograph shows through, the
    colors are no longer those of the bar. Nothing is filled in where no point was measured.
  </p>

  <h2>Strain as a relief</h2>
  <p>
    On a map of colors a steep rise and a gentle one can look alike.
    <strong>Analysis &gt; Show Strain as a Relief</strong> draws the strain map on
    screen as a graph over the picture: the more strain, the taller. Drag to
    turn it. It follows the frame and the map chosen in the main window.
  </p>
  <figure class="plate">
    <img src="../assets/strain-relief.png" alt="A window with a lattice of thin lines on dark blue. It has two holes, and is higher and redder beside them. Words in the picture say: a graph of strain, not a shape, 0.01 of strain stands 100 px tall.">
    <figcaption>
      <b>A strip with two holes, pulled lengthwise.</b> The strain rises
      beside each hole. The strip itself is flat.
    </figcaption>
  </figure>
  <p>
    <strong>It is not the shape of the specimen</strong>, and one camera cannot see
    whether a specimen bulged. How tall it is drawn is a choice, stated in the
    picture and yours to change; two pictures can be compared only if it is the
    same. A peak hides what is behind it, so press
    <strong>From Above</strong> to see all of it. Points without strain are holes.
    The shape two cameras measured (chapter 19) is drawn in another way
    on purpose, as a solid with the photograph on it.
  </p>

  <div class="callout">
    <p class="callout-label">The five-question pass</p>
    <p>
      Scale and units. Centered on zero, or not. Which direction is worse.
      Are the gaps real. Does this field outrun what it was built from.
      Running through these five before reading any conclusion off a DIC
      field takes seconds, and it is where most confident misreadings
      actually get caught.
    </p>
  </div>

  <h1 id="known-answer">11. Checking against a known answer</h1>
  <p class="lede">
    Every other chapter of this part is about reading a measurement whose
    true answer nobody knows. On the synthetic examples that ship with
    SurView, the true answer IS known - exactly, not approximately - and
    the application will put it on screen beside what it measured, with
    the difference between the two as a third map.
  </p>

  <h2>Why the answer is exact, and why that matters</h2>
  <p>
    The synthetic sets are not photographs that were warped. Each frame is
    rendered from a list of Gaussian blobs under a uniform deformation
    gradient, and a uniform deformation maps a Gaussian to another Gaussian
    exactly - so every frame is drawn afresh from the pattern at its own
    deformation, and no pixel is ever resampled. The displacement stated
    beside the images is therefore the truth, not a very good estimate of
    it. Sensor noise is added afterwards, and pixels are integrated by
    supersampling, which is what a real sensor does.
  </p>
  <p>
    That is what makes the third panel an <strong>error</strong> map rather
    than a disagreement between two estimates. Against a real specimen the
    same three panels could not be drawn at all: nothing states what the
    specimen did.
  </p>

  <h2>What the three panels show</h2>
  <ul>
    <li>
      <strong>Measured</strong> - the field SurView produced, exactly as
      the main viewport draws it, blank wherever the run measured nothing.
    </li>
    <li>
      <strong>Stated by the example</strong> - the same quantity from the
      stated deformation, at every point the run <em>attempted</em>,
      including the ones it could not measure. The two panels therefore
      differ in shape wherever the measurement has holes, which is the
      point: it shows what was missed as well as what was got wrong.
    </li>
    <li>
      <strong>Measured minus stated</strong> - the difference, only where
      something was measured. A point the solver rejected has no error of
      zero: an error of zero is the answer being right, and painting it
      over the points the instrument could not read would claim it did
      best exactly where it did nothing.
    </li>
  </ul>
  <p>
    The first two panels share one color scale, and the third is centered
    on zero. The shared scale is what makes the comparison mean anything:
    ranged separately, a field wrong by half would be painted in exactly
    the colors of the answer it missed.
  </p>

  <h2>Strain is compared in the measure you chose</h2>
  <p>
    The two strain measures genuinely disagree about the same deformation.
    A rigid rotation of three degrees is exactly zero strain in the
    Green-Lagrange form, and about -0.0014 in the linear one - the linear
    form's own well-known error on large rotations (Chapter 2), not a
    fault in the measurement. So the stated answer is evaluated in
    whichever measure the run used. Comparing a Cauchy run against a
    Green-Lagrange truth would show that difference of convention as an
    error of the instrument.
  </p>
  <p>
    This is also the most direct way to see the trade for yourself: run the
    rotation example both ways and watch which measure the difference panel
    prefers.
  </p>

  <div class="callout">
    <p class="callout-label">What the difference panel is not</p>
    <p>
      It is the error against one particular known deformation on one
      particular synthetic pattern, at the settings currently in the
      Analysis panel. It says what this configuration does on this data.
      It is not a general accuracy figure for SurView, and it is not an
      error bar you can carry over to a real specimen - a real speckle,
      a real camera and a real load path all fail in ways a rendered
      pattern cannot.
    </p>
  </div>


  {nav}
</main>
"""

# =========================================== part-4-beyond-one-field ===
part4_body = """
<main class="chapter">
  <p class="kicker">Part IV &middot; Beyond one field</p>
  <h1 id="sequence-as-curve">12. Reading a sequence as a curve</h1>
  <p class="lede">
    One field is a snapshot. What a loading test is actually for is a
    curve - strain against load step, elongation against time
    - and getting from a stack of fields to a trustworthy curve has
    its own ways of going wrong.
  </p>

  <h2>The virtual extensometer</h2>
  <p>
    A physical extensometer is a clip gauge: two arms attached to a
    specimen a fixed distance apart, reporting how that distance changes
    as the specimen deforms. A <strong>virtual extensometer</strong> is
    the same idea done in software: place two points anywhere on the
    measured field, and read the change in the distance between them
    across every frame of the sequence.
  </p>

  <h2>It measures the gap between the anchors, never the movement of either one</h2>
  <p>
    This is the rule that matters most, and it is easy to get backwards
    without noticing, because a common way to test the idea does not
    expose the mistake. A gauge has to compute the change in
    <strong>distance between</strong> its two anchor points, not the
    displacement of either anchor on its own. A specimen carried bodily
    across the frame - a pure rigid translation, no stretching at
    all - has genuinely strained by nothing whatsoever. An
    implementation that (by mistake) read one anchor's own displacement
    instead of the gap between the two would turn that rigid motion into
    a large, smooth-looking, entirely fictitious strain reading.
  </p>
  <p>
    The trap in verifying this: testing only with a pure stretch centered
    on the origin will not catch the bug, because under that specific kind
    of deformation the two calculations happen to agree by coincidence. It
    takes a genuinely rigid translation, tested on its own, to tell the
    two apart.
  </p>

  <h2>An anchor needs real measurement on all sides to mean anything</h2>
  <p>
    An anchor placed between grid points does not sit exactly on a
    measured point; its reading is interpolated from the four points
    around it. If any one of those four is a gap (Chapter 3), every
    obvious way to paper over it is dishonest in its own way: using the
    three that remain quietly changes what is being averaged; reaching
    further out for a substitute borrows a reading from somewhere the
    anchor is not; filling the gap with zero drags the whole reading
    toward "did not move," which is the most plausible-looking wrong
    answer available. The honest response is to refuse the reading
    outright and let the anchor be moved somewhere the field can actually
    support it.
  </p>

  <h2>A gap in the curve is drawn as a gap</h2>
  <p>
    Some frames will not be readable - an anchor sat over a hole
    (Chapter 5), or that frame's field simply did not measure enough of
    the specimen. Dropping that frame from the curve and drawing a
    straight line from the frame before it to the frame after would fill
    territory nobody actually measured with a segment that is, on the
    screen, indistinguishable from real data. The honest curve breaks
    visibly where a frame could not be read, and says so in words, rather
    than smoothing over the hole.
  </p>

  <h2>Verified, not merely argued</h2>
  <p>
    A synthetic tension sequence ships with an exactly known answer for
    every frame, and a virtual extensometer placed on it reads 0.005,
    0.010, 0.020 and 0.036 against stated strains of 0.005, 0.010, 0.020
    and 0.035 across four frames - close enough, over displacements
    reaching tens of pixels, to trust the method rather than merely the
    argument for it.
  </p>

  <figure class="plate">
    <img src="../assets/loading-curve.png" alt="A five-frame tension sequence: the displacement field over a speckled specimen with a virtual extensometer drawn across it, and beneath it a plot of engineering strain rising smoothly against frame number from near zero to about 0.055.">
    <figcaption>
      <b>A loading curve from two clicks.</b> The extensometer is the pale
      line drawn across the specimen; the curve beneath reads the change in
      the distance between its two ends across every frame. The caption
      above the chart states how many frames were readable, so a break in
      the line can never be mistaken for smoothing.
    </figcaption>
  </figure>

  <h2>Against time, or against force</h2>
  <p>
    Once the frames have a time or a force (<strong>Frame times</strong> and
    <strong>Frame forces</strong> on the Analysis panel), the curve can be
    drawn against either: choose it after <strong>against</strong> on the Plot
    panel. Against force, the force stands upright and the quantity runs along
    the bottom, as a testing machine draws a loading curve.
  </p>
  <p>
    The curve follows the frames in their order, so a specimen that is
    unloaded comes back along its own path. A frame without a force breaks the
    curve, as one that could not be read does. The panel also gives the force
    on the reference image, because every movement is counted from there: a
    curve from a preloaded specimen does not begin at zero force. <strong>Save
    plot data</strong> writes the time and the force beside each value.
  </p>

  <p>
    A time axis is in seconds, minutes, hours or days, whichever suits the
    length of the test. <strong>Time, logarithmic</strong> is how creep under a
    constant load is usually read; a frame at time zero has no place on it.
    Time is counted as the frame times say, which for the date in the files is
    from the reference image, unless you give the moment the load was applied.
  </p>

  <h2>A profile along a line</h2>
  <p>
    The extensometer reads one place across every frame. The
    <strong>line probe</strong> reads the other way: one frame, along a
    line. Two clicks draw it, and the Plot panel shows whichever map is on
    screen along it, for the frame on screen - switch the map or the frame
    and the profile follows. The line carries a tick at every sample, one
    per grid step or closer, because that is how densely the field was
    measured: each sample is interpolated from the four grid points around
    it, and where any of those four was not measured the profile has a gap,
    not a value. A map with two states, such as the second-pass map, has
    nothing between its states to read, and the panel says so.
  </p>

  <h1 id="leaving-the-application">13. The field leaving the application</h1>
  <p class="lede">
    A result rarely stays where it was produced. It gets opened in
    another tool entirely - a general-purpose scientific viewer, a
    spreadsheet, a finite-element package - and every principle this
    manual has argued for has to survive that trip, or it was never really
    upheld at all.
  </p>

  <h2>Geometry says where the instrument looked; the data says what it found</h2>
  <p>
    An exported field's underlying mesh should cover every place a
    measurement was <em>attempted</em>, not merely every place it
    <em>succeeded</em>. If the geometry itself shrank to fit only the
    successful points, a difficult specimen would quietly export as a
    smaller, easier-looking one than it really is - the very
    difficulty that makes it worth studying would disappear from the
    file before anyone else ever saw it. The data arrays sitting on that
    geometry are where "attempted but not measured" actually gets stated,
    following the same absence-not-zero rule as everything else.
  </p>

  <h2>The same "not zero" rule, one file format further out</h2>
  <p>
    In almost any viewer, a field of zeros renders as a perfectly
    reasonable, uniform blue region - entirely indistinguishable
    from a genuine measurement of no movement. An export has to carry
    unmeasured values as not-a-number, exactly as the application's own
    screen does, and state outright, in an array of its own, which points
    were actually measured - rather than leaving a reader to infer
    it from wherever the holes happen to be. A derived quantity that was
    never asked for at all (strain, on a run where it was switched off)
    should be <em>absent</em> from the file entirely, not present and
    filled with not-a-number everywhere: an array that is entirely
    not-a-number reads as "we tried and failed everywhere," which is a
    much more alarming and much less accurate claim than "this was never
    attempted."
  </p>

  <h2>A file has to state its own coordinate frame</h2>
  <p>
    Chapter 4 explained why one consistent coordinate frame matters
    inside the application. The moment a field leaves it, that guarantee
    is gone: whatever opens the file next has its own default assumption
    about which way is up, and there is no reason to expect it matches.
    The file has to say, explicitly, which convention its coordinates
    use, so a reader - human or software - does not have to
    guess and does not draw the field mirrored without any way to notice.
  </p>

  <h2>Said twice: once for a person, once for a program</h2>
  <p>
    The <code>.vtu</code> file states how it was made in sentences, and
    beside them it states the facts another program needs as plain values
    under fixed names: the subset radius, the grid step, the frame number,
    and exactly how strain was fitted. A program that sets a simulation
    beside the measurement has to average its prediction over the same
    ground, and it cannot read a sentence to find out what that ground was.
  </p>
  <p>
    One of them is a number for every point. Where the strain subregion
    held too few points, the fit used the nearest ones instead, however far
    away they were, and that strain is averaged over more of the specimen
    than the stated radius. <code>strain_fit_reach_px</code> gives the
    distance to the farthest point each fit used, in both the
    <code>.vtu</code> and the <code>.csv</code>: a value beyond the
    subregion radius marks such a point.
  </p>

  <h2>A sequence leaves as one file per frame, and one that opens them all</h2>
  <p>
    Exporting a sequence writes a numbered <code>.vtu</code> for every
    frame and a <code>.pvd</code> beside them. Open the <code>.pvd</code>
    in ParaView and the test plays as an animation. Keep the files
    together: the <code>.pvd</code> holds only their names.
  </p>
  <p>
    SurView does not know when a frame was taken, so the time axis is the
    frame number until you say. Under <strong>Frame times</strong> on the
    Analysis panel, choose where the time comes from: the date taken that
    the camera wrote into each image, a number in the file names, a frame
    rate, or a time between frames. For the file names, write the name
    with <code>{s}</code> where the seconds are and <code>*</code> for
    anything that varies: <code>*_{s}s</code> reads 12.5 seconds from
    <code>creep_012.5s.tif</code>. The line underneath shows what the
    choice gives. It changes nothing that is measured, so it can be set
    after the run.
  </p>
  <p>
    A frame the source says nothing about gets no time, and the series is
    then numbered by frame instead, with the reason in the log. The same
    happens when two frames share a time. Watch for it
    with the date taken: where a file records it only to the whole second,
    frames taken faster than that cannot be told apart by it.
  </p>

  <p>
    A creep test starts when the weight goes on, not when the first picture
    was taken. With the date taken as the source, tick <strong>Count from
    when the load was applied</strong> and give that moment as the camera's
    own clock would have shown it. Images from before it then have times
    below zero, which a logarithmic axis leaves out.
  </p>

  <h2>A scale, and places you can find on the part</h2>
  <p>
    Everything SurView measures is in pixels, and stays that way in the
    file. To say what a pixel is worth, open <strong>Scale and
    landmarks</strong> on the Analysis panel, press <strong>Mark Known
    Length</strong>, click the two ends of something whose real length you
    know, and type that length in millimeters. The file then carries the
    scale beside the field, with where it was marked. A longer length gives
    a finer scale: the ends are marked to the whole pixel, so 100 pixels is
    good to about one per cent.
  </p>
  <p>
    With one camera, a scale holds only in the plane it was marked in. A
    ruler held in front of the specimen gives the scale of the ruler. Mark
    something on the specimen's own surface.
  </p>
  <p>
    <strong>Mark Landmark</strong> names a place that can be found both in
    the photograph and on the part: a hole's center, a corner, a scribed
    mark. A program that lays the field over a model of the part matches
    them by name, and needs at least two, far apart. The list underneath
    lets you change the name and type the position, to a fraction of a
    pixel. None of this changes the measurement, so it can be done after
    the run. Opening a different reference image takes the scale and the
    landmarks off, because they describe the picture they were marked on.
  </p>

  <h2>The force on each frame</h2>
  <p>
    To set a field beside a simulation, both have to be at the same load.
    Under <strong>Frame forces</strong> on the Analysis panel, choose where
    the force of each frame comes from.
  </p>
  <p>
    <strong>Test record, by time</strong> reads a MatterSense test record and
    looks up each frame's time in it. The testing machine and the camera
    each count from their own start, so you say what the record's clock
    read at frame time 0. Get this wrong and every force is shifted, so
    check the list underneath against a frame whose load you know.
    <strong>Test record, by image</strong> needs no clocks: it is for a
    record that lists the images themselves. <strong>Typed for each
    frame</strong> takes the forces from you, one by one or pasted as a
    column from a spreadsheet, in newtons.
  </p>
  <p>
    <strong>One hung weight</strong> is for a test loaded with a constant
    mass: give the mass once, in kilograms, with the hook and grip counted
    in, and through a lever the mass times the lever's ratio. It is turned
    into newtons at standard gravity, which is within about 0.3 per cent of
    the true value anywhere on Earth's surface at ordinary heights. If the
    frame times count from when the load was applied, images from before
    that carry none; otherwise say whether the weight was already hanging
    in the reference image.
  </p>
  <p>
    The list starts with the reference image. All movement is counted from
    it, so if the specimen was already loaded when it was taken, a
    simulation has to start from that load too. Give its force along with
    the others; where it is not known, the file says so rather than
    calling it zero. A pasted column starts at frame 1 unless you select
    another row first.
  </p>
  <p>
    A frame taken before the record starts or after it ends gets no force,
    rather than the nearest one. Like the times and the scale, forces change
    nothing that is measured and can be given after the run.
  </p>

  <h2>Provenance travels with the file, captured at the moment that matters</h2>
  <p>
    A trustworthy result carries an account of how it was made: both
    source images identified precisely enough that a substitution would
    be caught, the settings the correlation actually ran with, the region
    that was used, and the exact version of the software and its engine
    that produced it. That account has to be captured <strong>when the
    run starts</strong>, not read back from an on-screen panel afterward
    - a panel that keeps accepting input after a run finishes will,
    if read late, describe a configuration that never actually produced
    anything, attached with complete confidence to a result that was
    really made under different settings entirely.
  </p>

  <figure class="plate">
    <img src="../assets/paraview.png" alt="ParaView with an exported .vtu file open: the pipeline browser lists the file, the properties panel lists displacement, strain, correlation, solved and both reliability arrays, and the strain field is drawn on the specimen with unmeasured points left as visible holes.">
    <figcaption>
      <b>The same field, opened somewhere else.</b> No conversion step: the
      format is VTK's own, so ParaView and FreeCAD's FEM workbench read it
      directly. Every channel the run measured is in the array list, and
      the gaps are still gaps - unmeasured points arrive as not-a-number
      rather than as a flat blue region no reader could tell from a real
      measurement of no movement.
    </figcaption>
  </figure>

  <div class="callout warn">
    <p class="callout-label">A trap worth knowing about, generally</p>
    <p>
      A file-writing call that reports success is not automatically proof
      a file was written. It is worth checking, once, that the specific
      writer a pipeline depends on actually fails loudly - some
      report success even when the destination directory does not exist
      and nothing was written at all. A confirmed write, not merely an
      unrejected one, is the only thing that should tell a user their
      result is saved.
    </p>
  </div>

  <h1 id="separate-sessions">14. A reference and a target from separate sessions</h1>
  <p class="lede">
    Not every target is photographed by a camera that stayed where it
    was. A specimen is taken off the machine and photographed again a
    week later; the camera is moved, refocused or replaced; a strip is
    recovered from a structure and photographed on a bench. The target
    then sees the scene larger or smaller, turned and shifted, and often
    in an image of a different size. SurView measures such a pair, and
    says plainly what the move between the sessions costs.
  </p>

  <h2>The camera move is taken out of the coordinates, never out of the pixels</h2>
  <p>
    Turn on <strong>Reference and target from separate sessions</strong>,
    first in the Reference section of the Analysis panel. Each target is
    then aligned to the reference before it is measured: features are
    matched between the two images, the camera move is fitted to them as
    a <strong>similarity</strong> (a scale, a turn and a shift), and the
    fit is refined by correlating subsets, to a few thousandths of a pixel.
  </p>
  <p>
    The move is then applied to <em>coordinates</em>. Every point starts
    from it, is measured on the target exactly as the target was recorded,
    and has its answer carried back into the reference's pixels. No image
    is warped to match the other at any step. Warping one would put an
    interpolation into the record before anything had been measured, and
    the record is what everything else stands on. The run report and both
    exported files say which frame the answers are in: positions and
    displacements are in the reference image's pixels, with the camera
    move taken out.
  </p>
  <p>
    Each target is measured against the reference on its own. A point
    followed from one target to the next would sit in that target's
    camera, which no alignment describes, so with the switch on the
    reference is never re-anchored (Chapter 7), and the panel grays that
    control and says why beside it.
  </p>

  <h2>Seeing the two in one place</h2>
  <p>
    <strong>Flip Between Photographs</strong>, in the Analysis menu once a
    frame is measured, shows the reference and the target in the same place,
    one at a time. The space bar flips between them, and <em>Keep
    flipping</em> does it for you. What stood still stays put, and a crack
    that grew or a corner that sagged jumps out.
  </p>
  <p>
    Across sessions the target is lined up first by the camera move the run
    found, so photographs months apart can be compared by eye. That picture is
    made for looking: it is drawn afresh for the window, never saved, and
    nothing is measured on it.
  </p>

  <h2>What the move is fitted on decides what can be measured</h2>
  <p>
    A similarity is a scale, a turn and a shift. A specimen's own rigid
    motion is a turn and a shift, and its <strong>uniform
    dilatation</strong>, the part of the strain that is the same in every
    direction, looks to a camera exactly like a zoom. Fitted on the
    specimen itself, the alignment cannot tell the two apart, and takes
    all of it for the camera. The strain lost is a real strain, and every
    point still correlates well, so nothing in the field gives the loss
    away.
  </p>
  <p>
    Measured on a pair made for the purpose, with the specimen strained
    by 0.012 in x and -0.005 in y and the camera moved by a scale of 1.07,
    a turn of 3.5 degrees and a shift: with the move fitted on stationary
    ground, every strain term comes back within 3e-4 of the truth. Fitted
    on the specimen, both normal strains come back short by the same
    0.004, which is the dilatation, gone from both in equal measure.
  </p>

  <h2>Ground: mark what did not move</h2>
  <p>
    <strong>Mark Ground</strong> on the toolbar draws a rectangle, an
    ellipse or a polygon over something that did not move between the
    sessions: the bench, a fixture, the frame of the machine. Ground is
    drawn in blue. It is not measured, it is not part of the region's
    order (Chapter 5), it stays where it was drawn when the region is
    dragged, and auto-detection keeps it. It needs no region at all: with
    ground alone, the whole image is measured and the target is aligned
    on the ground. Fitted on ground, the specimen's own movement is
    measured in full, its rigid motion included.
  </p>
  <p>
    The tool is live only with the switch on, and while it is not, it
    says which switch would make it so. Ground marked with the switch off
    stays on the reference and is listed in the project as <em>not
    used</em>.
  </p>
  <p>
    The fit is refined on subsets lying <em>wholly</em> on the ground,
    each the run's own subset size, so ground must be wider than one
    subset, and needs room for at least six of them. The project tree
    counts them as the ground is drawn and warns when there are too few
    ("Ground fits 0 of 6 subsets needed"), following the subset radius
    as it changes.
  </p>
  <p>
    Ground drawn over the region measured is warned of in the tree too,
    in pixels ("Ground inside region"), since it is then taken as
    stationary and measured as moving at once; that is right only for a
    stretch of bench measured on purpose. After a run, the report names
    every ground subset the fit set aside as not following the camera
    move, how far from the fit each was found against the subsets it
    kept, and where the farthest one is. Set aside 1.5 px from a fit good
    to 0.002 px, ground moved. The picture marks each of them with an orange
    cross, full size at 1 px and more, and gives the farthest in figures;
    specks are only the fit's own noise. What moved is not ground, and should be taken out
    of what is marked. The fit's setting aside is a safeguard, not a
    substitute for keeping ground clear of everything that moves.
  </p>

  <figure class="plate">
    <img src="../assets/separate-sessions.png" alt="A speckled rig with a specimen disc on it. Two tall blue rectangles at the left and right edges mark stationary ground; a green ellipse marks the region measured on the disc, which carries a displacement field colored from blue to red, 1.05 to 1.92 px.">
    <figcaption>
      <b>A target from a second session, aligned on ground.</b> The target
      was photographed 7 per cent closer, turned 3.5 degrees and shifted,
      in an image of another size. The two blue rectangles are ground
      marked on the rig; the field on the disc is the specimen's own
      movement, 1.05 to 1.92 px, in the reference's pixels, with the
      camera move taken out.
    </figcaption>
  </figure>

  <h2>A bare bench: code markers</h2>
  <p>
    Ground can only be matched where it carries some pattern. A painted
    bench or a bare frame does not, and there <strong>code markers</strong>
    serve: printed black squares that each carry a number, so that there
    is no doubt which is which. PatternFab prints sheets of them
    (<em>File &gt; Make code markers</em>); ArUco markers of 4 x 4, 5 x 5 or
    6 x 6 cells numbered up to 249, and AprilTag 36h11, are read whoever
    printed them.
  </p>
  <p>
    Fix at least two, better four, to something that does not move, one
    toward each corner of the picture, flat and at about the specimen's
    own distance from the camera. Then <strong>Mark Code Markers as
    Ground</strong>, in the Mark Ground menu, finds them in the reference
    and marks each one. A marker on the region measured is left out, since
    it moves with the specimen.
  </p>
  <p>
    The ground's own pattern is still tried first, because where there is
    speckle it does better. The markers are used where that gives no
    camera move, or gives one that puts at least half of them somewhere
    they are not. The report says which was used and why. The numbers only
    say where to begin: the camera move is then refined by correlating the
    markers themselves. On a test pair with a plain bench and four markers
    30 px wide, the specimen's movement came out 0.005 px off on average, and
    0.017 px with a camera that had also tilted. Without the markers the
    tilted pair was measured 4.1 px wrong, with nothing to show for it.
  </p>
  <ul>
    <li>
      <strong>30 px or more across the black square</strong>, with its white
      border whole. Below about 12 px a marker is not used.
    </li>
    <li>
      <strong>Each number once.</strong> One seen twice in a picture is not
      used, since which of the two is meant cannot be told.
    </li>
    <li>
      <strong>Four markers to find a tilt.</strong> With two or three, a
      scale, a turn and a shift are fitted.
    </li>
    <li>
      <strong>One on the specimen names it.</strong> When the reference and
      the target show different numbers off the ground, the report says that
      the target may not show the same specimen.
    </li>
  </ul>

  <h2>No ground: a known length gives the scale</h2>
  <p>
    Sometimes there is nothing stationary in the picture at all; a strip
    photographed on its own is the usual case. What is lost then is one
    number, the camera's scale, and a <strong>known length</strong>
    restores it: two points whose distance did not change between the
    sessions, such as the ends of a scale bar, two fiducials, or two marks
    on a part that does not deform. <strong>Mark Known Length</strong>,
    in the Mark Ground menu, places it with two clicks on the reference.
  </p>
  <p>
    Each end is found on the target by correlation, and the camera's
    scale is taken from the ratio of the two lengths. Only the turn and
    the shift are then fitted on the specimen, so its rigid motion is
    still taken for the camera, and all of its strain is measured, the
    dilatation included. On the same pair as above, every strain term
    comes back within 3e-4 again.
  </p>
  <ul>
    <li>
      <strong>Its ends must be on something that did not deform.</strong>
      Its length is taken as unchanged, so an end on the specimen hands
      the specimen's stretch along it to the camera's zoom; the tree warns
      of an end inside the region measured.
    </li>
    <li>
      <strong>Its ends must be found.</strong> Each needs distinct marks
      or pattern visible in both sessions, a subset radius clear of the
      edge of both images. An end that does not correlate refuses the run,
      naming the end, rather than measuring as though no length had been
      marked.
    </li>
    <li>
      <strong>A longer length is a better one.</strong> An error in
      finding an end changes the measured dilatation by that error divided
      by the length, and the run report states what 0.01 px at either end
      does: over 250 px, 4e-5.
    </li>
    <li>
      <strong>Ground comes first.</strong> Ground measures the scale
      itself, from far more of the picture than two points, so with ground
      marked the known length is listed and reported as not used.
    </li>
  </ul>

  <h2>With neither, the result says what it could not measure</h2>
  <p>
    A run with no ground and no known length still aligns, on the region
    measured or failing that on the whole image, and the switch's note,
    the run report and both exported files say what that cost: the
    specimen's rigid motion and its uniform dilatation are not measured.
    Strain differences between directions, and shear, are measured
    either way.
  </p>

  <h2>A camera that also tilted</h2>
  <p>
    A camera set up again by hand is rarely square to the specimen in the
    same way twice. Tilted, it sees one side of the scene a little larger
    than the other, which a scale, a turn and a shift cannot describe: on
    a test pair whose scale runs 5 per cent across the picture, the
    similarity is wrong by several pixels at the edges.
  </p>
  <p>
    Every run aligned on ground also fits a <strong>perspective</strong>
    move through the same ground, as a check, and the report says how far
    it departs from the similarity over the region measured, and how closely
    each of the two follows the ground. When the perspective follows it more
    than twice as closely, the camera must have tilted, and SurView uses that
    fit and says so. The report then gives the scale as a range across the
    region measured, with the homography itself.
  </p>
  <p>
    The departure alone is no proof of a tilt. With the ground marked all
    round, a camera that did not tilt departs by about a thousandth of a
    pixel; with only a narrow strip at one side it departed by 0.2 px across
    a simulated picture, all of it noise. Mark ground on more than one side
    of the specimen where you can.
  </p>
  <p>
    <strong>Correct for a tilted camera when the ground shows one</strong>,
    beneath the sessions switch, turns this off. <strong>Camera tilted
    between the sessions (perspective)</strong> uses the perspective fit
    whatever the ground shows. A project saved before SurView looked for
    tilts opens with the first one off, and measures as it did.
  </p>
  <ul>
    <li>
      <strong>On ground only.</strong> A perspective move fitted on the
      specimen would take up every uniform strain, not only the
      dilatation, so a run asking for it with no ground marked is refused,
      and the switch's note says so before the run.
    </li>
    <li>
      <strong>With second-order subsets.</strong> Under a tilt the
      camera's own warp curves across each subset, which a first-order
      subset cannot follow: on the test pair, first-order subsets measured
      the specimen 0.024 px off on average where second-order ones measured
      0.002 px. The report says so when a tilted run used first order.
    </li>
    <li>
      <strong>The plane, not what stands off it.</strong> A homography
      maps one plane exactly. The ground and the specimen surface should
      lie in about the same plane, as a specimen on its bench does.
    </li>
  </ul>

  {nav}
</main>
"""

# ================================================== part-5-practice ===
part5_body = """
<main class="chapter">
  <p class="kicker">Part V &middot; Practice</p>
  <h1 id="speckling">15. Speckling a specimen</h1>
  <p class="lede">
    Chapter 1 explained why a speckle pattern is necessary at all: a
    featureless surface has no unique texture to lock onto. This chapter
    is about what makes one pattern actually work well and another one
    fail quietly.
  </p>

  <h2>What a good pattern needs</h2>
  <ul>
    <li>
      <strong>Random, not periodic.</strong> A repeating pattern -
      an evenly spaced grid of dots, a woven fabric texture - gives
      the correlation search more than one place that looks like an
      equally good match. The search can lock onto the wrong repeat of
      the pattern with high apparent confidence, which is a far worse
      failure than an honest low correlation score: it reports a
      plausible, wrong answer instead of admitting doubt.
    </li>
    <li>
      <strong>High local contrast.</strong> The correlation is only as
      good as the intensity gradient inside each subset. A washed-out,
      low-contrast pattern gives the search little to grip, which is
      exactly what a noise floor (Chapter 9) measures directly: weak
      local contrast against a given camera's own noise level produces a
      correspondingly coarse noise floor, however good the pattern looks
      to the eye.
    </li>
    <li>
      <strong>Feature size matched to the subset, not to the whole
      image.</strong> What matters is not how the pattern looks across
      the whole specimen, but how much distinct texture falls inside one
      subset. A pattern with speckles far larger than the subset gives
      each subset too little variation to be unique; a pattern with
      speckles far smaller can blur together at the imaging resolution
      actually being used. Chapter 16 covers choosing the subset itself;
      the two decisions have to be made together, not in either order
      alone.
    </li>
    <li>
      <strong>Genuine full-range contrast, without saturating.</strong> A
      pattern that is mostly pure black and pure white loses gradient
      information exactly where the camera clips - a saturated
      pixel carries no information about how much brighter or darker the
      true value was, so a pattern that clips throws away contrast it
      could otherwise have used.
    </li>
  </ul>

  <h2>How a pattern gets onto a specimen</h2>
  <p>
    Some specimens already carry enough natural texture to correlate
    well and need nothing applied at all - worth checking, with a
    real photograph and a real quality estimate, before assuming a
    pattern is necessary. Where one is needed, common methods include
    spray or airbrush application of a fine random speckle, and printing
    a computer-generated, non-periodic pattern onto a decal or stencil
    and transferring or applying it to the specimen.
  </p>
  <h2 id="measurement-goal">Planning a pattern for what has to be seen</h2>
  <p>
    PatternFab can start from the other end. Under <em>Make &gt; Plan a Measurement</em> you say how
    small a movement has to be seen, how large the specimen is and how many pixels it fills. It draws
    the speckles for that, and its file says which subset radius goes with them.
  </p>
  <p>
    Open that file in SurView with <em>File &gt; Open Measurement Goal</em>. The subset radius is set,
    and after every run the report says whether the goal was met. A movement counts as seen where it is
    three times what the point may be off, by its <a href="part-3-how-much-to-trust-it.html#expected-error">expected
    error</a>, and the goal is met where that holds at 95 of 100 points. A point that was not found sees
    nothing. Where it is missed, the report says from what size movements are seen instead.
  </p>
  <p>
    Mark a known length, or give the size of the code markers. Without a scale the report has to use
    the one the pattern was planned for, and says so.
  </p>
  <h2>Checking a pattern before committing to a whole test</h2>
  <p>
    The cheapest check is the one done before any load is applied at
    all: photograph the specimen as speckled, and look at the reliability
    figures a correlation of that reference image against itself, or
    against a first small step, actually produces. A live estimate of
    what a chosen subset radius can resolve against the pattern actually
    present is worth having on screen while those settings are still
    being chosen, precisely because it is far cheaper to re-speckle a
    specimen before a test than to discover a pattern was too weak only
    after the test is finished and cannot be repeated.
  </p>

  <h1 id="subset-and-step">16. Choosing subset radius and grid step</h1>
  <p class="lede">
    Two numbers control almost every correlation: how large a patch of
    pixels each measurement point looks at, and how far apart the
    measurement points are spaced. Neither has a single correct value;
    both are trade-offs that depend on the pattern and on what is being
    measured.
  </p>

  <h2>Subset radius: robustness against locality</h2>
  <p>
    A larger subset contains more texture, which generally makes its
    correlation more robust and its noise floor finer (Chapter 9) -
    more pixels means more gradient energy to work with, and a steadier
    average against sensor noise. The cost is spatial: a large subset
    blurs the field, because a single reported point is really an average
    over a fairly wide patch of the specimen. Where the deformation
    changes sharply over a short distance - near a hole, at a crack
    tip, across a narrow gauge section - too large a subset
    averages the interesting detail away before it is ever reported.
  </p>
  <p>
    The panel puts a number on that cost, beside the subset radius: each
    displacement is an average over its subset, 2r + 1 pixels across, so
    33 px at the default radius of 16. Strain is averaged further. It is
    fitted from the points inside the strain subregion, each of which is
    itself a subset's average, so it covers the span between the outermost
    points the fit uses plus one subset: the <em>virtual strain gauge</em>,
    73 px at the defaults. Both lengths are the scale of the averaging, not
    the smallest feature that is measured at full size. A feature at that
    scale is measured, but smaller than it is: on a displacement wave of
    known size, a 33 px subset keeps 90 per cent of its amplitude only once
    the wavelength reaches about 130 px. Read the two lengths as the
    other half of the noise floor's trade: one says how finely movement is
    measured, the other how widely it is averaged to get there.
  </p>
  <p>
    A smaller subset can follow sharper local detail, but has less
    texture to work with, is more sensitive to noise, and needs a
    correspondingly finer speckle pattern to still contain enough unique
    contrast to correlate reliably at all.
  </p>

  <h2>Grid step: sampling density against cost</h2>
  <p>
    The grid step is simply how far apart the measurement points are
    placed. A finer step gives a denser field and a smoother-looking
    result, at a roughly proportional cost in computation. It does not,
    on its own, improve the quality of any individual point's
    measurement - that is entirely the subset's job - so
    a very fine grid step over an unreliable subset produces a dense
    field of unreliable answers, not a genuinely more precise one.
  </p>
  <p>
    Strain is the exception. Its fit uses the points that fall inside the
    strain subregion, so the step decides how far out the outermost of
    them sit, and with it the length of the virtual strain gauge. The
    panel states that length under the strain settings and updates it as
    the step, the subregion or the subset changes.
  </p>

  <h2>Working from the reliability figures, rather than guessing</h2>
  <p>
    The two settings are not really independent, and neither is right or
    wrong in isolation: the sensible way to choose them is to look at
    what the actual pattern, at the actual imaging resolution being used,
    can resolve at a candidate subset radius - the noise floor from
    Chapter 9, computed live against the settings under consideration
    - rather than picking a subset radius by habit or by copying a
    value from an unrelated test.
  </p>

  <h2>Seeing the numbers on the specimen</h2>
  <p>
    Both settings can also be drawn over the reference image, at the size
    they will actually be measured at, from the switches beside them on
    the Analysis panel. The square is the subset the correlation will
    solve - two radii plus one pixel across, its own center pixel
    included - and the circle is the subregion the strain fit will span.
    Both are placed at the nearest point the run would really measure,
    and they follow the pointer over the image, so a candidate setting can
    be put over the part of the pattern that worries you and looked at.
  </p>
  <p>
    This answers a question no number can: whether the pattern inside the
    square is <em>distinct</em> - whether there is enough unique texture
    in that particular patch of speckle for the correlation to have
    anything to lock onto. It does not replace the reliability figures
    above. The noise floor is the rigorous answer to how finely this
    subset could resolve; the box is the fast answer to whether it is
    looking at a pattern at all.
  </p>
  <p>
    The points the strain fit would use are marked inside the circle, and
    the panel states how many there are. At a fine grid step there can be
    dozens of them inside a circle a few dozen pixels across, so the marks
    themselves appear only once the view is zoomed in far enough to tell
    them apart - the count beside the switch is exact either way. Near
    the edge of the image, and beside a hole, you will see genuinely
    fewer: the fit has fewer there too, which is the same lopsidedness
    Chapter 2 describes.
  </p>

  <h2>Settings you come back to</h2>
  <p>
    Once a subset radius and a grid step suit your specimens, they can be
    where every new project starts. Set them on the Analysis panel, open
    <strong>File &gt; Settings</strong>, and keep the panel's settings as
    the defaults. The window lists every run setting with the value a new
    project starts at beside SurView's own, and marks the ones that
    differ; <strong>Restore SurView's own defaults</strong> forgets them
    again.
  </p>
  <p>
    A project you open keeps the settings it was saved with, whatever the
    defaults are, so a saved session measures the same way on a colleague's
    machine as on yours. And when the window starts from saved defaults
    that differ from SurView's own, the log says which, so a 20 px subset
    chosen weeks ago never reads as the standard one.
  </p>

  <h1 id="lighting-and-imaging">17. Lighting and imaging</h1>
  <p class="lede">
    Everything in Parts I through IV assumes the two photographs differ
    only by the deformation being studied. Lighting, focus, and camera
    settings that drift between reference and target introduce
    differences that have nothing to do with the specimen, and DIC cannot
    tell those apart from real movement.
  </p>

  <h2>Even, diffuse, and stable</h2>
  <p>
    Direct, hard lighting produces specular highlights - small,
    very bright patches that shift position as the specimen itself
    moves, even though the surface underneath is speckled normally.
    A highlight sliding across a subset between reference and target
    looks, to a correlation search, like a change in the pattern itself,
    and can corrupt an otherwise perfectly good measurement. Even,
    diffuse lighting, without a strong single source, avoids this.
  </p>
  <p>
    Lighting also has to stay <strong>stable</strong> for the whole
    duration of a test, not merely at the moment each photograph is
    taken. A light that dims, flickers, or casts a moving shadow across
    the specimen over the course of a long test introduces intensity
    changes a correlation search has no way to separate from real
    deformation.
  </p>

  <h2>Fixed focus, fixed aperture, fixed everything that can auto-adjust</h2>
  <p>
    Any camera setting that can change automatically between shots
    - autofocus, auto-exposure, auto white balance - is a
    setting that can quietly change the image in a way indistinguishable,
    to the correlation, from real deformation. All of them should be
    fixed manually before a test begins and left untouched for its
    entire duration, including through however many load steps and
    however much time the test takes.
  </p>

  <h2>The camera itself has to hold still</h2>
  <p>
    Everything this manual has said about a stable coordinate frame
    (Chapter 4) assumes the camera did not move between the reference
    photograph and any target. A tripod or rigid mount that cannot shift,
    even slightly, over the course of a test is not a minor
    convenience - a camera that moves introduces a rigid
    displacement across the entire field that is real, in the sense that
    it genuinely happened, and completely uninteresting, in the sense
    that it has nothing to do with the specimen being studied, and no
    way to tell the two apart after the fact.
  </p>

  <h2>Reading the exposure off the picture itself</h2>
  <p>
    All of the above is judged from the photograph, and the point panel
    reads it out pixel by pixel from the moment an image is loaded, before
    any correlation exists. Moving the pointer over the image reports what
    the camera actually recorded there: the value the file holds, the type
    it is stored in, and the range that type allows. Clicking pins the
    reading so it can be looked at rather than chased.
  </p>
  <p>
    The number is the <em>file's</em> own, not the brightness on screen.
    Scientific images routinely occupy a small part of their type's range
    - a 16-bit image sitting in 0 to 5000 would render very nearly black
    - so the viewport stretches the intensity window for display. What
    correlation works from is the file's value, so that is what is
    reported, with the stretch stated beside it. A camera that records 10,
    12 or 16 bits is worth saving at full depth: every level is used, and
    on a test pair the same scene measured from 12 bits was twice as good
    as from those 12 bits cut down to 8 by their file's type.
  </p>
  <p>
    Some cameras also write how they think they were held, and ask for the
    picture to be shown turned. SurView does not turn it: a camera pointing
    straight down guesses differently from shot to shot, and the pixels are
    where they are. The Record panel says when a file asks for it.
  </p>
  <div class="callout warn">
    <p class="callout-label">A pixel at the extreme is a warning, not a value</p>
    <p>
      Where the sensor ran out of range, the speckle in those pixels is
      gone rather than merely bright or dark: every clipped pixel holds
      the same number, so a subset covering them carries no gradient at
      all and the correlation there has nothing to lock onto. The readout
      says so, along with how much of the image shares that value - a
      handful of pixels is ordinary, a large share means the exposure is
      wrong and no amount of care later will recover the pattern.
    </p>
  </div>

  <div class="status-note">
    This chapter covers the fundamentals that apply regardless of
    equipment. It does not yet cover camera and lens selection. See the
    Appendix for what else is still to come.
  </div>

  <h1 id="calibrating-two-cameras">18. Calibrating two cameras</h1>
  <p class="lede">
    Two cameras can measure depth only if it is known exactly how each of
    them sees and where they stand to each other. Those numbers are found
    by photographing something whose size is known: a calibration board.
  </p>
  <div class="status-note">
    This chapter finds the two cameras and saves them. The next one measures
    with them.
  </div>

  <h2>The board</h2>
  <p>
    PatternFab makes the board and a small file that describes it, and
    <strong>Calibrate Two Cameras</strong> in the Analysis menu begins by
    opening that file. The eight characters after <em>Id</em> on the board
    are in the file's name, so a board and its file can always be matched.
  </p>
  <p>
    The board also carries two check lengths, each between two bars.
    Measure both on the finished board, from the middle of one bar to the
    middle of the other, and enter what you measured. This matters more
    than anything else in this chapter: a printer or a laser that made the
    board one per cent too long makes every length you later measure one
    per cent wrong, and nothing in the photographs can show it. A board
    that is bent cannot be seen in this way either. Mount it on something
    flat and stiff.
  </p>

  <h2>The photographs</h2>
  <p>
    Set both cameras up and focus them as they will be used, and do not
    touch them again. Then hold the board where the specimen will be and
    take ten or more pairs, both cameras at the same moment.
  </p>
  <ul>
    <li><strong>Tilt it</strong>, 20 to 40 degrees, toward each of its sides
    in turn. A board held square to the cameras every time looks the same to
    a long lens far away as to a short one nearby.</li>
    <li><strong>Move it</strong> so that it has been in every corner of both
    pictures. A lens is only known where a dot was seen through it; the box
    under the photographs shows where that has been.</li>
    <li><strong>Keep the three rings visible</strong> in both pictures. They
    say which way the board lies. Other dots may be hidden.</li>
    <li><strong>Hold it still.</strong> If it moves between the two
    exposures, the pair is worth nothing.</li>
  </ul>
  <p>
    A left and a right photograph belong together by the number in their
    names: <code>left_07.tif</code> and <code>right_07.tif</code>. One
    without a partner is named and not added, so a photograph missing on one
    side cannot shift all those after it.
  </p>

  <h2>Reading the result</h2>
  <figure class="plate">
    <img src="../assets/calibrate-two-cameras.png" alt="The calibration window. At the left the board, a list of eight photograph pairs with their tilt, error, check and size, and the numbers of both cameras with their uncertainties; at the right a left and a right photograph of a tilted board of dots with a cross drawn on every dot found.">
    <figcaption>
      <b>Eight simulated pairs.</b> One was knocked and is left out by hand, and in
      one a ring of the board is hidden. The cross on each dot is where it was found. The cameras that took these pictures had focal lengths of 2400
      and 2430 px.
    </figcaption>
  </figure>
  <p>
    Every number is given with its uncertainty, one standard deviation.
    That is the figure to read. The <strong>error</strong> says how well the
    cameras fit the dots they were fitted to, and is just as small when the
    photographs were poor: eight pairs with the board held within two
    degrees of flat have the same error as eight tilted ones, and a focal
    length some seventy times less sure.
  </p>
  <p>
    The <strong>check</strong> is a harder question. Each photograph in turn
    is set aside, the cameras are calibrated from the others, and those
    cameras then measure the board in the photograph they never saw.
    <strong>Size off</strong> is how far its size comes out from the real
    one.
  </p>
  <p>
    A photograph that agrees far less with the others than they do with each
    other is marked and named, as when the board moved. SurView does not
    leave it out by itself: untick it, calibrate again, and compare. Any
    change takes the old cameras off the screen, so the numbers you see
    always come from the photographs that are ticked.
  </p>

  <h2>Keeping it</h2>
  <p>
    The saved file holds the cameras, their uncertainties, the board, the
    lengths you measured and every dot that was found, so it can be opened
    and calculated again without the photographs. A calibration belongs to
    one set-up. If a camera is moved, refocused or bumped, make a new one.
  </p>
  <p>
    When in doubt, ask. Open the saved calibration, photograph the board
    once more with both cameras and give SurView the pair with <strong>Check
    With a New Photograph</strong>. The board is measured by the old cameras
    without changing them, and the answer is in words: the cameras are as
    they were, or they are not. In simulated photographs a camera turned by a
    twentieth of a degree was noticed. Doing this before and after a test tells you whether
    everything between the two can be trusted.
  </p>

  <h1 id="measuring-with-two-cameras">19. Measuring with two cameras</h1>
  <p class="lede">
    One camera sees a specimen that comes nearer as one that has grown. Two
    calibrated cameras tell the two apart: they give the shape of the surface
    and its movement in every direction, in millimeters.
  </p>
  <div class="status-note">
    Tried on simulated photographs, whose answer is known exactly, and on
    published pairs from a real test. It has not been used on a pair of
    cameras of our own yet.
  </div>

  <h2>What to give it</h2>
  <p>
    In the Analysis panel open <strong>Cameras</strong> and switch on
    <strong>Measure with two cameras</strong>. Three buttons ask for what is
    needed: the calibration (Chapter 18), the right camera's reference image
    and its target images. The left camera's images are imported as always.
    The note under the buttons, and the Run button itself, say what is still
    missing.
  </p>
  <p>
    Left and right images belong together by the number in their names, and
    the project list shows each left image with its partner. One without a
    partner is skipped and says so. This is not a detail: two photographs of
    different moments give a surface that looks quite reasonable and is
    entirely wrong.
  </p>
  <p>
    Everything you draw, the region, a gauge, a line, a landmark, is drawn on
    the left camera's reference image. The right image can be looked at, but
    nothing is drawn on it.
  </p>

  <h2>What comes back</h2>
  <figure class="plate">
    <img src="../assets/two-cameras.png" alt="The main window after a run with two cameras. The project list shows each left image with its right partner; the picture shows part of a speckled cylinder colored by strain, with a red band across its middle; the Cameras section says three pairs of target images are ready.">
    <figcaption>
      <b>A simulated cylinder, 60 mm in radius, that stretches most in a band
      across its middle.</b> The map is the strain along it.
    </figcaption>
  </figure>
  <p>
    Positions and movements are along the specimen, not along a camera. A
    flat plane is fitted to it on the reference images: <strong>x</strong>
    runs along its length, or along the picture's horizontal when it is not
    clearly longer one way, <strong>z</strong> stands out of it toward the
    cameras, and <strong>y</strong> is square to both. The axes are set once
    and kept, so a specimen that turns is seen to turn.
  </p>
  <p>
    Beside the movement and its three parts there is a map of the
    <strong>height</strong> of the surface. Strain is that of the surface
    where the point lies, with x laid down on it. Nothing is said about
    strain through the thickness, which no camera sees. A gauge reads the
    distance between its ends in space, in mm, so a specimen that turns or
    comes nearer does not read as stretched.
  </p>

  <h2>Turning the surface</h2>
  <p>
    <strong>Analysis &gt; Show the Surface in 3D</strong> draws the surface as
    a solid, in mm, with the photograph and the map's colors on it. Drag to
    turn it, or look from the front, the side or the top. It follows the main
    window: choose another frame or another map there and it changes here.
  </p>
  <figure class="plate">
    <img src="../assets/surface-3d.png" alt="The 3D window: a curved, speckled surface colored by strain, seen a little from one side, with a red band across it, axes in millimeters and a color scale.">
    <figcaption>
      <b>The same cylinder, seen from one side.</b>
    </figcaption>
  </figure>
  <p>
    Movement is often too small to see at its true size.
    <strong>Enlarge differences in movement</strong> multiplies how each
    point's movement differs from the average one, and the words above the
    picture then say that it is not the true shape. Points that were not
    measured are holes, never bridged. Read values from the flat map: light
    and photograph darken the colors on the solid.
  </p>

  <h2>How far to trust it</h2>
  <p>
    The <strong>movement noise</strong> is the part of the error that image
    noise makes, and it is a lower bound: in simulated photographs it was
    about two thirds of the true error. Movement out of the specimen is the
    least certain of the three directions. An error of the calibration is not
    in the figure.
  </p>
  <p>
    The <strong>camera mismatch</strong> is how far the two cameras' lines of
    sight miss each other at a point. If it has grown everywhere since the
    reference, a camera has moved: check the calibration with a new photograph
    of the board, or mark ground.
  </p>
  <div class="callout">
    <p class="callout-label">A small mismatch is not a proof</p>
    <p>
      A match that slid along the line the cameras allow, or a camera turned
      sideways since the calibration, gives a wrong depth and no mismatch at
      all. The board, photographed before and after the test, is what shows
      it.
    </p>
  </div>

  <h2>If a camera may be moved during the test</h2>
  <p>
    Someone leans on a tripod, or the cameras are set up again for each visit
    to a test that lasts months. Before the first photograph, see to it that
    both cameras also show something that will stand still: a speckled plate on
    the frame or the wall, on more than one side of the specimen and not all
    along one line. Mark it with <strong>Mark Ground</strong>. SurView then
    finds where each camera stands at every moment, and measures from there.
  </p>
  <p>
    In simulated photographs with both cameras moved 3 mm and turned a degree,
    the movement was within 0.005 mm along the specimen and 0.014 mm out of it.
    The report says how far each camera had moved, and how uncertain that
    leaves the movement. The lenses must stay as they were calibrated: after a
    change of focus or aperture, calibrate again. Still ground does not make up for it: in a
    simulated creep test, lenses focused anew by up to 0.2 per cent of their focal length left the
    average strain up to 0.00016 off, and nothing on the screen could say so.
  </p>
  <p>
    If the cameras were knocked and there is no such ground in the pictures, tick
    <strong>The cameras may have turned since the reference</strong> in the Cameras
    section. How they point at each other is then found from the speckle on the
    specimen. Three things to know:
  </p>
  <ul>
    <li>It holds only if they still stand as far apart as when they were
    calibrated, as two cameras on one stiff bar do. 1 per cent farther reads as
    1 per cent of stretch, and nothing shows it. If that may have changed, choose
    <strong>Mark Known Length</strong> and click the two ends of something that did not
    stretch and that both cameras see every time: a scale bar, or a part of the grip. Its
    size in millimeters is not needed. In simulated photographs with cameras 1.5 per cent
    farther apart, strain was 0.0147 off without it and 0.00002 with it. It also makes the
    strain surer, so it is worth marking in any case. An end that is not found again stops
    the run, which says which one.</li>
    <li>What the specimen did as a whole cannot be told from what the cameras did,
    so the movement is given without it.</li>
    <li>The strain is less sure, the same amount everywhere, and the report says by
    how much. In simulated photographs with cameras turned up to a degree the
    average was 0.0001 to 0.0003 off on a specimen that filled the picture, and
    about 0.0009 on a narrow strip. Differences in strain from place to place
    suffer little. Leave it off if the cameras did not move.</li>
  </ul>

  <h2>What works differently</h2>
  <ul>
    <li>The solver is always ICGN with a second order shape, because
    perspective bends a subset. Every frame is measured from the left
    reference image, and the second pass always runs. Those controls are
    grayed and the panel says why.</li>
    <li>A cut in the region is left out of the subsets beside it, as with one
    camera.</li>
    <li>A known length is not needed for a scale. The calibration gives the
    millimeters.</li>
    <li>The exported file holds the surface itself, in mm along the specimen,
    with the pixel of the left reference image beside every point. A point
    never located on the reference has no position and is not in the file,
    which says how many there were.</li>
  </ul>

  <h1 id="inside-a-specimen">20. Measuring inside a specimen</h1>
  <p class="lede">
    CT scans of the same specimen, before and after it was loaded, show
    how the material moved inside. What Chapter 1 says about squares of a
    photograph is done here with cubes of a scan.
  </p>
  <div class="status-note">
    Tried on simulated scans, whose answer is known exactly, and on real scans
    of an aluminum foam that come with the engine, where it gives the engine's
    published answer. On seven sets of the DVC Challenge 2.0, published by the National
    Institute of Standards and Technology, its spread is as small as the published
    one or smaller; on one of them, a concrete with little contrast, it left out three
    points in ten.
  </div>

  <h2>What to give it</h2>
  <p>
    Choose <strong>Measure Inside a Specimen</strong> in the Analysis menu.
    Open the reference volume, then add the later scan, or all of them. A volume is either one TIFF
    file with a page for each slice, or all its slice files chosen at once, or
    an <code>.emd</code> file saved from tomviz, or an NRRD or NIfTI file, or the DICOM slices of a
    scan chosen together;
    slice files are put in the order of the numbers in their names, DICOM slices in the
    order in which they lie. The
    scans may differ in size, but not in how large a voxel is.
  </p>
  <p>
    <strong>DICOM, NIfTI and NRRD</strong> (<code>.nrrd</code>, <code>.nhdr</code>, <code>.nii</code>,
    <code>.nii.gz</code>) say how large a voxel is, when the program that wrote
    them did. A DICOM scan with a slice missing is refused, and the two slices around the gap
    are named. So is one whose pixels are packed: save it again uncompressed. If such a file also
    holds a scale, into Hounsfield units for example, SurView states it and shows the values
    as stored, so gray values here can differ from those in another program.
  </p>
  <p>
    An <code>.emd</code> file also says how large a voxel is, and SurView fills in
    the voxel's side from it. If the file has several quantities, the one tomviz
    was showing is read. If tomviz was never told the unit, the file does not know the
    size either, and SurView leaves it for you to enter. A tilt series is refused:
    those are the pictures a volume is made from.
  </p>
  <p>
    If the slices lie farther apart than the voxels in them, the voxels are not cubes.
    SurView then draws the slices in their true proportions, and strain is that of
    the material. Movement along each axis is still in voxels of that axis.
  </p>
  <p>
    <strong>Look at all three slices before measuring.</strong> x runs along a
    row of a slice, y down its rows, and z from slice to slice. A scan stored
    with its axes in another order is measured just as readily, and the answer
    is then about the wrong directions.
  </p>

  <h2>Choosing the cube and the box</h2>
  <p>
    The white square in the slices is the cube followed at each point. It has
    to hold structure: grains, pores, fibers, particles. Where it holds
    only empty pore or plain material there is nothing to follow, and the point
    comes back as not measured. In the foam, cubes of radius 15 were found again
    at two points in three, and cubes of radius 30, wider than a pore, at every
    one tried. The price is the usual one: a larger cube averages over more of
    the material.
  </p>
  <p>
    Draw a box around the specimen to leave out the air around it.
    <strong>Draw the Box</strong> sets two directions at a time; drag over one
    slice, then over another. It need not be tight: the next section says how to leave out
    exactly what is not the specimen. Time grows with the number of points and with the
    cube's volume: twice the radius is eight times the work, and half the grid step
    is eight times the points.
  </p>
  <p>
    A scan may be larger than the computer's memory. SurView then keeps it on disk while it is
    open and measures it block by block, and the window says so. The answer is the
    same but for rounding.
  </p>
  <p>
    Nearly all the time goes to matching cubes, and a graphics card does that several times
    faster. Tick <strong>Use the graphics card</strong> in the settings. SurView never takes the card
    unless you do, and does not save the choice with the project. The answers are the same
    but for rounding, and the report names the card. If there is none that can be used, or it gives up, the
    processor does the work and the report says why.
  </p>
  <p>
    Rounding matters in one place: where material that changed is left out, it can decide which voxels on
    the edge of the change are. On two scans of an aluminum foam under load, 3 points in 100 differed by more than
    0.01 voxel between a run on the card and one without, nearly all by less than their expected error.
  </p>

  <h2>Saying what the specimen is</h2>
  <p>
    A cube at the specimen's surface holds some air too, and beside a holder it holds
    some of the holder. The air is the same everywhere and the holder does not move
    with the specimen, so both pull at the answer. In a simulated scan, points beside air
    were wrong by 1.8 voxels, and three in four of those beside a holder were lost. With
    the air and the holder left out none was lost, and all were right to about a
    twentieth of a voxel.
  </p>
  <p>
    <strong>Specimen is</strong> offers three ways:
  </p>
  <ul>
    <li><strong>Everything in the box</strong> leaves nothing out.</li>
    <li><strong>What has its gray values</strong> takes the voxels between two gray
    values. SurView suggests the first pair: air below, everything else in. If a metal
    holder is brighter than the specimen, lower the upper one. Gaps up to the width you
    give are filled, and so is every hollow the specimen encloses; a foam needs that
    width to be more than its pores. Loose specks are dropped.</li>
    <li><strong>What another volume marks</strong> takes a volume of the same size from
    another program, tomviz for instance: 0 where there is no specimen, anything else
    where there is. If the file has several marks, <strong>Its mark is</strong> says which
    one is the specimen.</li>
  </ul>
  <p>
    The slices show at once what was found: a line along its edge, and the rest darkened.
    <strong>Go through all of them before measuring.</strong> Points are then placed
    in the specimen only, and each cube uses only the voxels that belong to it and
    lie 2 voxels or more from its edge. A cube with less than a quarter left is not
    measured. A point at the edge has less to go by, and its expected error says so.
  </p>

  <h2>Marking the specimen in tomviz</h2>
  <p>
    Where gray values alone will not do, let <a href="https://tomviz.org">tomviz</a> say
    what the specimen is. It has far more ways to do so.
  </p>
  <ol>
    <li>Open the first scan in tomviz. Do not crop, turn or resample it: the marking has to
    have the same voxels as the scan.</li>
    <li>Mark the specimen. <strong>Segmentation</strong> has <strong>Thresholding</strong>:
    <strong>Binary Threshold</strong> marks one range of gray values, and
    <strong>Otsu Multiple Threshold</strong> finds the ranges itself and numbers them: with
    two thresholds usually 0 for air, 1 for the specimen and 2 for a brighter holder.</li>
    <li>If the specimen has pores, as a foam has, fill them with
    <strong>Morphology &gt; Binary Close</strong>. They are part of what is
    followed, and without them hardly a voxel lies clear of an edge.</li>
    <li>Choose <strong>File &gt; Save Data</strong> and save the marking as EMD or TIFF.</li>
    <li>In SurView open <strong>the scans as they were recorded</strong>, choose
    <strong>What another volume marks</strong>, and open the marking. If it has several
    marks, choose the specimen's.</li>
  </ol>
  <p>
    Do not clean the scans themselves. If the air is made black, its edge still pulls at
    every cube that reaches it; SurView has to be told which voxels to leave out.
    In a simulated scan with air and a platen, taken through tomviz, 199 of the 759
    points in the specimen were wrong by more than 0.3 voxels with nothing left out, 43
    with every mark counted, and none with the specimen's own mark chosen.
  </p>

  <h2>What it does</h2>
  <ul>
    <li>It first finds how far the whole specimen was moved, because nobody
    puts it back in the scanner exactly where it was.</li>
    <li>It then follows each cube, to a small part of a voxel.</li>
    <li>Points that failed are tried again, starting from where their neighbors
    went, round after round. That is how a specimen that was also turned a
    little is measured out to its corners.</li>
    <li>It lays the later scan back over the first. Where the two still differ far more
    than around it, the material itself changed: a pore grew, a crack opened, a grain
    came loose. The points it reaches are measured again without those voxels, and the
    report says how many. In a simulated specimen whose pores grew, points were 0.13
    voxels wrong with them and 0.003 without. Untick <strong>Leave out material that
    changed</strong> to keep it in.</li>
    <li>It looks for <strong>cracks</strong>: surfaces that the movement jumps across. If there are any, the report says
    how far they opened and where, and the map <strong>Jump across a crack</strong> shows them. It can also be the
    boundary between two things. In simulated scans, cracks open by a quarter of a voxel and more were found, and
    strain that only rises steeply was not taken for one. Points whose cube reaches a crack are then
    measured again by what lies on their own side of it, and no strain is fitted across it. In a simulated scan with a
    crack open by one voxel, the points beside it were 0.1 voxels off before, and 0.007 after. Untick <strong>Measure
    each side of a crack by itself</strong> to measure across it.</li>
    <li>If most of the specimen is still not found, it may be turned further than that.
    A few cubes are then looked for turned every way, up to 35 degrees, and the rest
    is followed from there. A cube found like this is believed only if the points
    beside it agree, and the report says how far the specimen is turned.</li>
    <li>A point found far from where the points right around it went is tried
    again, and set aside if it stays there. Material that repeats itself can be
    found again in the wrong place, and correlate well there.</li>
  </ul>

  <h2>A series of scans</h2>
  <p>
    A specimen loaded step by step, or left under a weight and scanned now and then,
    gives many scans. Add them all under <strong>Add Later Scans</strong>: files that
    hold a whole volume each become a scan each, in the order of the numbers in their
    names; slice files chosen together are one scan. <strong>Measure</strong> then
    measures every one, and the row you choose in the list is the one shown. The colors
    keep one scale for the whole series, so you can go through the scans and compare.
  </p>
  <p>
    Every scan is compared with the reference itself wherever that works, so no error
    builds up from scan to scan. Material that rearranges looks in the end like
    something else. A point lost that way is followed from a later scan in which it was
    still found, and the movements are added. The map <strong>Scans followed
    through</strong> shows where that happened and how often: 0 is a point measured
    against the reference itself. The error grows with each scan gone through.
    Scan often enough that the material still looks like itself in the next scan.
  </p>
  <p>
    A scan that shows nothing, or whose file is gone, costs that scan only.
  </p>
  <p>
    Type the time of each scan and the force on the specimen in the list, if you know them;
    this can also be done later. The Plot panel in the main window then draws how strain or
    movement went from scan to scan, against number, time or force. Each curve is given twice:
    as an average, and at the point under the crosshair. The average is over the points
    found in <em>every</em> scan. Points are lost as a specimen loads up, and an
    average over whichever are left would bend for that reason alone.
  </p>
  <p>
    The list, the times and the forces are saved with the project. The files are read
    again when you measure, and one that has changed since it was added is refused.
  </p>

  <h2>Reading the result</h2>
  <ul>
    <li><strong>Where the scan shows through the colors, nothing was
    measured.</strong> Each colored square is one point.</li>
    <li><strong>Leave out the average movement</strong> takes away how far the
    whole specimen was carried, which says where it was put and nothing about
    the material.</li>
    <li><strong>The noise floor</strong> is the spread to expect from noise
    alone, worked out for each point from what is left between its two cubes. On
    simulated scans with noise it agreed with the real spread.</li>
    <li><strong>The expected error</strong> is the number to go by. It cuts each cube
    in 27 parts and sees how far they disagree about where the cube went. Under plain noise it is
    a little above the noise floor. Where the material itself changed between
    the scans, the floor is far too small and this one is not: over six simulated materials
    it stated 0.139 voxels where the points were 0.136 off. If it is three times the
    floor or more, the report says so. It is still too small, by up to a half, where the
    structure is nearly as large as the cube, and it knows nothing of the scanner's
    geometry: the same foam, scanned again after it was moved by 1 mm, came out up to
    0.17 voxels off where 0.04 was stated.</li>
    <li><strong>Strain</strong> is fitted over the points within the strain
    radius, as in Chapter 2, and given in all six directions, shear as tensor
    components. Its own expected error comes from those of the points it was fitted to, and
    is a map of its own. The Green-Lagrange form is the default here, because a
    specimen put back is always turned a little and the linear form reads a turn
    as strain.</li>
  </ul>

  <div class="callout warn">
    <p class="callout-label">A scanner is not a ruler</p>
    <p>
      If the scanner magnifies a little more the second time, every direction
      reads as stretched by the same amount, and nothing in the two volumes tells
      that from real swelling. Scan the unloaded specimen twice, taking it
      out in between, and measure one scan against the other. What that shows is
      the least your real measurement can be trusted to.
    </p>
    <p>
      Better still, have something in the scan that does not deform: a platen, a glass
      ball, the rod of the rig. Draw a box on it and press <strong>Box Is Still
      Ground</strong>, once for each such place, on both sides of the specimen if you can.
      How it shifted, turned and grew is then taken out of every movement and
      strain, and the report says what it was. In a simulated pair where the scanner
      magnified 0.4 % more, a false strain of 0.004 became one under 0.00002.
      It must be matter with structure in it, like the specimen. Whatever happens to it,
      warming or bending, is taken for the scanner's doing too.
    </p>
  </div>

  <h2>Saving</h2>
  <p>
    <strong>Save Result</strong> writes a <code>.vtu</code> file for ParaView, with
    every map at every point, not a number where nothing was measured, and both
    scans named by their SHA-256. Lengths are in voxels. If the voxel's side is
    given, by you or by the scan's own file, it is written beside them, and the
    readout gives millimeters too. It is the side along x. A series is saved as one
    <code>.vtu</code> for each scan and a <code>.pvd</code> file that opens them all as a
    film, in seconds if every scan has a time.
  </p>
  <p>
    To lay the result in a model of the part, name places that can be found in both, such
    as the end of a pin or a corner. Show the reference volume, click in the slices until all
    three meet there, and press <strong>Mark Landmark</strong>. Double-click its name to give it
    the one the part uses, or a number to place it more finely. Three that are not in one line
    say how the part is turned. They are saved with the result and change nothing that is
    measured, so they can be marked after a run.
  </p>

  <h1 id="separate-marks">21. Following separate marks</h1>
  <p class="lede">
    Some things have no pattern all over, or one that was cut into pieces on
    purpose. Then single marks are followed, each on its own: where every one
    of them went, and how the distance between two of them changed.
  </p>
  <div class="status-note">
    Tried on simulated photographs, whose answer is known exactly, and not yet
    on photographs of a real specimen.
  </div>

  <h2>What can be a mark</h2>
  <ul>
    <li><strong>A dot</strong>, dark on light or light on dark, standing alone on
      plain ground. It is placed by an ellipse fitted to its outline, to
      about a hundredth of a pixel in the simulated photographs. It should be
      at least 8 px across, and 15 is better.</li>
    <li><strong>A code marker</strong>, as PatternFab makes them. Each carries
      its number, so nothing has to be guessed however far it went.</li>
    <li><strong>A patch of pattern</strong>, such as one island of a sticker
      that was cut up so that it cannot stiffen the specimen. It is followed
      by its picture, as a subset is, and may stand up to about 20 degrees
      from how it stood in the reference. In the simulated photographs this was
      the most exact of the three.</li>
  </ul>

  <h2>Doing it</h2>
  <p>
    Open the reference and the targets in the main window as always, then
    choose <strong>Follow Separate Marks</strong> in the Analysis menu.
    <strong>Find Dots and Code Markers</strong> finds those two kinds by
    itself. Remove what is not a mark: on a speckled surface a round speckle
    can look like a dot. <strong>Add by Clicking</strong> adds one where you
    click, and is how islands are chosen; set the patch radius first, so that
    the square stays inside the island.
  </p>
  <p>
    Select two marks in the list, holding Ctrl, and press
    <strong>Measure Between Two</strong> for the length between them. This is an
    extensometer: its strain is the change in length over the first length.
    Then press <strong>Follow</strong>. The curves are in the main window's Plot
    panel, against frame, time or force, and
    <strong>Save Table</strong> writes every mark in every photograph.
  </p>

  <h2>Strain between the marks</h2>
  <p>
    Each three neighboring marks make a triangle, and how it changed its shape
    is the strain in it. Choose <strong>Strain along x</strong>, along y, the shear or the
    largest above the photograph, and the triangles are colored on it, with one
    scale for all photographs. <strong>Save Strain</strong> writes them all, each with how
    uncertain it is. Marks far apart give a surer strain and less detail.
  </p>
  <p>
    Nothing is smoothed and nothing is guessed: outside the marks there is no
    strain, and none where a corner was not found. A triangle across a crack or a
    gap reads the opening as strain, which SurView cannot tell. Marks that stand
    still take no part.
  </p>
  <p>
    Where the specimen is speckled as well, the full map measured in the main window
    and the marks check each other. The map is read at the same marks and its strain
    told in the same way, so a difference is an error of one of them. The
    report says how large it is, and where it is more than the two state
    of themselves. If they are all the triangles of one mark, that mark is named: it probably slipped or was
    mistaken for another. <strong>Less the full map's</strong> colors the triangles by the
    difference, and the saved table has both. What a lens did, or a camera nobody
    took out, is in both alike and does not show here.
  </p>

  <h2>Marks that stand still</h2>
  <p>
    Tick <strong>Stands still</strong> for marks on the bench or the frame. With
    two or more, the camera's own movement is taken out of all the others, also
    when the camera came nearer or turned. With six or more a camera that was
    tilted is noticed and taken out too. For a creep test photographed over
    weeks, with the camera set up anew each time, this is what makes the
    photographs comparable. The report says how well the still marks agree
    with one another; if one of them was knocked, that number is large. With
    only two, nothing checks them.
  </p>
  <p>
    In a photograph where too few of them are found, no movement is given and the curve
    has a gap, because the camera's movement would be in it. Frames are numbered here by their place
    among all target photographs, also those a field was not measured on.
  </p>
  <p>
    With one camera, marks that stand still must lie in the same plane as those that move, or
    nearly. One far behind the specimen shifts differently when the camera is
    moved, and that difference would be read as movement.
  </p>

  <h2>With two cameras</h2>
  <p>
    In a project measured with two cameras (chapter 19) the marks are measured in
    millimeters, and toward the cameras as well. Choose them on the left camera's
    reference as before; SurView finds them in the right one. x and y run along the
    marks, and z straight out toward the cameras. Tick <strong>Right camera</strong>
    above the photograph to see where each was found there.
  </p>
  <p>
    Plain dots look alike to the two cameras too. A dot's neighbor can fit
    just as exactly, only as if everything stood at another distance.
    <strong>Compare the distance in the report with the real one</strong>: if it is
    wrong, the dots were matched wrongly. Where they fit in two ways nothing is
    measured; one code marker among them, or a patch of pattern added as a mark,
    settles it.
  </p>
  <p>
    To take out how the cameras moved, three marks that stand still are needed, not
    in one line, and they may be at any distance. That is for two cameras that moved
    together, on their common bar. If one moved against the other, the report says
    that they no longer agree, and they have to be calibrated again.
  </p>

  <h2>When a mark is not read</h2>
  <p>
    Dots look alike, so which is which is told by the pattern they make
    together, compared with the reference and with the photograph before. A row of
    equal dots, evenly spaced, that moved by about its own spacing could have
    gone either way, and is then not read at all. Uneven spacing, or one
    code marker among the dots, settles it. A mark that is hidden, came off or
    cannot be told from another is said to be not found, with the reason; its
    curve has a gap there and its cells in the table are empty.
  </p>
  <p>
    The stated noise of a mark tells how well its outline or pattern
    fitted. It knows nothing of a lens that bends lines, or of a mark that
    peeled away from the surface it was put on.
  </p>

  <h1 id="one-camera-in-3d">22. In 3D with one camera</h1>
  <p class="lede">
    A specimen that stands still does not need two cameras. One, carried
    around it, sees it from as many sides, and the next state can wait for
    months.
  </p>
  <div class="status-note">
    For creep under a weight, and for anything else that holds still for the
    few minutes the photographs take. Tried on simulated photographs, whose answer is
    known exactly: from eight places at 430 mm, movement was right to 0.001 mm
    along the surface and 0.002 mm toward the camera.
  </div>

  <h2>Taking the photographs</h2>
  <ul>
    <li>Stand a calibration board from PatternFab beside the specimen. Fix it
    to the frame or the table, <strong>not to the specimen</strong>. It has to
    stay where it is until the last photograph of the whole test.</li>
    <li>Fix two code markers beside the board (PatternFab prints them), on the
    same frame or table: not on the board and not on the specimen. They tell a
    board that was moved from a specimen that did.</li>
    <li>Set focus, aperture and zoom once, and turn off everything automatic.
    Every photograph of every state has to be taken with the same camera and
    the same settings.</li>
    <li>Take about eight photographs from places spread around the specimen,
    some higher and some lower, with the board and the pattern both in every
    picture. Three is the least. The places need not be the same next
    time.</li>
    <li>Take one of them from close to where the reference photograph was taken. Cracks are looked
    for in that one, and small ones show only there.</li>
    <li>End with the first place once more. It shows best whether the specimen
    moved while you walked around it.</li>
    <li>Put the photographs of each time in a folder of its own. Such a
    folder is called a <strong>state</strong>, and states are put in the order of
    the folders' names.</li>
  </ul>

  <h2>Measuring</h2>
  <p>
    In the Analysis panel, under Cameras, switch on <strong>Measure in 3D with
    one camera, carried around</strong>. Open the board's file, and enter its
    two check lengths as you measured them (Chapter 18). Then add the
    states: one folder at a time, or the folder they are all in. There
    is no calibration to do first. The board, seen from every place, gives
    the camera as well.
  </p>
  <figure class="plate">
    <img src="../assets/one-camera.png" alt="The main window after a run: a speckled cylinder beside a board of dots, part of the cylinder colored by its movement of 0.3 mm, and the Cameras section with the board's check lengths and the words that two states are ready.">
    <figcaption>
      <b>A simulated cylinder beside its board, moved by 0.3 mm.</b>
    </figcaption>
  </figure>
  <p>
    The region is drawn on the reference image, which is one photograph of
    the first state. Only what that photograph shows is measured, so choose one
    that faces the specimen: import another of the first state as the
    reference image to use it instead.
  </p>
  <p>
    Every later state becomes a frame, and everything is then as with two
    cameras (Chapter 19): the maps, the surface in 3D, gauges, curves and
    files. For a curve over months, choose where the times come from in the
    panel's section for the time of each frame, and the hung mass in the one for
    force (Chapter 13).
  </p>

  <h2>All round a specimen</h2>
  <p>
    A column or a can has no photograph that shows all of it. Walk all the way
    round it, and measure it from several <strong>sides</strong>. A side is a
    photograph of the first state with a region of its own.
  </p>
  <ul>
    <li>From behind, the board is out of sight. Fix code markers all round
    the specimen, to what the board is fixed to, so that every photograph
    shows several of them. Nobody has to measure where they are, but they have to
    stay there until the last photograph. In the simulated test there were 19, above
    and below the specimen and 30 degrees apart, and 16 photographs in each state.</li>
    <li>In the project list, pick a photograph of the first state that faces
    another side, and press <strong>Add This Side</strong> in the Cameras section.
    Draw its region. Let neighboring sides show a strip of the same
    surface.</li>
    <li>One run measures all sides. The window shows one at a time: pick
    another under Sides in the project list. Region, marks, curves and
    results are those of the side shown.</li>
    <li><strong>Analysis &gt; Show the Surface in 3D</strong> shows all of them
    together. The sides are not fitted to each other: they lie where the camera's
    places put them. Where two show the same spots, the report says how far apart
    they have them, which is a check of the whole measurement.</li>
    <li>x is the same direction on all sides, except on one that looks along it,
    such as a top face: that one has its own, and its report says so. y and z are each side's own, with
    z toward its camera.</li>
    <li>Exporting writes the files of each side, and with <code>.vtu</code> one
    more for each frame under the name you gave: all sides together, along
    the first side's axes.</li>
  </ul>
  <figure class="plate">
    <img src="../assets/all-round.png" alt="A window with a speckled cylinder drawn in 3D with axes in mm, open at both ends. It is colored from blue at one end to red at the other, by its movement along its length. Between the sides are a few narrow gaps.">
    <figcaption>
      <b>A simulated column, stretched by 0.4 per cent, measured from four sides.</b>
      The colors run on from one side to the next though nothing was fitted
      together. The narrow gaps are where no region reached, or a point was not
      measured.
    </figcaption>
  </figure>

  <h2>How far to trust it</h2>
  <ul>
    <li><strong>A board that was moved looks exactly like a specimen that
    moved.</strong> The code markers beside it tell the two apart, and the report
    says for each state whether the board stood where it did in the first one, and
    how sure that is. If it was moved, that is in every movement of
    that state, and SurView does not take it out. One marker shows that something
    was moved, two that it was the board. With none, nothing would tell you.</li>
    <li>The report says for each state whether the specimen stood still while
    it was photographed, and how sure that is. If it moved, a movement
    smaller than that means nothing.</li>
    <li>A photograph in which the board cannot be read, or that shows the
    specimen elsewhere than the others of its state do, is left out and
    named. A state that cannot be measured costs only itself, unless it is
    the first.</li>
    <li>Where the camera stood is found from the same photographs, and how
    unsure that is, is part of the stated errors. The board's own size is not:
    that is the check lengths'.</li>
  </ul>

  <h1 id="strain-from-radiographs">23. Strain from two radiographs</h1>
  <p class="lede">
    A long test in a CT scanner need not be scanned at every visit. One scan at
    the start and two radiographs at each later visit give the strain along
    the specimen: minutes of scanner time and not hours.
  </p>
  <div class="status-note">
    Tried on NIST's published scans of a printed metal bar in tension
    (doi.org/10.18434/mds2-3127): 3.02 per cent of strain from two radiographs, where
    two whole scans gave 3.04. Nobody has tried it with weeks between the visits
    yet.
  </div>

  <h2>What to take</h2>
  <ul>
    <li><strong>At the first visit</strong>, scan the specimen, standing along
    the axis it turns about. Keep the scan and the file of radiographs it was made
    from.</li>
    <li><strong>At each later visit</strong>, take two radiographs about 90
    degrees apart: the same two directions every time, with the source, the
    detector and the lens where they were for the scan. Choose directions the scan
    has too.</li>
    <li>The specimen needs something inside it, or on it, that shows in a
    radiograph: pores, grains of another kind, a rough surface or powder. A
    smooth, even bar has nothing to follow, and is refused.</li>
    <li><strong>Wood and plastic</strong>: the grain of wood runs along most
    specimens and looks the same all the way, so it does not help, and neither
    does a plastic with nothing in it. Dust the surface with metal powder that
    stays where it is, before the scan. In simulations that gave the strain to
    within 0.03 per cent up to 3 per cent, and 0.07 at 10. Fillers in a plastic
    do too, if they are about a tenth denser or more: to within 0.1 per cent.</li>
    <li>Wood also swells and shrinks with the moisture in the air, and that is
    strain like any other. Keep an unloaded piece of the same wood beside the
    loaded one, measure both, and note the humidity.</li>
    <li>Files of Zeiss scanners are read (<code>.txrm</code> and
    <code>.xrm</code>). A later visit's file may have no picture without the
    specimen in it; the scan's own is then used, and the report says so.</li>
  </ul>

  <h2>Measuring</h2>
  <ol>
    <li>Choose <strong>Analysis &gt; Strain from Two Radiographs</strong>, and open
    the scan and then its own radiographs.</li>
    <li>Add the visits. A file with both radiographs in it is one visit, and
    many can be added at once. Two files with one radiograph each are added
    together.</li>
    <li>Times come from the scanner's clock, counted from the scan's first
    radiograph. They can be typed over, and forces typed in.</li>
    <li>Leave the voxel size as it is, unless the scan was worked out with
    voxels of another size than the radiographs' pixels.</li>
    <li>Press <strong>Measure</strong>. The first visit takes a minute or two on
    a large scan, for the scanner's axis is found first.</li>
  </ol>
  <figure class="plate">
    <img src="../assets/radiographs.png" alt="A window with a list of three visits after 9.5, 30 and 60 days with strains of 0.398, 1.199 and 2.000 per cent. To the right, eight bars of nearly equal length show how much each piece of the specimen stretched at the third visit, over a table of heights and a report.">
    <figcaption>
      <b>A simulated specimen, stretched by 0.4, 1.2 and 2 per cent.</b>
      The bars are drawn to one scale for all visits, so choosing another visit
      shows how much more it stretched.
    </figcaption>
  </figure>
  <p>
    The Plot panel draws the strain against time, force or visit.
    <strong>Save Table</strong> writes every visit and every height as a
    <code>.csv</code> file. All of it is saved with the project.
  </p>

  <h2>What is measured, and what is not</h2>
  <ul>
    <li><strong>One figure for the specimen's length</strong>, along its middle,
    and the movement at each of a few heights. Two shadows do not show what
    happened at a point inside. For that, both states have to be scanned
    (Chapter 20).</li>
    <li>If the specimen bent, one side stretched more than the other. The report
    says by how much the strain changes across it.</li>
    <li>Twisting is not told, and a stretch of ten per cent or more is mostly
    refused.</li>
  </ul>

  <h2>How far to trust it</h2>
  <ul>
    <li>The scan's own radiographs are measured as if they were a visit. Nothing
    had stretched yet, so what they read is taken off, and how much they scatter
    is <strong>the least</strong> a reading is uncertain by. On the metal bar that
    was 0.006 per cent. Taking the specimen out and putting it back weeks later adds
    to it, by how much is not known.</li>
    <li>To learn it for your own scanner, take the specimen out and back once
    before the load is hung, and add that as a visit. It should read
    nothing.</li>
    <li>If the scan's own radiographs read more than 0.1 per cent, nothing is
    measured. The voxel size is then usually wrong.</li>
    <li>A visit is refused where too little shows how the specimen moved along
    its length. The shadow of a smooth bar fits perfectly wherever along it one
    lays it, so a good fit alone means nothing.</li>
    <li>Radiographs of another specimen, or a scan that is not the one these
    radiographs made, are refused.</li>
  </ul>

  {nav}
</main>
"""

# ======================================================== appendix ===
appendix_body = """
<main class="chapter">
  <p class="kicker">Appendix</p>
  <h1 id="glossary">Glossary</h1>
  <p class="lede">
    Terms as this manual uses them. Where SurView's own screens use a
    different word for the same idea, that word is given alongside it.
  </p>

  <dl class="glossary">
    <dt>Reference image</dt>
    <dd>The photograph taken before deformation. Every displacement in a
    run is measured relative to it.</dd>

    <dt>Target image</dt>
    <dd>A photograph taken after some deformation has occurred, compared
    against the reference (or, after reference updating, against a
    previous target) to measure movement.</dd>

    <dt>Subset</dt>
    <dd>The small patch of pixels around one measurement point that is
    matched between the reference and the target. Its size is the subset
    radius.</dd>

    <dt>Grid step</dt>
    <dd>The spacing, in pixels, between neighboring measurement points.</dd>

    <dt>Correlation coefficient (ZNCC)</dt>
    <dd>A number stating how closely a candidate match in the target
    resembles the original subset in the reference. A measure of matching
    confidence, not of physical correctness.</dd>

    <dt>Ground</dt>
    <dd>Part of the scene that did not move between two sessions, such as
    the bench or a fixture, marked on the reference so that a target from
    the second session can be aligned on it. Not measured.</dd>

    <dt>Known length</dt>
    <dd>Two points whose distance did not change between two sessions,
    such as the ends of a scale bar. Where no ground is marked, the
    camera's scale is taken from it.</dd>
    <dt>Perspective (camera tilted)</dt>
    <dd>A camera move between two sessions that includes a tilt, fitted
      as a homography on stationary ground, so the camera's scale varies
      across the picture. Chapter 14.</dd>

    <dt>Displacement field</dt>
    <dd>The measured movement, in pixels, at every point of the grid.</dd>

    <dt>Strain</dt>
    <dd>Local stretching or shearing, fitted from the displacements of
    neighboring points rather than measured directly at any one point.
    Reported in three common forms: Cauchy (small-strain), Green-Lagrange,
    and Euler-Almansi, which agree closely at small deformations and
    diverge at large ones.</dd>

    <dt>Region of interest (ROI)</dt>
    <dd>The boundary restricting where measurement points are placed,
    drawn by hand or proposed by automatic segmentation of the speckle
    quality. May exclude one or more holes: places inside the outer
    boundary that are not to be measured.</dd>

    <dt>Sequence</dt>
    <dd>A reference image plus an ordered series of target images, making
    up one loading test.</dd>

    <dt>Reference updating (re-anchoring)</dt>
    <dd>Switching a sequence's comparison from the original reference to
    a more recent frame, once too little of the field still correlates
    against the original. Off by default.</dd>

    <dt>Recovery pass ("Points that failed" in the Analysis panel)</dt>
    <dd>A second attempt at points the first correlation could not measure
    well, seeded with a displacement fitted from nearby reliable points
    and then fully re-solved. On by default; never accepts an answer worse
    than the one it would replace.</dd>

    <dt>Noise floor (sigma)</dt>
    <dd>The finest displacement a given subset's own speckle quality could
    resolve against the camera's sensor noise. A lower bound, computed
    from the reference image alone.</dd>

    <dt>Expected error</dt>
    <dd>How far off a point may be, from how much the parts of its subset
    disagree. Unlike the noise floor it also sees a pattern that changed. Strain has
    one too, from the points it was fitted to.</dd>

    <dt>Match conditioning (beta)</dt>
    <dd>How sharply the matching cost rises around the solution actually
    found for one point. Meaningful only within a single run.</dd>

    <dt>Clipped share of subset</dt>
    <dd>How much of a point's reference subset sits at the darkest or
    brightest value the image holds, where the camera recorded no pattern.
    More than half is reported as a warning.</dd>

    <dt>Virtual extensometer</dt>
    <dd>Two points placed on the measured field whose changing distance
    apart is plotted against frame, standing in for a physical clip
    gauge.</dd>
  </dl>

  <h1 id="on-screen">Where to find it on screen</h1>
  <table class="data">
    <thead><tr><th>To do this</th><th>Look here</th></tr></thead>
    <tbody>
      <tr><td>Import the reference or target images</td><td>File menu or toolbar: <strong>Import Reference Image</strong>, <strong>Import Target Image(s)</strong></td></tr>
      <tr><td>Draw or auto-detect a region</td><td>Analysis menu or toolbar: <strong>Add to Region</strong> (rectangle, ellipse or polygon), <strong>Auto-detect ROI</strong></td></tr>
      <tr><td>Cut a hole out of a region</td><td>Analysis menu or toolbar: <strong>Cut from Region</strong> (needs a region first)</td></tr>
      <tr><td>Take one shape out of the region</td><td>Select it in the project list, then Analysis &gt; <strong>Remove Shape</strong></td></tr>
      <tr><td>Choose the solver, subset, grid step, strain settings</td><td><strong>Analysis</strong> panel</td></tr>
      <tr><td>Turn reference updating on and see its cost</td><td><strong>Analysis</strong> panel, "Reference" group</td></tr>
      <tr><td>Turn the recovery pass on and adjust it</td><td><strong>Analysis</strong> panel, "Points that failed" group</td></tr>
      <tr><td>Choose the settings a new project starts from</td><td>File menu: <strong>Settings</strong></td></tr>
      <tr><td>Leave cuts out of the subsets beside them, and the least share kept</td><td>Analysis panel, <strong>Correlation</strong> section</td></tr>
      <tr><td>Leave out where paint came off or a stain appeared</td><td>Analysis panel, <strong>Correlation</strong> section</td></tr>
      <tr><td>Follow stains with soft edges, bleaching and shade</td><td>Analysis panel, <strong>Correlation</strong> section</td></tr>
      <tr><td>Start or stop measuring</td><td>Analysis menu or toolbar: <strong>Run Correlation</strong>, <strong>Stop</strong></td></tr>
      <tr><td>Read a value at one point of the field</td><td><strong>Point</strong> panel; hover the field, click to pin</td></tr>
      <tr><td>Switch between displacement, strain, and reliability channels</td><td>"Color by" above the field</td></tr>
      <tr><td>Choose other colors for a map</td><td>The strip of colors beside "Color by". The choice stays with that map</td></tr>
      <tr><td>Compare frames, or a prediction, on one scale</td><td>The button beside the colors: <strong>Over All Frames</strong>, or <strong>Set the Range</strong>. What lies beyond a set range has a color of its own, named under the selector</td></tr>
      <tr><td>Go through the frames</td><td>View menu or toolbar: <strong>First</strong>, <strong>Previous</strong>, <strong>Play</strong>, <strong>Next</strong>, <strong>Last</strong></td></tr>
      <tr><td>Save the picture with its map and scale</td><td>File menu or toolbar: <strong>Save Picture</strong></td></tr>
      <tr><td>Make a map ready for an article, with its width, letters and resolution chosen and a preview</td><td>File menu: <strong>Picture for an Article</strong></td></tr>
      <tr><td>Take the subset radius from a pattern planned in PatternFab, and be told whether its goal was met</td><td>File menu: <strong>Open Measurement Goal</strong></td></tr>
      <tr><td>See which way each point moved</td><td><strong>Arrows</strong>, beside "Color by"; the line under it gives their drawing scale</td></tr>
      <tr><td>See which measured points carry a caution, and how many</td><td>Field bar over the image: <strong>Cautions</strong></td></tr>
      <tr><td>Run the measurement</td><td>Analysis menu or toolbar: <strong>Run Correlation</strong> (F5)</td></tr>
      <tr><td>Bring the whole image back after zooming</td><td>View menu: <strong>Fit Image to Window</strong> (Ctrl+0)</td></tr>
      <tr><td>Place a virtual extensometer</td><td>Analysis menu or toolbar: <strong>Extensometer</strong>, then two clicks on the specimen</td></tr>
      <tr><td>Plot the map on screen along a line</td><td>Analysis menu or toolbar: <strong>Line Probe</strong>, then two clicks on the specimen</td></tr>
      <tr><td>Plot a quantity against frame</td><td><strong>Plot</strong> panel</td></tr>
      <tr><td>See provenance for an imported image</td><td><strong>Record</strong> panel</td></tr>
      <tr><td>Export a field</td><td>File menu: <code>.vtu</code> for ParaView and FreeCAD, or <code>.csv</code>. A sequence also gets a <code>.pvd</code> that opens every frame as one animation</td></tr>
      <tr><td>Say what force each frame was taken at</td><td><strong>Analysis</strong> panel, "Frame forces" group</td></tr>
      <tr><td>Give the exported field a scale in millimeters</td><td><strong>Analysis</strong> panel, "Scale and landmarks" group: <strong>Mark Known Length</strong>, then type its real length</td></tr>
      <tr><td>Take that scale from printed code markers on the specimen</td><td><strong>Analysis</strong> panel, "Scale and landmarks" group: type the side of their black square under "Or code marker side". Every sharp marker that is not on ground is measured and the mean taken; the note says how far they agree. Measure a printed one, since many printers fit the page and change its size.</td></tr>
      <tr><td>Name places to lay the field over the part by</td><td><strong>Analysis</strong> panel, "Scale and landmarks" group: <strong>Mark Landmark</strong>. For scans, the same button in <strong>Measure Inside a Specimen</strong></td></tr>
      <tr><td>Say when each frame was taken</td><td><strong>Analysis</strong> panel, "Frame times" group</td></tr>
      <tr><td>Measure a target photographed after the camera moved</td><td><strong>Analysis</strong> panel, "Reference" group: <strong>Reference and target from separate sessions</strong></td></tr>
      <tr><td>Fit a camera that also tilted between the sessions</td><td><strong>Analysis</strong> panel, "Reference" group: <strong>Camera tilted between the sessions (perspective)</strong></td></tr>
      <tr><td>Mark ground that did not move between the sessions</td><td>Analysis menu or toolbar: <strong>Mark Ground</strong> (rectangle, ellipse or polygon; with the switch above on)</td></tr>
      <tr><td>See the reference and a target one over the other</td><td>Analysis menu: <strong>Flip Between Photographs</strong></td></tr>
      <tr><td>Align on printed code markers, where the bench is bare</td><td>Analysis menu or toolbar: <strong>Mark Ground</strong> menu, <strong>Mark Code Markers as Ground</strong></td></tr>
      <tr><td>Mark a length that did not change, where there is no ground</td><td>Analysis menu or toolbar: <strong>Mark Ground</strong> menu, <strong>Mark Known Length</strong>, then two clicks</td></tr>
    </tbody>
  </table>

  <h1 id="not-yet">What is not in this manual yet</h1>
  <p>
    Written up only where the screen it describes actually exists, this
    manual is necessarily behind SurView's own roadmap. As of this
    writing, the following are real, tracked work that simply has not
    landed:
  </p>
  <ul>
    <li>A curved specimen seen from all round, with one camera: for now only what
    one photograph shows is measured.</li>
  </ul>
  <p>
    See <a href="https://github.com/katalystnord/SurView/blob/main/ROADMAP.md">ROADMAP.md</a>
    for the current state of each. This manual will gain a chapter for
    each one as it ships.
  </p>

  {nav}
</main>
"""

print("all bodies staged")

# ============================================================== assembly ===
pages = [
    ("index",                          "Front matter",
     "Digital image correlation, measured carefully",
     "Who this manual is for, how it is organized, and what is not written yet.",
     index_body, None),
    ("part-1-what-dic-measures",       "Part I: What DIC measures",
     "Part I. What DIC measures - The SurView DIC Manual",
     "Two photographs, a speckle pattern, and what a correlation actually measures. Why strain is fitted, not measured, and why an unmeasured point must never look like a zero.",
     part1_body, "index"),
    ("part-2-running-a-measurement",   "Part II: Running a measurement",
     "Part II. Running a measurement - The SurView DIC Manual",
     "Regions and holes, frame order, reference updating, and the second pass that recovers points the first solve could not measure.",
     part2_body, "part-1-what-dic-measures"),
    ("part-3-how-much-to-trust-it",    "Part III: How much to trust it",
     "Part III. How much to trust it - The SurView DIC Manual",
     "Noise floor and match conditioning: different questions about reliability, and a five-question checklist for reading any DIC field critically.",
     part3_body, "part-2-running-a-measurement"),
    ("part-4-beyond-one-field",        "Part IV: Beyond one field",
     "Part IV. Beyond one field - The SurView DIC Manual",
     "Reading a whole sequence as a curve with a virtual extensometer, what a result has to carry with it once it leaves the application, and measuring a target photographed after the camera moved.",
     part4_body, "part-3-how-much-to-trust-it"),
    ("part-5-practice",                "Part V: Practice",
     "Part V. Practice - The SurView DIC Manual",
     "Speckling a specimen, choosing subset radius and grid step, and lighting a rig for digital image correlation.",
     part5_body, "part-4-beyond-one-field"),
    ("appendix",                       "Appendix",
     "Appendix - The SurView DIC Manual",
     "Glossary, where to find each task on screen, and what this manual does not cover yet.",
     appendix_body, "part-5-practice"),
]

for i, (slug, navlabel, title, desc, body, current_key) in enumerate(pages):
    prev = None
    nxt = None
    if i > 0:
        pslug, plabel = pages[i-1][0], pages[i-1][1]
        prev = (f"{pslug}.html", plabel)
    if i < len(pages) - 1:
        nslug, nlabel = pages[i+1][0], pages[i+1][1]
        nxt = (f"{nslug}.html", nlabel)
    nav_html = chapter_nav(prev, nxt)
    # A chapter added after the end of its part has no layout, and no page of its own in print.
    assert body.rstrip().endswith("</main>"), f"{slug}: something stands after its </main>"
    filled = body.replace("{nav}", nav_html)
    filled = filled.replace("VERSION_TOKEN", VERSION).replace("VERSION_DATE_TOKEN", VERSION_DATE)
    full = page(title, desc, slug, filled)
    with open(OUT + slug + ".html", "w", encoding="utf-8") as f:
        f.write(full)
    print("wrote", slug, len(full), "bytes")


# ============================================== print / PDF rendering ===
# A single continuous document: title page, printed contents, then every
# chapter in reading order. Deliberately NOT the web pages with a print
# stylesheet bolted on - the web layout is a sticky header and a sticky
# sidebar, and neither paginates. This shares the chapter BODIES and nothing
# else, which is the only part that must not drift.

PRINT_STYLE = """
@page {
  size: A4;
  margin: 22mm 20mm 20mm 20mm;
  @bottom-center { content: counter(page); font-family: Inter, sans-serif; font-size: 9pt; color: #55616d; }
}
@page :first { margin: 0; @bottom-center { content: ""; } }

:root {
  --text: #131a21; --text-dim: #55616d; --border: #d8e0e8;
  --accent: #1a6fb5; --accent-strong: #14568c; --accent-soft: #eef4fa;
  --hot: #b8461a; --code-bg: #f3f6f9; --dark: #0f1720;
}
* { box-sizing: border-box; }
body {
  margin: 0; color: var(--text); background: #fff;
  font-family: Inter, -apple-system, "Segoe UI", Roboto, Helvetica, Arial, sans-serif;
  font-size: 10.5pt; line-height: 1.55;
  -webkit-print-color-adjust: exact; print-color-adjust: exact;
}
a { color: var(--accent-strong); text-decoration: none; }
code { font-family: "SF Mono", Menlo, Consolas, monospace; background: var(--code-bg); padding: 0.05em 0.3em; border-radius: 3px; font-size: 0.92em; }

/* ---- title page ---- */
.cover {
  height: 297mm; padding: 45mm 22mm 20mm; background: var(--dark); color: #eef3f7;
  break-after: page; page-break-after: always; position: relative;
}
.cover h1 { font-size: 30pt; line-height: 1.12; margin: 0 0 10mm; letter-spacing: -0.01em; font-weight: 800; }
.cover .sub { font-size: 13pt; color: #a7b4c0; margin: 0 0 22mm; max-width: 130mm; line-height: 1.5; }
.cover .meta { position: absolute; bottom: 24mm; left: 22mm; right: 22mm; font-size: 10pt; color: #a7b4c0; }
.cover .meta strong { color: #eef3f7; }
.cover .ver { display: inline-block; border: 1px solid #4aa3e0; color: #8ccbf2; border-radius: 999px; padding: 3mm 7mm; font-size: 10pt; font-weight: 700; margin-bottom: 10mm; }

/* ---- printed contents ---- */
.contents { break-after: page; page-break-after: always; }
.contents h2 { font-size: 17pt; margin: 0 0 8mm; }
.contents .part { font-size: 8.5pt; text-transform: uppercase; letter-spacing: 0.07em; font-weight: 800; color: var(--accent-strong); margin: 7mm 0 2.5mm; }
.contents ol { list-style: none; margin: 0; padding: 0; }
.contents li { margin: 0 0 1.8mm; font-size: 10.5pt; }
.contents li a { color: var(--text); }
.contents li a::after { content: " . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . . ." ; color: var(--border); }
.contents li .pg { float: right; color: var(--text-dim); font-size: 9.5pt; }

/* ---- chapters ---- */
.part-body { break-before: page; page-break-before: always; }
.part-body:first-of-type { break-before: auto; page-break-before: auto; }
.kicker { color: var(--accent-strong); font-weight: 800; text-transform: uppercase; letter-spacing: 0.06em; font-size: 8pt; margin: 0 0 3mm; }
h1 { font-size: 19pt; margin: 0 0 3mm; letter-spacing: -0.005em; break-after: avoid; page-break-after: avoid; }
h1:not(:first-of-type) { break-before: page; page-break-before: always; margin-top: 0; }
.lede { color: var(--text-dim); font-size: 11.5pt; margin: 0 0 7mm; max-width: 150mm; }
h2 { font-size: 13pt; margin: 8mm 0 2.5mm; break-after: avoid; page-break-after: avoid; }
h3 { font-size: 11pt; margin: 6mm 0 2mm; break-after: avoid; page-break-after: avoid; }
p { margin: 0 0 3.2mm; orphans: 3; widows: 3; }
ul, ol { margin: 0 0 3.5mm; padding-left: 6mm; }
li { margin: 0 0 1.8mm; orphans: 2; widows: 2; }

.callout { border-left: 2.5pt solid var(--accent); background: var(--accent-soft); padding: 4mm 6mm; margin: 5mm 0; break-inside: avoid; page-break-inside: avoid; }
.callout p:last-child { margin-bottom: 0; }
.callout .callout-label { font-weight: 800; font-size: 8pt; text-transform: uppercase; letter-spacing: 0.05em; color: var(--accent-strong); margin: 0 0 1.5mm; }
.callout.warn { border-left-color: var(--hot); background: #fdf1ec; }
.callout.warn .callout-label { color: var(--hot); }

figure.plate { margin: 6mm 0; break-inside: avoid; page-break-inside: avoid; }
figure.plate img { display: block; width: 100%; border: 0.5pt solid var(--border); border-radius: 2mm; }
figure.plate.tight img { max-width: 90mm; }
figure.plate figcaption { font-size: 9pt; color: var(--text-dim); margin-top: 2mm; line-height: 1.45; }
figure.plate figcaption b { color: var(--text); }

table.data { border-collapse: collapse; margin: 4mm 0 6mm; font-size: 9.5pt; width: 100%; break-inside: avoid; page-break-inside: avoid; }
table.data th, table.data td { border: 0.5pt solid var(--border); padding: 2mm 3mm; text-align: left; }
table.data th { background: var(--code-bg); font-weight: 700; }
table.data td.num, table.data th.num { text-align: right; font-family: "SF Mono", Menlo, Consolas, monospace; }

dl.glossary dt { font-weight: 800; margin-top: 4mm; break-after: avoid; page-break-after: avoid; }
dl.glossary dd { margin: 1mm 0 0; color: var(--text-dim); }
.status-note { font-size: 9.5pt; color: var(--text-dim); border: 0.5pt dashed var(--border); border-radius: 2mm; padding: 3.5mm 5mm; margin: 5mm 0; break-inside: avoid; }
.cite-box { border: 0.5pt solid var(--border); border-radius: 2mm; padding: 4mm 5mm; margin: 5mm 0; break-inside: avoid; }
.cite-box .cite-text { font-family: "SF Mono", Menlo, Consolas, monospace; font-size: 9pt; background: var(--code-bg); padding: 3mm 4mm; border-radius: 1.5mm; }
.version-chip, .pdf-link, .chapter-nav, .book-toc { display: none !important; }
"""


REFERENCE_ENTRIES = [
    ("glossary", "Glossary"),
    ("on-screen", "Where to find it on screen"),
    ("not-yet", "What is not in this manual yet"),
]


def print_document(page_map=None):
    """One continuous HTML document, print-styled, ready for Chrome to render.

    `page_map` maps a chapter title to the printed page it starts on. It is
    absent on the first pass, because the page a chapter lands on is not
    knowable until the document has been laid out once: Chrome does not
    implement target-counter(), so the numbers are read back off the rendered
    PDF and the document is built a second time. A reference manual wants real
    page numbers - a passage cited as "p. 12" has to be on page 12.
    """
    def pg(title):
        if not page_map or title not in page_map:
            return ''
        return f'<span class="pg">{page_map[title]}</span>'

    toc = ['<div class="contents"><h2>Contents</h2>']
    for slug, label, chapters in PARTS:
        if chapters is None:
            continue
        toc.append(f'<div class="part">{label}</div><ol>')
        for csl, ctitle in chapters:
            toc.append(f'<li>{pg(ctitle)}<a href="#{csl}">{ctitle}</a></li>')
        toc.append('</ol>')
    toc.append('<div class="part">Reference</div><ol>')
    for anchor, ctitle in REFERENCE_ENTRIES:
        toc.append(f'<li>{pg(ctitle)}<a href="#{anchor}">{ctitle}</a></li>')
    toc.append('</ol>')
    toc.append('</div>')

    cover = f"""<div class="cover">
  <div class="ver">Version {VERSION}</div>
  <h1>Digital image correlation,<br>measured carefully</h1>
  <p class="sub">
    What a DIC measurement actually is, what it can and cannot tell you,
    and how to run one that holds up. The manual for SurView DIC.
  </p>
  <div class="meta">
    <strong>SurView DIC</strong> &middot; version {VERSION} &middot; {VERSION_DATE}<br>
    A Katalyst Nord project. Free and open source, LGPL-2.1-or-later.<br>
    github.com/katalystnord/SurView
  </div>
</div>"""

    # Chapter bodies, stripped of the things that only mean something on the web.
    bodies = []
    for slug, navlabel, title, desc, body, _prev in pages:
        if slug == "index":
            continue          # the cover and contents replace the front matter
        filled = body.replace("{nav}", "")
        filled = filled.replace("VERSION_TOKEN", VERSION).replace("VERSION_DATE_TOKEN", VERSION_DATE)
        # relative asset paths differ: the print doc sits in the same folder
        filled = filled.replace('src="../assets/', 'src="../assets/')
        filled = filled.replace('<main class="chapter">', '<div class="part-body">')
        filled = filled.replace('</main>', '</div>')
        bodies.append(filled)

    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>The SurView DIC Manual {VERSION}</title>
<link href="https://fonts.googleapis.com/css2?family=Inter:wght@400;500;600;700;800&display=swap" rel="stylesheet">
<style>{PRINT_STYLE}</style>
</head>
<body>
{cover}
{"".join(toc)}
{"".join(bodies)}
</body>
</html>
"""


def build_pdf(print_path, pdf_path):
    """Render the print document to PDF with whatever Chrome is on PATH."""
    for exe in ("google-chrome", "chromium", "chromium-browser", "google-chrome-stable"):
        chrome = shutil.which(exe)
        if chrome:
            break
    else:
        print("no Chrome or Chromium on PATH: wrote print HTML only, PDF not built")
        return False

    cmd = [chrome, "--headless", "--disable-gpu", "--no-sandbox",
           "--no-pdf-header-footer",
           f"--print-to-pdf={pdf_path}",
           "file://" + print_path]
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
    if not os.path.exists(pdf_path):
        print("PDF not produced:", result.stderr[-400:])
        return False
    print("wrote", os.path.basename(pdf_path), os.path.getsize(pdf_path), "bytes")
    return True


def read_back_page_numbers(pdf_path):
    """Which printed page each chapter and reference section starts on.

    Read out of the rendered PDF with pdftotext, one page at a time, by
    looking for the chapter's own heading text. Matched on a normalized,
    space-collapsed form because the PDF's extracted text breaks lines
    wherever the layout did, and only the FIRST page a heading appears on
    counts - a chapter mentioned again later must not move its own entry.
    """
    if not shutil.which("pdftotext"):
        print("no pdftotext: contents will have no page numbers")
        return None

    wanted = []
    for slug, label, chapters in PARTS:
        if chapters:
            wanted.extend(t for _, t in chapters)
    wanted.extend(t for _, t in REFERENCE_ENTRIES)

    def norm(text):
        return re.sub(r"\s+", " ", text).strip().lower()

    found = {}
    pages = int(subprocess.run(["pdfinfo", pdf_path], capture_output=True, text=True)
                .stdout.split("Pages:")[1].split()[0])
    for page in range(1, pages + 1):
        out = subprocess.run(["pdftotext", "-f", str(page), "-l", str(page),
                              pdf_path, "-"], capture_output=True, text=True).stdout
        flat = norm(out)

        # ⚑ SKIP THE CONTENTS PAGES. They list every chapter title, so
        # without this the first page each title appears on is the contents
        # itself and every entry reads the same number. Found by rendering it
        # and reading the page: all eighteen said "2".
        if flat.startswith("contents"):
            continue

        for title in wanted:
            if title in found:
                continue
            # A chapter starts a page of its own, so its heading is at the
            # top. Requiring that, rather than anywhere on the page, keeps a
            # passing mention of one chapter inside another from claiming it.
            if norm(title) in flat[:300]:
                found[title] = page
    missing = [t for t in wanted if t not in found]
    if missing:
        print("page numbers not found for:", ", ".join(missing))
    return found


print_path = OUT + "surview-dic-manual.print.html"
pdf_path = OUT + "surview-dic-manual.pdf"

with open(print_path, "w", encoding="utf-8") as f:
    f.write(print_document())
print("wrote surview-dic-manual.print.html")

if "--pdf" in sys.argv:
    # Pass one lays the document out so the page numbers exist to be read.
    if build_pdf(print_path, pdf_path):
        page_map = read_back_page_numbers(pdf_path)
        if page_map:
            with open(print_path, "w", encoding="utf-8") as f:
                f.write(print_document(page_map))
            # Pass two carries the numbers. Contents length is unchanged by
            # adding them, so the numbers it states stay the true ones.
            build_pdf(print_path, pdf_path)
            print("contents carries page numbers for", len(page_map), "sections")
