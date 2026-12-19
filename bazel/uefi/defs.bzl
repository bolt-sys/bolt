"""
Bazel macros for building freestanding x86_64 UEFI libraries and applications.
"""

load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("//bazel/transitions:platform.bzl", "platform_transition_file")

UEFI_COPTS = [
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wno-unused-parameter",
    "-Wno-unused-function",
    "-Wno-unused-variable",
    "-Wno-ignored-attributes",
]

UEFI_TARGET_COMPATIBLE_WITH = [
    "@platforms//cpu:x86_64",
    "@platforms//os:uefi",
]

UEFI_TAGS = [
    "no_asan",
]

def uefi_cc_library(
        name,
        srcs = [],
        hdrs = [],
        copts = [],
        deps = [],
        tags = [],
        features = [],
        **kwargs):
    """Defines a freestanding x86_64 UEFI C library."""
    cc_library(
        name = name,
        srcs = srcs,
        hdrs = hdrs,
        copts = UEFI_COPTS + copts,
        deps = deps,
        features = features,
        tags = UEFI_TAGS + tags,
        target_compatible_with = UEFI_TARGET_COMPATIBLE_WITH,
        **kwargs
    )

def uefi_cc_binary(
        name,
        entry_point = "EfiMain",
        srcs = [],
        deps = [],
        copts = [],
        linkopts = [],
        tags = [],
        visibility = None,
        **kwargs):
    """Defines a freestanding x86_64 UEFI PE/COFF application and a transitioned wrapper target."""
    bin_name = name + "_raw"
    cc_binary(
        name = bin_name,
        srcs = srcs,
        copts = UEFI_COPTS + copts,
        deps = deps,
        linkopts = [
            "/entry:%s" % entry_point,
        ] + linkopts,
        linkstatic = True,
        tags = UEFI_TAGS + tags,
        target_compatible_with = UEFI_TARGET_COMPATIBLE_WITH,
        visibility = visibility,
        **kwargs
    )

    platform_transition_file(
        name = name,
        tags = UEFI_TAGS + tags,
        target = ":" + bin_name,
        target_platform = "//bazel/platforms:x86_64_uefi",
        visibility = visibility,
    )
