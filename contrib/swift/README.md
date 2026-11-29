# mimalloc for Swift

Swift package for [mimalloc](https://github.com/microsoft/mimalloc), built from the sources in this repository. Requires Swift 6.2 or later, on Linux or macOS.

## Usage

Add the product to an executable target:

```swift
dependencies: [
    .package(url: "https://github.com/microsoft/mimalloc", from: "3.7.2"),
],
targets: [
    .executableTarget(
        name: "MyServer",
        dependencies: [.product(name: "mimalloc", package: "mimalloc")]
    ),
]
```

The default `Override` trait replaces `malloc`, `free` and C++ `new` and `delete` for the whole process, so the Swift runtime, Foundation and C libraries all allocate from mimalloc. Depend on the product only from the executable: a dynamic library that depends on it links a second copy.

The C API is available with `import Cmimalloc`; see the [API documentation](https://microsoft.github.io/mimalloc/).

## Traits

- `Override` (default): replace `malloc` process-wide.
- `Secure`, `SecureChecked`, `SecureBasic`: `MI_SECURE` 4, 2 and 1.
- `Debug`: assertions (`MI_DEBUG=2`); `DebugInDebug` only in debug builds.
- `LocalDynamicTLS`: for mimalloc inside a `dlopen`ed library.
- `NoTHP`: no transparent huge pages by default on Linux.
- `OptArch`: architecture specific optimizations, as `-DMI_OPT_ARCH=ON`. On Linux these follow the build machine's architecture, so do not use it when cross-compiling.
- `MTE`, `PAC`: memory tagging and pointer authentication, required at runtime (aarch64 Linux and macOS).

```swift
.package(url: "https://github.com/microsoft/mimalloc", from: "3.7.2", traits: ["Override", "SecureBasic"]),
```

Other defines go through `MIMALLOC_DEFINES`, e.g. `MIMALLOC_DEFINES="MI_GUARDED=1" swift build`.
