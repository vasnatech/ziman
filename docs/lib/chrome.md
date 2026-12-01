# `chrome`

The window's own title bar: a bar the application draws, in a window the window manager has been
asked not to frame.

**This module exists because the alternative does not.** A ziman window's bar is drawn by the
window manager -- GNOME Shell and mutter on this desktop -- and no X11 protocol lets a client
paint it: not its colour, not its font, not its buttons. So "restyle our title bar" is not a
request that can be answered. Dropping the frame and drawing the bar in the window's own pixels
is the only route, and it is the one GTK, Chrome and VS Code all take.

**What is here and what is in `window`.** `window` has the four asks a platform understands --
the frame off, a drag handed to the manager, maximize, minimize -- and knows nothing about
widgets. This has the bar: what it looks like, what each of its parts is called, what a press on
one means, and where the resize edges are now that the manager is not providing any. The split is
`desktop`'s: one module per thing a backend has to do, none of them knowing about the others.

**Three things an application still owns**, and they are not oversights:


```
* **Whether to use it at all.** `window.Options.decorated` is `true` by default and a window
  that drops its frame without drawing a working bar is a window the user cannot move. This is
  opt-in, per window.
* **Closing.** `perform` answers whether the user asked to close; it does not close, for the
  same reason `window` delivers a `Close` event rather than exiting -- a program with unsaved
  work must be able to refuse.
* **Reading the state back.** `Bar.maximized` and `Bar.allowed` are facts the window manager
  owns, and asking it costs a round trip. The application decides when to pay for one; the
  answer is a `Resize`, which is the event a maximize produces.
```

`use chrome` -- or `use chrome.Name` to bring one item in bare.

### `Bar`

```
pub struct Bar {
    title: string
    // The application's mark, drawn at the leading edge. `None` leaves the title where it is rather
    // than shifting it, because the title is centred in the bar and not placed after the icon.
    icon: Option<widget.Icon>
    // Whether the window is maximized, which decides the middle button's glyph and what pressing it
    // asks for. From `window.state`.
    maximized: bool
    // What the window manager says the user may do, from `window.allowed`. A button for something
    // that is not allowed is drawn disabled rather than left out, so the bar does not change width
    // when the window moves to another workspace.
    allowed: window.Actions
    // Whether something modal has the window: a dialog is open in the content below this bar.
    //
    // **The bar dims with the rest of the window and takes nothing while it is true.** A scrim says
    // the window is blocked; a title bar that stayed bright over a dimmed window would be the one
    // live-looking strip on a blocked window, which is the defect `controls.paint_scrolled` exists
    // for one layer down -- a scroll bar painted over the dialog in front of it, undimmed while the
    // scrim greyed everything beside it.
    //
    // **The window controls go inert with it, which is a real cost and is deliberate.** The other
    // reading is coherent: the bar stands in for the window manager's frame, and no application's
    // dialog may dim *that*. It was rejected because the dialog here is inside this window rather
    // than a window of its own -- there is one surface, and half of a surface cannot be blocked. It
    // is also what libadwaita's `AdwDialog` does to its parent's header bar, and that is the
    // desktop this draws on.
    //
    // **Derived from the laid content, each time the window is laid out** -- `widget.modal_within`
    // of the tree below the bar. Asking the *finished* window instead would latch it on for good:
    // the blocked bar is itself a key-taking layer, so it would answer its own question yes.
    blocked: bool
    // Which of the bar's own controls the pointer is on, or `""` for none.
    //
    // **The bar keeps its own hover rather than borrowing the window's.** This was the application's
    // `Frame.hovered` at first, and the bar never lit up: a frame's hover is whatever the *showing
    // screen* tracks, and no screen has ever heard of a title bar, so the name was never one of
    // these and the window's move-skip went on discarding every frame. Measured: hovering a window
    // control painted **zero frames** and changed **zero pixels**. It is the same mistake
    // `controls.tip_words` was in, and the fix is the same -- the thing that owns the control owns
    // the fact about it.
    hovered: string
    // When the drag area was last pressed, on the clock the application hands `pressing`.
    //
    // **This is what makes a double click possible at all**, and the reason it is a *time* and not
    // a count: a press on a title bar has to start a drag immediately -- waiting to see whether a
    // second one is coming would make every window drag feel broken -- so the first press moves and
    // the second maximizes. Nothing in `controls.Input` counts clicks, because nothing else in this
    // library needs it.
    pressed_at: int
}
```

What a window's own bar shows, and the two facts about the window it cannot work out for itself.

**Built fresh every frame except for `pressed_at`**, which is the one thing here that is memory
rather than a description: everything else is either the application's (the title, the icon) or
the window manager's (the state, the actions), and a bar that cached those would draw a stale
maximize glyph after the user tiled the window with a keyboard shortcut.

### `double_click_millis`

```
pub val double_click_millis = 400
```

How close together two presses have to be to be one double click, in milliseconds.

**400, which is what X11 toolkits have used for thirty years** and what GTK still defaults to.
It is not read from the desktop: `org.gnome.desktop.peripherals.mouse double-click` holds the
user's setting, and reading it would mean a D-Bus dependency in a module that has none, for a
number almost nobody changes. Named so that an application that does read it can say so.

### `resize_margin`

```
pub val resize_margin = 8.0
```

How far inside the window's own edge a press counts as a resize rather than as content.

**With no frame there is no resize border either**, so these are our pixels and this is the
number that decides how forgiving the grab is. Eight points is what GTK's shadow-based grab
region works out to and is comfortably over the 24-point minimum target in *one* axis -- a corner
is 8 by 8, which is small, and is why the corners are not the only way to resize.

### `drag_name`

```
pub val drag_name = "chrome-drag"
```

The names the bar's own controls carry, which are what a press is routed by.

**Public because routing a press is the application's job**, not because anything here is
configurable: an application finds the control under the pointer in its laid tree, exactly as it
does for every other press, and hands the name to `pressing`. These are the names it will see.

### `minimize_name`

```
pub val minimize_name = "chrome-minimize"
```

### `maximize_name`

```
pub val maximize_name = "chrome-maximize"
```

### `close_name`

```
pub val close_name = "chrome-close"
```

### `title_name`

```
pub val title_name = "chrome-title"
```

The title's own label. **Named like the rest, although nothing presses it**: a name is how a test
finds a node and how click-to-source finds a widget, and the title is the one part of this bar
whose *position* is a claim worth checking.

### `blocked_name`

```
pub val blocked_name = "chrome-blocked"
```

The scrim a blocked bar draws over itself, and the name every point on it then answers to.

**Named and owned, because that is what makes the bar swallow the press it refuses.** A point on
a blocked bar reports this name, `owns` says yes, and `pressing` finds no control called it and
asks for nothing -- so the press is consumed rather than offered to whatever the bar is over. It
is the whole-bar case of the rule `owns` was written for one button at a time.

### `bar_of`

```
pub fn bar_of(title: string) -> Bar
```

A bar with nothing but a title: no icon, not maximized, and everything allowed.

**Everything allowed is the right default for the same reason `window.actions_of` reads an empty
list that way**: a bar that greys its buttons until it has been told otherwise is a bar that is
dead on the first frame.

### `owns`

```
pub fn owns(name: string) -> bool
```

Whether the control called `name` is one of the bar's.

**A caller needs this as well as `pressing`, because `None` has two meanings.** A press on a
button the window manager forbids asks for nothing, and so does a press on a control that is
nothing to do with the bar -- but the first one has been *consumed* and must not then be offered
to the window's content, and the second must. A disabled control that still let the press through
to whatever is behind it is the defect this prevents.

### `control_at`

```
pub fn control_at(laid: widget.Laid, at: geom.Point) -> string
```

The bar's own control under a point, or `""` for none of them.

**One walk, in one place.** An application has the laid tree and the point and could do this
itself, but then the knowledge that the deepest owned name wins -- a button inside the drag area
is both -- would live at every call site instead of here.

### `BarMove`

```
pub struct BarMove {
    bar: Bar
    changed: bool
}
```

Where the pointer is now, named by `control_at`, and **whether a pixel changed**.

**Two answers, for the reason `frame.Ticked` carries two.** A move that leaves the pointer on the
same control changes nothing, and a window that redrew for it would redraw for every pixel the
mouse crosses; a move onto or off a window control changes its face and must be drawn. Only the
caller knows how to redraw, and only this knows whether there is any point.

### `moving`

```
pub fn moving(b: Bar, name: string) -> BarMove
```

### `Gesture`

```
pub enum Gesture {
    // Drag the window. Handed straight to the window manager, which takes the grab from there.
    Move
    Resize(window.Edge)
    Minimize
    // **Toggle**, not "maximize": which way it goes is `Bar.maximized`, read when it is performed
    // rather than when it is asked for, so a state change between the two cannot invert it.
    Maximize
    Close
}
```

What a press on the bar, or on the window's edge, is asking for.

### `BarStep`

```
pub struct BarStep {
    bar: Bar
    gesture: Option<Gesture>
}
```

### `pressing`

```
pub fn pressing(b: Bar, name: string, at_millis: int) -> BarStep
```

What a press on the control called `name` means, and the bar afterwards.

`at_millis` is a monotonic clock reading -- `clock.millis()` -- and is only ever compared with
the last one, so its origin does not matter.

**A button the window manager does not allow answers `None`**, which is the same answer as a
press on nothing: the bar draws such a button disabled, and this is the half that makes the
drawing true. Checking it in one place rather than at each button is why `allowed` is a field.

### `edge_at`

```
pub fn edge_at(at: geom.Point, within: widget.Size, margin: float) -> Option<window.Edge>
```

Which edge or corner the point is in, or `None` for the content.

**Corners win over sides**, which is the only interesting thing in the arithmetic: a point in the
top-left corner is in the top margin *and* the left margin, and answering `Top` for it would make
the corners unreachable -- the user would resize one axis at a time everywhere.

`within` is the window, in the same units as `at`. Pure, so the whole rule is checkable without a
window: this is the one piece of a title bar that is easy to get subtly wrong and impossible to
see wrong, because an off-by-one here is a corner that resizes the wrong way one point in.

### `cursor_for`

```
pub fn cursor_for(e: window.Edge) -> widget.Cursor
```

The pointer shape over an edge.

**The four sides reuse the divider cursors on purpose.** A window's left edge and a column
boundary resize in the same direction, so `ResizeAcross` is the honest answer for both; the
corners are the two shapes that did not exist before this module and are now `ResizeDownRight`
and `ResizeDownLeft`.

### `perform`

```
pub fn perform(w: window.Window, b: Bar, g: Gesture) -> Result<bool, string>
```

Does what the gesture asks of the window manager, and answers **whether the application should
now close**.

`true` comes back for `Close` alone, and this function does not act on it: a program with unsaved
work must be able to refuse, which is the same reason `window` delivers a `Close` event instead
of exiting. Everything else is performed and answers `false`.

**The maximize toggle reads `Bar.maximized` here rather than when the press happened**, so a
state change in between cannot invert it.

## What it looks like

### `bar_height`

```
pub fn bar_height(b: Bar, f: controls.Frame) -> float
```

How tall the bar is, answered without building it.

**The application needs this before it can lay anything out, and the bar needs the laid-out
content before it knows whether it is blocked** -- so the height has to be answerable on its own
or the two would chase each other round: the content is laid below a bar whose height depends on
a scrim that depends on a dialog in the content. The height does not in fact change when the
scrim appears, and that is exactly the kind of invariant that holds until it does not; this makes
it structural instead. `bar_widget` is measured by the same function, so there is still one
number.

### `bar_widget`

```
pub fn bar_widget(b: Bar, f: controls.Frame) -> widget.Widget
```
