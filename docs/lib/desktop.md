# `desktop`

The desktop backend's adapter, both ways: a `window.Event` as a `controls.Input`, and a
`scene.Scene` onto the window's pixels.

**This module exists so that `lib/ui/` need not know what X11 is.** The control set -- buttons,
fields, lists, menus, dialogs -- is the same logic whatever is drawing it, and the thing that
differs between a desktop, a terminal and a browser is only how an event arrives. So the shared
half names keys (`controls.Key`), each backend has an adapter like this one, and `lib/ui/browser`
will be another of these rather than another copy of the controls.

It was not always so. `controls.Input` used to carry `window.KeyPress` directly, on the argument
that a key vocabulary of its own would be a third copy of fifteen magic numbers. That held with
one backend. With more than one it inverts: a vocabulary in the shared layer is the *one* copy,
and this file is where the numbers stop.

**The keysym numbers are still in exactly one place**, and it is not here: this maps
`window.key_name`'s output, which is the name X11 already agreed on, so adding a key means
touching `window.zm` and this table and nothing else.
**The repaint half lives here too, and that is the reason this file is `desktop` rather than
`events`.** Joining a renderer to a window is exactly the backend-specific work this module
exists to hold: `raster` knows nothing about windows and `window` knows nothing about scenes --
deliberately, each says so in its own header -- so something has to own a surface, remember what
it last showed, and work out what to send. That something is backend glue, and this is where the
backend glue goes.

`use desktop` -- or `use desktop.Name` to bring one item in bare.

### `set_cursor`

```
pub fn set_cursor(w: window.Window, c: widget.Cursor) -> Result<unit, string>
```

What a window event means to the control layer, or `None` for one it has no use for.

**Pixels become points here**, which is the input half of the unit: a pointer position arrives
from the display in device pixels and every function in `lib/ui/` expects points. One conversion,
at the edge, for the reason `widget.Density` gives.

`Resize`, `Close`, `FocusIn`, `FocusOut` and `Exposed` answer `None` -- not because they do not
matter, but because they are the *application's* business: a control cannot decide whether a
window should close.
The pointer's shape over this window.

**Both halves of this mapping live in one commit and must stay that way**, which is the note
`atspi.code_of` carries for the same reason: `Cursor` is switched on without a default arm, so
a new shape is a compile error that leads here, and the C answers the ordinary arrow for any
number it does not know rather than guessing.

### `input_of`

```
pub fn input_of(e: window.Event, d: Density) -> Option<controls.Input>
```

### `stroke_of`

```
pub fn stroke_of(k: KeyPress) -> controls.Keystroke
```

A keystroke with its modifiers, from the platform's own.

## Repainting

### `Painter`

```
pub struct Painter {
    surface: raster.Surface
    // `None` before the first frame, and after `forget`.
    shown: Option<scene.Scene>
    // What the surface was made for, so a resize or a changed ratio is noticed rather than refused.
    width_pt: float
    height_pt: float
    px_per_pt: float
}
```

A window's pixels, kept between frames, with the scene they last showed.

**Keeping the last scene is the whole mechanism.** `raster.damage_between` can say what changed
between two scenes, but only if the previous one still exists -- and because a `Scene` is an
immutable value, keeping it costs a reference rather than a copy. That is what makes this a few
lines rather than a change to the widget tree: F271 made the tree pure and rebuilt every frame,
so there is nowhere in a widget to record "I changed", and no need for one.

### `Repaint`

```
pub struct Repaint {
    // The painter for the next frame. Values are immutable, so the remembered scene comes back this
    // way: `p = try desktop.repaint(p, ...).next` is the shape of a loop.
    next: Painter
    // The pixels redrawn, as one entry per region, and **empty when the scene was unchanged** --
    // in which case nothing was drawn and nothing was sent to the display at all. Worth reading:
    // it is the signal that a loop can afford to wait for the next event rather than spin.
    //
    // **Several, because two distant changes are cheaper as two rectangles than as the box
    // between them** -- see `raster.damage_regions`. It was one `Option<Painted>` until
    // 2026-11-14; a caller that only wants "did anything change" asks `len(regions) > 0`, and one
    // that wants the extent can union them.
    regions: [raster.Painted]
}
```

What one `repaint` did.

### `painter_of`

```
pub fn painter_of(width_pt: float, height_pt: float, px_per_pt: float) -> Result<Painter, string>
```

### `painter_fitting`

```
pub fn painter_fitting(
    p: Painter,
    width_pt: float,
    height_pt: float,
    px_per_pt: float
) -> Result<Painter, string>
```

The painter at a new size, **over the pixels it already has** where they are big enough.

This is `painter_of` for a window that is already running, and the difference is the canvas:
`raster.surface_fitting` keeps the buffer when the new frame fits in it, where `surface_of`
allocates four floats a pixel every time. A drag of a window's edge passes through a new size
every few milliseconds and each one used to throw 25 MB away -- see `surface_fitting`, which
carries the measurement and the two bounds it grows and shrinks by.

What is *not* kept is `shown`: the frame has a new shape, so the next repaint draws all of it.

### `forget`

```
pub fn forget(p: Painter) -> Painter
```

Forgets what the window is showing, so the next `repaint` redraws all of it.

**This is what an `Exposed` event needs**, and without it a damage-driven loop is wrong rather
than slow: a compositor can lose a window's contents and ask for them again, and the scene has not
changed, so `damage_between` would correctly answer "nothing" and the window would stay blank. The
same applies after anything else draws over the window behind this code's back.

### `repaint`

```
pub fn repaint(
    p: Painter,
    w: window.Window,
    s: scene.Scene,
    o: raster.Options
) -> Result<Repaint, string>
```

Draws `s` onto the window, redrawing **only what changed** since the last call.

The whole of the damage path in four steps: ask `raster.damage_between` what differs from the scene
this painter last showed, redraw that rectangle with `raster.draw_into_region`, send that same
rectangle with `window.present_region`, and remember the scene for next time. A first frame, or one
after `forget`, redraws everything because the surface holds no known scene.

**A resize makes a new surface rather than an error.** `draw_into_region` refuses a scene whose
size does not match its surface -- correctly, since the two must agree -- but a caller whose window
just resized should not have to notice that, so a changed size or ratio is taken as the resize it
is. The next frame is a full one, which is right: none of the old pixels mean anything.

## Telling an input method where to put itself

### `caret_on_screen`

```
pub fn caret_on_screen(
    at: window.Position,
    laid: widget.Laid,
    d: Density,
    focused: string
) -> Option<window.Region>
```

Where the caret is **on the screen, in pixels**, which is the one thing an input method needs
that an application cannot work out on its own.

`at` is the window's own corner, from `window.origin`; the caret's box comes out of the laid
tree, where `controls` names it. Both halves are needed because ibus's `SetCursorLocation` is
defined in root coordinates and a window only knows where its caret is inside itself -- without
the first the candidate list sits at the corner of the display, and without the second it sits
at the corner of the window.

**`None` is the ordinary answer**, not an error: a caret is drawn by a field that has the focus,
so a window whose focus is on a button has none and the method should be left where it was.

The arithmetic is here, and the `ibus` call is not, so that this module keeps no dependency on
an input method and stays testable without one. An application writes:


```
if Some(box) = desktop.caret_on_screen(try window.origin(w), laid, density, focused) {
    ibus.caret_at(box.x, box.y, box.width, box.height)
}
```

**`focused` was added on 2026-11-15, and without it this answered the wrong caret.** Every text
field put a caret box in the tree, so `node_named` handed back the first one in document order
-- which is the field nearest the top left, not the one being typed into. An input method's
candidate list therefore opened under some other field. The caret is still in every field's
layout (it is a layout participant; see `widget.collect`), so the focused control is what picks
the right one, exactly as painting does.

### `input_in`

```
pub fn input_in(
    w: window.Window,
    e: window.Event,
    d: Density
) -> Option<controls.Input>
```

The same as `input_of`, except that it can reach the clipboard.

**A second door rather than a changed one**, because `input_of` is pure and worth keeping that
way: everything that tests it, and everything that replays recorded events through it, would
otherwise need a live window. This one is for an application's real loop.

**Ctrl+V is turned into the text it means, here.** `Input.Paste` carries text rather than an
intention precisely so that `controls` never reaches a platform -- see F273, and the comment on
`controls.Input.Paste`. Ctrl+C and Ctrl+X are the other half and are not here, because what to
copy is the *field's* answer, not the keystroke's: a control hands it back on
`EntryStep.clipboard`, and the application passes that to `window.put_clipboard`.

## Handing a link to the desktop

### `open_url`

```
pub fn open_url(url: string) -> Result<unit, string>
```

Open a URL in whatever the desktop uses for one: the user's browser, their mail client, their
file manager.

**A window has nowhere to navigate to**, which is the difference between an application and a
page. A web front end writes `window.location.href = url` and the same tab becomes the other
site; a desktop application has to ask the desktop, and this is where that asking belongs --
beside `window.put_clipboard`, for the same reason: it is the one door between a program's own
world and the machine it is running on.

**It does NOT wait.** The opener returns as soon as it has handed the URL over, and the browser
it starts outlives this program -- `process.release` says so, rather than leaving a child to be
reaped by a window that is busy painting.

**The URL is passed as an ARGUMENT and never through a shell**, so a URL containing `;` or a
backtick is a URL and not a command. That is the whole reason this is not two lines at each
call site.

It is still worth showing the address as well as opening it: a machine with no opener, a
headless session, or a sandbox without permission all answer `Err` here, and a person who can
read the link can always paste it themselves.

### `openable`

```
pub fn openable(url: string) -> bool
```

**`http` and `https` only.** `open_url` hands its argument to whatever the desktop has
registered, and a desktop will cheerfully open `file:///`, `smb://` or a scheme some other
application claimed. A link that arrived over the network is not a thing to hand that power to,
and no caller of this has ever wanted anything but a web address.

## The faces a window draws in

### `text_font_paths`

```
pub fn text_font_paths() -> [string]
```

Where the common distributions keep a proportional face for text, best first.

### `mono_font_paths`

```
pub fn mono_font_paths() -> [string]
```

Where they keep a monospaced one, for the look's `code` role, best first.

**Liberation Mono first because Liberation Sans is first above**: a machine with one usually has
the other, and a window whose two faces come from one family looks like one window.

### `italic_font_paths`

```
pub fn italic_font_paths() -> [string]
```

Where they keep the italic of a text face, for the look's `emphasis` role, best first.

**The text faces' own italics, in `text_font_paths`' order**, so the first one found is usually
the italic of the face the window draws its text in: a window whose upright and italic come from
two families looks like two windows. A machine with none is not an error -- see
`controls.TypeScale.emphasis`, which draws upright when the window loaded no italic.

### `first_font`

```
pub fn first_font(paths: [string]) -> Option<font.FontRef>
```

The first of `paths` that exists and reads as a face, or `None`.

**A file that is there and does not load is passed over, not an error**: a broken symlink or a
face this reader cannot parse is the next path's business, which is what a list in order of
preference is for.
