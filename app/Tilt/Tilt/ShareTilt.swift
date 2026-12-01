// Share Tilt: the iOS share sheet (Messages, AirDrop, Mail) with the App Store link, and the Let Someone In steps
// under an Owner's People list. Pure layout: the link, the message and the steps are in Shared/Words.swift, tested on the Mac.
import SwiftUI

/// Opens the share sheet with Tilt's App Store link and one short message. The link gives no access.
struct ShareTiltButton: View {
    var body: some View {
        if let link = URL(string: TiltWords.appStoreLink) {
            ShareLink(item: link, message: Text(TiltWords.shareMessage)) { Label("Share Tilt", systemImage: "square.and.arrow.up") }
        }
    }
}

/// For an Owner: how someone new gets in, step by step, and the way to send them the app.
struct LetSomeoneInRows: View {
    var body: some View {
        ForEach(Array(TiltWords.letSomeoneIn.enumerated()), id: \.offset) { i, step in
            Label { Text(step) } icon: { Image(systemName: "\(i + 1).circle") }
        }
        ShareTiltButton()
    }
}
