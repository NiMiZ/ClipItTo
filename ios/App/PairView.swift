import SwiftUI

struct PairView: View {
    let model: Model
    @State private var address = ""
    @State private var typed = ""
    @State private var problem: String?
    @State private var isScanning = false
    @State private var replacing: PairingCode?

    var body: some View {
        Form {
            Section {
                if isScanning {
                    ScannerView(onLink: scanned, onProblem: stopped).frame(height: 300).listRowInsets(EdgeInsets())
                } else {
                    Button("Scan the code", systemImage: "qrcode.viewfinder") {
                        problem = nil
                        isScanning = true
                    }
                }
            } footer: {
                Text("On the PC open ClipItTo, then Settings, Sync, Phones, Pair a phone. It shows a code.")
            }
            Section("Or type what is under it") {
                TextField("Address, like 192.168.1.20:48211", text: $address).keyboardType(.numbersAndPunctuation)
                TextField("Code", text: $typed)
                Button("Pair") {
                    if let code = PairingCode(address: address, code: typed) {
                        use(code)
                    } else {
                        problem = "This is not a pairing code of ClipItTo"
                    }
                }
                .disabled(address.isEmpty && typed.isEmpty)
            }
            .autocorrectionDisabled()
            .textInputAutocapitalization(.never)
            if let problem { Text(problem).foregroundStyle(.red) }
        }
        .navigationTitle("Pair with a PC")
        .alert("Pair with another PC?", isPresented: Binding { replacing != nil } set: { if !$0 { replacing = nil } }, presenting: replacing) { code in
            Button("Pair") { pair(code) }
            Button("Cancel", role: .cancel) {}
        } message: { code in
            Text("The copies of the PC at \(code.addresses.joined(separator: ", ")) replace the ones that are here now.")
        }
    }

    private func scanned(_ link: String) {
        guard let code = PairingCode(link: link) else {
            problem = "That is another code. In ClipItTo on the PC: Settings, Sync, Phones, Pair a phone."
            return
        }
        isScanning = false
        use(code)
    }

    private func stopped(_ why: String) {
        isScanning = false
        problem = why
    }

    /// Asked only when there is something to replace.
    private func use(_ code: PairingCode) {
        problem = nil
        if model.isPaired { replacing = code } else { pair(code) }
    }

    private func pair(_ code: PairingCode) {
        model.sheet = nil
        Task { await model.pair(code) }
    }
}
