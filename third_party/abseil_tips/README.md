# Abseil Tips of the Week (pinned, indexed for reviewers)

Abseil's Tips of the Week are design guidance here
([Precedence, and the Abseil Tips of the
Week](/docs/rules/style/precedence-abseil-tips.md)), and reviews cite them by
number. The pin lets one without a network read the tip behind a number, and
gives the check `totw_citations` the numbers that there are.

## Pin

- **abseil/abseil.github.io, commit `e9e24835cb889fe25251cb9ec6d51b79233e358d`**
  (the `master` tip on 2026-10-17; Bazel repository `@abseil_tips`, an
  `http_archive`).
  - URL: `https://github.com/abseil/abseil.github.io/archive/e9e24835cb889fe25251cb9ec6d51b79233e358d.tar.gz`
  - sha256: `39ef558457e44fa1908194a8f3db432c186779a438dd0a548c7959ceed90a178`
  - How the sha256 was obtained: `curl -L` of the URL above and `sha256sum`
    of the file, on 2026-10-17 and again on 2026-12-28; Bazel verifies it on
    every fetch.
- Licence: **Apache-2.0** (the archive's `LICENSE`, "Apache License Version
  2.0, January 2004"). The tips are Markdown posts in `_posts/`; this
  repository does not copy them, it only builds an index and a concatenation
  from the fetched archive (build outputs, not checked in, never shipped).

The archive has 85 published `*-totw-N.md` posts for 83 tips (TotW 3 and 5
are published in two files each; the later file is taken), plus the post of
2019-11-25 with the number 132, which is `published: false` and so left out. The Performance Tips
(`*-fast-N.md`) and the blog posts are not read.

## Reading the tips

`bazel build @bedrock//third_party/abseil_tips:tips` leaves, in
`third_party/abseil_tips/` of bedrock's outputs:

| File | Content |
|---|---|
| `index.tsv` | number, title and archive file of each published tip, tab-separated, in number order |
| `tips.md` | every published tip, each under `# TotW #N: title` |

Read tip 122 with `grep -n '^# TotW #122' tips.md`, then the lines after it.

## Checks

- `:index_test` fails if the index loses a tip that is known to be there, is cut
  short, or has other numbers than the check `totw_citations` accepts
  (`checks/totw_citations.cc:kPublished`).
- `:make_index_test` covers which posts are tips.
- `totw_citations` refuses a document or C++ that cites a number that no tip
  has. Cite as `TotW #103`, `TotW 103`, `totw/103`, `https://abseil.io/tips/103`
  or `Tip of the Week #103`.

## Updating the pin

1. Take the current `master` tip: `git ls-remote
   https://github.com/abseil/abseil.github.io.git refs/heads/master`.
2. Download `https://github.com/abseil/abseil.github.io/archive/<commit>.tar.gz`
   and `sha256sum` it.
3. Update `urls`, `strip_prefix` and `sha256` of `http_archive(name =
   "abseil_tips")` in `MODULE.bazel`, and the Pin section above.
4. `bazel test //third_party/abseil_tips/...`. If `:index_test` names other
   numbers, put them in `kPublished`.
5. Compare the old and the new `tips.md`. A changed advice that a rule of ours
   rests on goes to russ.
