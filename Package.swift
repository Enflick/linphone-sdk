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
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/bctoolbox-ios.xcframework.zip",
            checksum: "30c0fe7a3dc7a975cdb001ea6a421cb2223cbcfdd8abb2f98e6c9adb0e438a50"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/bctoolbox.xcframework.zip",
            checksum: "3bf332a83d64386555420b31c8ddae6f217fffb757aad22240014cb01b9e7dab"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/belcard.xcframework.zip",
            checksum: "9c341d52f3a4942e823c1930e624ebfbe0778017e9a87de8c6434370577d0973"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/belle-sip.xcframework.zip",
            checksum: "456096ca5d621d0b3141961868812e5c997ba1db36f25527858147d7d29c87e4"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/belr.xcframework.zip",
            checksum: "37b7c301837f4f52f6c57f270a36561ed79554148f8c2767af7deace16869dd7"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/lime.xcframework.zip",
            checksum: "5c8891c88dd84e99a77de989df062d7b6b151c3f51ebafae9491a16c95c9e3d4"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/linphone.xcframework.zip",
            checksum: "14c7c8921ff4206d9f5ca4b01da52398ee47e99bd736d423105198b137566e85"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/mbedcrypto.xcframework.zip",
            checksum: "eeb5898b655becca3fe9d47194a59302dca1f29a07f3b6708d9b0b1bdf046593"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/mbedtls.xcframework.zip",
            checksum: "2308135ae11105a496e9a8b7944b7e7b14dc48e0c5116b8c96c7b3e4da75c1eb"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/mbedx509.xcframework.zip",
            checksum: "256de0e74da91a832b1afb9d68d208caa7f661b952ca503d7265e25899f57611"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/mediastreamer2.xcframework.zip",
            checksum: "d783a6d44bdc2c79d8befeb6a5796f0dda4017e691c23164b0484114bec1f49c"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/msamr.xcframework.zip",
            checksum: "4dcd4924b695c9dac87d63b880de3377c6b61d2c9f5b6b7fccec6d2dc6925c1b"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/mscodec2.xcframework.zip",
            checksum: "3c46556c4b39028e9a577a320685acfeb09391b72741f42177087050eb7c49ba"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/msopenh264.xcframework.zip",
            checksum: "709515c2bab779a61cbd8ced77dc383a8e6029ab9ea003ba17911d55776176f5"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.47-d526983a8/ortp.xcframework.zip",
            checksum: "ea92460012353f99561f485c47311a742f0fa7aba352ceefb299e11b842fc4b0"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
