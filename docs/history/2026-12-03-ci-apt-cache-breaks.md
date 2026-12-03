## CI: cached packages that upgrade the runner's own

**Graphics tests (OpenGL, Direct3D)** failed on `main` after PR #645, in
its install step, before any test ran.  Its packages came from the Actions
cache (`.github/actions/deps`), which a job earlier that day had filled
from the mirror: by then Ubuntu had published `libasound2t64` and
`libasound2-data` 1.2.11-1ubuntu0.5, a step past the runner image's
0ubuntu0.3.  `tools/ci/install.sh` installs a cache with one `dpkg -i`,
which takes the files in name order, so `libasound2-data` came first; it
breaks the image's older `libasound2t64`, dpkg refused it and left the
pair half-installed, and apt's two retries could not repair that.

- **Fix:** the cache is installed with `dpkg --auto-deconfigure`, which
  deconfigures the broken package for the moment, upgrades it from the
  same set of files and configures both.  Checked with two made-up
  packages in the same relation, in a scratch dpkg root: plain `dpkg -i`
  fails as CI did, and with `--auto-deconfigure` both end up configured.
- Changing `install.sh` also changes every profile's cache key, so the
  next run of each job fills its cache afresh.
