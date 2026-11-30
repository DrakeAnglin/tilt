// Words the Tilt Hub's push alerts. iCloud sends what happened (the Alert record's kind, room name and detail); this
// turns it into Tilt's own words (Shared/Words.swift AlertWords), so the wording lives in one place. If this does not
// run in time, iOS shows the push as it came ("<room> needs a look").
import CloudKit
import UserNotifications

final class NotificationService: UNNotificationServiceExtension {
    override func didReceive(_ request: UNNotificationRequest, withContentHandler done: @escaping (UNNotificationContent) -> Void) {
        guard let c = request.content.mutableCopy() as? UNMutableNotificationContent,
              let note = CKNotification(fromRemoteNotificationDictionary: request.content.userInfo) as? CKQueryNotification,
              let words = AlertWords.push(note.recordFields) else { done(request.content); return }
        c.title = words.title
        c.body = words.body
        c.threadIdentifier = "alert"
        done(c)
    }
}
