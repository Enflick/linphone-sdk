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
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/bctoolbox-ios.xcframework.zip",
            checksum: "04833b2d574b4278225800d866338a89e3d1c1731808ea9f0dcb6616c4ae0936"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/bctoolbox.xcframework.zip",
            checksum: "54d738824a4bcfb8af3fdca99b35fe3f547b4adf52cbe53422e0b8a83a7196f4"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/belcard.xcframework.zip",
            checksum: "31f2bfe00143cf9e2e4eef2b98d824eaf2045c36b34d25bacc4e1cd39799b043"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/belle-sip.xcframework.zip",
            checksum: "fa449640c44e1176fd8f0964c116a276ee804e225be1ecbfbe95ff39839126d5"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/belr.xcframework.zip",
            checksum: "1ad6edac32cb948373d0f4ceb18d9d5f292a55997ca91cde73cb6a39329e31a4"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/lime.xcframework.zip",
            checksum: "4fcd4f8fa97d265e1472ca9f4bd21b1bb2067a015a028321c9e02fc9037f2add"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/linphone.xcframework.zip",
            checksum: "aa0d8c9d437b790137d60fcf35c2a23730ee50d23e7414549b30df952a4dd1bc"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/mbedcrypto.xcframework.zip",
            checksum: "7a1a41de50a19a0ffc807e15effc42ceecc9d08a7f37382b7b05159b75d1efb4"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/mbedtls.xcframework.zip",
            checksum: "e1420a7fed2b0702098a789d8657c3fd9dae8776d752ca64635847230dc6a1b0"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/mbedx509.xcframework.zip",
            checksum: "5d331fb87d6cc25c031c6a105d187c9141ff0833a9d89d05fe43213f7a200cc2"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/mediastreamer2.xcframework.zip",
            checksum: "6d288908949501284b363dc33969d56ab3195b579fd3cd82003f097fdaae9e2a"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/msamr.xcframework.zip",
            checksum: "220ca630ffda2676e39fb8408dc99720f9087e1884f9926d2e5dedc0152a718f"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/mscodec2.xcframework.zip",
            checksum: "8953236ac5f019a9f972fc5c295e8ff5b5de4a5d274105c8e576634d2ec8d4ad"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/msopenh264.xcframework.zip",
            checksum: "64d912db7c302bd02e4b1587fb2544dd2e8aa78d2c0cee931bd256e46b64c41a"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.36-f464f2cb4/ortp.xcframework.zip",
            checksum: "c63f05a45d6d7ae78e1f2ec251389af3620900e9ef686c8aa6f6f95839b7755e"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
