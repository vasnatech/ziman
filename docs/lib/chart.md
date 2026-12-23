# `chart`

A line or a bar chart, drawn into a scene.

**A drawing, not a widget.** No window, no pointer, no state: this turns numbers and a box into
the ops that draw them, which is what lets a chart go into a PDF or a PNG as readily as into a
window. A chart that existed only as a control could not be exported, and an exported report is
where a chart is most often actually read.

**Two marks and not a grammar of graphics**, which is a measurement rather than a preference:
see `docs/design/charts.md`.

`use chart` -- or `use chart.Name` to bring one item in bare.

### `Mark`

```
pub enum Mark {
    Line
    Bars
}
```

How a series is drawn.

### `Series`

```
pub struct Series {
    name: string
    mark: Mark
    points: [float]
    ink: Color
}
```

One run of numbers, drawn one way, in one colour.

**Numbers against labels, not pairs.** The axis is categorical -- a point's x is its index --
so a pair would carry an x that is always its own position, and a caller could write two series
whose points disagreed about where the third label is.

### `Band`

```
pub struct Band {
    from: float
    to: float
    ink: Color
}
```

A shaded range across the whole width, behind everything.

**This is the feature that is not decoration.** A reading is meaningful against a range, and a
chart that drew the line and left the range out has shown the number and hidden the meaning.

### `Chart`

```
pub struct Chart {
    // One per position on the x axis. A series longer or shorter than this is drawn only as far as
    // the two agree -- see `points_shown`.
    labels: [string]
    series: [Series]
    bands: [Band]
}
```

### `ChartStyle`

```
pub struct ChartStyle {
    ink: Color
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
}
```

The colours and sizes a chart draws with, which belong to the caller's look rather than here.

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

### `points_shown`

```
pub fn points_shown(c: Chart, s: Series) -> int
```

How many points of a series are actually drawn.

**The shorter of the two, rather than an error or a guess.** A series with more points than
there are labels has points with nowhere to stand; one with fewer simply stops. Both happen
while data is still arriving, and neither is worth refusing to draw the rest of the chart over.

### `y_gaps`

```
pub fn y_gaps(c: Chart) -> int
```

How many gaps this chart's y axis is divided into.

**It used to be the literal `4` in two places**, and that was fine until a chart of counts
needed its labels to be whole. With a fixed four gaps a span of 5 cannot have whole labels
without stretching the axis to 8 -- a 60% overshoot that squashes every bar. Letting the count
move instead makes 5 exact at five gaps, 3 exact at three, and 10 exact at five, with no
overshoot at all in any of them.

**The gridlines and the labels must agree about this**, which is why it is one function rather
than a number repeated: a grid drawn at quarters beside a range divided into fifths would put
every label between two lines.

### `y_range`

```
pub fn y_range(c: Chart) -> geom.Point
```

### `plot_box`

```
pub fn plot_box(c: Chart, box: Rect, style: ChartStyle) -> Rect
```

The box the data is drawn in: the chart's box less the room the labels need.

### `y_at`

```
pub fn y_at(c: Chart, value: float, plot: Rect, style: ChartStyle) -> float
```

Where a value sits, vertically. **Shared by the drawing and by anything asking where a point
is**, so the two cannot disagree -- which is the defect the calendar cost twenty-two points to.

### `x_at`

```
pub fn x_at(c: Chart, index: int, plot: Rect, style: ChartStyle) -> float
```

Where a slot's centre sits, horizontally.

### `chart_scene`

```
pub fn chart_scene(c: Chart, box: Rect, style: ChartStyle) -> scene.Scene
```

The whole chart, as ops.

### `labels_shown`

```
pub fn labels_shown(c: Chart, plot: Rect, style: ChartStyle) -> [int]
```

Which x labels are drawn, by index, left to right.

**Every one of them when they fit, and otherwise the last and every `k`th before it**, with `k`
the smallest step at which no drawn label reaches the next. Thirty dates across a card drew
thirty labels each from its slot's centre, and they overwrote one another into a grey bar; the
first application to draw one blanked all but every few labels itself, guessing at the width
it would be given -- and blanked them in the chart's table too, which is its accessible form.
`recharts` does this by default (`interval="preserveEnd"`), and this is that, kept evenly
spaced so a reader can count along the axis.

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
