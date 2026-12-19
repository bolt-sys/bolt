"""
Bazel macros for building freestanding x86_64 kernel libraries and binaries.
"""

load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("//bazel/transitions:platform.bzl", "platform_transition_file")

KERNEL_COPTS = [
    # Enable all warnings and treat them as errors.
    "-Wall",
    "-Wextra",
    "-Werror",

    # Disable some warnings that are overly noisy for low-level kernel code.
    "-Wno-unused-parameter",
    "-Wno-unused-function",
    "-Wno-unused-variable",
    "-Wno-ignored-attributes",
]

KERNEL_TARGET_COMPATIBLE_WITH = [
    "@platforms//os:none",
    "@platforms//cpu:x86_64",
]

KERNEL_TAGS = [
    "no_asan",
]

def kernel_cc_library(
        name,
        srcs = [],
        hdrs = [],
        copts = [],
        deps = [],
        tags = [],
        features = [],
        **kwargs):
    """Defines a freestanding x86_64 kernel C/assembly library."""
    cc_library(
        name = name,
        srcs = srcs,
        hdrs = hdrs,
        copts = KERNEL_COPTS + copts,
        deps = deps,
        features = ["dbg"] + features,
        tags = KERNEL_TAGS + tags,
        target_compatible_with = KERNEL_TARGET_COMPATIBLE_WITH,
        **kwargs
    )

def kernel_cc_binary(
        name,
        linker_script,
        srcs = [],
        deps = [],
        copts = [],
        linkopts = [],
        tags = [],
        visibility = None,
        **kwargs):
    """Defines a freestanding x86_64 kernel ELF binary and a transitioned wrapper target."""
    elf_name = name + "_elf"
    cc_binary(
        name = elf_name,
        srcs = srcs,
        additional_linker_inputs = [linker_script],
        copts = KERNEL_COPTS + copts,
        deps = deps,
        features = ["dbg"],
        linkopts = [
            # Override toolchains_llvm's `x86_64-unknown-none` triple so Clang 23+
            # invokes ld.lld directly instead of falling back to host gcc/ld64 on macOS.
            "--target=x86_64-unknown-none-elf",
            "-Wl,-pie",
            "-nostdlib",
            "-fuse-ld=lld",
            "-Wl,--build-id=none",
            "-T",
            "$(location %s)" % linker_script,
        ] + linkopts,
        linkstatic = True,
        tags = KERNEL_TAGS + tags,
        target_compatible_with = KERNEL_TARGET_COMPATIBLE_WITH,
        visibility = visibility,
        **kwargs
    )

    platform_transition_file(
        name = name,
        tags = KERNEL_TAGS + tags,
        target = ":" + elf_name,
        target_platform = "//bazel/platforms:x86_64",
        visibility = visibility,
    )
