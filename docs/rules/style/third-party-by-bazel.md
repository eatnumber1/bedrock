---
id: rule-third-party-by-bazel
kind: local
mechanized: groundrules:third_party_readmes
audience: [author, style-review]
strength: rule
section: 3
order: 60
layout: bullet
title: Third-party code is fetched by Bazel
index: style
index_order: 560
index_with: bazel-style
---

Bazel must fetch each third-party dependency. The `README.md` of a pin must
state the source, the checksum and the update procedure of the pin.

<!-- background -->

`third_party/<name>/` holds only what we write for a pin (BUILD overlay,
patches, config, lock files) and a `README.md` with a "Pin" section
(version, URL, sha256, how the sha256 was obtained, date) and an
"Updating the pin" procedure (`third_party/tlaplus/README.md`).
Third-party code is fetched by Bazel: the Bazel Central Registry
(`bazel_dep`), else `http_archive`/`http_file` with a sha256.
Debian's packages are pinned to a snapshot by the lock files of
`third_party/debian` (each `.deb` has its sha256), and
`third_party/debian/README.md` says how.
Third-party test-only code may instead be checked in, still pinned
([test-only code](https://github.com/eatnumber1/dircachefs/blob/6504d4e9cdd01929405743aef15e549bf70097d6/docs/rules/licenses/test-only-code.md)).
`third_party_readmes` of groundrules refuses a directory of `third_party/`
without a `README.md`.
