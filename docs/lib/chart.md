# `chart`

A line, bar or dot chart, drawn into a scene.

**A drawing, not a widget.** No window, no pointer, no state: this turns numbers and a box into
the ops that draw them, which is what lets a chart go into a PDF or a PNG as readily as into a
window. A chart that existed only as a control could not be exported, and an exported report is
where a chart is most often actually read.

**Three marks on a categorical axis, and not a grammar of graphics**, which is a measurement
rather than a preference: see `docs/design/charts.md`. What grew since the first version is what
a chart of readings turned out to need, each as an option that leaves a chart which does not ask
for it drawing exactly what it drew:

- **Two orientations** (`Orientation`): bars standing up, or lying across with the categories
  down the left.
- **A colour per point** (`Series.inks`): a bar per category, a dot per interpretation.
- **Gaps** (`Series.known`, built by `series_of`): a missing reading is not a zero, and a line
  breaks at it or, if asked (`Series.bridge`), steps over it.
- **Dashes, widths and dots** on a line; **range bars** (`Series.starts`, `range_series`) from a
  low to a high.
- **A domain** (`Domain`) the value axis covers at least, and **ticks** chosen three ways
  (`Ticks`): the even division this library always drew, `recharts`' "nice" ticks, or values the
  caller names -- printed by a function of the value when numbers are not the axis's words.
- **A cursor** (`chart_scene_at`): the slot a pointer or a keyboard is on, drawn.
- **A look** (`ChartStyle`): the grid's dash, a rule at every slot, the cursor's colours, hollow
  dots and a ringed active dot, the sublabels' face, bar thickness, rounding and opacity, and the
  card's face and edge -- each defaulting to what this library drew before it was asked.
- **A range's words** (`Chart.range_words`): "142/91" where the default says "91–142".
- **A curve** (`Series.curve`): a line through its readings as `recharts`' `type="monotone"`
  draws one -- d3's monotone cubic, which never overshoots a reading -- rather than straight.
- **A reading's own words** (`Series.words`): "13.1 g/dL, Low" for the one reading that says so,
  where the chart's words are a function of the number alone.
- **Stacks** (`Series.stack`): bar series that share a name stand one on another, a column per
  slot as `recharts`' `stackId` draws them, each segment still its own series' reading.
- **A number axis** (`Chart.number_axis`): each slot standing at a number of its own -- an age in
  years -- on a linear axis ticked as `recharts`' `type="number"` ticks one, rather than in an
  equal share of the axis.
- **Two more dot looks** (`ChartStyle.dot_edge`, `active_fill`): a reading's dot ringed in a
  colour of the look's, and the cursor's dot filled in its series' colour, as `recharts` fills one.
- **A stack rounded by its series or as one column** (`Series.radius` per segment, as a bare
  `stackId` rounds; `Chart.stack_radius` for the whole column, as `<BarStack radius>` does).
- **A band's words** (`Chart.band_labels`): "Ovulation window" set inside a band's top right, as
  `<ReferenceArea label>` places one.
- **No dot at the cursor for a series** (`Series.active_dot`), as `activeDot={false}`.

`use chart` -- or `use chart.Name` to bring one item in bare.

## Example

```
use chart
use geom
use paint
use scene

// A chart is numbers against labels, drawn into a scene -- so the same chart goes into a window, a
// PNG or a PDF. Everything a chart can do beyond a plain line is an option on it.
fn demo() -> Result<unit, string> {
    val none = Option<float>.None
    // A reading per visit, with a visit where nothing was measured: a gap, not a zero.
    val pressure = chart.series_of("Pressure", chart.Mark.Line, [
        Option<float>.Some(14.0),
        Option<float>.Some(17.0),
        none,
        Option<float>.Some(21.0)
    ], paint.rgb8(28, 110, 214))
    val c = with chart.chart_of(["Jan", "Mar", "Jun", "Sep"], [pressure]) {
        // `recharts`' ticks, over a domain the axis covers at least, behind a normal range.
        ticks: chart.Ticks.Nice,
        domain: chart.domain_of(0.0, 24.0),
        bands: [chart.Band { from: 10.0, to: 21.0, ink: paint.rgb8(228, 244, 228) }]
    }
    print(chart.ticks(c))
    print(chart.value_at(c, pressure, 2))

    // The line breaks at the gap: two runs, one stroke.
    val style = chart.style_of(
        paint.black(),
        paint.rgb8(200, 200, 200),
        10.0,
        0,
        2.0,
        fn(text: string, size: float) -> float { return (len(text) as float) * size * 0.6 }
    )
    val drawn = chart.chart_scene(c, geom.rect_of(0.0, 0.0, 320.0, 160.0), style)
    print(scene.op_count(drawn))

    // A look is a value: a dashed grid with a rule at every slot, and hollow dots.
    val look = with style {
        grid_dash: [3.0, 3.0],
        slot_rules: true,
        dot_face: Option<paint.Color>.Some(paint.white())
    }
    print(scene.op_count(chart.chart_scene(c, geom.rect_of(0.0, 0.0, 320.0, 160.0), look)))

    // A band's words, set in from its top right corner as `recharts` sets a `<ReferenceArea>`'s label:
    // drawn last, one op more.
    val labelled = with c {
        band_labels: [chart.band_label("Normal", chart.LabelPosition.InsideTopRight, paint.rgb8(60, 120, 60))]
    }
    print(scene.op_count(chart.chart_scene(labelled, geom.rect_of(0.0, 0.0, 320.0, 160.0), style)))

    // A bar from a low to a high, lying across, each its own colour.
    val ranges = with chart.chart_of(["Mon", "Tue"], [
        with chart.range_series("Blood pressure", [80.0, 76.0], [122.0, 131.0], paint.rgb8(90, 90, 90)) {
            inks: [paint.rgb8(30, 160, 60), paint.rgb8(200, 30, 30)]
        }
    ]) {
        orientation: chart.Orientation.Across
    }
    for r in chart.readings_at(ranges, 1) {
        if Some(low) = r.start {
            printf("{} from {} to {}\n", r.series, low, r.value)
        }
    }
    // Read out low to high, unless the chart words its ranges: a pressure is its high over its low.
    print(chart.range_said(ranges, "76", "131"))
    val worded = with ranges {
        range_words: Option<fn(string, string) -> string>.Some(fn(low: string, high: string) -> string {
            return concat(high, "/", low)
        })
    }
    print(chart.range_said(worded, "76", "131"))

    // Bars that share a stack stand one on another: the axis covers each column, and each segment is
    // still its own series' reading.
    val kcal = Option<string>.Some("kcal")
    val meals = with chart.chart_of(["Mon", "Tue"], [
        with chart.bar_series("Lunch", [640.0, 590.0], paint.rgb8(30, 160, 60)) { stack: kcal },
        with chart.bar_series("Dinner", [810.0, 900.0], paint.rgb8(28, 110, 214)) { stack: kcal }
    ]) {
        ticks: chart.Ticks.Nice
    }
    print(chart.ticks(meals))
    if Some(ends) = chart.bar_ends(meals, meals.series[1], 0) {
        printf("Dinner on Monday stands from {} to {}\n", ends.x, ends.y)
    }
    print(chart.stack_total(meals, "kcal", 1))

    // Slots at numbers of their own: ages in years on a linear axis, ticked at nine.
    val ages = with chart.chart_of(["0.3y", "1.2y", "2y"], [
        chart.line_series("Length", [61.0, 77.9, 87.8], paint.black())
    ]) {
        number_axis: Option<chart.NumberAxis>.Some(with chart.numbers_at([0.3, 1.2, 2.0]) {
            domain: chart.domain_of(0.0, 2.0),
            count: 9
        })
    }
    print(chart.x_ticks(ages))
    return unit
}

fn main() {
    if Err(e) = demo() {
        print(e)
    }
}
```

Output:

```
[0.0, 6.0, 12.0, 18.0, 24.0]
None
17
21
18
Blood pressure from 76.0 to 131.0
76–131
131/76
[0.0, 400.0, 800.0, 1200.0, 1600.0]
Dinner on Monday stands from 640.0 to 1450.0
Some(1490.0)
[0.0, 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0]
```

### `Mark`

```
pub enum Mark {
    Line
    Bars
    // A dot at each reading and nothing joining them: readings that are separate facts -- a lab
    // result each time it was taken -- where a line would draw a trend between them that nobody
    // measured.
    Dots
}
```

How a series is drawn.

### `Curve`

```
pub enum Curve {
    // A straight segment between each two readings: what this library always drew, and still the
    // default.
    Straight
    Monotone
}
```

How a line runs from one reading to the next.

**`Monotone` is d3-shape's `curveMonotoneX`, ported exactly** -- what `recharts` draws for
`<Line type="monotone">`, and so what a chart ported from one is compared against. A cubic
Hermite spline with Steffen's tangents (1990): **it never overshoots**, so a curve between two
readings stays between them, a run of equal readings stays flat, and a peak is not drawn higher
than it was measured -- the property that makes a curve honest on a chart of readings, where a
natural spline would draw a value nobody took. Lying across, the same curve along the rows
(`curveMonotoneY`, as `recharts` picks for `layout="vertical"`).

### `Orientation`

```
pub enum Orientation {
    Upright
    Across
}
```

Which way the chart stands.

**Across is not a rotated picture**: the categories go down the left, where a long name has the
whole gutter to be read in, and the values along the bottom. That is the reason to lay bars on
their side at all -- a breakdown by category whose names are words, not dates.

### `Scale`

```
pub enum Scale {
    Band
    Point
}
```

How the slots share the category axis.

**`Band`, each label owning an equal slot with its point in the middle**, is what a bar needs and
what this library always drew. **`Point` puts the first reading on the plot's left edge and the
last on its right** -- `recharts`' and d3's point scale, a line chart's own axis, which wastes no
half-slot at either end. Bars on a `Point` axis are centred on their point, so the two end bars
overhang the plot by half; it is a scale for lines and dots.

### `Ticks`

```
pub enum Ticks {
    // Four, five or three equal gaps over the data's own range, whole when the data is whole -- what
    // this library has always drawn, and still the default.
    Even
    // `recharts`' arithmetic (`recharts-scale`): five ticks at a step rounded to a twentieth of its
    // own power of ten, zero on one of them when the range crosses it, and the range widened to the
    // first and last. Told both ends of its domain, it ticks from the bottom and ends on the top.
    Nice
    // **Exactly these values**, which is what an axis whose words are not numbers needs: an acuity
    // chart ticked at the lines of an eye chart, labelled by `Chart.tick_words`. The axis reaches
    // every one of them.
    At([float])
}
```

Where the value axis puts its ticks, and so its gridlines and its numbers.

### `Domain`

```
pub struct Domain {
    low: Option<float>
    high: Option<float>
}
```

The least a value axis covers: an end left `None` is the data's.

**A floor, not a clip.** A reading outside a domain stretches the axis rather than being drawn
off the chart -- the reason the bands stretch it too: a value hidden by its own axis is a reading
silently removed. This is `recharts`' default (`allowDataOverflow={false}`) as well.

### `open_domain`

```
pub fn open_domain() -> Domain
```

### `domain_of`

```
pub fn domain_of(low: float, high: float) -> Domain
```

Both ends given.

### `domain_from`

```
pub fn domain_from(low: float) -> Domain
```

From `low` up to wherever the data goes: `recharts`' `[0, 'auto']` is `domain_from(0.0)`.

### `NumberAxis`

```
pub struct NumberAxis {
    // Where each slot stands, one per label and **in ascending order**, as `recharts`' rows are drawn
    // in the order given. A label past the end of these has no place on the axis and no reading.
    at: [float]
    // The least the axis covers, as the value axis's `Domain` is: `open_domain()` is `recharts`'
    // `['dataMin', 'dataMax']` widened to nice ticks, `domain_of(2.0, 20.0)` its `domain={[2, 20]}`,
    // and its default for a number axis, `[0, 'auto']`, is `domain_from(0.0)`.
    domain: Domain
    // How the axis is ticked, as the value axis is (`Ticks`).
    ticks: Ticks
    // **How many ticks `Nice` asks for**: `recharts`' `tickCount`, 5 by default. The value axis asks
    // for five; a number axis across a wide chart often wants more.
    count: int
    // The axis's words for a number: `${v}y`. `None` prints the number.
    words: Option<fn(float) -> string>
}
```

**A category axis that is a number line**: each slot stands at a number of its own -- an age in
years, a week of a pregnancy -- on a linear scale, rather than in an equal share of the axis.
`recharts`' `<XAxis type="number">`, and what a chart needs whose readings were not taken at evenly
spaced moments: seven percentile curves given at every half month, and a child measured at 2.3,
3.1 and 5.8 years, all on one axis in years.

**Still slots, not pairs.** A slot is a row of the chart, as a row of `recharts`' `data` is: its
number says where it stands, its label names it to a reader and in the card, and each series has a
reading there or a gap. Readings of different series taken at different numbers are different
slots with gaps in the other series -- the row `recharts` would be given -- so the table, the
reader, the keyboard and the card stay one row per slot, and nothing about a reading changes.

**The cursor goes to the nearest slot.** A pointer is on the slot whose number is nearest it --
`recharts`' tooltip on a number axis, which snaps to the nearest of the data's own numbers, each
owning the axis from the midpoint with the one before to the midpoint with the one after. The
arrows step from slot to slot, in order.

### `numbers_at`

```
pub fn numbers_at(at: [float]) -> NumberAxis
```

A number axis with its slots at these numbers, ticked `Nice` at five, over the data's own range.

### `Series`

```
pub struct Series {
    name: string
    mark: Mark
    points: [float]
    ink: Color
    // Which points are readings. **Empty means every one** -- the common case costs nothing; a
    // `false` is a gap. `series_of` builds this from `[Option<float>]`.
    known: [bool]
    // A colour per point, for the bar or dot at that index; empty, or shorter than the points,
    // leaves the rest in `ink`. A line itself stays `ink` -- a line is one thing.
    inks: [Color]
    // **Bars only: where each bar starts**, so a bar spans two values -- a blood pressure from
    // diastolic to systolic, a day's low to its high. Empty, or shorter than the points, starts the
    // rest from the baseline.
    starts: [float]
    // A line's dash, as on-off lengths; empty is solid.
    dash: [float]
    // A line's width; 0 is the style's.
    width: float
    // The radius of the dot at each reading; 0 is none on a line, and the style's own on `Dots`.
    dot: float
    // **A line steps over a gap rather than breaking at it** (`recharts`' `connectNulls`). Off by
    // default, because a line drawn through a missing week says the week was measured.
    bridge: bool
    // Rounds the far end of a bar -- the end away from where it starts. **In a stack, the series' own
    // segment**, at its own far end, as a bare `stackId` rounds each `<Bar>` by its own `radius`; the
    // whole column is `Chart.stack_radius`'s.
    radius: float
    // **A line's way from one reading to the next** (`Curve`): straight, or `recharts`' monotone
    // curve. Lines only; a run of two readings is straight either way, as in d3.
    curve: Curve
    // **Bars only: the stack the series stands in**, or `None` for a bar of its own -- `recharts`'
    // `stackId`. Bar series with the same stack are drawn as one column per slot, a segment each, in
    // series order from the baseline out: the first series' reading at the bottom, the next standing
    // on it. **Each segment is still its own series' reading**, which is what the card, the reader
    // and the table say -- "Lunch 640 kcal", not the 1,060 the segment's top reaches. A gap stands
    // nothing there and the next segment stands where it would have; a stacked series' `starts` are
    // not read, since a segment starts where the one below it ends.
    stack: Option<string>
    // **A reading's own words**, one per point, for where a reading is read out -- the card, the
    // reader, the table -- in place of the chart's words for its number (`Chart.reading_words`,
    // `range_words`). Empty, or shorter than the points, or `""` at a point, leaves the chart's.
    //
    // **For what a function of the number cannot say**: a flag after the value ("13.1 g/dL, Low"),
    // or a reading filed in a unit of its own while the axis is in the series' ("101 mg/dL" on a
    // line drawn in mmol/L). A list beside the points, as `inks` and `starts` are, because what it
    // depends on is which reading it is -- which the caller knows when it builds the points, and a
    // function of the number cannot be told.
    words: [string]
    // **Whether the series' reading at the cursor is drawn as a dot** -- lines and dots only, `true`
    // by default. `false` is `recharts`' `activeDot={false}`: the reading keeps its dot at rest, and
    // the cursor's rule or band, the card and every part a reader walks are as they were. Per series,
    // as `recharts` sets it per `<Line>`.
    active_dot: bool
}
```

One run of numbers, drawn one way.

**Numbers against labels, not pairs.** The axis is categorical -- a point's x is its index --
so a pair would carry an x that is always its own position, and a caller could write two series
whose points disagreed about where the third label is.

**Read a point through `value_at`**, not `points[i]`: a point with no reading holds a 0.0 that is
not a reading, and `known` is what says so.

### `Band`

```
pub struct Band {
    from: float
    to: float
    ink: Color
}
```

A shaded range across the whole plot, behind everything: horizontal on an upright chart, a
column on one lying across.

**This is the feature that is not decoration.** A reading is meaningful against a range, and a
chart that drew the line and left the range out has shown the number and hidden the meaning.

### `LabelPosition`

```
pub enum LabelPosition {
    // Centred in the band (`recharts`' `inside`, `middle` and `center`).
    Inside
    InsideTop
    InsideBottom
    InsideLeft
    InsideRight
    InsideTopLeft
    InsideTopRight
    InsideBottomLeft
    InsideBottomRight
}
```

Where a band's words go in it: `recharts`' `<Label position>` for an area, each set in from the
band's edges by the label's `offset`.

**Only the positions inside**: the band runs the plot's whole width (or height, lying across), so
a word to its left or right would sit in the gutter over the axis's numbers.

### `BandLabel`

```
pub struct BandLabel {
    text: string
    position: LabelPosition
    ink: Color
    // The text's size; 0 is the style's `text_size`.
    size: float
    // How far the words are set in from the band's edges, in the box's units: `recharts`' `offset`,
    // 5 by default (`defaultLabelProps` in `recharts/es6/component/Label.js`).
    offset: float
}
```

**A band's words**: what the range is -- "Ovulation window", "Normal" -- set in it where `position`
says. `recharts`' `<ReferenceArea label={{ value, position, fontSize, fill }}>`.

Build one with `band_label` and change it with `with`.

### `band_label`

```
pub fn band_label(text: string, position: LabelPosition, ink: Color) -> BandLabel
```

Words for a band, at the style's text size and set in 5 from its edges, as `recharts` sets a label.

### `Chart`

```
pub struct Chart {
    // One per position on the category axis. A series longer or shorter than this is drawn only as
    // far as the two agree -- see `points_shown`.
    labels: [string]
    series: [Series]
    bands: [Band]
    orientation: Orientation
    scale: Scale
    domain: Domain
    ticks: Ticks
    // The value axis's words for a value, when they are not its number: `0.5` as `20/40`. `None`
    // prints the number.
    tick_words: Option<fn(float) -> string>
    // A reading's words, where it is read out -- the card, the reader, the table -- when they are
    // not the axis's: "2 times" where the axis says "2". `None` uses `tick_words`, and with neither
    // a reading is a number in the reader's locale.
    reading_words: Option<fn(float) -> string>
    // The long form of each label, for the card and the reader: a whole date where the axis has
    // room only for the day. Empty, or shorter than the labels, leaves the rest as the label.
    long_labels: [string]
    // **A second row under the labels, upright only**: the longer period each slot falls in -- the
    // year under a run of dates -- given where it changes and blank elsewhere. Drawn where given,
    // and not thinned: the caller has already chosen which to name.
    sublabels: [string]
    // **How a range bar's reading is worded**, given its two ends already in the chart's words (low,
    // then high). `None` says `low–high`. A blood pressure is conventionally its high over its low,
    // `142/91`, and a day's temperatures `9 to 17 °C`: the order and the joint are the reading's,
    // not the chart's. Used wherever a reading is read out -- the card, the reader, the table.
    range_words: Option<fn(string, string) -> string>
    // **A number axis** (`NumberAxis`): each slot at a number of its own on a linear axis, in place
    // of an equal share of the category axis. `None`, the default, is the categorical axis `scale`
    // lays out. With one, `scale` and `sublabels` are not read, and the axis prints its own ticks'
    // words rather than the labels -- which still name each slot to a reader, in the table and in
    // the card.
    number_axis: Option<NumberAxis>
    // **A stack's column rounded as one**, at its far end, by this radius: `recharts`' `<BarStack
    // radius>`, which clips every segment of a column to one rounded rectangle. `None`, the default,
    // is a bare `stackId`: each segment rounded at its own far end by its own series' `radius`, so a
    // chart that rounds only its last series draws a square top on a day that series has nothing.
    // Every stack on the chart is rounded the same way.
    stack_radius: Option<float>
    // **Words for each band**, one per band in `bands`' order (`BandLabel`); empty, or shorter than
    // the bands, leaves the rest unworded. A list beside the bands, as `Series.inks` is beside the
    // points, because a `Band` is written as a literal and a field more would break every one.
    band_labels: [BandLabel]
}
```

### `ActiveFill`

```
pub enum ActiveFill {
    // The colour the reading is drawn in: its own (`Series.inks`), or the series'.
    Reading
    // The series' colour (`Series.ink`), as `recharts` fills it.
    Series
}
```

What a reading's dot is filled with at the cursor.

`recharts` fills an active dot in its line's colour (`activeDot`'s `fill` is the `<Line>`'s
`stroke`), whatever colour the dot at rest was given: a high reading's red dot lights up in the
line's green. This library has filled it in the reading's colour, and still does by default.

### `ChartStyle`

```
pub struct ChartStyle {
    // The category labels, and the sublabels unless `sublabel_ink` says otherwise.
    ink: Color
    // The gridlines; and the value axis's numbers and the cursor, unless the fields for those say
    // otherwise.
    grid: Color
    // The axis labels.
    text_size: float
    font: int
    line_width: float
    // How much of each slot a bar fills, 0 to 1.
    bar_fill: float
    // Room for the y labels on the left and the x labels below.
    left_gutter: float
    bottom_gutter: float
    // How wide a string is in `font` at a size, in the units of the box -- what decides which x
    // labels there is room to draw (see `labels_shown`).
    //
    // **A function and not a font**, for the reason `widget.FaceMetrics` gives: `font` is an index
    // into a table only the caller holds, and `font.advance` answers a `Result` that a drawing
    // should not have to carry. A window passes its own metrics; an export passes the face it
    // embeds.
    text_width: fn(string, float) -> float
    // The value axis's numbers; `None` is `grid`. A look whose grid is faint and whose numbers are
    // not -- `recharts`' own, a near-white grid under grey numbers -- needs the two apart.
    number_ink: Option<Color>
    // The gridlines' dash, as on-off lengths; empty is solid.
    grid_dash: [float]
    // The gridlines' width; 0 is half `line_width`. The cursor's rule is drawn this wide too.
    grid_width: float
    // **A rule at every slot as well as at every tick**, in the grid's colour, width and dash:
    // through each slot's point upright, along each row across -- `recharts`' `<CartesianGrid>`,
    // which rules both ways.
    slot_rules: bool
    // The band shaded behind the cursor's slot on a chart with bars, as given; `None` is `grid` at
    // 45%.
    cursor_band: Option<Color>
    // The rule through the cursor's slot on a chart of lines and dots; `None` is `grid`.
    cursor_rule: Option<Color>
    // **A dot's face.** `None` fills each dot in its reading's colour; a colour draws every dot a
    // series puts at its readings hollow -- filled with this and ringed in the reading's colour, as
    // wide as the line it sits on. A lone reading on a line with no dots is still filled: there it
    // stands for the line.
    dot_face: Option<Color>
    // **A ring round every dot at rest, in this colour**: `recharts`' `dot={{ stroke: '#fff' }}`. On a
    // filled dot, a ring of the look's round the reading's colour -- two readings side by side stay
    // two; on a hollow one (`dot_face`), the ring's colour in place of the reading's. `None` rings a
    // hollow dot in the reading's colour and a filled one not at all.
    dot_edge: Option<Color>
    // The ring's width, on a hollow dot or an edged one; 0 is the width of the line it sits on.
    dot_edge_width: float
    // How much larger the cursor's dot is than the dot at the reading: 0 is this library's own rule
    // (a dot half as large again; on a line with no dots, two and a half line widths), and more is
    // that many units over the dot's radius. A series that wants no dot at the cursor says so itself
    // (`Series.active_dot`).
    active_grow: float
    // A ring on the edge of the cursor's dot, and how wide; `None` is none.
    active_edge: Option<Color>
    active_edge_width: float
    // **What the cursor's dot is filled with** (`ActiveFill`): the reading's colour, the default, or
    // the series' as `recharts` fills it.
    active_fill: ActiveFill
    // The row of sublabels: its colour (`None` is `ink`) and its face (`None` is `font`) -- a year
    // under the dates in a heavier weight.
    sublabel_ink: Option<Color>
    sublabel_font: Option<int>
    // The thickest a bar is drawn, however wide its slot; 0 is no limit (`recharts`' `maxBarSize`).
    bar_max: float
    // The rounding of a bar's far end for a series that gives none of its own (`Series.radius`).
    // **Not a stacked segment's**: a look's rounding on every segment would scallop the column, and on
    // the column would round a top the chart's series say is square -- a stack is rounded by its
    // series' own `radius` and by `Chart.stack_radius`.
    bar_radius: float
    // How opaque a bar is, 0 to 1, over whatever its colour says (`fillOpacity`). Bars only: the
    // card and the reader name the colour at full strength.
    bar_opacity: float
    // **The card a widget raises beside a reading**: its face and its edge, `None` for the look's
    // own. The drawing has no card; these are here so that one value is the whole of a chart's look
    // -- see `controls.chart_card_layer`.
    card_face: Option<Color>
    card_edge: Option<Color>
}
```

The colours and sizes a chart draws with, which belong to the caller's look rather than here.

**A look is a value, not a repaint.** Everything below `text_width` is decoration a look may ask
for and a chart that asks for none draws exactly as it did before they existed: a solid grid in
`grid`, no slot rules, the cursor in the grid's colour, filled dots with no ring, an active dot
filled in its reading's colour, the sublabels as the labels, a bar as thick as its share of the
slot, square and opaque. Build one with `style_of` and change what the look changes with `with`.

### `style_of`

```
pub fn style_of(
    ink: Color,
    grid: Color,
    text_size: float,
    font: int,
    line_width: float,
    text_width: fn(string, float) -> float
) -> ChartStyle
```

A style in these colours and sizes, with every decoration at its plain default: a solid grid, no
slot rules, filled dots, opaque square bars. **The starting point for a look**, changed with `with`.

The proportions are the ones a window has always drawn a chart in: a bar fills 62% of its slot,
and the gutters are 2.6 and 1.9 times the text.

### `chart_of`

```
pub fn chart_of(labels: [string], series: [Series]) -> Chart
```

### `line_series`

```
pub fn line_series(name: string, points: [float], ink: Color) -> Series
```

### `bar_series`

```
pub fn bar_series(name: string, points: [float], ink: Color) -> Series
```

### `dot_series`

```
pub fn dot_series(name: string, points: [float], ink: Color) -> Series
```

### `series_of`

```
pub fn series_of(name: string, mark: Mark, values: [Option<float>], ink: Color) -> Series
```

A series with gaps: `None` is a position with no reading.

### `range_series`

```
pub fn range_series(name: string, lows: [float], highs: [float], ink: Color) -> Series
```

Bars from `lows[i]` to `highs[i]`. The shorter of the two decides how many.

### `points_shown`

```
pub fn points_shown(c: Chart, s: Series) -> int
```

How many points of a series are actually drawn.

**The shorter of the two, rather than an error or a guess.** A series with more points than
there are labels has points with nowhere to stand; one with fewer simply stops. Both happen
while data is still arriving, and neither is worth refusing to draw the rest of the chart over.

### `value_at`

```
pub fn value_at(c: Chart, s: Series, i: int) -> Option<float>
```

A series' reading at a position, or `None` -- past its end, or a gap.

### `start_at`

```
pub fn start_at(s: Series, i: int) -> Option<float>
```

Where a bar at a position starts, when the series says: `None` is the baseline -- or, for a series
in a stack, the segment below it (`bar_ends`), since a stacked series' `starts` are not read.

### `ink_at`

```
pub fn ink_at(s: Series, i: int) -> Color
```

The colour of the bar or dot at a position.

### `words_at`

```
pub fn words_at(s: Series, i: int) -> Option<string>
```

A reading's own words at a position, when the series gives them (`Series.words`); `None` leaves
the chart's words for its number.

### `long_label`

```
pub fn long_label(c: Chart, i: int) -> string
```

A position's long label: the long form when given, else the label.

### `Reading`

```
pub struct Reading {
    series: string
    value: float
    // A range bar's low end.
    start: Option<float>
    ink: Color
    // The reading's own words (`Series.words`), which stand for the whole reading -- a range's two
    // ends included -- where given.
    words: Option<string>
}
```

One series' reading at a position, as a card or a reader states it.

### `readings_at`

```
pub fn readings_at(c: Chart, i: int) -> [Reading]
```

Every series' reading at a position, in series order, leaving out the ones with none there.

**What a hover card and a reader are told, from the same `Chart` the drawing is drawn from** --
one set of numbers, so the words cannot drift from the picture.

## Stacks

### `stack_total`

```
pub fn stack_total(c: Chart, stack: string, i: int) -> Option<float>
```

A stack's total at a slot: the sum of the readings its series have there, or `None` where none
has one.

**Not said by the chart.** `recharts`' tooltip lists each series' own reading and no total
(`combineTooltipPayload`), and so do the card, the reader and the table here. A caller that wants
the total read out has it from this -- in the slot's long label, say.

## The value axis

### `y_gaps`

```
pub fn y_gaps(c: Chart) -> int
```

How many gaps this chart's value axis is divided into.

**It used to be the literal `4` in two places**, and that was fine until a chart of counts
needed its labels to be whole. With a fixed four gaps a span of 5 cannot have whole labels
without stretching the axis to 8 -- a 60% overshoot that squashes every bar. Letting the count
move instead makes 5 exact at five gaps, 3 exact at three, and 10 exact at five, with no
overshoot at all in any of them.

**The gridlines and the labels must agree about this**, which is why it is one function rather
than a number repeated. On an axis with `Nice` or `At` ticks it is one less than their count.

### `y_range`

```
pub fn y_range(c: Chart) -> Point
```

The range the value axis covers: up the side when the chart is upright, along the bottom when it
lies across.

**The bands are part of the range, not drawn on top of it.** A band outside the data's own range
would otherwise be clipped away, which redraws the chart's meaning in silence: a reading sitting
inside a normal range, drawn as though the range were somewhere else entirely. A domain is part
of it the same way, and the data is part of a domain's (see `Domain`).

### `ticks`

```
pub fn ticks(c: Chart) -> [float]
```

The values the value axis is ticked at, lowest first: where its gridlines and numbers go.

## Recharts' arithmetic

### `format_step`

```
pub fn format_step(rough: float, decimals: bool, correction: int) -> float
```

`getFormatStep`: the rough step rounded up to a twentieth (a tenth, for one digit) of its own
power of ten, plus `correction` of those, then up to a whole number when decimals are not allowed.

### `nice_ticks`

```
pub fn nice_ticks(low: float, high: float, decimals: bool) -> [float]
```

Five ticks over `[low, high]` as an axis left to choose its own draws them: `getNiceTickValues`.

### `nice_ticks_of`

```
pub fn nice_ticks_of(low: float, high: float, count: int, decimals: bool) -> [float]
```

`count` ticks over `[low, high]`, as an axis left to choose its own draws them: `getNiceTickValues`
at a `tickCount` (`recharts/es6/util/scale/getNiceTickValues.js`), widened to nice ends.

### `fixed_ticks`

```
pub fn fixed_ticks(low: float, high: float, decimals: bool) -> [float]
```

Ticks over a domain the axis was told: `getTickValuesFixedDomain` at five.

### `fixed_ticks_of`

```
pub fn fixed_ticks_of(low: float, high: float, count: int, decimals: bool) -> [float]
```

`count` ticks over a domain the axis was told: `getTickValuesFixedDomain` -- every step from the
bottom that is still below the top, and then the top itself.

**As `recharts` 3.8 draws them** (`recharts/es6/util/scale/getNiceTickValues.js`), which steps
until the top (`rangeStep(min, max, step)`) and, without decimals, rounds every tick. Until
2026-12-25 this was `recharts-scale`'s older rule, which stopped a whole step short of the top: an
acuity axis told 0.1 to 1.25 was ticked 0.1, 0.4, 0.7, 1.25 where the chart it was ported from
draws 0.1, 0.4, 0.7, 1, 1.25 -- without the line at 20/20.

## The words

### `number_words`

```
pub fn number_words(v: float) -> string
```

A number as an axis of `Nice` or `At` ticks prints it: as few decimals as it has, up to six, and
none when it is whole -- `0.45`, `1.35`, `-2.1`, `4`. JavaScript's `String(n)` with the float
noise rounded off, which is what `recharts` prints.

### `tick_said`

```
pub fn tick_said(c: Chart, v: float) -> string
```

What the value axis prints at a tick.

### `reading_said`

```
pub fn reading_said(c: Chart, v: float) -> Option<string>
```

A reading's words when the chart names them, or `None` for the caller's own number formatting --
a locale's, in `controls`.

### `range_said`

```
pub fn range_said(c: Chart, low: string, high: string) -> string
```

A range bar's reading, from its two ends already in words: the chart's `range_words`, or `low–high`.

## The geometry

### `left_room`

```
pub fn left_room(c: Chart, style: ChartStyle) -> float
```

Room left of the plot.

**Upright, the style's gutter, unless the widest number on the axis would not fit in it** -- a
five-digit axis, or words like `20/200` -- in which case enough for that, so a label never runs
into the plot it labels. **Across, the widest category name**, held to twelve ems so one long
name cannot squeeze the bars away; a name longer than that is cut short with an ellipsis.

**Across, with half an em on both sides of the name**: against the plot, and before it. The second
is for a widget: a reading's part lying across is its whole row, gutter and all, and a focus ring
is drawn inside the part it rings -- so with the widest name set flush against the row's left
edge, the ring ran over its first letter. The plot, and everything in it, sits half an em further
right than it did before 2026-12-24 for it.

### `bottom_room`

```
pub fn bottom_room(c: Chart, style: ChartStyle) -> float
```

Room under the plot: the style's, and a line more for a row of sublabels.

### `plot_box`

```
pub fn plot_box(c: Chart, box: Rect, style: ChartStyle) -> Rect
```

The box the data is drawn in: the chart's box less the room the labels need.

## The number axis

### `x_range`

```
pub fn x_range(c: Chart) -> Point
```

The range a number axis covers, low end first: its domain and every slot's number, widened to its
ticks' ends as the value axis is (`y_range`). A chart without a number axis answers 0 to 1.

### `x_ticks`

```
pub fn x_ticks(c: Chart) -> [float]
```

The numbers a number axis is ticked at, lowest first -- `recharts`' ticks for `<XAxis
type="number" tickCount={count}>`: `getNiceTickValues` over an open end, `getTickValuesFixedDomain`
over a domain given both ends. Empty on a categorical axis.

### `x_tick_said`

```
pub fn x_tick_said(c: Chart, v: float) -> string
```

What a number axis prints at a tick: its words, or the number as `tick_said` prints one.

## The places

### `y_at`

```
pub fn y_at(c: Chart, value: float, plot: Rect, style: ChartStyle) -> float
```

Where a value sits, vertically, on an upright chart. **Shared by the drawing and by anything
asking where a point is**, so the two cannot disagree -- which is the defect the calendar cost
twenty-two points to.

### `value_pos`

```
pub fn value_pos(c: Chart, value: float, plot: Rect, style: ChartStyle) -> float
```

Where a value sits along the value axis: `y_at` upright, the same share from the left across.

### `x_at`

```
pub fn x_at(c: Chart, index: int, plot: Rect, style: ChartStyle) -> float
```

Where a slot's centre sits, horizontally, on an upright chart: an equal share of the axis, or on a
number axis (`Chart.number_axis`) its number's place.

### `slot_pos`

```
pub fn slot_pos(c: Chart, index: int, plot: Rect, style: ChartStyle) -> float
```

Where a slot's centre sits along the category axis: `x_at` upright, down from the top across.

### `slot_step`

```
pub fn slot_step(c: Chart, plot: Rect) -> float
```

How far one slot's centre is from the next -- on a number axis, the closest two.

### `slot_box`

```
pub fn slot_box(c: Chart, index: int, plot: Rect, style: ChartStyle) -> Rect
```

The band of the plot a slot owns: a column upright, a row across. On a `Point` axis the two end
slots are halves, since their points stand on the plot's edges; on a number axis each slot owns
the stretch nearer its number than any other's, and the end ones reach the plot's edges.

### `slot_shares`

```
pub fn slot_shares(c: Chart) -> [float]
```

The share of the category axis each slot's box takes (`slot_box`), one per label, together 1:
what a widget lays a part per slot out by.

### `point_at`

```
pub fn point_at(c: Chart, index: int, value: float, plot: Rect, style: ChartStyle) -> Point
```

Where a reading is drawn.

### `slot_at`

```
pub fn slot_at(c: Chart, p: Point, plot: Rect, style: ChartStyle) -> int
```

The slot a point in the plot's box is over, or -1 for a chart with none. A point outside the plot
is held to the nearest end, so a pointer on the labels still names a slot.

**On a number axis, the slot whose number is nearest**, a point midway between two going to the
first: `recharts`' rule for its tooltip on a number axis (`calculateActiveTickIndex` in
`recharts/es6/util/getActiveCoordinate.js`, over the data's own numbers).

### `bar_ends`

```
pub fn bar_ends(c: Chart, s: Series, i: int) -> Option<Point>
```

A bar's two ends at a slot, as values -- where it starts (`x`) and where its reading takes it
(`y`) -- or `None` where its series has no reading: from the baseline, from its own start
(`Series.starts`), or in a stack from the top of the readings below it there.

**A series is found in its chart by value**, the first series equal to it, since the ones before
it in its stack are what it stands on; a series that is not in the chart stands alone.

### `bar_box`

```
pub fn bar_box(c: Chart, s: Series, index: int, plot: Rect, style: ChartStyle) -> Option<Rect>
```

The rectangle a bar is drawn as, or `None` where its series has no reading. In a stack, the
series' own segment.

### `bar_thickness`

```
pub fn bar_thickness(c: Chart, plot: Rect, style: ChartStyle) -> float
```

How thick a bar is: its share of the slot, and no more than the style's most.

## Drawing

### `chart_scene`

```
pub fn chart_scene(c: Chart, box: Rect, style: ChartStyle) -> scene.Scene
```

The whole chart, as ops.

### `chart_scene_at`

```
pub fn chart_scene_at(c: Chart, box: Rect, style: ChartStyle, at: int) -> scene.Scene
```

The whole chart with a cursor on slot `at`, or none for -1.

**The cursor is drawn here and not by the widget**, because it is a fact about where a reading is
and this is the one place that knows: a shaded band behind the slot on a chart with bars, a rule
through it on one of lines and dots, and each line's and dot series' reading there drawn larger.
A cursor a keyboard moves and nothing shows is a cursor only a screen reader can follow.

### `band_box`

```
pub fn band_box(c: Chart, index: int, plot: Rect) -> Option<Rect>
```

The box band `index` of a chart covers in `plot`, or `None` for a band it does not have.

### `label_at`

```
pub fn label_at(box: Rect, position: LabelPosition, offset: float, wide: float, size: float) -> Point
```

Where words `wide` across at `size` start, set in a box at a position: the baseline's left end.

**`recharts`' arithmetic** (`getCartesianPosition` in `recharts/es6/cartesian/getCartesianPosition.js`,
which `Label` calls for a `<ReferenceArea>`'s box): a point `offset` in from the edges a position
names, or the middle, with the text anchored at its start, middle or end across and its top, middle
or bottom down. **Down, as `recharts/es6/component/Text.js` sets one line**: anchored at the top
its baseline is a cap height (`0.71em`) below the point, at the middle half that, at the bottom on
the point.

### `curve_through`

```
pub fn curve_through(path: shape.PathBuilder, points: [Point], curve: Curve, across: bool)
```

A run of points added to a path, from a move to its first: joined straight, or by the monotone
curve (`Curve`) along the category axis -- x upright, y lying `across`.

**The monotone curve is d3-shape's `curveMonotoneX` step for step**, so a chart here and one from
`recharts` draw the same path: a run of one point is a move, of two a straight line, and from
three a cubic per gap whose control points sit a third of the way along it, on a tangent from
both neighbours at each inner point (d3's `slope3`) and from the one at each end (`slope2`). A
point equal to the one before it is skipped, as d3 skips it.

### `labels_shown`

```
pub fn labels_shown(c: Chart, plot: Rect, style: ChartStyle) -> [int]
```

Which category labels are drawn, by index, in order.

**Every one of them when they fit, and otherwise the last and every `k`th before it**, with `k`
the smallest step at which no drawn label reaches the next. Thirty dates across a card drew
thirty labels each from its slot's centre, and they overwrote one another into a grey bar; the
first application to draw one blanked all but every few labels itself, guessing at the width
it would be given -- and blanked them in the chart's table too, which is its accessible form.
`recharts` does this by default (`interval="preserveEnd"`), and this is that, kept evenly
spaced so a reader can count along the axis. **Across**, the same rule by height: a row shorter
than a line of text shares its label with the rows around it.

**The last one is the one kept** because on a chart of readings over time it is the newest, and
the newest is what a reader looks for first.

**Only the drawing thins.** `labels` is untouched, so the table a reader hears names every
position, and the slots do not move: a point still stands where it always did.

**An empty label occupies nothing**, so a caller that already left some blank is measured by
the ones it did name rather than thinned a second time against gaps that hold no ink.

**No `interval` option, deliberately.** The box arrives only when the chart is drawn -- inside a
window's canvas, after layout -- so a caller choosing a step is guessing at a width it has not
been given, which is exactly the workaround this replaces. A step larger than the one that fits
would be a matter of taste with no caller asking for it.

**On a number axis, none**: it prints its ticks' words (`x_ticks`, `x_tick_said`) where a
categorical axis prints its labels, and the labels name the slots to a reader and in the card.

### `label_start`

```
pub fn label_start(c: Chart, index: int, width: float, plot: Rect, style: ChartStyle) -> float
```

Where an x label of `width` starts: centred under its slot, and held inside the plot.

**Centred, because a label names the point above it.** Started at the slot's centre, every date
sat half its width to the right of its point and the last one hung off the chart's edge.

**Held inside the plot's left and right**, as charting libraries hold their end ticks: the first
label is pushed right until it starts at the plot's left, the last pushed left until it ends at
the plot's right. The plot and not the chart's whole box, because the box's only extra room is
the y labels' gutter on the left -- a date drawn into it would sit under the axis's numbers and
read as one of them -- and on the right the two edges are the same. A label wider than the whole
plot starts at its left.

### `axis_number`

```
pub fn axis_number(v: float) -> string
```

A number on an even axis.

**Whole numbers without a decimal point**, because an axis of counts reading "1.0, 2.0, 3.0"
says that something was measured to a tenth when it was counted.

## Small multiples

### `shared_domain`

```
pub fn shared_domain(charts: [Chart]) -> Domain
```

One domain that covers every one of `charts`, for drawing them side by side.

**Small multiples are many charts in a grid, and the grid is the caller's**: a chart has a box and
a scene, and laying several out is what a layout already does. What the grid cannot do is make
them comparable -- each chart chooses its own axis from its own data, and a panel whose 10 sits
where its neighbour's 50 does is a row of pictures that invites the wrong comparison. So this
is the one thing the library adds: the axis all of them would choose together, as a `Domain`
to give each. With `Nice` ticks it is itself a nice range, so each panel ticks the same values.

The first chart's `ticks` decide how; an empty list is an open domain.
