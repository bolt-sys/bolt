"""
Bazel repositories for third-party dependencies.
"""

load("@bazel_tools//tools/build_defs/repo:http.bzl", "http_archive")

def source_dependencies():
    http_archive(
        name = "uncrustify",
        build_file = "//third_party/uncrustify:uncrustify.BUILD",
        sha256 = "7243f17704c95311a6d7d4d3d4dca802f8a265c6ff9f5dfa238a320d38685287",
        strip_prefix = "uncrustify-73.0.11",
        urls = [
            "https://github.com/tianocore/uncrustify/archive/refs/tags/73.0.11.tar.gz",
        ],
    )
