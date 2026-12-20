# 0023. Fast test builds start from a kept build

Status: Accepted, 2026-12

## Context

A full build of every platform takes 10 to 15 hours on free runners
([ADR 0001](0001-build-on-github-actions.md)), even when only one Khoj page
changed. Testing a small change should not take a day.

Other Chromium forks were checked. ungoogled-chromium builds from scratch in
stages, like Khoj. Helium adds a compiler cache (sccache), but GitHub's free
cache holds 10 GB per repository, too little for five platforms, and a cache
does not help the final link, which takes one to two hours with ThinLTO.
Cromite keeps its build folder on its own servers, which Khoj does not have.

## Decision

Every full build (`build.yml`) keeps its finished tree, the Chromium source
and the build folder, as the artifact `khoj-base-<platform>` for 30 days,
when the last stage has 50 minutes to spare.

`fast-build.yml` starts from the newest kept tree that a trusted run made: a
run of `build.yml` started by hand from a branch of this repository. It does
not trust an artifact by its name, because a pull request's workflows can
upload one with the same name.

`khoj_build.py refresh` brings the kept tree up to date. When the full build
applied Khoj's changes, it recorded the upstream copy of every file they
changed or added (`khoj-state/`). Refresh puts those copies back, applies this
checkout's changes as a full build would, and gives every file whose content
ended up the same its old timestamp. ninja then rebuilds only what changed,
in one job. The result does not depend on which kept tree was used.

Fast builds are for testing only. Releases always come from clean full
builds: `release.yml` accepts only runs of `build.yml`, and a fast build's
`build-info.json` names the run it started from.

## Consequences

- A change to Khoj's pages or C++ builds in about 1.5 to 3 hours. The final
  link still takes much of that.
- A change to a header that much of Chromium includes, a new Chromium
  version, or an updated compiler on the runner rebuilds too much for one
  job. Then the fast build stops with a clear message, and a full build is
  needed.
- Each full build spends about 30 to 40 more minutes packing and uploading
  the kept tree, and the artifacts use 10 to 16 GB each.
- A full build must run at least once every 30 days for fast builds to work.
