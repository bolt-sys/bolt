"""Unit tests for the Bazel aquery compile_commands.json extractor."""

from __future__ import annotations

import os
import tempfile
import unittest

import extract


class ExtractCompileCommandsTest(unittest.TestCase):
    def test_group_targets_by_flags(self) -> None:
        groups = extract._group_targets_by_flags(
            {
                "//kernel/...": ["--platforms=//bazel/platforms:x86_64"],
                "//compat/...": ["--platforms=//bazel/platforms:x86_64"],
                "//boot/uefi/...": ["--platforms=//bazel/platforms:x86_64_uefi"],
                "//runtime/...": ["--platforms=@platforms//host"],
            }
        )
        self.assertEqual(
            groups,
            [
                (("--platforms=//bazel/platforms:x86_64",), ["//kernel/...", "//compat/..."]),
                (("--platforms=//bazel/platforms:x86_64_uefi",), ["//boot/uefi/..."]),
                (("--platforms=@platforms//host",), ["//runtime/..."]),
            ],
        )

    def test_rewrites_wrappers_flags_paths_and_deduplicates(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            ws = os.path.join(tmp, "ws")
            execroot = os.path.join(tmp, "execroot")
            output_base = os.path.join(tmp, "output_base")
            os.makedirs(ws)
            os.makedirs(execroot)
            os.makedirs(output_base)

            existing_inc = os.path.join(execroot, "bazel-out/k8-fastbuild/bin")
            os.makedirs(existing_inc)

            kernel_action = {
                "arguments": [
                    "external/toolchains_llvm++llvm+llvm_toolchain/bin/cc_wrapper.sh",
                    "--target=x86_64-unknown-none",
                    "-Bexternal/toolchains_llvm++llvm+llvm_toolchain_llvm/bin/",
                    "-resource-dir",
                    "external/toolchains_llvm++llvm+llvm_toolchain_llvm/lib/clang/23",
                    "-MD",
                    "-MF",
                    "bazel-out/x/entry.d",
                    "-frandom-seed=bazel-out/x/entry.o",
                    "-iquote",
                    ".",
                    "-iquote",
                    "bazel-out/k8-fastbuild/bin",
                    "-Xclang",
                    "-fmodule-map-file-home-is-cwd",
                    "-c",
                    "kernel/boot/entry.c",
                    "-o",
                    "bazel-out/k8-fastbuild/bin/kernel/entry.o",
                ]
            }
            external_action = {
                "arguments": [
                    "external/toolchains_llvm++llvm+llvm_toolchain/bin/cc_wrapper.sh",
                    "-c",
                    "external/catch2+/src/catch2/catch_test_macros.cpp",
                    "-o",
                    "bazel-out/k8-fastbuild/bin/catch.o",
                ]
            }
            host_action = {
                "arguments": [
                    "bazel-out/darwin_arm64-opt-exec/bin/external/apple_support+/crosstool/wrapped_clang_pp",
                    "-fdebug-prefix-map=__BAZEL_EXECUTION_ROOT__=.",
                    "-isysroot",
                    "__BAZEL_XCODE_SDKROOT__",
                    "-F__BAZEL_XCODE_DEVELOPER_DIR__/Platforms/MacOSX.platform/Developer/Library/Frameworks",
                    "-Iexternal/catch2+/src",
                    "-Ibazel-out/darwin_arm64-fastbuild/bin/external/catch2+/_virtual_includes/catch2_generated",
                    "-c",
                    "runtime/types_test.cc",
                    "-o",
                    "bazel-out/darwin_arm64-fastbuild/bin/runtime/types_test.o",
                ]
            }
            duplicate_uefi_action = {
                "arguments": [
                    "external/toolchains_llvm++llvm+llvm_toolchain_llvm/bin/clang",
                    "--target=x86_64-unknown-uefi",
                    "-c",
                    "kernel/boot/entry.c",
                    "-o",
                    "bazel-out/uefi/entry.o",
                ]
            }

            entries, missing = extract.extract_compile_commands(
                [
                    (("--platforms=//bazel/platforms:x86_64",), ["//kernel/..."], [kernel_action, external_action]),
                    (("--platforms=@platforms//host",), ["//runtime/..."], [host_action]),
                    (("--platforms=//bazel/platforms:x86_64_uefi",), ["//boot/uefi/..."], [duplicate_uefi_action]),
                ],
                workspace_root=ws,
                execution_root=execroot,
                output_base=output_base,
                get_sdkroot=lambda: "/SDK",
                get_dev_dir=lambda: "/DEV",
                xcrun_find=lambda tool: f"/usr/bin/{tool}",
            )

            self.assertEqual([e["file"] for e in entries], ["kernel/boot/entry.c", "runtime/types_test.cc"])

            k_entry = entries[0]
            self.assertEqual(k_entry["directory"], ws)
            k_args = k_entry["arguments"]
            self.assertEqual(
                k_args[0],
                os.path.join(output_base, "external/toolchains_llvm++llvm+llvm_toolchain_llvm/bin/clang"),
            )
            self.assertNotIn("-MD", k_args)
            self.assertNotIn("-MF", k_args)
            self.assertNotIn("-fmodule-map-file-home-is-cwd", k_args)
            self.assertNotIn("-Xclang", k_args)
            self.assertIn(f"-B{os.path.join(output_base, 'external/toolchains_llvm++llvm+llvm_toolchain_llvm/bin/')}", k_args)
            self.assertIn(
                os.path.join(output_base, "external/toolchains_llvm++llvm+llvm_toolchain_llvm/lib/clang/23"),
                k_args,
            )
            self.assertIn(existing_inc, k_args)
            self.assertIn(".", k_args)
            # First group wins on duplicate source file.
            self.assertIn("--target=x86_64-unknown-none", k_args)

            h_entry = entries[1]
            h_args = h_entry["arguments"]
            self.assertEqual(h_args[0], "/usr/bin/clang++")
            self.assertIn("/SDK", h_args)
            self.assertIn("-F/DEV/Platforms/MacOSX.platform/Developer/Library/Frameworks", h_args)
            self.assertIn(f"-I{os.path.join(output_base, 'external/catch2+/src')}", h_args)
            expected_missing = os.path.join(
                execroot,
                "bazel-out/darwin_arm64-fastbuild/bin/external/catch2+/_virtual_includes/catch2_generated",
            )
            self.assertIn(f"-I{expected_missing}", h_args)
            self.assertEqual(
                missing,
                [(("--platforms=@platforms//host",), ["//runtime/..."], [expected_missing])],
            )

    def test_cc_wrapper_uses_clangxx_for_cpp_sources(self) -> None:
        compiler = extract._rewrite_compiler(
            "external/toolchains_llvm++llvm+llvm_toolchain/bin/cc_wrapper.sh",
            "kernel/foo.cc",
            "/exec",
            "/out_base",
            lambda t: t,
        )
        self.assertEqual(
            compiler,
            "/out_base/external/toolchains_llvm++llvm+llvm_toolchain_llvm/bin/clang++",
        )


if __name__ == "__main__":
    unittest.main()
