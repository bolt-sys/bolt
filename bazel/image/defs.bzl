"""
Bazel rules for creating disk images.
"""

load("//bazel/image/private:fat32_image.bzl", _fat32_image = "fat32_image")

fat32_image = _fat32_image
