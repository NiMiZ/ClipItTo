import SwiftUI

struct ContentView: View {
    @Bindable var model: Model
    @Environment(\.scenePhase) private var scenePhase
    @State private var query = ""
    @State private var onlyPasswords = false
    @State private var shown: [Row] = []
    @State private var isForgetting = false

    /// What the list depends on: another value searches again.
    private struct Search: Equatable {
        let query: String
        let onlyPasswords: Bool
        let ids: [Int64]
        let synced: Date?
    }

    var body: some View {
        NavigationStack {
            List {
                status
                ForEach(shown) { row in
                    Button { Task { await model.open(row) } } label: { RowView(row: row) }
                        .accessibilityIdentifier("copy")
                }
            }
            .listStyle(.plain)
            .overlay { if shown.isEmpty { empty } }
            .navigationTitle("ClipItTo")
            .navigationBarTitleDisplayMode(.inline)
            .searchable(text: $query, placement: .navigationBarDrawer(displayMode: .always), prompt: "Search the copies")
            .autocorrectionDisabled()
            .textInputAutocapitalization(.never)
            .toolbar { toolbar }
            .safeAreaInset(edge: .bottom) { noticeView }
        }
        .task(id: Search(query: query, onlyPasswords: onlyPasswords, ids: model.rows.map(\.id), synced: model.settings.pairing?.lastSync)) {
            let found = await Self.search(model.rows, query, onlyPasswords)
            if !Task.isCancelled { shown = found }
        }
        .sheet(item: $model.sheet) { SheetView(model: model, sheet: $0).hiddenWhenInactive() }
        .hiddenWhenInactive()
        .onChange(of: scenePhase, initial: true) {
            switch scenePhase {
            case .active: Task { await model.opened() }
            case .background: model.hidePassword()
            default: break
            }
        }
        .confirmationDialog("Delete the copies and passwords on this iPhone and forget the PC? Nothing changes on the PC.",
                            isPresented: $isForgetting, titleVisibility: .visible) {
            Button("Forget the PC", role: .destructive) { Task { await model.forget() } }
        }
    }

    /// Not on the main thread: megabytes of text must not hold up the typing.
    private nonisolated static func search(_ rows: [Row], _ query: String, _ onlyPasswords: Bool) async -> [Row] {
        let words = query.lowercased().split(separator: " ").map(String.init)
        return rows.filter { (!onlyPasswords || $0.copy.isPassword) && $0.matches(words) }
    }

    @ViewBuilder private var status: some View {
        VStack(alignment: .leading, spacing: 4) {
            Picker("Show", selection: $onlyPasswords) {
                Text("All").tag(false)
                Text("Passwords").tag(true)
            }
            .pickerStyle(.segmented)
            if let text = model.doing ?? model.problem {
                Text(text).accessibilityIdentifier("status")
            }
            if let pairing = model.settings.pairing, let last = pairing.lastSync {
                Text("Synced with \(pairing.pc): \(last, format: .relative(presentation: .named))")
            }
            if model.left > 0 {
                Text(model.left == 1 ? "1 copy is too large and stayed on the PC" : "\(model.left) copies are too large and stayed on the PC")
            }
        }
        .font(.footnote)
        .foregroundStyle(.secondary)
        .listRowSeparator(.hidden)
    }

    @ViewBuilder private var empty: some View {
        if !model.isLoaded {
            EmptyView()
        } else if !model.isPaired {
            ContentUnavailableView {
                Label("No PC yet", systemImage: "desktopcomputer")
            } description: {
                Text("Pair this iPhone with ClipItTo on your PC to see its copies and passwords here.")
            } actions: {
                Button("Pair with a PC") { model.sheet = .pair }.buttonStyle(.borderedProminent)
            }
        } else if model.rows.isEmpty {
            ContentUnavailableView("Nothing here yet", systemImage: "doc.on.clipboard")
        } else {
            ContentUnavailableView("Nothing found", systemImage: "magnifyingglass")
        }
    }

    @ToolbarContentBuilder private var toolbar: some ToolbarContent {
        ToolbarItem(placement: .topBarLeading) {
            Button("Sync now", systemImage: "arrow.triangle.2.circlepath") { Task { await model.sync() } }
                .disabled(!model.isPaired || model.isBusy)
        }
        ToolbarItem(placement: .topBarTrailing) {
            Menu("More", systemImage: "ellipsis.circle") {
                Toggle("Sync only with Sync now", isOn: Binding { model.settings.onlyByButton } set: { model.setOnlyByButton($0) })
                Button("Pair with a PC", systemImage: "qrcode.viewfinder") { model.sheet = .pair }
                Button("Forget the PC", systemImage: "trash", role: .destructive) { isForgetting = true }.disabled(!model.isPaired)
            }
            .disabled(!model.isLoaded)
        }
    }

    @ViewBuilder private var noticeView: some View {
        if let notice = model.notice {
            Text(notice)
                .font(.callout)
                .padding(.horizontal, 16)
                .padding(.vertical, 10)
                .background(.regularMaterial, in: .rect(cornerRadius: 16))
                .padding()
                .task(id: notice) {
                    try? await Task.sleep(for: .seconds(4))
                    if !Task.isCancelled { model.notice = nil }
                }
        }
    }
}

private struct RowView: View {
    let row: Row

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack {
                if row.copy.isPassword { Image(systemName: "lock.fill").foregroundStyle(.secondary).accessibilityLabel("Password") }
                Text(row.title).lineLimit(2)
            }
            HStack(spacing: 4) {
                if !row.group.isEmpty { Text("\(row.group) ·") }
                Text(row.date, format: .relative(presentation: .named))
            }
            .font(.footnote)
            .foregroundStyle(.secondary)
        }
        .foregroundStyle(.primary)
    }
}

private struct SheetView: View {
    let model: Model
    let sheet: Model.Sheet

    var body: some View {
        NavigationStack {
            Group {
                switch sheet {
                case .pair: PairView(model: model)
                case .copy(let row): CopyView(model: model, row: row)
                case .master(let row): MasterView(model: model, row: row)
                case .password(let title, let text): PasswordView(model: model, title: title, text: text)
                }
            }
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Close") { model.sheet = nil }.accessibilityIdentifier("closeSheet") }
            }
        }
    }
}

private struct CopyView: View {
    let model: Model
    let row: Row

    var body: some View {
        LongText(text: row.copy.text ?? "")
            .navigationTitle(row.copy.note ?? "")
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Copy") { model.toClipboard(row.copy.text ?? "", isPassword: false) }
                }
            }
    }
}

/// SwiftUI's Text lays out all of a long text at once; this one only what is on the screen.
private struct LongText: UIViewRepresentable {
    let text: String

    func makeUIView(context: Context) -> UITextView {
        let view = UITextView()
        view.isEditable = false
        view.isSelectable = false // the system's own Copy goes to the user's other devices, Look Up and Share further
        view.font = .preferredFont(forTextStyle: .body)
        view.adjustsFontForContentSizeCategory = true
        view.textContainerInset = UIEdgeInsets(top: 16, left: 12, bottom: 16, right: 12)
        view.text = text
        return view
    }

    func updateUIView(_ view: UITextView, context: Context) {}
}

private struct PasswordView: View {
    private static let showSeconds = 30

    let model: Model
    let title: String
    let text: String
    @Environment(\.isSceneCaptured) private var isCaptured // recorded or shown on another screen

    var body: some View {
        VStack(spacing: 24) {
            if isCaptured {
                Text("Hidden while the screen is recorded or shared").foregroundStyle(.secondary)
            } else {
                Text(text).font(.title2.monospaced()).multilineTextAlignment(.center).accessibilityIdentifier("password")
            }
            Button("Copy") { model.toClipboard(text, isPassword: true) }.buttonStyle(.borderedProminent)
        }
        .padding()
        .navigationTitle(title)
        .presentationDetents([.medium])
        .task {
            try? await Task.sleep(for: .seconds(Self.showSeconds))
            if !Task.isCancelled { model.hidePassword() }
        }
    }
}

private struct MasterView: View {
    let model: Model
    let row: Row
    @State private var typed = ""
    @State private var problem: String?
    @State private var isUnlocking = false
    @FocusState private var isFocused: Bool

    var body: some View {
        Form {
            Section {
                SecureField("Master password of the PC", text: $typed)
                    .focused($isFocused)
                    .submitLabel(.go)
                    .onSubmit(unlock)
                Button(isUnlocking ? "Unlocking…" : "Unlock", action: unlock).disabled(typed.isEmpty || isUnlocking)
            } footer: {
                VStack(alignment: .leading, spacing: 8) {
                    if let problem { Text(problem).foregroundStyle(.red).accessibilityIdentifier("problem") }
                    Text("Asked once. After this, Face ID, Touch ID or the iPhone's passcode opens the passwords.")
                }
            }
        }
        .navigationTitle("Master password")
        .presentationDetents([.medium, .large])
        .onAppear { isFocused = true }
    }

    private func unlock() {
        guard !typed.isEmpty, !isUnlocking else { return }
        let password = typed
        typed = ""
        problem = nil
        isUnlocking = true
        Task {
            do { try await model.unlock(row, with: password) } catch { problem = Problem(error).text }
            isUnlocking = false
        }
    }
}

extension View {
    /// The copies do not show in the app switcher.
    fileprivate func hiddenWhenInactive() -> some View { modifier(HiddenWhenInactive()) }
}

private struct HiddenWhenInactive: ViewModifier {
    @Environment(\.scenePhase) private var scenePhase

    func body(content: Content) -> some View {
        content.overlay {
            if scenePhase != .active {
                Color(.systemBackground).ignoresSafeArea()
                    .overlay { Image(systemName: "doc.on.clipboard").font(.largeTitle).foregroundStyle(.secondary) }
            }
        }
    }
}
