# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What the lines of releases.txt say."""

def _numbers(release):
    """The numbers of `release`, or None if it is not two or three."""
    parts = release.split(".")
    if len(parts) not in [2, 3]:
        return None
    for part in parts:
        if not part.isdigit() or str(int(part)) != part:
            return None
    return [int(part) for part in parts]

def parse_releases(text):
    """The files of each release of `text`, in the order of its lines.

    Args:
      text: lines of a sha256sums.asc of kernel.org, `SHA256  linux-6.14.tar.xz`
        for the first release of a series, 6.14, and then `SHA256
        patch-6.14.1.xz` for each later one. An empty line and one that starts
        with `#` say nothing.

    Returns:
      A dict from the release to a struct of tarball, tarball_sha256, patch and
      patch_sha256 (the last two None for the first release of a series), and
      what is wrong with the text, or None.
    """
    releases = {}
    for line in text.split("\n"):
        if not line or line.startswith("#"):
            continue
        sha256, _, name = line.partition("  ")
        if len(sha256) != 64 or sha256.strip("0123456789abcdef"):
            return None, "no sha256, two spaces and a file: %r" % line
        if name.startswith("linux-") and name.endswith(".tar.xz"):
            release = name.removeprefix("linux-").removesuffix(".tar.xz")
            wanted = 2
        elif name.startswith("patch-") and name.endswith(".xz"):
            release = name.removeprefix("patch-").removesuffix(".xz")
            wanted = 3
        else:
            return None, "neither linux-A.B.tar.xz nor patch-A.B.C.xz: %r" % name
        numbers = _numbers(release)
        if not numbers or len(numbers) != wanted:
            return None, "neither linux-A.B.tar.xz nor patch-A.B.C.xz: %r" % name
        if release in releases:
            return None, "%s is there twice" % release
        if wanted == 2:
            releases[release] = struct(
                tarball = name,
                tarball_sha256 = sha256,
                patch = None,
                patch_sha256 = None,
            )
            continue
        first = releases.get("%d.%d" % (numbers[0], numbers[1]))
        if not first:
            return None, "%s comes before the tarball of its series" % name
        releases[release] = struct(
            tarball = first.tarball,
            tarball_sha256 = first.tarball_sha256,
            patch = name,
            patch_sha256 = sha256,
        )
    return releases, None
