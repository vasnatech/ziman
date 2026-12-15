# `websites`

One directory per site, named after the domain it is served at. Each directory is a complete static
site -- no build step, no dependencies, no generator.

| directory | domain | what it is |
| --- | --- | --- |
| `ziman.dev/` | ziman.dev | The language's public page: the pitch, a runnable taste, real error output, the standard library, and links to the manuals and examples in this repository. |

## Deploying

`ziman.dev/` is deployed to **Cloudflare Pages** by `.github/workflows/cloudflare-pages.yml`, on
every push to `main` that touches `websites/ziman.dev/**`, and on demand through *Actions -> Deploy
ziman.dev (Cloudflare) -> Run workflow*. It is a Direct Upload of the directory: no build step,
because the site is three static files.

The job first runs `python3 tools/check_site.py websites/ziman.dev` -- **and so does `make check`,
since 2026-11-15, through `site-check` in `docs-check`.** It did not until then, and the cost was
four red deploys in a row: a day's work added four worked examples, the page has to link every one
of them, and nothing local knew. A gate that only runs at deploy time tells you after the push. It asserts the files are present, the title survived, `CNAME` still names the directory's
domain, and `index.html` has no unclosed or stray tags. Then `cloudflare/wrangler-action` uploads
the directory with the `CLOUDFLARE_API_TOKEN` and `CLOUDFLARE_ACCOUNT_ID` repository secrets.

**Live at <https://ziman.dev> and <https://www.ziman.dev>.** Both are `CNAME` records to
`ziman-dev.pages.dev`, proxied, written by Cloudflare itself when the custom domains were added to
the Pages project -- the apex needs no `A`/`AAAA` workaround because Cloudflare flattens it.
Certificates are Cloudflare's and renew themselves. The project also keeps its own
`ziman-dev.pages.dev` address, and each deployment gets a permanent preview URL of its own.

`CNAME` in the site directory sets nothing -- neither host reads it -- but the check asserts it
still names the directory's domain, so it stays as a record of what the directory is for.

**A missing path returns the page with a 200, not a 404**, which is Cloudflare Pages' default for a
site with no `404.html`. Harmless for one page; add a `404.html` to the directory if that ever
matters.

### Known for next time

`wrangler pages project create` now delegates to "the latest version of Cloudflare Pages, now part
of Cloudflare Workers", and that delegation fails unless it is run where it can find static files.
This project was created with `--force`, which uses Cloudflare Pages directly; wrangler says that is
needed once only. Cloudflare is folding Pages into Workers, so moving this to a Worker with static
assets is a likely future change -- cheap for three files, but it would mean a different workflow
(`wrangler deploy` with an `assets` block rather than `wrangler pages deploy`).

## Keeping the page true

The page makes claims that the repository can disprove. When one of these changes, change the page:

- The **taste example** and its output are `tests/lang/readme_example.zm` and its `.out`, run by
  `make check` on every change. The page's copy must stay character-identical to them.
- The **error messages** were captured from the built `ziman` binary with `--check`. Re-capture them
  if a diagnostic's wording changes.
- The **counts** -- fixtures in `tests/lang`, repositories in the sample backend -- and the
  **experimental markers** (`*`), which are the modules carrying `#![experimental]` in `lib/`.
- The **manual links** point at `docs/*.md` on the `main` branch; the **example links** at
  `docs/lib/examples/`.
- The **editor section** quotes the extension's version in the symlink path
  (`ziman-lang.ziman-0.3.0`), which is `editors/vscode/package.json`'s `version`, and the four
  editors' server configuration, which is `editors/vscode/README.md`'s.
- The **screenshots** (`shot-vitals.png`, `shot-assessments.png`) are the health-record desktop
  client's vitals and assessments screens, drawn by its own render probe and not by a screenshot
  tool. They live in the "Built with Ziman" section; the hero carried a third, `shot-hero.png`,
  until 2026-12-15, when it was dropped and the page stated the two applications in prose instead:

      cd ../health-record/health-record-frontend-ziman
      ZIMAN_MODULE_PATH=src/main/ziman ../../ziman/ziman-gui src/test/other/shot.zm -- /tmp/hr.png
      magick /tmp/hr-vitals.png -resize 1888x -strip -colors 220 -depth 8 shot-vitals.png

  Re-draw them when the client's look changes; `check_site.py` only checks that they are present,
  not that they are current. The records in them are invented, as that probe's test data always is.

A missing file is the one claim the checker does make: every relative `src` and `href` on every
page must resolve to a file in the directory, so a renamed image fails the gate instead of
deploying as a broken icon.
