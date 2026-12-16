// swift-tools-version:5.7
import PackageDescription

let package = Package(
    name: "linphonesw",
    platforms: [
        .iOS(.v15)
    ],
    products: [
        .library(
            name: "linphonesw",
            targets: ["linphonesw"]
        )
    ],
    targets: [
        .binaryTarget(
            name: "bctoolbox-ios",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/bctoolbox-ios.xcframework.zip",
            checksum: "b62bc726ba3e066df4485e7ca55a97fc31ea529b76c28baae9efda7561753b1d"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/bctoolbox.xcframework.zip",
            checksum: "059d0dfab3eb681e0724bfd0b4a094d3a897d0cb8cb0fce4f3fffebe9155775a"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/belcard.xcframework.zip",
            checksum: "95968dc9dc713c408da015c9f327dc55ff35b8d955a58a3803ce6b1a8e49753d"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/belle-sip.xcframework.zip",
            checksum: "55a06fbd78cd71f9a3f8447bee2165a522e5716a31b7c33604bc52f151fa561c"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/belr.xcframework.zip",
            checksum: "2303ed3f2e1ca3357d93ad83f46c89e3013f558a6721bac001c94711ad3663aa"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/lime.xcframework.zip",
            checksum: "0c4371daa0216f5a7d8366a6227eb1eb292840ae9ea0d7bfdc3c121f60b862bf"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/linphone.xcframework.zip",
            checksum: "7620ede1ff08a280c9ca3ffb736266ba2f9b061af4cf62d706fa5ec8ce665afc"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/mbedcrypto.xcframework.zip",
            checksum: "f5c5f45843cfa9c348718982a97292eb6a35ffc9642df150df6694d9caffea8b"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/mbedtls.xcframework.zip",
            checksum: "2b6a414dc4cfeae7ced06b362fdc1aa67f8490653df4f357bd6ba3a472bfa64f"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/mbedx509.xcframework.zip",
            checksum: "aa6eff15e36ae2a498d0ff2d74145f22ce39601aa6fbcbf5f2aa526e30b7e43d"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/mediastreamer2.xcframework.zip",
            checksum: "a4d61d2094f88d12926e50cdec07eeade586c47d29140942c088f93d822d4984"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/msamr.xcframework.zip",
            checksum: "d0b6f8449f5146c9757424b0b66d4e91fceea20fe1569589dcbaaab8dbaf4fa5"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/mscodec2.xcframework.zip",
            checksum: "26aee0564422c2c1f09f78711c31b6387a65778d938de53a73e51cd1e249a171"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/msopenh264.xcframework.zip",
            checksum: "3c8586e30ec31bde0a278777cee7a0a1a2f18c6a701d5bc8467de69eb57e0d62"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.46-dcf624722/ortp.xcframework.zip",
            checksum: "d3eb909f132f5b99c8c5e049df85326c9e6fdf07c8316641d5d8d5147d7d7fc0"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
