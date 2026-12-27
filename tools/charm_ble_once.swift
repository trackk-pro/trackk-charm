import CoreBluetooth
import Foundation

// Transient BLE command sender for Trackk "The Charm".
// Connects, sends chunked JSON over 7a4c0002, reads reply on 7a4c0004, and exits immediately
// so the Charm returns to advertising for the rider's phone.

let svcUUID = CBUUID(string: "7a4c0001-b5a3-f393-e0a9-e50e24dcca9e")
let rxUUID  = CBUUID(string: "7a4c0002-b5a3-f393-e0a9-e50e24dcca9e")
let txUUID  = CBUUID(string: "7a4c0004-b5a3-f393-e0a9-e50e24dcca9e")

let payloadStr = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "{\"t\":\"ping\"}"

func chunkJson(_ text: String, maxChunk: Int = 180) -> [Data] {
  let bytes = Data(text.utf8)
  if bytes.count <= maxChunk - 1 {
    var d = Data([0x00])
    d.append(bytes)
    return [d]
  }
  let firstCap = maxChunk - 2
  let contCap = maxChunk - 1
  var slices: [Data] = []
  slices.append(bytes.subdata(in: 0..<min(firstCap, bytes.count)))
  var off = firstCap
  while off < bytes.count {
    let end = min(off + contCap, bytes.count)
    slices.append(bytes.subdata(in: off..<end))
    off = end
  }
  let total = UInt8(slices.count)
  var frames: [Data] = []
  for (i, s) in slices.enumerated() {
    if i == 0 {
      var d = Data([0x40, total])
      d.append(s)
      frames.append(d)
    } else {
      var d = Data([0x80 | UInt8(i & 0x3F)])
      d.append(s)
      frames.append(d)
    }
  }
  return frames
}

class Client: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
  var central: CBCentralManager!
  var peripheral: CBPeripheral?
  var gotReply = false

  override init() {
    super.init()
    central = CBCentralManager(delegate: self, queue: nil)
  }

  func centralManagerDidUpdateState(_ central: CBCentralManager) {
    if central.state == .poweredOn {
      central.scanForPeripherals(withServices: [svcUUID], options: nil)
    }
  }

  func centralManager(_ central: CBCentralManager, didDiscover p: CBPeripheral, advertisementData: [String: Any], rssi RSSI: NSNumber) {
    self.peripheral = p
    central.stopScan()
    central.connect(p, options: nil)
  }

  func centralManager(_ central: CBCentralManager, didConnect p: CBPeripheral) {
    p.delegate = self
    p.discoverServices([svcUUID])
  }

  func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
    guard let s = p.services?.first else { exit(2) }
    p.discoverCharacteristics([rxUUID, txUUID], for: s)
  }

  func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
    var rx: CBCharacteristic?
    for c in service.characteristics ?? [] {
      if c.uuid == txUUID { p.setNotifyValue(true, for: c) }
      if c.uuid == rxUUID { rx = c }
    }
    guard let rxChar = rx else { exit(3) }
    let frames = chunkJson(payloadStr)
    DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) {
      for (idx, frame) in frames.enumerated() {
        DispatchQueue.main.asyncAfter(deadline: .now() + Double(idx) * 0.025) {
          p.writeValue(frame, for: rxChar, type: .withoutResponse)
        }
      }
      // If command doesn't emit hello (e.g. say/page/rec), exit cleanly after 0.6s
      if !payloadStr.contains("\"ping\"") && !payloadStr.contains("\"run\"") {
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.65) {
          if !self.gotReply {
            print("{\"t\":\"ack\"}")
            exit(0)
          }
        }
      }
    }
  }

  func peripheral(_ p: CBPeripheral, didUpdateValueFor c: CBCharacteristic, error: Error?) {
    if let d = c.value, let str = String(data: d, encoding: .utf8), str.hasPrefix("{") {
      gotReply = true
      print(str)
      exit(0)
    }
  }
}

let client = Client()
RunLoop.main.run(until: Date().addingTimeInterval(4.5))
exit(4)
