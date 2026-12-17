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
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/bctoolbox-ios.xcframework.zip",
            checksum: "2c35729e78cb30f070c212ab568a8a9232589a13079a330be4c99c0a6c3412d6"
        ),
        .binaryTarget(
            name: "bctoolbox",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/bctoolbox.xcframework.zip",
            checksum: "97385f67fe118d9dc85e3e4e0c6a5148f41daa62c9cb2394c32d9107f1ed1523"
        ),
        .binaryTarget(
            name: "belcard",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/belcard.xcframework.zip",
            checksum: "8d167ac189bf2a77f963aee62afa58d5db6a6918fbc5e40cd57899a948ed2ee2"
        ),
        .binaryTarget(
            name: "belle-sip",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/belle-sip.xcframework.zip",
            checksum: "88c897f5805f019fd3d58b50566776516eee0333f8d89e1c7e4469b2b13a275a"
        ),
        .binaryTarget(
            name: "belr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/belr.xcframework.zip",
            checksum: "04ea6fdac4b8d88796f759d4bf75f0ca2f0a72f9cb6a2abdd6193b3a2b0165de"
        ),
        .binaryTarget(
            name: "lime",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/lime.xcframework.zip",
            checksum: "0c5c0989c1e4e8f01e2a282897c58e86206fd7954da88b6fda14933c02ed4c9e"
        ),
        .binaryTarget(
            name: "linphone",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/linphone.xcframework.zip",
            checksum: "06352f4d7984fcb2022f9f02f20bfe26999c6c3203341bcab4e73bb6372bb2f4"
        ),
        .binaryTarget(
            name: "mbedcrypto",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/mbedcrypto.xcframework.zip",
            checksum: "b3ba0519c2bde96136dce79fb40eb999559f9c43befc464142e49de0551fd542"
        ),
        .binaryTarget(
            name: "mbedtls",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/mbedtls.xcframework.zip",
            checksum: "3ee09656fedf63b03e989e89611ac05ea01dff2a4e3e2b5445b66beb7cc4a240"
        ),
        .binaryTarget(
            name: "mbedx509",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/mbedx509.xcframework.zip",
            checksum: "f6cdd9f71713620ad302ec8eb7d35669cd3fa2e893c89e13d35607040ab2ed13"
        ),
        .binaryTarget(
            name: "mediastreamer2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/mediastreamer2.xcframework.zip",
            checksum: "8b73dcc0b1085923c6a3c77a21547d99278bf421ad3aa6467bca50fd52921460"
        ),
        .binaryTarget(
            name: "msamr",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/msamr.xcframework.zip",
            checksum: "63b4f6220bd297bf5aedd1fc500432c5e79f5c45f758a50e88f702e21b966db8"
        ),
        .binaryTarget(
            name: "mscodec2",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/mscodec2.xcframework.zip",
            checksum: "697d226b4a66969ed602fdca1f414250f98dd08eb219d852e3c883304e8a0806"
        ),
        .binaryTarget(
            name: "msopenh264",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/msopenh264.xcframework.zip",
            checksum: "c7c0619a944a8dbaeb32b1ed9d0b8a776f04ef366f53f7e3bb7d1adc1e103e38"
        ),
        .binaryTarget(
            name: "ortp",
            url: "https://nexus.tools.textnow.io/repository/ios-release/LinphoneSDK/5.5.13-pre.48-89ff5ddc9/ortp.xcframework.zip",
            checksum: "dc307976e32ef6b3b16a42d2910f44262f096740fc35895d4c172e91ca1d6a18"
        ),
        .target(
            name: "linphonesw",
            dependencies: ["bctoolbox-ios", "bctoolbox", "belcard", "belle-sip", "belr", "lime", "linphone", "mbedcrypto", "mbedtls", "mbedx509", "mediastreamer2", "msamr", "mscodec2", "msopenh264", "ortp"]
        )
    ]
)
