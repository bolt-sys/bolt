"""
Bazel transition rule for building a target under a specific platform.
"""

def _platform_transition_impl(_settings, attr):
    return {
        "//command_line_option:platforms": [str(attr.target_platform)],
    }

_platform_transition = transition(
    implementation = _platform_transition_impl,
    inputs = [],
    outputs = ["//command_line_option:platforms"],
)

def _platform_transition_file_impl(ctx):
    src = ctx.file.target
    out = ctx.actions.declare_file(ctx.attr.name)
    ctx.actions.symlink(
        output = out,
        target_file = src,
    )
    return [DefaultInfo(files = depset([out]))]

platform_transition_file = rule(
    doc = "Builds a single-file target under the specified platform and re-exports it under this target's name.",
    implementation = _platform_transition_file_impl,
    attrs = {
        "target": attr.label(
            allow_single_file = True,
            cfg = _platform_transition,
            mandatory = True,
        ),
        "target_platform": attr.label(
            mandatory = True,
        ),
    },
)
