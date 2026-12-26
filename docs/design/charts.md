# Charts

Status: **built, 2026-11-20; grown 2026-12-24** (§6) to draw what the first desktop application
on this toolkit had to draw for itself, **and again the same day** (§7): a look as a value, a focus
ring clear of a row's name, and a range's own words; **and on 2026-12-25** (§8): a line that curves
as `recharts`' `type="monotone"` does, and a reading worded its own way. §4's shape is what shipped, unchanged: `lib/graphics/chart.zm`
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
- **A continuous or time axis.** §1: every axis in the target is categorical.
- **Zoom, brush, pan, animation.** Nothing uses them, and animation wants a clock the library does
  not have.
- **Stacking, and bars grouped side by side.** No `stackId` appears in the target, and two bar
  series still draw over each other -- a second quantity is a line over the bars.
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
