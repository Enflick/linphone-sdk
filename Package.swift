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
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/bctoolbox-ios.xcframework.zip",
            checksum: "dda54bfbf6a88f581801cebb6650dbc08d785d1bf7e62ff322c9758024a6412a"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/bctoolbox.xcframework.zip",
            checksum: "1cd4df2c0ab5467807a5f90866877a7a1df80341fec7271762509c48670cbcbd"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/belcard.xcframework.zip",
            checksum: "1f893a337a93b9fea84786b31c22d9ff67075abac2be7ad6fbe2fb519ca389c2"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/belle-sip.xcframework.zip",
            checksum: "fe12d64a4c089b4e1ed36813a9321b79e99259b12314d3b0ff188bc1d3f35cf8"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/belr.xcframework.zip",
            checksum: "8946f83aacb7234026e25088ef95a57410eb5c20d38b097877af6d748064b6ca"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/lime.xcframework.zip",
            checksum: "85b1ab2d44c0a883671761651198f03136290858b21b3392b4961d11d9412d8f"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/linphone.xcframework.zip",
            checksum: "af07d65fe37500bec448e3a6a015da4fc271e1c918b3e554e7f018a9f609a31f"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/mbedcrypto.xcframework.zip",
            checksum: "ac26988c05aa98b696dae9520358487cb6b0e6f2860c5d6aec715151b1140b9a"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/mbedtls.xcframework.zip",
            checksum: "9b0bed4caafbedf709d697214ba3bf41365272ac8944daec2ad7f7fc5549c7f6"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/mbedx509.xcframework.zip",
            checksum: "8fb0d986bcc0beabb490802063bfefd740c2bdc616f65d961ee3f38946be5210"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/mediastreamer2.xcframework.zip",
            checksum: "44dedd5eba8eca51d3114d893c3f461d6e245b5f483becd6cc72ab6ef6baba9c"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/msamr.xcframework.zip",
            checksum: "82103531f56d0e580ab11b0671fa6d5b52370ea2d0034bd017613ae030aec436"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/mscodec2.xcframework.zip",
            checksum: "8767f75d6b31a189487e1ed03b7fab21b14e5acf6fba72d8ade0e3bb825d4709"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/msopenh264.xcframework.zip",
            checksum: "2077cfa4df9219036326a27c7644b59626347d19737525004ffdac2ebb6f2bff"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.45-a034c2438/ortp.xcframework.zip",
            checksum: "a78db2e5e061cffcd1bf445aca62562d7f15183d00ec606e860d235be9e20386"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
