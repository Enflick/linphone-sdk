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
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/bctoolbox-ios.xcframework.zip",
            checksum: "4720af378f71a469078312ad259ebcf20c6a3112d2a39db5ddc463f432a2e91d"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/bctoolbox.xcframework.zip",
            checksum: "947189e26c89de55a8d1c244f60bb8f80abd376c437b9cf9d5e46cb676bd26e1"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/belcard.xcframework.zip",
            checksum: "ef61b9b5fab18a7935f38f0ec129b503f0034f0f0b56ee723a7f6c7bb33efc76"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/belle-sip.xcframework.zip",
            checksum: "05f25ddce03f84379b6720fa3dddf2148a913897347be8e3914761c2f9b33d7c"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/belr.xcframework.zip",
            checksum: "f7182d4dc2072033ea7d118c2757c0dc60235fc10d04d7fd9f37f8e9fa03c21c"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/lime.xcframework.zip",
            checksum: "96a406665a420034072b4ee96290b3e293c9f7c3a60d6f56b2018c1ec069d865"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/linphone.xcframework.zip",
            checksum: "1de7a067456050b83d607042bb219af1b78135eb8b4c97042737b691087d081d"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/mbedcrypto.xcframework.zip",
            checksum: "80e368b53b8aa16aecf5118ebb2d1bca68222617b9aff881c6627035dbd3b333"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/mbedtls.xcframework.zip",
            checksum: "c9c74991f6bfd949209955ff7bfb27704defd557a2b7a72e830c1f3eaa99b4bb"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/mbedx509.xcframework.zip",
            checksum: "52a6fdbda70751fa5598aa2040c990cf9b992ee2f76e6033b68692a53f5aee35"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/mediastreamer2.xcframework.zip",
            checksum: "842b31a7dc89bb2d57b184a2262e19fe33d1036cbc71be1d29b6eefd9438845a"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/msamr.xcframework.zip",
            checksum: "11daa9468dcf87942b61d4c137f4dfe20e59447d6ef27c1373d267c9e98978d1"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/mscodec2.xcframework.zip",
            checksum: "651511211a54c102e5d918c0e4701f79949baaca5b56ae1e47f76ba93665e530"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/msopenh264.xcframework.zip",
            checksum: "32f528c83a95af92aa9c374308d67c7bc1aa15c7c073d50a3db899dc1b45335a"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.43-a703a9d7f/ortp.xcframework.zip",
            checksum: "dd763d734cc4d3cda495240f370f35766071cab1145e7b5eb45aa97d0645ec52"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
