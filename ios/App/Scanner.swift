import AVFoundation
import SwiftUI

/// The rear camera, looking for QR codes. iOS reads them itself; no picture is kept.
struct ScannerView: UIViewRepresentable {
    let onLink: (String) -> Void
    let onProblem: (String) -> Void

    func makeCoordinator() -> Scanner { Scanner() }

    func makeUIView(context: Context) -> PreviewView {
        let view = PreviewView()
        view.preview.session = context.coordinator.session
        view.preview.videoGravity = .resizeAspectFill
        context.coordinator.onLink = onLink
        context.coordinator.start(onProblem)
        return view
    }

    func updateUIView(_ view: PreviewView, context: Context) { context.coordinator.onLink = onLink }

    static func dismantleUIView(_ view: PreviewView, coordinator: Scanner) { coordinator.stop() }

    final class PreviewView: UIView {
        override class var layerClass: AnyClass { AVCaptureVideoPreviewLayer.self }
        var preview: AVCaptureVideoPreviewLayer { layer as! AVCaptureVideoPreviewLayer }
    }
}

final class Scanner: NSObject, AVCaptureMetadataOutputObjectsDelegate, @unchecked Sendable {
    let session = AVCaptureSession()
    var onLink: (String) -> Void = { _ in } // main thread
    private var last: String?
    private var isStopped = false // on `queue`
    private let queue = DispatchQueue(label: "clipitto.camera") // starting the camera takes long

    func start(_ onProblem: @escaping (String) -> Void) {
        AVCaptureDevice.requestAccess(for: .video) { [self] allowed in
            queue.async { [self] in
                let problem = allowed ? run() : "ClipItTo may not use the camera. Allow it in the Settings app, or type the code."
                if let problem { DispatchQueue.main.async { onProblem(problem) } }
            }
        }
    }

    private func run() -> String? {
        guard !isStopped else { return nil }
        let output = AVCaptureMetadataOutput()
        guard let camera = AVCaptureDevice.default(for: .video), let input = try? AVCaptureDeviceInput(device: camera),
              session.canAddInput(input), session.canAddOutput(output) else {
            return "The camera could not be used. Type the code instead."
        }
        session.addInput(input)
        session.addOutput(output)
        output.setMetadataObjectsDelegate(self, queue: .main)
        output.metadataObjectTypes = [.qr]
        session.startRunning()
        return nil
    }

    func stop() {
        queue.async { [self] in
            isStopped = true
            session.stopRunning()
        }
    }

    func metadataOutput(_ output: AVCaptureMetadataOutput, didOutput objects: [AVMetadataObject], from connection: AVCaptureConnection) {
        guard let link = (objects.first as? AVMetadataMachineReadableCodeObject)?.stringValue, link != last else { return }
        last = link // seen many times a second
        onLink(link)
    }
}
