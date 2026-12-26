# Local release and deployment

## Clean checkout

Use the [quickstart](../README.md#try-it-locally) to build the native engine and
generate the grid. The core setup uses about 55 MB of wheels and keeps them in
`.venv`. Budget 250 MiB for core setup. Browser setup can download about
200 MB and uses a separate node_modules and browser cache. With a system
CMake 3.21 or newer, the native engine also builds directly via
`cmake --preset release` and `cmake --build --preset release`.

For offline provisioning, download the locked core wheels on the target
platform with the following command.

```sh
python3.12 -m pip download --require-hashes --only-binary=:all: -r tools/core.lock -d wheelhouse
PIP_NO_INDEX=1 PIP_FIND_LINKS=wheelhouse make setup-core
```

For replay alone, `npm --prefix web ci --no-fund --no-audit` installs the
locked dependencies. `make setup-web` also installs Playwright Chromium for
the browser tests and recording. `make web-build` produces `web/dist`. Start
an offline production preview using the standard library.

```sh
python3.12 -m http.server 4173 --bind 127.0.0.1 --directory web/dist
```

Open the [replay](http://127.0.0.1:4173/), the
[illustrated walkthrough](http://127.0.0.1:4173/guide/article.html) or the
[case gallery](http://127.0.0.1:4173/guide/cases.html). Each case works with a
static file server. To preview the packaged release under a repository prefix,
run `make release-preview` and open the [subpath replay](http://127.0.0.1:4174/rank241/).

## Reproduce and package

Run the evaluation commands in the [measurement method](method.md) and install
FFmpeg with an H.264 encoder plus ffprobe for the local recording. Use
`make verify-all` for the cumulative release audit. Artifacts stay under
`artifacts/phase-08/`. The static ZIP contains only the allowlisted site. The
separate media ZIP contains silent MP4s, captions, posters and a transcript.
The case gallery also links a smaller archive of synthetic request examples
and JSON schemas.

The repository and site URLs are pending owner review. The loopback addresses
above are usable while the local server runs.

After owner authorization, upload the contents of the tested static ZIP to a
static host as its deployment root. On a repository subpath, keep the output
tree together and serve directory index files, JSON, CSS, JS, and WebP with
their normal MIME types. Check the opening case, graph deep link and gallery
at the assigned URL. Use the approved project license and retain the bundled
third-party notices. [License proposal](LICENSE.proposed.txt)
