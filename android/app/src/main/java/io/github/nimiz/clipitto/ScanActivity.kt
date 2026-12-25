package io.github.nimiz.clipitto

import android.Manifest.permission.CAMERA
import android.annotation.SuppressLint
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager.PERMISSION_GRANTED
import android.graphics.ImageFormat
import android.hardware.camera2.CameraAccessException
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.media.Image
import android.media.ImageReader
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.util.Size
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowInsets
import android.widget.FrameLayout
import android.widget.TextView
import android.widget.Toast
import com.google.zxing.BinaryBitmap
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.ReaderException
import com.google.zxing.common.HybridBinarizer
import com.google.zxing.qrcode.QRCodeReader

/** Reads the pairing code with the camera. The pictures are looked at in memory only; the result is the text of the code. */
class ScanActivity : Activity(), SurfaceHolder.Callback {
    /** One use of the camera, from the preview's surface to leaving the screen. */
    private class Session(val reader: ImageReader) {
        val thread = HandlerThread("scan").apply { start() }
        val handler = Handler(thread.looper)
        var camera: CameraDevice? = null
        var closed = false

        fun close() {
            closed = true
            camera?.close()
            handler.post { // after a picture that is being read
                reader.close()
                thread.quitSafely()
            }
        }
    }

    private lateinit var preview: SurfaceView
    private lateinit var cameraId: String
    private lateinit var size: Size
    private var session: Session? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_scan)
        findViewById<View>(R.id.root).setOnApplyWindowInsetsListener { view, insets ->
            val bars = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
            view.setPadding(bars.left, bars.top, bars.right, bars.bottom)
            WindowInsets.CONSUMED
        }
        preview = findViewById(R.id.preview)
        if (checkSelfPermission(CAMERA) == PERMISSION_GRANTED) {
            prepare()
        } else if (savedInstanceState == null) { // else the question is still on the screen
            requestPermissions(arrayOf(CAMERA), 0)
        }
    }

    override fun onRequestPermissionsResult(request: Int, permissions: Array<String>, results: IntArray) {
        if (results.firstOrNull() == PERMISSION_GRANTED) prepare() else giveUp(R.string.scan_not_allowed)
    }

    // Finds the camera and a picture size, and shows the preview; the surface then starts the camera.
    private fun prepare() {
        val manager = getSystemService(CameraManager::class.java)
        try {
            val ids = manager.cameraIdList
            cameraId = ids.firstOrNull {
                manager.getCameraCharacteristics(it)[CameraCharacteristics.LENS_FACING] == CameraCharacteristics.LENS_FACING_BACK
            } ?: ids.firstOrNull() ?: return giveUp(R.string.scan_no_camera)
            val about = manager.getCameraCharacteristics(cameraId)
            val sizes = about[CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP] ?: return giveUp(R.string.scan_no_camera)
            val shown = sizes.getOutputSizes(SurfaceHolder::class.java).orEmpty().toSet()
            size = sizes.getOutputSizes(ImageFormat.YUV_420_888).orEmpty()
                .filter { it in shown && it.width <= MAX_WIDTH && it.height <= MAX_HEIGHT }
                .maxByOrNull { it.width * it.height } ?: return giveUp(R.string.scan_no_camera)
            fit((about[CameraCharacteristics.SENSOR_ORIENTATION] ?: 0) % 180 != 0)
        } catch (e: CameraAccessException) {
            return giveUp(R.string.scan_no_camera)
        }
        preview.holder.setFixedSize(size.width, size.height)
        preview.holder.addCallback(this)
        preview.visibility = View.VISIBLE
    }

    // The preview keeps the shape of the picture. Android turns it with the screen by itself, but not its frame.
    private fun fit(sensorTurned: Boolean) {
        val screenTurned = display?.rotation.let { it == android.view.Surface.ROTATION_90 || it == android.view.Surface.ROTATION_270 }
        val upright = sensorTurned != screenTurned
        val width = if (upright) size.height else size.width
        val height = if (upright) size.width else size.height
        findViewById<View>(R.id.frame).addOnLayoutChangeListener { frame, left, top, right, bottom, _, _, _, _ ->
            val scale = minOf((right - left).toFloat() / width, (bottom - top).toFloat() / height)
            val params = preview.layoutParams as FrameLayout.LayoutParams
            val fitted = Size((width * scale).toInt(), (height * scale).toInt())
            if (params.width != fitted.width || params.height != fitted.height) {
                params.width = fitted.width
                params.height = fitted.height
                frame.post { preview.layoutParams = params }
            }
        }
    }

    // --- The camera runs as long as the preview has its surface

    override fun surfaceCreated(holder: SurfaceHolder) = Unit

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        if (session == null && width == size.width && height == size.height) start(holder)
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) = stop()

    override fun onPause() {
        super.onPause()
        stop()
    }

    override fun onResume() {
        super.onResume()
        // Back from a screen that only covered this one: the surface is still there.
        if (::size.isInitialized && session == null && preview.holder.surface.isValid && preview.holder.surfaceFrame.width() == size.width) {
            start(preview.holder)
        }
    }

    private fun stop() {
        session?.close()
        session = null
    }

    @SuppressLint("MissingPermission") // prepare() runs only with it, and Android ends the app when it is taken away
    private fun start(holder: SurfaceHolder) {
        val reader = ImageReader.newInstance(size.width, size.height, ImageFormat.YUV_420_888, 2)
        val current = Session(reader)
        session = current
        reader.setOnImageAvailableListener({ from ->
            val text = from.acquireLatestImage()?.use(::read)
            if (text != null) runOnUiThread { if (session === current) found(text) }
        }, current.handler)
        try {
            getSystemService(CameraManager::class.java).openCamera(cameraId, mainExecutor, object : CameraDevice.StateCallback() {
                override fun onOpened(camera: CameraDevice) {
                    current.camera = camera
                    if (current.closed) camera.close() else film(camera, current, holder)
                }

                override fun onDisconnected(camera: CameraDevice) = lost(camera)
                override fun onError(camera: CameraDevice, error: Int) = lost(camera)

                private fun lost(camera: CameraDevice) {
                    camera.close()
                    if (session === current) giveUp(R.string.scan_no_camera)
                }
            })
        } catch (e: CameraAccessException) {
            giveUp(R.string.scan_no_camera)
        }
    }

    private fun film(camera: CameraDevice, current: Session, holder: SurfaceHolder) {
        val targets = listOf(holder.surface, current.reader.surface)
        val callback = object : CameraCaptureSession.StateCallback() {
            override fun onConfigured(capture: CameraCaptureSession) {
                if (current.closed) return
                try {
                    val request = camera.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW)
                    targets.forEach(request::addTarget)
                    request.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE)
                    capture.setRepeatingRequest(request.build(), null, null)
                } catch (e: CameraAccessException) {
                    giveUp(R.string.scan_no_camera)
                }
            }

            override fun onConfigureFailed(capture: CameraCaptureSession) {
                if (session === current) giveUp(R.string.scan_no_camera)
            }
        }
        try {
            camera.createCaptureSession(
                SessionConfiguration(SessionConfiguration.SESSION_REGULAR, targets.map(::OutputConfiguration), mainExecutor, callback),
            )
        } catch (e: CameraAccessException) {
            giveUp(R.string.scan_no_camera)
        }
    }

    // --- The code

    private val qr = QRCodeReader()
    private var grey = ByteArray(0)

    /** On the session's thread: the text of a QR code in the picture, whichever way up it is. */
    private fun read(image: Image): String? {
        val plane = image.planes[0] // the brightness, one byte per pixel
        val bytes = plane.buffer
        val needed = plane.rowStride * image.height
        if (grey.size != needed) grey = ByteArray(needed)
        bytes.get(grey, 0, minOf(needed, bytes.remaining())) // the last row can end early
        val source = PlanarYUVLuminanceSource(grey, plane.rowStride, image.height, 0, 0, image.width, image.height, false)
        return try {
            qr.decode(BinaryBitmap(HybridBinarizer(source))).text
        } catch (e: ReaderException) {
            null // nearly every picture: no code in it
        }
    }

    private fun found(text: String) {
        if (PairingCode.fromLink(text) == null) {
            findViewById<TextView>(R.id.hint).setText(R.string.scan_other)
            return
        }
        stop()
        setResult(RESULT_OK, Intent().putExtra(CODE, text))
        finish()
    }

    private fun giveUp(why: Int) {
        Toast.makeText(this, why, Toast.LENGTH_LONG).show()
        finish()
    }

    companion object {
        const val CODE = "code"
        private const val MAX_WIDTH = 1920
        private const val MAX_HEIGHT = 1080
    }
}
