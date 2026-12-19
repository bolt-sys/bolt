# Cheat-Sheet for Common Commands and Operations

This cheat-sheet provides a quick reference for the most common commands and operations.

## Table of Contents

- [Booting BoltOS](#booting-boltos)
- [Formatting Code](#formatting-code)
- [Generating compile_commands.json](#generating-compile_commandsjson)
- [Generating and Viewing Code Coverage](#generating-and-viewing-code-coverage)

### Booting BoltOS

To build the disk image and boot BoltOS in QEMU with OVMF:

```shell
bazel run //:boot
```

To pause at startup and wait for a debugger on `localhost:1234`:

```shell
bazel run //:boot -- --debug
```

To boot headless (serial console only, no window):

```shell
bazel run //:boot -- --headless
```

### Formatting Code

To format all C/C++ files in the project with Project Mu / TianoCore Uncrustify:

```shell
bazel run //:format
```

To check formatting without modifying files:

```shell
bazel run //:format -- --check
```

### Generating compile_commands.json

The `compile_commands.json` file is used by the `clangd` extension in VSCode to provide intellisense. You may need to generate this file if you're using `clangd`. 

To generate a `compile_commands.json` file, run the following command in your shell:

```shell
bazel run //:compile_commands
```

### Generating and Viewing Code Coverage

To generate a code coverage report, run the following command:

```shell
bazel coverage -c dbg --nocache_test_results --combined_report=lcov //runtime/...
```

After generating the report, you can view it by running:

```shell
genhtml --branch-coverage --output genhtml "$(bazel info output_path)/_coverage/_coverage_report.dat"
```

For more details on code coverage with Bazel, visit [bazel.build/configure/coverage](https://bazel.build/configure/coverage)
