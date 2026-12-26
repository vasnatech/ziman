# Charts

Status: **built, 2026-11-20; grown 2026-12-24** (§6) to draw what the first desktop application
on this toolkit had to draw for itself, **and again the same day** (§7): a look as a value, a focus
ring clear of a row's name, and a range's own words; **and on 2026-12-25** (§8): a line that curves
as `recharts`' `type="monotone"` does, and a reading worded its own way; and later the same day
(§9): stacked bars, a number axis, and two more dot looks; **and on 2026-12-26** (§10): a stack
rounded by its series as a bare `stackId` rounds one, a band's words, and no dot at the cursor. §4's shape is what shipped, unchanged: `lib/graphics/chart.zm`
(F332, the drawing) and `controls.ChartView` (F333, the widget, its keyboard and what §3 says a
reader is told), each with a gallery demo. This is how **P1** of
[the health-record port](health-record-port.md) §4.2 was answered -- build the layer, rather than
port the twelve views without it.

## 1. What is actually needed, measured

Eleven files, one library (`recharts`). Counted by component across all of them:

| | |
|---|---|
| Line charts | `LineChart` 35, `Line` 32 |
| Bar charts | `BarChart` 31, `Bar` 30 |
| Both on one | `ComposedChart` 6 |
| Axes / grid | `XAxis` 43, `YAxis` 39, `CartesianGrid` 39 |
| Hover readout | `Tooltip` 40 |
| **Shaded bands** | `ReferenceArea` 11 |
| Per-point colour | `Cell` 7 |
| Legend | 9 |
| Pie, area, scatter, radar, brush | **none** |

**Two marks, not a grammar of graphics.** Line and bar, and a chart that has both. Nothing in the
target needs a pie, an area, a scatter or a radar, so building a general plotting grammar would be
building the hardest thing for nobody -- the same conclusion the catalogue measurement reached
about plural rules.

Two details that are easy to get wrong by assuming:

- **The x axis is categorical, not a time axis.** Every one is `dataKey="date"`: evenly spaced
  points carrying date labels. A continuous time axis -- irregular spacing, tick selection, zoom --
  is not needed and is most of the work in a charting library.
- **The bands are horizontal.** `<ReferenceArea y1={low} y2={high} />`: a shaded range drawn behind
  the data. This is the one feature that is not decoration -- a reading is meaningful against a
  range, and a chart that drew the line and left the range out has shown the number and hidden the
  meaning.

## 2. Two layers, because a chart has to leave the screen

**`lib/graphics/chart.zm` turns data and a box into a scene.** No window, no pointer, no state: a
chart is a drawing, and this layer draws it.

**`lib/ui/` wraps that in a widget**, which adds the hover readout and the accessibility.

The split is not tidiness. `lib/graphics` already has a PDF backend and a raster backend, and this
library exports thirteen formats; **a chart that existed only as a widget could not go in an
exported report**, and the export is where a chart is most often actually read. Drawing to a scene
gets PDF and PNG for nothing.

## 3. What a reader is told, which is the part nobody builds

A chart is the one thing in a window that a screen reader cannot read at all. The usual answers are
a text summary (which is a guess at what matters) or nothing (which is most of the web).

**The chart's accessible form is its table.** `controls.Table` already holds `Value`, already
spells a number or a date in a locale, already sorts, and a reader already knows how to walk one.
A chart and the table of the same data are the same `[[Value]]`, so the chart publishes rows rather
than inventing a vocabulary -- and the data a reader hears cannot drift from the data drawn,
because there is one of it.

This also answers "is a chart focusable": **yes**, unlike a card or a screen. It carries
information that is reachable no other way, so it is a tab stop and its rows are what it announces.

## 4. The shape

```ziman
// lib/graphics/chart.zm
pub enum Mark { Line  Bars }
pub struct Series { name: string  mark: Mark  points: [float]  ink: Color }
pub struct Band   { from: float  to: float  ink: Color }   // horizontal, behind everything
pub struct Chart  { labels: [string]  series: [Series]  bands: [Band] }

pub fn chart_scene(c: Chart, box: Rect, style: ChartStyle) -> scene.Scene
```

- **Points are `[float]` against `labels`, not pairs.** The axis is categorical, so a point's x is
  its index; a series with a different length than the labels is a caller error worth catching
  rather than a case worth supporting.
- **A band is behind everything**, which is what makes it a band and not a series.
- **The y range is computed from the data and the bands together.** A band outside the data's range
  that got clipped would silently redraw the chart's meaning -- a reading inside a normal range,
  drawn as though the range were not there.
- **The x labels thin themselves when they would collide** (`labels_shown`, added 2026-12-23):
  every label when they fit, otherwise the last and every `k`th before it, `k` the smallest step at
  which each drawn label clears the next by half an em -- `recharts`' default
  `interval="preserveEnd"`, kept evenly spaced. It measures with `ChartStyle.text_width`, a
  function rather than a font for the reason `widget.FaceMetrics` is one. **No `interval` option**:
  the box is known only when the chart is drawn, so a caller choosing a step is guessing at a width
  it has not been given. Only the drawing thins; `labels`, and so the accessible table, keeps every
  one.
- **An x label is centred under its slot and held inside the plot** (`label_start`, 2026-12-23):
  it used to start at the slot's centre, so every date sat half its width right of its point and
  the last hung off the chart's edge. The first and last are pushed in to the plot's left and
  right, as charting libraries hold their end ticks -- the plot and not the whole box, because the
  box's only extra room is the y labels' gutter, where a date would read as one of the axis's
  numbers. The thinning is judged on these drawn boxes.

## 5. Not in scope

- **Pie, area, radar.** §1: nothing uses them. (A scatter on a categorical axis is `Mark.Dots`, §6.)
- **A time axis.** §1: every date axis in the target is categorical. (A *number* axis -- an age in
  years -- is §9.)
- **Zoom, brush, pan, animation.** Nothing uses them, and animation wants a clock the library does
  not have.
- **Bars grouped side by side.** Two bar series that do not share a stack still draw over each
  other at the slot's centre -- a second quantity is a line over the bars. (Stacks are §9; this said
  "no `stackId` appears in the target", which was wrong: three of its charts stack.)
- **Anything about any particular application.** A series has a name, a mark and numbers. What
  those numbers are is the caller's business.

## 6. Grown: what a chart of readings turned out to need (2026-12-24)

The first application to port twelve `recharts` views (health-record's desktop client) drew three
of them itself, in an app-local `ui/plot.zm` of 1,243 lines, because `chart.Series` was one
colour, solid, a value at every label, on an axis it chose. Its README listed the gaps as toolkit
candidates, and its list of tabs still to port wanted three more: a bar spanning two values, a colour
per point, small multiples over a band. **Every one of them is a general chart feature**, so the
library grew them -- as the whole of each, not plot.zm copied in, and with nothing named for the
application. Each is an **option**: a chart that asks for none of them draws the ops it drew
before, which the old tests and an op-for-op comparison of five charts against the previous build
both show. The one exception is a fix, below.

### The decisions

- **Orientation is a field, not a second chart** (`Orientation.Upright | Across`). Across, the
  categories go down the left with the gutter sized to the widest name (held to twelve ems, longer
  names cut with an ellipsis), the values along the bottom, bands become columns, and the row
  labels thin by height by the same last-and-every-`k`th rule as dates along the bottom.
- **A colour per point is a list beside the points** (`Series.inks`), shorter meaning "the series'
  own for the rest". It colours a bar or a dot; **a line stays one colour**, because a line is one
  thing -- a line whose points mean different things wants dots on it (`Series.dot`).
- **A third mark, `Dots`**: readings that are separate facts, where a line would draw a trend
  nobody measured. Still categorical: a scatter on a measured x axis stays out (§1).
- **Gaps are a mask, not `[Option<float>]`** (`Series.known`, built by `series_of`). `points: [float]`
  is public and read by callers today; changing its type would break every one of them for a
  feature most charts do not use. A point is read through `value_at`, which is what the drawing,
  the table and the card all do. A line **breaks** at a gap unless `bridge` says to step over it
  (`connectNulls`), because a line drawn through a missing week says the week was measured. **A
  reading with no neighbour is drawn as a dot, dots or no dots** -- the one change to an existing
  chart's ops, and a fix: a line of one point has no length, so a single reading used to draw
  nothing at all, the vanishing-bar defect again.
- **Dashes, widths, dot radii and rounded bar ends** are per series (`dash`, `width`, `dot`,
  `radius`): `recharts` sets them per `<Line>` and `<Bar>`, and so does a caller here.
- **A range bar is a bar with starts** (`Series.starts`, `range_series`), and **is not dragged to
  zero**: the zero rule exists because a bar's length is the quantity, and a span's length is not.
- **A domain is a floor, not a clip** (`Domain`, each end optional: `domain_of`, `domain_from(0)` for
  `[0, 'auto']`). Data or a band outside it stretches the axis, for the reason bands always did: a
  reading hidden by its own axis is a reading silently removed. `recharts` agrees by default
  (`allowDataOverflow={false}`).
- **Three kinds of ticks** (`Ticks`): `Even`, what this library has always drawn and still the
  default; `Nice`, `recharts-scale` ported; and `At(values)`, an axis ticked where the caller says.
  **`Nice` is a port in `decimal`, as `recharts` computes in `Decimal.js`** -- a first port in
  `float` disagreed on ranges such as -3 to -2.4 (`-2.7 / 0.15` is 18 in one and a hair under in
  the other). A number enters by its shortest printed form, as `new Decimal(n)` takes it. Whole
  data steps whole, as on the even axis; that is this library's counted-axis rule and
  `allowDecimals={false}` both.
- **Words for an axis are a function of the value** (`tick_words`), with a second for a reading
  where it is read out (`reading_words`: the card, the reader, the table), falling back to the
  first: an acuity axis ticked `At` the lines of an eye chart prints `20/40`, and so does its
  table. **The left gutter grows to the widest tick** when that would not fit -- which also fixes
  a five-digit even axis that used to run into the plot.
- **`Scale.Point`** puts the first reading on the plot's left edge and the last on its right --
  a line chart's own axis in `recharts` and d3. Bands stay the default, because bars need them.
- **`long_labels` and `sublabels`**: the long form of a label for the card and the reader (a whole
  date where the axis has room for the day), and a second row under the labels (the year where it
  changes), drawn where given and not thinned.
- **The cursor is drawn by the chart** (`chart_scene_at`): a shaded band behind a bar slot, a rule
  through a line's, and each line's and dot series' reading there drawn larger. A cursor a keyboard
  moves and nothing shows is a cursor only a screen reader can follow.

### In `controls`

- **`ChartView` is a list of its readings to a reader**: `Role.List`, a `ListItem` part per reading
  (`<name>/point/<i>`) named by `chart_point_said` ("Imaging, Count 1"), the cursor's selected and
  the control's `focus_part` -- the toolkit's roving focus, as a list's rows have it. It was
  `Role.Image`, which `widget.Role` itself says is not declarable: a picture with nothing inside.
  The parts are laid by `left_room` and `bottom_room`, the numbers `plot_box` draws with.
- **`hover` is kept apart from `at`**: a pointer that leaves takes its card with it, and the
  keyboard's cursor stays. Up and Down walk a chart lying across; Enter, Space, or a press and
  release on one reading open it (`ChartStep.opened`).
- **`chart_card_layer`** is `recharts`' `<Tooltip>`: the long label, then a line per series in the
  colour that reading is drawn in. Shown for the hovered reading, **or the cursor's while the chart
  has the focus** -- a card only a pointer can raise leaves a keyboard user without it. Beside the
  slot and never on it, so the pointer is never on the card it raised.
- **The table speaks the chart's words** (`chart_rows`): a long label, a reading in
  `reading_words`/`tick_words` when given, a range in `range_words` (low to high when not given,
  §7), a gap blank.

### Small multiples

**A grid of charts, and the grid is the caller's**: a chart has a box and a scene, and laying out
several is what a layout does. What a grid cannot do is make them comparable, since each chart
chooses its own axis -- so the library adds the one thing: `shared_domain(charts)`, the axis all
of them would choose together, to give each as its `domain`. With `Nice` ticks every panel ticks
the same values.

### What replaces what in the application's `ui/plot.zm`

| `plot.zm` | the library |
|---|---|
| `Shape.Across` / `Upright` / `Lines` | `Chart.orientation`, and a `Line` series with `Chart.scale: Scale.Point` |
| `Plot.inks` (a colour per bar) | `Series.inks` |
| `Run.values: [Option<float>]`, `connectNulls` stepping | `series_of`, `Series.known`, `Series.bridge` |
| `Run.dashed`, `Run.weight`, the `r: 2` dots | `Series.dash`, `Series.width`, `Series.dot` |
| `Plot.domain`, `Plot.band` | `Chart.domain` (`domain_of`), `Chart.bands` |
| `nice_ticks`, `fixed_ticks`, `format_step`, `calculate_step`, `ticks` | `Ticks.Nice`: `nice_ticks`, `fixed_ticks`, `format_step`, `ticks` |
| `Plot.tick` (`snellen_said`, `number_said`) | `Chart.tick_words`, `Chart.reading_words`, `number_words` |
| `Plot.whole` (`allowDecimals`) | automatic: whole data steps whole |
| `Plot.years` (second axis) | `Chart.sublabels` |
| `Plot.headings` | `Chart.long_labels` |
| `plot_box`, `slot_box`, `bar_box`, `point_x` | `plot_box`, `slot_box`, `bar_box`, `x_at` / `point_at` |
| `labels_kept`, `fitted` | `labels_shown` (both orientations), the ellipsis across |
| radius 3 on the bar's far end | `Series.radius` |
| the tooltip's cursor band / rule and `activeDot` | `chart_scene_at` |
| `Charts`, `cursor`, `step`, `plot_input`, `part_under`, `slot_named` | `ChartView.at` / `hover` / `armed`, `chart_input`, `ChartStep.opened`, `chart_slot_at` |
| `chart_widget` with a part per slot | `controls.chart_widget`, `chart_point_name` |
| `Plot.said` (a reader's words per slot) | `chart_point_said`, from the labels and the chart's words |
| `shown_in`, `card_lines`, `card_layer` | `chart_shown`, `chart_card_lines`, `chart_card_layer` |

**Left with the application, deliberately:** the look's *values* -- `recharts`' own greys, the
`#E5EEE4` card edge -- which since §7 it states as a `ChartStyle` rather than by repainting; a
breakdown growing 22 points a bar (`tall` is the caller's layout); the wheel scrolling the page
of charts, which is a viewport's; and "which chart of several is the card's", which is the page's
(`chart_shown` per view answers it). Two places the application's arithmetic differs from
`recharts` and the library follows `recharts`: one value of zero ticks 0 to 4, not -2 to 2
(`getTickOfSingleValue`), and the ranges where `float` and `Decimal` disagree.

## 7. A look, a ring and a range's words (2026-12-24)

Three follow-ups the same application found once §6 had shipped. Its README listed them as toolkit
gaps, and each is general: nothing below is named for it.

### A look is a value (`ChartStyle`)

**The gap:** `controls.chart_widget` drew in `chart_style_of(frame)` and took no style, so the
application got its look by repainting the library's ops -- finding the grid by its colour, the
cursor by being first, the lit dots by counting back from the words, the year by its baseline -- a
second program that depended on the first's op order. **The answer is that every one of those is a
property of a look**, so `ChartStyle` grew them, each defaulting to what was drawn before:

| field | what it changes | default |
|---|---|---|
| `number_ink` | the value axis's numbers | `grid` |
| `grid_dash`, `grid_width` | the gridlines' dash and width (and the cursor rule's width) | solid, half `line_width` |
| `slot_rules` | a rule at every slot as well as every tick, both orientations | off |
| `cursor_band`, `cursor_rule` | the cursor's shade behind a bar slot, its rule through a line's | `grid` at 45%, `grid` |
| `dot_face` | hollow dots: this face inside a ring of the reading's colour, as wide as the line | filled |
| `active_grow`, `active_edge`, `active_edge_width` | the cursor's dot: this much over the dot, ringed | ×1.6 (2.5 line widths on a dotless line), no ring |
| `sublabel_ink`, `sublabel_font` | the second row's colour and face -- a bold year | `ink`, `font` |
| `bar_max` | the thickest a bar is drawn (`maxBarSize`) | no limit |
| `bar_radius` | a bar's far-end rounding where the series gives none | square |
| `bar_opacity` | a bar's opacity over its colour (`fillOpacity`); bars only, so a card names the colour at full strength | 1 |
| `card_face`, `card_edge` | the card `chart_card_layer` raises | a popup's panel |

`chart.style_of(ink, grid, text_size, font, line_width, text_width)` answers the plain style,
changed with `with`. **Adding the fields broke a struct literal**, which Ziman has no defaults for --
the two in this repository (a test helper, the manual's example) now start from `style_of`.

**The style travels on the view** (`ChartView.style`, `None` for the frame's; `chart_style_for`
answers whichever), not as an argument to `chart_widget`: the drawing, the parts a reader walks, the
slot a pointer is over (`chart_slot_at`) and the card's place (`chart_card_box`) are all worked out
from it, and a look given to one and not the others would put a bar beside its part.

**Default unchanged, checked op for op:** five upright charts covering every §6 feature, each in six
cursor, hover and focus states with the focus ring, the card, the words and the table, are identical
against the build before this change. The one chart that differed lies across -- the ring fix below.

### The ring on a row lying across

**The defect:** a reading's part lying across is its whole row, gutter included (§6), and a focus
ring is drawn *inside* the part it rings. The gutter was the widest name plus half an em between it
and the plot, so the widest name started at the row's left edge -- under the ring's first two points.

**The fix is in `left_room`:** across, half an em on **both** sides of the name. What moved: the
names, the plot, and everything in it shift right by `text_size * 0.5`, and the plot is that much
narrower; the room a name may take before its ellipsis is unchanged (twelve ems at most). Upright,
nothing moved: a slot's part is its column, which ends where the dates begin and starts right of
the axis's numbers, and a test now holds both.

### A range's words (`Chart.range_words`)

**The gap:** a range bar was read out `low–high` -- "91–142" -- and a blood pressure is
conventionally "142/91". The order and the joint belong to what the range *is*, so the chart takes
`range_words: fn(low: string, high: string) -> string`, given the two ends already in the chart's
words (`reading_words`, `tick_words`, or the locale's number) and answering the reading:
`concat(high, "/", low, " mmHg")`. `None` is `low–high`, as before. `chart.range_said` is the one
place it is applied, and `controls`' one reading-in-words function calls it, so **the table, the
reader (the control's value and each reading's part) and the card** cannot word a range three ways.

On the chart rather than the series, beside `reading_words`, whose words it joins: a chart of two
different kinds of range is not one this library has met.

### What the application writes to drop its repaint

```ziman
with controls.chart_style_of(look(f)) {
    ink: if across { category_ink() } else { number_ink() },
    grid: grid_ink(),                      // #F3F4F6
    number_ink: Option<Color>.Some(number_ink()),
    grid_dash: [3.0, 3.0],
    grid_width: 1.0,
    slot_rules: !across,
    cursor_band: Option<Color>.Some(paint.fade(cursor_ink(), 0.5)),
    cursor_rule: Option<Color>.Some(cursor_ink()),
    dot_face: Option<Color>.Some(paint.white()),
    active_grow: 2.0,
    active_edge: Option<Color>.Some(paint.white()),
    active_edge_width: 2.0,
    sublabel_ink: Option<Color>.Some(year_ink()),
    sublabel_font: Option<int>.Some(f.style.text.label.face),
    bar_fill: if spans(c) { 0.8 * 0.3 } else { 0.8 },
    bar_radius: 3.0,
    bar_opacity: if across { 0.85 } else { 1.0 },
    card_face: Option<Color>.Some(paint.white()),
    card_edge: Option<Color>.Some(edge_ink())
}
```

set as the view's `style`, and its `drawn`, `repainted` and the op-order walk go. The gallery's
"More kinds" demo draws a chart in such a look, and a blood pressure worded high over low.

## 8. A curve, and a reading's own words (2026-12-25)

Two more gaps from the same application's README, both general.

### A curve (`Series.curve`)

**The gap:** `recharts` draws `<Line type="monotone">`, and every line chart in the target is one;
this library drew straight segments, so a ported chart's lines had corners where the target's curve.

**`Curve.Straight | Monotone`, on the series**, default `Straight`. On the series because
`recharts` sets `type` per `<Line>` and a chart may hold a curved trend over a straight target;
lines only, since a bar or a dot has nothing to curve. **No areas**: the library fills nothing under
a line (§5), so there is no second shape to keep in step.

**`Monotone` is d3-shape's `curveMonotoneX`, ported step for step** (`chart.curve_through`), the
curve `recharts` hands to d3 for `type="monotone"`. A cubic Hermite spline whose tangents are
Steffen's (1990), written as Béziers:

- **An inner point's tangent** (`slope3`): with `h0`, `h1` the gaps either side and `s0`, `s1` the
  slopes over them, `p = (s0·h1 + s1·h0) / (h0 + h1)` and the tangent is
  `(sign s0 + sign s1) · min(|s0|, |s1|, ½|p|)` -- **zero at a peak, a trough or a flat**, because
  the two signs cancel, and never steeper than either neighbour allows.
- **An end's tangent** (`slope2`): `(3·(y1 − y0)/h − t) / 2`, from the one gap and the tangent at
  its other end.
- **The controls sit a third of the way along each gap**: from `(x0, y0)` to `(x1, y1)` with
  tangents `t0`, `t1` and `dx = (x1 − x0)/3`, the cubic `(x0 + dx, y0 + dx·t0)`,
  `(x1 − dx, y1 − dx·t1)`, `(x1, y1)`.
- **d3's edges, kept**: a run of one point is a move, of two a straight line; a point equal to the
  one before it is skipped; a gap of zero width divides as a signed zero and a NaN tangent is
  flat (`|| 0`). A plot only reaches those with no width, and they are pinned anyway.

**Never overshooting is the reason to have this curve and not another**: a curve between two
readings stays between them, so a peak is drawn as high as it was measured and a run of equal
readings is a flat line -- where a natural spline would draw values nobody took. **Lying across**,
the same curve along the rows, `curveMonotoneY`, which is what `recharts` picks for
`layout="vertical"`. **Gaps are runs**, as d3's `defined` makes them: a line that breaks curves each
run on its own, and a bridged one (`connectNulls`, which `recharts` does by filtering first) is one
curve over an uneven step.

**Tested against d3 itself, not against this port**: every expected number in `chart_test.zm` was
computed by d3-shape 3.2.0 (the copy `recharts` 3.8.1 draws with) drawing into a context that
records its calls -- even and uneven gaps, rising, falling, flat runs, one, two and three points,
a repeated point, points stacked on one x, a gap broken and bridged on a chart upright and across.
**What a curve does not move**: the dots, the cursor's rule and band, the larger dot at the cursor,
the slot under a pointer and every part a reader walks are where the readings are, and a test holds
a monotone chart's scene op for op against the straight one's in four cursor states, the line's
own path the only difference.

### A reading's own words (`Series.words`)

**The gap:** a reading was worded by the chart -- `reading_words`, a function of the number --
and read out as "long label, series words". So a flag could not follow the value ("13.1 g/dL,
Low"), and a reading filed in a unit other than its series' -- drawn converted, as it must be to
share an axis -- was said in the series' unit. The application put the flag on the long label,
before the value, and said such a reading in a unit it was not taken in.

**`Series.words: [string]`, a phrase per point**, standing in for the whole reading -- a range's
two ends and its joint included -- wherever a reading is read out: the table's cell, the reader
(the control's value and each reading's part, `chart_point_said`) and the card's line. Empty,
shorter than the points, or `""` at a point leaves the chart's words; a gap has no reading to
word. `chart.words_at` reads it and `Reading.words` carries it, and `controls`' one
reading-in-words function puts it first, so the three places cannot disagree. A cell with words is
text; a reading nobody worded is still a number the table sorts.

**Why a list on the series and not a function on the chart.** The chart's three word functions
(`tick_words`, `reading_words`, `range_words`) are functions of *numbers*, because what they say
depends only on the number. What this says depends on *which reading it is* -- its flag, the unit
it was filed in -- which the caller knows at exactly one moment, when it builds the points from its
records. A list beside the points is what `inks` (a colour per reading), `starts` and `known`
already are for the same reason, and what `long_labels` is for a label. A `fn(series, index)` would
make the caller keep those records alive and index them again from inside the drawing.

**Why the reading's words and not the whole sentence.** The sentence a reader hears is the card
read top to bottom: the long label, then a line per series. A per-reading phrase that replaced
the sentence would have to repeat the date for every series at that slot, and could not fill the
table's cell or the card's line, which are a reading without its label. So the date stays first,
as the card's heading is, and the reading's own words follow its series' name.

### What the application writes

```ziman
// (a) every line it draws, curved as recharts' type="monotone"
with chart.line_series(name, points, ink) { curve: chart.Curve.Monotone }

// (b) a lab reading with its flag after the value, in the unit it was filed in
with chart.line_series(g.name, points, line_ink()) {
    words: words   // per reading: "13.1 g/dL, Low", "8.4 mmol/L", or "" for the chart's
}
```

and drops the flag from its long labels. The part is then "02/11/2025, Hemoglobin 13.1 g/dL, Low",
the card's line "Hemoglobin 13.1 g/dL, Low" and the table's cell "13.1 g/dL, Low". The gallery's
"More kinds" demo curves its styled chart's two lines and words its out-of-range dots their own
way, one in mg/dL on an axis in mmol/L.

**Default unchanged, checked op for op**: the gallery's nine charts (both orientations, every §6
and §7 feature), each in six cursor and hover states under ten focus states, with every op, every
reading's part and the control's value, the card's ops, the table and the card's lines -- 18,063
lines -- are identical against the build before this change.

## 9. Stacks, a number axis, and two dot looks (2026-12-25)

Three more gaps from the same application, each general. **Where `recharts` decides a detail, it
was read from its source** -- `recharts` 3.8.1 and the `d3-shape` it draws with, as installed beside
the target -- and the numbers the tests expect were computed by that code in node, not by this port.

### Stacks (`Series.stack`)

**The gap:** three of the target's charts stack bars with `stackId` -- a day's calories by meal,
its macros, a week's contractions by intensity -- and this library drew several bar series over one
another at the slot's centre. Faking a stack with range bars (`starts`) drew the right picture and
said the wrong thing: the card, the reader and the table read a segment as "1,060–1,870", its span,
where the reading is "Dinner 810".

**`Series.stack: Option<string>`**, `None` by default -- `recharts`' `stackId`, a name on the
series, so the stack is wherever its series are and a chart may hold two. Bars only: `recharts`'
`<Line>` has no `stackId`, and a line or dot series here ignores one.

- **The arithmetic is d3's, as `recharts` calls it** (`getStackedData` in
  `recharts/es6/util/ChartUtils.js`: `stack().order(stackOrderNone).offset(stackOffsetNone)`, the
  default `stackOffset="none"`). Series in the order given, the first at the bottom; each segment
  from the running total to the total plus its own reading; a gap counted as nothing, which is
  `recharts`' `getValueByDataKey(d, key, 0)`. A negative reading goes down from the total below it,
  as that default draws one; `stackOffset="sign"` is not ported -- no chart of readings this was
  built for has a negative to stack. `chart.bar_ends(c, s, i)` answers a segment's two ends, and the
  test's expected ends are d3's own `stack()` over the same data.
- **The axis covers the columns** (`recharts`' `getDomainOfStackGroups`): every segment's two ends
  are in the extent, so `Nice` ticks over a week of 2,020 kcal at most are 0, 550, 1,100, 1,650,
  2,200 -- `getNiceTickValues`' answer -- where the meals side by side reach 900. A stack stands on
  zero (it is a based bar), and its series' `starts` are not read.
- **A segment of nothing is not drawn**: `recharts` leaves a zero-sized rectangle out
  (`computeBarRectangles` in `recharts/es6/cartesian/Bar.js`), and so a column's top is its top
  *drawn* segment.
- **A column is rounded once, at its far end**, by the largest `radius` any series in the stack
  gives (or the style's `bar_radius`), on whichever segment is that column's top. *(Replaced in §10:
  a bare stack now rounds each segment by its own series' `radius`, as `recharts` does, and the
  whole column is `Chart.stack_radius`'s.)* **This is
  `<BarStack radius>`** (`recharts/es6/cartesian/BarStack.js`, since 3.6: one rounded clip over the
  whole column), not a bare `stackId`, where each `<Bar>` rounds by its own `radius` -- the target
  rounds only its last series, so on a day that series has nothing, its column is square. A
  `stackId` chart whose last series always has something draws the same either way.
- **Each segment is its own series' reading** to everything that reads one out: a stacked series'
  `Reading.start` is `None`, so the table's cell is the number 640 (still sortable), the reader says
  "Monday, Breakfast 420, Lunch 640, Dinner 810", and the card has a line per meal in its colour.
  That is `recharts`' tooltip, whose payload is each series' own value
  (`combineTooltipPayload.js`: `getValueByDataKey(tooltipPayload, finalDataKey)`), with no total.
  **The total is not said by the chart** for the same reason; `chart.stack_total(c, stack, i)`
  answers it for a caller that wants it read out -- in the long label, say.
- **Not grouped.** Bar series that do not share a stack are drawn as they always were: each the
  full bar width, centred on the slot, over one another in series order. A stack is one more such
  column, and two stacks of different names overlap the same way. `recharts` would put them side by
  side; nothing here has asked for that yet, and it would move every chart that holds two bar
  series today.

### A number axis (`Chart.number_axis`)

**The gap:** the target's CDC growth chart is `<XAxis type="number" scale="linear" tickCount={9}
domain={[xMin, xMax]}>` with ticks worded `${v}y`: seven percentile curves given every half month
and the child's measurements at whatever ages they were taken. On a categorical axis every row is
an equal step, so a measurement at 2.3 years between two at 2.0 and 5.8 stood halfway between them.

**`Chart.number_axis: Option<NumberAxis>`**, `None` by default -- the categorical axis exactly as
before. A `NumberAxis` is `at` (each slot's number, one per label, ascending), a `Domain`, `Ticks`, a
tick `count` and the tick `words`; `chart.numbers_at(at)` starts one open, `Nice`, at five.

- **Still slots.** A slot is a row, as a row of `recharts`' `data` is: its number places it, its
  label names it to a reader and in the card, and each series has a reading there or a gap. The
  child's measurement at an age no curve is given at is a row of its own with gaps in the curves --
  the row the target builds -- so the table, the reader, the card and the keyboard are untouched.
- **Ticks as `recharts` ticks a number axis** (`combineNiceTicks` in
  `recharts/es6/state/selectors/axisSelectors.js`): `getNiceTickValues(domain, tickCount)` when an
  end is open, widening the axis to the ticks' ends; `getTickValuesFixedDomain` when both are
  given. 0 to 2 years at nine is every quarter; 2 to 20 steps by 3 and ends on 20. The tick count is
  `NumberAxis.count`, and `nice_ticks_of` / `fixed_ticks_of` take one. Whole data ticks whole, the
  library's counted-axis rule; ages in years are not whole.
- **A fix found on the way, to the value axis too:** `fixed_ticks` was `recharts-scale`'s older
  rule, stepping only to a whole step short of the top. `recharts` 3.8 steps until the top
  (`rangeStep(min, max, step)`) and, without decimals, rounds every tick. The acuity axis the
  application draws, `domain={[0.1, 1.25]}`, is 0.1, 0.4, 0.7, 1, 1.25 in the target -- a line at
  20/20 -- and was 0.1, 0.4, 0.7, 1.25 here. Only a `Nice` axis told both ends moves; the default
  `Even` axis and an open one do not.
- **The cursor goes to the nearest slot**: a slot owns the axis from the midpoint with the slot
  before to the midpoint with the one after, the first taking a point exactly midway -- `recharts`'
  `calculateActiveTickIndex` (`recharts/es6/util/getActiveCoordinate.js`) over the data's own
  numbers, which is what its tooltip on a number axis snaps to. `slot_box` is that stretch, so the
  cursor's band, the card's place and **a reading's part** (`controls`, laid by
  `chart.slot_shares`) are the reading a pointer there lights. The arrows step slot by slot.
- **Lines and curves need nothing new**: a point is placed at its number, and the monotone curve was
  already d3's over uneven steps -- a test holds a curve over a number axis against d3's path.
- **A bar** is as thick as the closest two slots allow, `recharts`' `getBandSizeOfAxis` for a number
  axis.
- **The axis prints its ticks' words**, thinned as the labels are (the last kept, every `k`th
  before it), centred under each and held inside the plot; `labels_shown` is empty, `sublabels` and
  `scale` are not read. `slot_rules` rule the axis at its ticks, as `<CartesianGrid>` does on a
  number axis. Lying across, the same axis runs down the page, smallest at the top -- `recharts`'
  `selectYAxisRange` for `layout="vertical"` -- with its words in the gutter.

**Placing a point used to cost a pass over every reading** -- `y_at` worked the value axis's range
out afresh each time -- which a chart of eight series over two hundred rows, the size of the growth
chart, made three seconds a frame. A drawing now works both ranges out once (`Axes`), and the
public `y_at`, `x_at` and the rest answer the same numbers by working out only the one they need:
the same chart draws in 60 ms.

### Two dot looks (`ChartStyle.dot_edge`, `active_fill`)

**The gap:** the application drew two dots itself, over the library's control: a dot in its
reading's colour ringed in white (`<circle stroke="#fff" strokeWidth={1.5}>`), and the cursor's dot
filled in the line's colour. `recharts`' dot is a circle with a fill and a stroke
(`recharts/es6/component/Dots.js` merges the `<Line>`'s `fill`, `stroke` and `strokeWidth` under the
`dot` prop's), and its active dot is filled with the line's `stroke` (`fill: mainColor` in
`recharts/es6/component/ActivePoints.js`, `mainColor` being the `<Line>`'s `stroke`), whatever
colour the dot at rest was.

- **`dot_edge: Option<Color>`, `dot_edge_width: float`**: a ring in the look's colour round every
  dot at rest. On a filled dot, round the reading's colour -- `dot={{ stroke: '#fff', strokeWidth:
  1.5 }}`; on a hollow one (`dot_face`), the ring's colour in place of the reading's. The width is the
  line's when 0, as the hollow ring's always was. `None`, the default, rings a hollow dot in its
  reading's colour and a filled one not at all.
- **`active_fill: ActiveFill`**, `Reading` (the default, as before) or `Series`: the cursor's dot in
  the series' `ink` -- a high reading's red dot lights up in the line's green, as the target's does.

### Default unchanged, checked op for op

The gallery's nine charts as they were at c4c5301c (both orientations, every §6 to §8 feature),
each in six cursor and hover states under ten focus states -- every op, every reading's part and
the control's value, the card's ops, the table and the card's lines, 18,063 lines -- are identical
from the build before this change and the build after. The gallery's "More kinds" demo gains a
week of calories stacked by meal and a growth chart on an axis in years, whose child's dots are
ringed in white and light up in the line's colour.

### What the application writes

```ziman
// (1) a day's calories stacked by meal -- recharts' stackId="cal", radius on the top, fillOpacity
val kcal = Option<string>.Some("cal")
val meals = mutable_array_new<chart.Series>()
for meal in present {                       // the meals some day has, in the target's MEAL_ORDER
    push(meals, with chart.bar_series(meal_name(meal), totals(days, meal), meal_ink(meal)) { stack: kcal })
}
val calories = with chart.chart_of(day_labels, snapshot(meals)) {
    ticks: chart.Ticks.Nice,
    tick_words: Option<fn(float) -> string>.Some(thousands),     // `${v / 1000}k`
    reading_words: Option<fn(float) -> string>.Some(kcal_said)
}
// in its look: bar_radius 3.0 rounds each column's top once; bar_opacity 0.85

// (2) the CDC growth chart: seven curves and the patient's line on an axis in years
val growth = with chart.chart_of(age_labels, push(curves, patient)) {   // a row per age, sorted
    ticks: chart.Ticks.Nice,                                            // domain={['auto', 'auto']}
    number_axis: Option<chart.NumberAxis>.Some(with chart.numbers_at(ages_in_years) {
        domain: chart.domain_of(x_min, x_max),
        count: 9,
        words: Option<fn(float) -> string>.Some(fn(v: float) -> string {
            return concat(chart.number_words(v), "y")
        })
    })
}
// each curve:  with chart.series_of(label, chart.Mark.Line, column, ink) { dash: dash, width: width }
// the patient: with chart.series_of("Patient", chart.Mark.Line, column, ink) { dot: 5.0, width: 2.0 }
// its look:    dot_edge white, dot_edge_width 2.0, active_grow 2.0, active_edge white at 2.0

// (3) a lab reading's dot ringed in white, lit in the line's green -- and ringed_ops goes
with style_of(c, f) {
    dot_edge: Option<Color>.Some(paint.white()),
    dot_edge_width: 1.5,
    active_grow: 1.0,                         // activeDot r 5 over the dot's 4
    active_fill: chart.ActiveFill.Series      // activeDot fill: the line's #2d7a5e
}
```

## 10. A stack rounded by its series, a band's words, and no dot at the cursor (2026-12-26)

Three more gaps from the same application's README, each general. **Every `recharts` behaviour
below was read from its source and then checked against `recharts` 3.8.1 itself**, rendered by
`react-dom` into jsdom (both installed beside the target) and its SVG read back: the paths, clip
rectangles, text positions and document order quoted are what that render wrote.

### A stack rounded by its series (`Series.radius`) or as one column (`Chart.stack_radius`)

**The gap:** §9 rounded a stack's column once, at whichever segment was its top, by the largest
radius in the stack -- `<BarStack radius>`. The target's stacks are bare `stackId`s with `radius`
on the last series only (a day's calories by meal, a week's contractions with only Strong rounded),
and there `recharts` rounds each `<Bar>` by its own `radius`: **a week without a Strong segment has
a square top**. §9 drew it round.

- **A bare stack, the default** (`stack_radius: None`): each segment is rounded at its own far end
  by its own series' `radius` and nothing else -- `computeBarRectangles` in
  `recharts/es6/cartesian/Bar.js` draws each segment as a `Rectangle` of its own with its `<Bar>`'s
  `radius`. Rendered over the test's four days with `radius={[3, 3, 0, 0]}` on Snack alone, Monday's
  and Wednesday's snacks are arced and nothing else is: Tuesday's column ends in a square dinner,
  Thursday's in a square lunch.
- **Which corners on a falling segment**: a `Rectangle`'s first two corners are at its `y`, and
  `computeBarRectangles` sets `y` to where the segment *ends* (`yAxis.scale.map(value[1])`) with a
  height that is negative for a segment going down -- so `[3, 3, 0, 0]` on a stacked `-2` from 5 to
  3 arcs at its **bottom** (`M20,184.5A 3,3 ... 23,187.5` on a segment from 112.5 to 187.5). This
  library's `radius` has always meant the far end, so it agrees, and lying across the far end is the
  right or the left (`recharts`' corners are literal there: across, the same picture is
  `[0, 3, 3, 0]`).
- **The column as one, when asked** (`Chart.stack_radius: Option<float>`, `Some(r)`): `<BarStack
  radius>` (`recharts/es6/cartesian/BarStack.js`, since 3.6) puts one `clipPath` per column -- a
  `Rectangle` over the union of the column's drawn segments (`expandRectangle` in
  `recharts/es6/state/selectors/barStackSelectors.js`) -- and draws every segment inside it. Here
  the same: each segment of a rounded column is a `scene.clipped` group, its clip the union of the
  column's segments rounded at the column's far end. So **a radius larger than the top segment
  rounds into the one below**, as the clip does, and **a segment's own `radius` still rounds it
  inside the clip**, as a `<Bar radius>` inside a `<BarStack>` does (the render: the column clips arced
  10, and Snack's own 3 arcs within them). The far end is the column's top when it reaches above
  zero -- `radius={[r, r, 0, 0]}` -- and its bottom when it only falls, where `recharts`' literal
  corners would round the baseline; a numeric `radius`, which `recharts` applies to all four
  corners, is not offered, since a column standing on its axis has no reason to round its foot.
  One radius for every stack on the chart: two stacks rounded two ways has not been asked for.
- **The look's `bar_radius` is a bar's, not a segment's.** Applied to every segment it would scallop
  the column; applied to the column it would round the top the chart's series say is square. A
  stack is rounded by its series' `radius` and by `stack_radius`, and a look that rounds bars leaves
  a stack alone.

**What changes for a chart that exists.** Exactly the stacks that relied on §9's rule: a column
whose last-listed series has nothing at a slot, or a stack rounded only by the look's `bar_radius`.
In this repository that is the gallery's week of calories, whose Tuesday and Friday (no snack) now
end in a square dinner -- what `recharts` draws for the same chart. In the application, the
contractions chart now matches the target with no change, and the calories and macros charts, which
were rounded by its look, are square until they give their last series `radius: 3.0` -- which is
what the target writes. Every chart without a stack draws op for op what it drew (below).

### A band's words (`Chart.band_labels`)

**The gap:** `chart.Band` had no words, and the target's cycle-day chart says what its 10-16 band
is: `<ReferenceArea label={{ value: 'Ovulation window', position: 'insideTopRight', fontSize: 10,
fill: '#92400e' }}>`. The application drew the word itself, over the chart, from the library's
geometry.

- **A list beside the bands, not a field on `Band`** (`Chart.band_labels: [BandLabel]`, one per band
  in order; shorter leaves the rest unworded): a `Band` is written as a struct literal by every caller,
  and Ziman has no field defaults, so a field more would have broken each of them -- the reason
  `Series.inks` and `Chart.long_labels` are lists too. A `BandLabel` is its `text`, `position`, `ink`,
  `size` (0 is the style's text size) and `offset`; `chart.band_label(text, position, ink)` starts
  one at `recharts`' own offset of 5 (`defaultLabelProps` in `recharts/es6/component/Label.js`).
- **Nine positions, the inside ones** (`LabelPosition`): `Inside` (`recharts`' `inside`, `middle`,
  `center`) and the eight inside edges and corners. The outside four are left out: a band spans the
  plot, so a word to its left or right would sit over the axis's numbers.
- **Placed by `recharts`' arithmetic**, `getCartesianPosition` in
  `recharts/es6/cartesian/getCartesianPosition.js` over the band's box: `offset` in from the edges the
  position names, anchored at the text's start, middle or end -- and down as
  `recharts/es6/component/Text.js` sets a line: a cap height (`0.71em`) below the point when anchored
  at the top, half that in the middle, on it at the bottom. `chart.label_at` is that function, and
  its test holds all nine against the render (`insideTopRight` on a box at 0,225 400 by 37.5 is
  `x="395" y="230" text-anchor="end" dy="0.71em"`). `chart.band_box` answers a band's box.
- **Drawn last, over everything**: `Label`'s default `zIndex` is `DefaultZIndexes.label`, 2000, above
  the reference area (100), bars (300), lines (400), axes (500) and the active dot (1200) -- the
  render's document order is area, line, label. The band itself stays where this library has always
  drawn it, behind the grid.
- **Not read out, as the band is not**: neither `controls`' parts, its value nor its table says
  anything about a band today, and a band's words follow the band. A reader hearing what a range
  means is a gap for both together.

### No dot at the cursor (`Series.active_dot`)

**The gap:** `ChartStyle.active_grow` at 0 means the library's own rule, so an application wanting
`activeDot={false}` asked for a growth of 0.001 and an edge -- a second dot drawn over the first.

**`Series.active_dot: bool`**, `true` by default, per series as `recharts` sets `activeDot` per
`<Line>`; `false` draws no dot at the cursor for that series (`ActivePoints` in
`recharts/es6/component/ActivePoints.js` renders nothing for `activeDot={false}`). **Nothing else
moves**: the cursor's rule or band is still drawn, the dot at rest is untouched, and the parts, the
control's value, the table and the card are worked out from the readings, not the drawing -- a test
holds all four equal with and without, and the lit scene equal to the unlit one plus the rule.

### Default unchanged, checked op for op

The gallery's eleven charts as they were at 387aa89b (both orientations, every §6 to §9 feature),
each in six cursor and hover states under twelve focus states -- every op, every reading's part and
the control's value, the card's ops, the table and the card's lines, 29,457 lines -- differ between
the build before and after in exactly 144 lines: the stacked week's Tuesday and Friday dinner, square
where it was rounded, in each of the 72 states it is drawn in. The gallery now shows that stack as a
bare `stackId` rounds it, and words its blood pressure's normal range "Normal" in the band's top
right.

### What the application writes

```ziman
// (a) round only the last series of a stack, as the target's radius={[3, 3, 0, 0]}
with chart.bar_series(name, values, ink) { stack: kcal, radius: if last { 3.0 } else { 0.0 } }
// -- the contractions chart already gives Strong `radius: 3.0`; its look's bar_radius no longer applies

// (b) the cycle-day chart's band, worded in its top right
bands: [chart.Band { from: 10.0, to: 16.0, ink: window_ink() }],
band_labels: [with chart.band_label(words.events_ovulation_window(), chart.LabelPosition.InsideTopRight,
    window_word_ink()) { size: 10.0 }]

// (c) no dot at the cursor on the event charts: activeDot={false}
with chart.dot_series(label, points, ink) { dot: dot_r, active_dot: false }
```

and its `window_word_ops` canvas and the look's `active_grow: no_growth` go.
