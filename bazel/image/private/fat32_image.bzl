"""
Implementation of the fat32_image rule.
"""

def _impl(ctx):
    out = ctx.actions.declare_file(ctx.attr.name + ".img")
    mkdisk = ctx.executable._mkdisk

    inputs = []
    args = ctx.actions.args()
    args.add("--output", out.path)
    args.add("--size-mb", str(ctx.attr.size_mb))

    for target, dest_path in ctx.attr.files.items():
        target_files = target.files.to_list()
        if len(target_files) != 1:
            fail(
                "Each entry in fat32_image.files must provide exactly one file, " +
                "but %s provided %d" % (target.label, len(target_files)),
            )
        src = target_files[0]
        inputs.append(src)
        args.add("--file", "%s:%s" % (src.path, dest_path))

    ctx.actions.run(
        executable = mkdisk,
        inputs = inputs,
        outputs = [out],
        arguments = [args],
        mnemonic = "Fat32DiskImage",
        progress_message = "Creating GPT/FAT32 disk image %s" % out.short_path,
    )

    return [DefaultInfo(files = depset([out]))]

fat32_image = rule(
    doc = "Create a GPT-partitioned raw disk image with a FAT32 EFI System Partition.",
    implementation = _impl,
    attrs = {
        "files": attr.label_keyed_string_dict(
            allow_files = True,
            doc = "Mapping from single-file target label to destination path inside the FAT32 volume.",
            mandatory = True,
        ),
        "size_mb": attr.int(
            default = 64,
            doc = "Total raw disk image size in MiB.",
        ),
        "_mkdisk": attr.label(
            cfg = "exec",
            default = Label("//bazel/image/private:mkdisk"),
            executable = True,
        ),
    },
)
