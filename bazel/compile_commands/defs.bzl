"""Macro for generating compile_commands.json via Bazel aquery."""

load("@bazel_skylib//rules:write_file.bzl", "write_file")
load("@rules_python//python:defs.bzl", "py_binary")

def compile_commands(name, targets, output = "compile_commands.json", **kwargs):
    """Defines a runnable target that writes compile_commands.json using bazel aquery.

    Args:
        name: Name of the generated py_binary target.
        targets: Dict mapping Bazel target pattern strings to lists of Bazel flags.
        output: Output file path relative to the workspace root.
        **kwargs: Additional keyword arguments passed to py_binary.
    """
    config_name = "_" + name + "_targets"
    write_file(
        name = config_name,
        out = name + ".targets.json",
        content = [json.encode_indent(targets, indent = "  "), ""],
    )

    py_binary(
        name = name,
        srcs = ["//bazel/compile_commands/private:extract.py"],
        main = "//bazel/compile_commands/private:extract.py",
        data = [":" + config_name],
        args = [
            "--targets-file",
            "$(rootpath :" + config_name + ")",
            "--output",
            output,
        ],
        legacy_create_init = 0,
        **kwargs
    )
