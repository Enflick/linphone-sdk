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
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/bctoolbox-ios.xcframework.zip",
            checksum: "b26363cd722c25f2a4e5de315b1dcea41fe0bec7f33b9bb97bc7810855caa04c"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/bctoolbox.xcframework.zip",
            checksum: "df090f17f5b9f5dbda2cd58c938b63c3a0c43dcd32faada54ff9da66bccd0d19"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/belcard.xcframework.zip",
            checksum: "bff45c2ad89bdefe470e6b65089e4d650cfdfac8d1ef23d425405a1e01e5713d"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/belle-sip.xcframework.zip",
            checksum: "65d08349d5a51d9d12bbd28933c49fca84085a210312ce39ac2091c763f7e9fe"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/belr.xcframework.zip",
            checksum: "83ae78e2887dd3280426f9d17820527fec039d7acdced2bba7cef6dddbec79d1"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/lime.xcframework.zip",
            checksum: "d8ac07e6367c9a05acc03ec24698ec8286cd9e780768a97d77f39e2477772825"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/linphone.xcframework.zip",
            checksum: "4fac60bfb95c413c2fa9a66898333ca0c471948a900e8b9fd63bf042e58f9b42"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/mbedcrypto.xcframework.zip",
            checksum: "e8a2defb18da4d8ad8efdcfd0bff3ffe5b81e61ce50bb5016351e3a2bb207f1f"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/mbedtls.xcframework.zip",
            checksum: "206586e3aa0a3e6a19e0a0d5de1f3265347a1d8f18df72b6059b4f8cffe93aab"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/mbedx509.xcframework.zip",
            checksum: "d4665555beeb95b0fd5c778856c614698f3181f430ec1e7602666fc29f91b326"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/mediastreamer2.xcframework.zip",
            checksum: "8a5fa4bb95d787ff36dbcc70631f2542d133f91a362276c205c14b27567fe981"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/msamr.xcframework.zip",
            checksum: "b861f84a44fc1a6280a3ccb98616d3dc6da1dcbfebb14841f9f238f63cbcc374"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/mscodec2.xcframework.zip",
            checksum: "4d45f4a60e4ef0fcf486f0681a5f19c9850d42e9711b016b58ecdcf2e26b2630"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/msopenh264.xcframework.zip",
            checksum: "7d0da76be840a69cb2700842e39a2b81ed1b489c1fa5d04001c6fa37531b90be"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.50-2e4eb9de8/ortp.xcframework.zip",
            checksum: "c49a38497072e56825838a315a2e6e9f1d9191d5bb605c196beaa9b93e44b4ef"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
