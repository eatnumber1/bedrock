# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What a project calls to follow the shared rules."""

load("@bazel_skylib//rules:native_binary.bzl", "native_test")

SHARED_URL = "https://github.com/eatnumber1/bedrock/blob"

def _page_impl(ctx):
    arguments = ctx.actions.args()
    arguments.add(ctx.outputs.out, format = "--output=%s")
    inputs = ctx.files.template + ctx.files.rules
    if ctx.attr.index:
        arguments.add("index")
    if ctx.file.module_file:
        arguments.add("--shared_url=" + SHARED_URL)
        arguments.add(ctx.file.module_file, format = "--module_file=%s")
        arguments.add(ctx.file.shared_template, format = "--shared_template=%s")
        arguments.add(ctx.file.without, format = "--without=%s")
        inputs += [ctx.file.module_file, ctx.file.shared_template, ctx.file.without]
    if ctx.attr.commit:
        arguments.add("--shared_commit=" + ctx.attr.commit)
    arguments.add_all(ctx.files.template)
    arguments.add_all(ctx.files.rules)
    ctx.actions.run(
        executable = ctx.executable._agents_md,
        arguments = [arguments],
        inputs = inputs,
        outputs = [ctx.outputs.out],
        mnemonic = "AgentsPage",
    )
    return [DefaultInfo(files = depset([ctx.outputs.out]))]

# Not a genrule, which would run the machine's shell.
_page = rule(
    implementation = _page_impl,
    attrs = {
        "commit": attr.string(),
        "index": attr.bool(),
        "module_file": attr.label(allow_single_file = True),
        "out": attr.output(mandatory = True),
        "rules": attr.label_list(allow_files = True),
        "shared_template": attr.label(allow_single_file = True),
        "template": attr.label(allow_single_file = True),
        "without": attr.label(allow_single_file = True),
        "_agents_md": attr.label(
            default = "//groundrules:agents_md",
            executable = True,
            cfg = "exec",
        ),
    },
)

def _left_out_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.write(out, "".join([
        "%s: %s\n" % (rule, reason)
        for rule, reason in ctx.attr.without.items()
    ]))
    return [DefaultInfo(files = depset([out]))]

# The file that groundrules/left_out.h reads.
_left_out = rule(
    implementation = _left_out_impl,
    attrs = {"without": attr.string_dict()},
)

def _current_test(name, page):
    """Fails unless the checked-in `page` is NAME.md, which the build makes."""
    native_test(
        name = name + "_current_test",
        size = "small",
        src = Label("//groundrules:agents_md"),
        out = name + "_agents_md",
        args = ["check", "$(rootpath %s)" % page, "$(rootpath %s.md)" % name],
        data = [page, name + ".md"],
    )

def rules_index(name, page, rules):
    """Makes the index of the shared rules, and tests that it is current.

    Args:
      name: the target's name. It builds NAME.md.
      page: the checked-in index.
      rules: the rule files.
    """
    _page(
        name = name,
        out = name + ".md",
        index = True,
        rules = rules,
    )
    _current_test(name, page)

def agents_page(
        name,
        template,
        page,
        commit = None,
        rules = [],
        words = [],
        without = {}):
    """Makes the project's AGENTS.md, and the tests that keep it right.

    `:NAME` builds NAME.md, the page. `:NAME_current_test` fails unless the
    checked-in `page` is that file. `:NAME_rules_test` reads the project's
    rules with the shared ones, and fails for one that is not in the rule
    language, contradicts another or repeats it.

    Args:
      name: the target's name.
      template: the page, with the line `<!-- shared rules -->` where the rules
        of every project go, and a line `<!-- rule: TOPIC/NAME -->` for each
        rule of the project's own. A rule that is added to bedrock's own
        page is then on this one as soon as MODULE.bazel pins a commit that has
        it.
      page: the checked-in page, AGENTS.md.
      commit: not needed. The page links the shared rules at the commit of
        bedrock that the project's MODULE.bazel pins. If a commit is given,
        the page does not build unless it is that one.
      rules: the project's own rule files, docs/rules/TOPIC/NAME.md.
      words: word lists of its own, whose names end in .txt.
      without: the shared rules that do not hold in the project, each
        `"TOPIC/NAME": "REASON"`. The page lists them with their reasons, and
        a rule of the project may contradict them.
    """
    shared_rules = Label("//:rules")
    shared_words = Label("//:docs/rules/words.txt")
    is_project = native.repo_name() != shared_rules.repo_name
    left_out = name + "_left_out"
    _left_out(
        name = left_out,
        without = without,
    )
    _page(
        name = name,
        out = name + ".md",
        commit = commit,
        module_file = "//:MODULE.bazel" if is_project else None,
        rules = [shared_rules] + rules,
        shared_template = Label("//:docs/rules/_agents.md") if is_project else None,
        template = template,
        without = left_out if is_project else None,
    )
    _current_test(name, page)
    native_test(
        name = name + "_rules_test",
        size = "small",
        src = Label("//groundrules:rule_check"),
        out = name + "_rule_check",
        args = ["--without=$(rootpath %s)" % left_out] +
               ["$(rootpath %s)" % shared_words] +
               ["$(rootpath %s)" % list for list in words] +
               ["$(rootpaths %s)" % shared_rules] +
               ["$(rootpaths %s)" % rule for rule in rules],
        data = [left_out, shared_words, shared_rules] + words + rules,
    )
