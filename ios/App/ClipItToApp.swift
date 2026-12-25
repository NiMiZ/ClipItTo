import SwiftUI

@main
struct ClipItToApp: App {
    @State private var model = Model()

    var body: some Scene {
        WindowGroup { ContentView(model: model) }
    }
}
