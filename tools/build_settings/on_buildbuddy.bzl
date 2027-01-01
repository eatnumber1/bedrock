# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""ON_BUILDBUDDY_COMPATIBLE: for a test of what BuildBuddy does with an action.

Where a build runs on the machine itself (buildbuddy.bazelrc), nothing does what
such a test looks for, so the test is not for that build. BuildBuddy's workflow
(buildbuddy.yaml) names each of these tests, and Bazel fails for a named test
that is not for the build: so a build there that lost the setting is red.
"""

ON_BUILDBUDDY_COMPATIBLE = select({
    Label("//tools/build_settings:on_buildbuddy_build"): [],
    "//conditions:default": [Label("@platforms//:incompatible")],
})
