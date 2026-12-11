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
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/bctoolbox-ios.xcframework.zip",
            checksum: "3da436d0a2920908db151f12f660d5b86df965fe49b1934bd9b818cacd4bb8eb"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/bctoolbox.xcframework.zip",
            checksum: "6c815501c3d17949f51014cad887e2bfaf6bac650467d048dc449ae7d8fefe57"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/belcard.xcframework.zip",
            checksum: "9b63d8f65f2239a02af2a51e011b4ebed3549789792e8c27f89c9ebf6ea45285"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/belle-sip.xcframework.zip",
            checksum: "5eb29a7a2f3356ced2bd3589663960920f5fb3b68a064da10db7b22e927e1a85"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/belr.xcframework.zip",
            checksum: "d7af235343baf43a693cef8559dd3d54823c07413b844d37e90ca0cdcd05e82e"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/lime.xcframework.zip",
            checksum: "026217b3265f22a708753b9e1664b900750497902932ec6992224313fc4b1f1b"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/linphone.xcframework.zip",
            checksum: "3fab16fb80848af06bf0457d032110d29790f0653ce07ea1a90bef80da588d5e"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/mbedcrypto.xcframework.zip",
            checksum: "5753774a6617a3efce2662a7fe5dd037558b69e71692229177dd49f353b195d7"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/mbedtls.xcframework.zip",
            checksum: "af70fd07f66036bb91ba7f20fb72bebfb852c98da8ebe50552c2f566980b3fba"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/mbedx509.xcframework.zip",
            checksum: "20280346f22d984800f7bb7ec50fed6e4a1a0080a38882399551679ab51c12fc"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/mediastreamer2.xcframework.zip",
            checksum: "66747b54d32979aac27f635e8cd5376323842cf5e594a7bc439581290d8199f3"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/msamr.xcframework.zip",
            checksum: "fdd2eb2505800331329bfff5527b0c1df3f43322b7421104b47ad4b72c9bd92c"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/mscodec2.xcframework.zip",
            checksum: "ec45d19b5ec8039a177cf4c5c04f2f99ada51d6bb95bb0c9a323ecbce86c645d"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/msopenh264.xcframework.zip",
            checksum: "4cc36681aba9b2673012f23968d4059c18bb5581e6a92940462710aec1c4d42a"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.42-bc2cc4927/ortp.xcframework.zip",
            checksum: "64440b39dee427156e7e7eb855f4964b7159de172bf2c6abaad8bc5275c649bb"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
