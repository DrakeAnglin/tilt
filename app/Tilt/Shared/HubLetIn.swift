// The Let In sheet's rules (Tilt/HubLetInSheet.swift only draws them): an Owner lets a person into the Tilt Hub as an
// Owner or a Guest, nothing picked at first, and a Guest gets the hub's rooms, all ticked. The same sheet, opened from a
// person in the hub's People list, changes their role and rooms later.
import Foundation

struct HubLetIn: Equatable {
    enum Role: Equatable { case owner, guest }
    struct Room: Equatable, Identifiable { let id: String; let name: String; var ticked: Bool }

    let person: PhoneKey
    /// The person is already in (changing them), not asking to join.
    let changing: Bool
    /// Nil until someone picks one: the sheet asks every time.
    var role: Role?
    var rooms: [Room]

    /// For a request to join: nothing picked, every room ticked. For someone already in: as they are now.
    init(person: PhoneKey, controllers: [HubInfo.Member]) {
        self.person = person
        changing = person.wait != 1
        role = changing ? (person.owner == 1 ? .owner : .guest) : nil
        let only: [String]? = if case .only(let ids) = person.access, changing { ids } else { nil }
        rooms = controllers.map { Room(id: $0.id, name: $0.name, ticked: only?.contains($0.id) ?? true) }
    }
    /// The rooms show for a Guest only (an Owner has them all).
    var showsRooms: Bool { role == .guest && !rooms.isEmpty }
    /// Let In (or Save) is on once a role is picked and, for a Guest, at least one room is ticked (a hub with no
    /// controllers yet: none to tick, and the Guest gets every one added later).
    var canGo: Bool {
        guard let role else { return false }
        return role == .owner || rooms.isEmpty || rooms.contains(where: \.ticked)
    }
    /// Every room ticked is "all", so controllers added later come too.
    var access: HubAccess { rooms.allSatisfy(\.ticked) ? .all : .only(rooms.filter(\.ticked).map(\.id)) }
    var roleLine: String? { role.map { TiltWords.hubRole(owner: $0 == .owner) } }

    /// Send it: let the person in, or change their role and then their rooms (a Guest's only).
    func go(on hub: HubClient) async throws {
        guard let role, canGo else { return }
        let owner = role == .owner
        if !changing { return try await hub.letIn(cid: person.cid, owner: owner, access: access) }
        if owner != (person.owner == 1) { try await hub.makeOwner(cid: person.cid, owner) }
        if !owner, access != person.access { try await hub.access(cid: person.cid, access) }
    }
}
