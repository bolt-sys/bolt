load("@rules_foreign_cc//foreign_cc:defs.bzl", "cmake")

package(default_visibility = ["//visibility:public"])

exports_files(["**/*"])

filegroup(
    name = "srcs",
    srcs = glob(["**/*"]),
)

cmake(
    name = "bin",
    build_data = ["@rules_python//python:current_py_toolchain"],
    cache_entries = {
        "BUILD_TESTING": "OFF",
        "CMAKE_BUILD_TYPE": "Release",
        "NoGitVersionString": "ON",
        "Python3_EXECUTABLE": "$$EXT_BUILD_ROOT$$/$(PYTHON3)",
    },
    generate_args = ["-GNinja"],
    lib_source = ":srcs",
    out_binaries = [
        "uncrustify",
    ],
    toolchains = ["@rules_python//python:current_py_toolchain"],
)

filegroup(
    name = "uncrustify_bin",
    srcs = [":bin"],
    output_group = "uncrustify",
)

genrule(
    name = "uncrustify",
    srcs = [":uncrustify_bin"],
    outs = ["bin/uncrustify"],
    cmd = "cp $(location :uncrustify_bin) $@",
    executable = True,
)
