# The Windows app icon: a tracker pattern in three colours (charcoal, amber,
# teal). Columns of note / instrument / effect cells, the cursor row lit.
# python3 make_tracker_icon.py, then rsvg-convert each SVG to PNG (see below).

BG, AMBER, TEAL = "#1C1E24", "#FFB21E", "#2EC4B6"


def icon(fname, rows, size=1024):
    els = []

    def rect(x, y, w, h, fill, r=0):
        els.append(f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{r:.1f}" fill="{fill}"/>')

    pad = size * 0.035
    rect(pad, pad, size - 2 * pad, size - 2 * pad, BG, size * 0.18)

    # The pattern area
    left, right = size * 0.15, size * 0.85
    top, bottom = size * 0.16, size * 0.84
    rowH = (bottom - top) / rows
    cellH = rowH * 0.56
    # Columns: note (3 cells), instrument (2), effect (3), as in "C-4 01 A08"
    columns = [(0.00, 0.36, AMBER), (0.43, 0.20, TEAL), (0.70, 0.30, AMBER)]
    width = right - left
    cursor = rows // 2
    # Which rows have a note: a simple pattern of hits
    hits = {0: (1, 1, 1), 2: (1, 1, 0), 3: (0, 0, 1), 4: (1, 1, 1), 6: (1, 0, 1), 7: (0, 1, 0), 8: (1, 1, 1), 10: (1, 1, 0), 11: (0, 0, 1)}
    for row in range(rows):
        y = top + row * rowH + (rowH - cellH) / 2
        if row == cursor:
            # The cursor row: a teal bar with the cells cut out in charcoal
            rect(left - size * 0.04, top + row * rowH + rowH * 0.06, width + size * 0.08, rowH * 0.88, TEAL, rowH * 0.18)
            for start, span, _ in columns:
                rect(left + start * width, y, span * width, cellH, BG, cellH * 0.25)
            continue
        on = hits.get(row % 12, (0, 0, 0))
        for (start, span, colour), lit in zip(columns, on):
            if lit:
                rect(left + start * width, y, span * width, cellH, colour, cellH * 0.25)
            else:
                # An empty cell: a short dash in the column
                rect(left + start * width, y + cellH * 0.38, span * width * 0.35, cellH * 0.24, colour if colour == TEAL else AMBER, cellH * 0.12)

    open(fname, "w").write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 {size} {size}">{"".join(els)}</svg>')


icon("SampleWorks-tracker.svg", 9)        # 1024 / 512 / 256
icon("SampleWorks-tracker-small.svg", 5)  # 16-48 px: fewer, bigger rows
# rsvg-convert -w 1024 -h 1024 SampleWorks-tracker.svg -o SampleWorks-tracker.png
# rsvg-convert -w 256 -h 256 SampleWorks-tracker-small.svg -o SampleWorks-tracker-small.png
