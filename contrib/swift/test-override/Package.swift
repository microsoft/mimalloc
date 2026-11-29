// swift-tools-version: 6.2

import PackageDescription

// Depends on the mimalloc package the way an application does, passing its Override trait through.
let package = Package(
    name: "test-override",
    platforms: [.macOS(.v15)],
    traits: [.default(enabledTraits: ["Override"]), .trait(name: "Override")],
    dependencies: [
        .package(
            name: "mimalloc",
            path: "../../..",
            traits: [.trait(name: "Override", condition: .when(traits: ["Override"]))]
        ),
    ],
    targets: [
        .executableTarget(
            name: "test-override",
            dependencies: [.product(name: "mimalloc", package: "mimalloc")]
        ),
    ]
)
