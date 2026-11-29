// The Bluetooth radio through CoreBluetooth: BleSetup's real BleRadio (Tilt/BluetoothSetup.swift). It only passes
// calls and callbacks on; every rule is in BleSetup, tested there with a fake radio. It needs a real radio, which the
// simulator does not have, so no test runs this file (app/Tilt/coverage-exclude.txt).
@preconcurrency import CoreBluetooth

@MainActor
final class SystemRadio: NSObject, BleRadio, CBCentralManagerDelegate, CBPeripheralDelegate {
    private weak var setup: BleSetup?
    private var central: CBCentralManager!
    private var seen: [UUID: CBPeripheral] = [:]
    private var rx: CBCharacteristic?
    private var tx: CBCharacteristic?

    init(setup: BleSetup) {
        self.setup = setup
        super.init()
        central = CBCentralManager(delegate: self, queue: .main)
    }

    var poweredOn: Bool { central.state == .poweredOn }
    func scan(duplicates: Bool) {
        central.scanForPeripherals(withServices: [BleSetup.svc], options: duplicates ? [CBCentralManagerScanOptionAllowDuplicatesKey: true] : nil)
    }
    func stopScan() { central.stopScan() }
    func connect(_ id: UUID) { if let p = seen[id] { p.delegate = self; central.connect(p) } }
    func cancel(_ id: UUID) { if let p = seen[id] { central.cancelPeripheralConnection(p) }; rx = nil; tx = nil }
    func discoverServices(_ id: UUID, all: Bool) { seen[id]?.discoverServices(all ? nil : [BleSetup.svc]) }
    func discoverCharacteristics(_ id: UUID) {
        if let p = seen[id], let s = p.services?.first(where: { $0.uuid == BleSetup.svc }) { p.discoverCharacteristics(nil, for: s) }
    }
    func write(_ data: Data, to id: UUID) { if let p = seen[id], let rx { p.writeValue(data, for: rx, type: .withResponse) } }
    func read(_ id: UUID) { if let p = seen[id], let tx { p.readValue(for: tx) } }

    // ---- callbacks (all on the main queue)
    nonisolated func centralManagerDidUpdateState(_ c: CBCentralManager) {
        let state = c.state
        MainActor.assumeIsolated { setup?.radioChanged(state) }
    }
    nonisolated func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData: [String: Any], rssi: NSNumber) {
        let name = (advertisementData[CBAdvertisementDataLocalNameKey] as? String) ?? p.name ?? "Blinds"
        MainActor.assumeIsolated { seen[p.identifier] = p; setup?.discovered(p.identifier, name: name) }
    }
    nonisolated func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
        let id = p.identifier
        MainActor.assumeIsolated { setup?.connected(id) }
    }
    nonisolated func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        MainActor.assumeIsolated { setup?.failedToConnect() }
    }
    nonisolated func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        MainActor.assumeIsolated { rx = nil; tx = nil; setup?.disconnected() }
    }
    nonisolated func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        let note = "services \(p.services?.count ?? -1) err \(error?.localizedDescription ?? "none")"
        let found = p.services?.contains { $0.uuid == BleSetup.svc } ?? false, id = p.identifier
        MainActor.assumeIsolated { setup?.foundServices(id, setup: found, note: note) }
    }
    nonisolated func peripheral(_ p: CBPeripheral, didModifyServices invalidated: [CBService]) {
        let id = p.identifier
        MainActor.assumeIsolated { setup?.servicesChanged(id) }
    }
    nonisolated func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        MainActor.assumeIsolated {
            rx = s.characteristics?.first { $0.uuid == BleSetup.rxId }
            tx = s.characteristics?.first { $0.uuid == BleSetup.txId }
            setup?.foundCharacteristics(both: rx != nil && tx != nil)
        }
    }
    nonisolated func peripheral(_ p: CBPeripheral, didWriteValueFor ch: CBCharacteristic, error: Error?) {
        let ok = error == nil
        MainActor.assumeIsolated { setup?.didWrite(ok: ok) }
    }
    nonisolated func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
        let v = error == nil ? ch.value : nil
        MainActor.assumeIsolated { setup?.didRead(v) }
    }
}
