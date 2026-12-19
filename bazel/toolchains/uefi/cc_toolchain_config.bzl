"""Custom Bazel cc_toolchain_config for standalone x86_64 UEFI PE/COFF builds."""

load("@rules_cc//cc:action_names.bzl", "ACTION_NAMES")
load(
    "@rules_cc//cc:cc_toolchain_config_lib.bzl",
    "action_config",
    "feature",
    "flag_group",
    "flag_set",
    "tool",
    "variable_with_value",
)
load("@rules_cc//cc/common:cc_common.bzl", "cc_common")
load("@rules_cc//cc/toolchains:cc_toolchain_config_info.bzl", "CcToolchainConfigInfo")

ALL_COMPILE_ACTIONS = [
    ACTION_NAMES.c_compile,
    ACTION_NAMES.cpp_compile,
    ACTION_NAMES.assemble,
    ACTION_NAMES.preprocess_assemble,
]

def _uefi_cc_toolchain_config_impl(ctx):
    clang_file = ctx.file.clang
    ar_file = ctx.file.ar
    lld_link_file = ctx.file.lld_link
    strip_file = ctx.file.strip

    action_configs = [
        action_config(
            action_name = ACTION_NAMES.c_compile,
            enabled = True,
            tools = [tool(tool = clang_file)],
        ),
        action_config(
            action_name = ACTION_NAMES.cpp_compile,
            enabled = True,
            tools = [tool(tool = clang_file)],
        ),
        action_config(
            action_name = ACTION_NAMES.assemble,
            enabled = True,
            tools = [tool(tool = clang_file)],
        ),
        action_config(
            action_name = ACTION_NAMES.preprocess_assemble,
            enabled = True,
            tools = [tool(tool = clang_file)],
        ),
        action_config(
            action_name = ACTION_NAMES.cpp_link_static_library,
            enabled = True,
            tools = [tool(tool = ar_file)],
        ),
        action_config(
            action_name = ACTION_NAMES.cpp_link_executable,
            enabled = True,
            tools = [tool(tool = lld_link_file)],
        ),
        action_config(
            action_name = ACTION_NAMES.strip,
            enabled = True,
            tools = [tool(tool = strip_file)],
        ),
    ]

    features = [
        feature(name = "no_legacy_features", enabled = True),
        feature(name = "dbg"),
        feature(name = "fastbuild"),
        feature(name = "opt"),
        feature(
            name = "default_compile_flags",
            enabled = True,
            flag_sets = [
                flag_set(
                    actions = ALL_COMPILE_ACTIONS,
                    flag_groups = [
                        flag_group(
                            flags = [
                                "--target=x86_64-unknown-uefi",
                                "-no-canonical-prefixes",
                                "-ffreestanding",
                                "-nostdinc",
                                "-fno-stack-protector",
                                "-fno-stack-check",
                                "-mno-stack-arg-probe",
                                "-fno-lto",
                                "-mno-80387",
                                "-mno-mmx",
                                "-mno-sse",
                                "-mno-sse2",
                                "-mno-red-zone",
                                "-fshort-wchar",
                                "-ffunction-sections",
                                "-fdata-sections",
                            ],
                        ),
                    ],
                ),
                flag_set(
                    actions = [ACTION_NAMES.c_compile],
                    flag_groups = [
                        flag_group(flags = ["-std=gnu11"]),
                    ],
                ),
                flag_set(
                    actions = ALL_COMPILE_ACTIONS,
                    with_features = [feature_set for feature_set in []],
                    flag_groups = [
                        flag_group(
                            expand_if_available = "dependency_file",
                            flags = ["-MD", "-MF", "%{dependency_file}"],
                        ),
                        flag_group(
                            expand_if_available = "preprocessor_defines",
                            iterate_over = "preprocessor_defines",
                            flags = ["-D%{preprocessor_defines}"],
                        ),
                        flag_group(
                            expand_if_available = "include_paths",
                            iterate_over = "include_paths",
                            flags = ["-I%{include_paths}"],
                        ),
                        flag_group(
                            expand_if_available = "quote_include_paths",
                            iterate_over = "quote_include_paths",
                            flags = ["-iquote", "%{quote_include_paths}"],
                        ),
                        flag_group(
                            expand_if_available = "system_include_paths",
                            iterate_over = "system_include_paths",
                            flags = ["-isystem", "%{system_include_paths}"],
                        ),
                        flag_group(
                            expand_if_available = "user_compile_flags",
                            iterate_over = "user_compile_flags",
                            flags = ["%{user_compile_flags}"],
                        ),
                        flag_group(
                            expand_if_available = "source_file",
                            flags = ["-c", "%{source_file}"],
                        ),
                        flag_group(
                            expand_if_available = "output_file",
                            flags = ["-o", "%{output_file}"],
                        ),
                    ],
                ),
            ],
        ),
        feature(
            name = "default_archive_flags",
            enabled = True,
            flag_sets = [
                flag_set(
                    actions = [ACTION_NAMES.cpp_link_static_library],
                    flag_groups = [
                        flag_group(
                            flags = ["rcsD", "%{output_execpath}"],
                        ),
                        flag_group(
                            iterate_over = "libraries_to_link",
                            flag_groups = [
                                flag_group(
                                    expand_if_equal = variable_with_value(
                                        name = "libraries_to_link.type",
                                        value = "object_file",
                                    ),
                                    flags = ["%{libraries_to_link.name}"],
                                ),
                                flag_group(
                                    expand_if_equal = variable_with_value(
                                        name = "libraries_to_link.type",
                                        value = "object_file_group",
                                    ),
                                    iterate_over = "libraries_to_link.object_files",
                                    flags = ["%{libraries_to_link.object_files}"],
                                ),
                            ],
                        ),
                    ],
                ),
            ],
        ),
        feature(
            name = "default_link_flags",
            enabled = True,
            flag_sets = [
                flag_set(
                    actions = [ACTION_NAMES.cpp_link_executable],
                    flag_groups = [
                        flag_group(
                            flags = [
                                "/subsystem:efi_application",
                                "/nodefaultlib",
                                "/machine:x64",
                                "/opt:ref",
                                "/opt:icf",
                            ],
                        ),
                        flag_group(
                            expand_if_available = "output_execpath",
                            flags = ["/out:%{output_execpath}"],
                        ),
                        flag_group(
                            expand_if_available = "user_link_flags",
                            iterate_over = "user_link_flags",
                            flags = ["%{user_link_flags}"],
                        ),
                        flag_group(
                            iterate_over = "libraries_to_link",
                            flag_groups = [
                                flag_group(
                                    expand_if_equal = variable_with_value(
                                        name = "libraries_to_link.type",
                                        value = "object_file",
                                    ),
                                    flags = ["%{libraries_to_link.name}"],
                                ),
                                flag_group(
                                    expand_if_equal = variable_with_value(
                                        name = "libraries_to_link.type",
                                        value = "static_library",
                                    ),
                                    flags = ["%{libraries_to_link.name}"],
                                ),
                                flag_group(
                                    expand_if_equal = variable_with_value(
                                        name = "libraries_to_link.type",
                                        value = "object_file_group",
                                    ),
                                    iterate_over = "libraries_to_link.object_files",
                                    flags = ["%{libraries_to_link.object_files}"],
                                ),
                            ],
                        ),
                    ],
                ),
            ],
        ),
        feature(
            name = "dbg_flags",
            enabled = True,
            flag_sets = [
                flag_set(
                    actions = ALL_COMPILE_ACTIONS,
                    flag_groups = [
                        flag_group(flags = ["-O2", "-g"]),
                    ],
                ),
            ],
        ),
    ]

    return cc_common.create_cc_toolchain_config_info(
        ctx = ctx,
        features = features,
        action_configs = action_configs,
        toolchain_identifier = "x86_64-unknown-uefi",
        host_system_name = "local",
        target_system_name = "x86_64-unknown-uefi",
        target_cpu = "x86_64",
        target_libc = "none",
        compiler = "clang",
        abi_version = "uefi",
        abi_libc_version = "none",
        builtin_sysroot = "",
        cxx_builtin_include_directories = [],
    )

uefi_cc_toolchain_config = rule(
    implementation = _uefi_cc_toolchain_config_impl,
    attrs = {
        "clang": attr.label(
            allow_single_file = True,
            mandatory = True,
        ),
        "ar": attr.label(
            allow_single_file = True,
            mandatory = True,
        ),
        "lld_link": attr.label(
            allow_single_file = True,
            mandatory = True,
        ),
        "strip": attr.label(
            allow_single_file = True,
            mandatory = True,
        ),
    },
    provides = [CcToolchainConfigInfo],
)
