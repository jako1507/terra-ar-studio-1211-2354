package com.terra.arstudio

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.net.Uri
import android.opengl.GLSurfaceView
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import com.google.android.material.button.MaterialButton
import com.google.android.material.progressindicator.CircularProgressIndicator
import com.google.android.material.slider.Slider
import com.google.ar.core.ArCoreApk
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.util.Locale
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

class MainActivity : AppCompatActivity(), GLSurfaceView.Renderer {

    companion object {
        init { System.loadLibrary("terra_ar") }
        private const val MAX_MODEL_BYTES = 200L * 1024 * 1024
    }

    private lateinit var glView: GLSurfaceView
    private lateinit var tvStatus: TextView
    private lateinit var progress: CircularProgressIndicator
    private lateinit var sliderLength: Slider
    private lateinit var sliderWidth: Slider
    private lateinit var sliderHeight: Slider
    private lateinit var sliderRotation: Slider
    private lateinit var sliderElevation: Slider
    private lateinit var tvLenVal: TextView
    private lateinit var tvWidVal: TextView
    private lateinit var tvHeiVal: TextView
    private lateinit var tvRotVal: TextView
    private lateinit var tvEleVal: TextView

    private var installRequested = false
    private var arReady = false
    private var arResumed = false
    private val handler = Handler(Looper.getMainLooper())
    private val statusRunnable = object : Runnable {
        override fun run() {
            tvStatus.text = nativeGetStatus()
            handler.postDelayed(this, 300)
        }
    }

    // ---- Native ko'prik (C++20 dvigatel) ----
    private external fun nativeInit(ctx: Context)
    private external fun nativeOnResume()
    private external fun nativeOnPause()
    private external fun nativeOnSurfaceCreated()
    private external fun nativeOnSurfaceChanged(w: Int, h: Int)
    private external fun nativeOnDrawFrame(rotation: Int)
    private external fun nativeOnTap(x: Float, y: Float)
    private external fun nativeLoadModel(buf: ByteBuffer, name: String): String
    private external fun nativeSetParams(l: Float, w: Float, h: Float, rot: Float, elev: Float)
    private external fun nativeGetStatus(): String
    private external fun nativeResetAnchor()
    private external fun nativePlaceCenter()
    private external fun nativeDestroyGL()
    private external fun nativeDestroy()

    private val permissionLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            if (granted) startAr()
            else {
                Toast.makeText(this, R.string.camera_needed, Toast.LENGTH_LONG).show()
                tvStatus.text = getString(R.string.camera_needed)
            }
        }

    private val openDocument =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
            uri?.let { loadModel(it) }
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContentView(R.layout.activity_main)

        glView = findViewById(R.id.glSurface)
        tvStatus = findViewById(R.id.tvStatus)
        progress = findViewById(R.id.progress)
        sliderLength = findViewById(R.id.sliderLength)
        sliderWidth = findViewById(R.id.sliderWidth)
        sliderHeight = findViewById(R.id.sliderHeight)
        sliderRotation = findViewById(R.id.sliderRotation)
        sliderElevation = findViewById(R.id.sliderElevation)
        tvLenVal = findViewById(R.id.tvLenVal)
        tvWidVal = findViewById(R.id.tvWidVal)
        tvHeiVal = findViewById(R.id.tvHeiVal)
        tvRotVal = findViewById(R.id.tvRotVal)
        tvEleVal = findViewById(R.id.tvEleVal)

        nativeInit(applicationContext)

        glView.setEGLContextClientVersion(3)
        glView.setEGLConfigChooser(8, 8, 8, 8, 24, 8)
        glView.preserveEGLContextOnPause = true
        glView.setRenderer(this)
        glView.renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
        glView.setOnTouchListener { v, e ->
            if (e.action == MotionEvent.ACTION_DOWN) {
                v.performClick()
                val x = e.x; val y = e.y
                glView.queueEvent { nativeOnTap(x, y) }
            }
            true
        }

        val listener = Slider.OnChangeListener { _, _, _ -> pushParams() }
        sliderLength.addOnChangeListener(listener)
        sliderWidth.addOnChangeListener(listener)
        sliderHeight.addOnChangeListener(listener)
        sliderRotation.addOnChangeListener(listener)
        sliderElevation.addOnChangeListener(listener)

        findViewById<MaterialButton>(R.id.btnLoad).setOnClickListener {
            openDocument.launch(arrayOf("*/*"))
        }
        findViewById<MaterialButton>(R.id.btnPlace).setOnClickListener { nativePlaceCenter() }
        findViewById<MaterialButton>(R.id.btnReset).setOnClickListener {
            nativeResetAnchor()
            Toast.makeText(this, R.string.anchor_reset, Toast.LENGTH_SHORT).show()
        }
        pushParams()
    }

    private fun pushParams() {
        tvLenVal.text = String.format(Locale.US, "%.1f m", sliderLength.value)
        tvWidVal.text = String.format(Locale.US, "%.1f m", sliderWidth.value)
        tvHeiVal.text = String.format(Locale.US, "%.1f m", sliderHeight.value)
        tvRotVal.text = String.format(Locale.US, "%.0f°", sliderRotation.value)
        tvEleVal.text = String.format(Locale.US, "%.1f m", sliderElevation.value)
        nativeSetParams(
            sliderLength.value, sliderWidth.value, sliderHeight.value,
            sliderRotation.value, sliderElevation.value
        )
    }

    override fun onResume() {
        super.onResume()
        if (!arReady) {
            try {
                when (ArCoreApk.getInstance().requestInstall(this, !installRequested)) {
                    ArCoreApk.InstallStatus.INSTALL_REQUESTED -> {
                        installRequested = true
                        return
                    }
                    ArCoreApk.InstallStatus.INSTALLED -> {
                        arReady = true
                        startAr()
                    }
                }
            } catch (e: Exception) {
                Toast.makeText(this, R.string.arcore_unavailable, Toast.LENGTH_LONG).show()
                finish()
                return
            }
        } else {
            startAr()
        }
        handler.post(statusRunnable)
    }

    private fun startAr() {
        if (ContextCompat.checkSelfPermission(this, Manifest.permission.CAMERA)
            == PackageManager.PERMISSION_GRANTED
        ) {
            if (!arResumed) {
                glView.onResume()
                nativeOnResume()
                arResumed = true
            }
        } else {
            permissionLauncher.launch(Manifest.permission.CAMERA)
        }
    }

    override fun onPause() {
        handler.removeCallbacks(statusRunnable)
        if (arResumed) {
            glView.onPause()
            nativeOnPause()
            arResumed = false
        }
        super.onPause()
    }

    override fun onDestroy() {
        // GL resurslari kontekst tirik bo'lsa tozalanadi; aks holda tizim
        // EGL kontekst bilan birga avtomatik bo'shatadi (leak yo'q).
        glView.queueEvent { nativeDestroyGL() }
        nativeDestroy()
        super.onDestroy()
    }

    // ---- GLSurfaceView.Renderer (GL thread) ----
    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) = nativeOnSurfaceCreated()
    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) = nativeOnSurfaceChanged(width, height)
    override fun onDrawFrame(gl: GL10?) {
        @Suppress("DEPRECATION")
        val rotation = windowManager.defaultDisplay.rotation
        nativeOnDrawFrame(rotation)
    }

    // ---- SAF orqali model yuklash: fayl oqimi to'g'ridan-to'g'ri C++ xotirasiga ----
    private fun loadModel(uri: Uri) {
        progress.visibility = View.VISIBLE
        lifecycleScope.launch {
            val result = withContext(Dispatchers.IO) {
                try {
                    val name = displayName(uri)
                    val bytes = contentResolver.openInputStream(uri)?.use { ins ->
                        val out = ByteArrayOutputStream()
                        val chunk = ByteArray(1 shl 16)
                        var total = 0L
                        while (true) {
                            val n = ins.read(chunk)
                            if (n <= 0) break
                            total += n
                            if (total > MAX_MODEL_BYTES)
                                throw IllegalStateException("Fayl 200MB limitdan katta")
                            out.write(chunk, 0, n)
                        }
                        out.toByteArray()
                    } ?: throw IllegalStateException("Fayl oqimi ochilmadi")
                    val buf = ByteBuffer.allocateDirect(bytes.size)
                    buf.put(bytes)
                    buf.rewind()
                    nativeLoadModel(buf, name)
                } catch (e: Exception) {
                    "Xato: ${e.message ?: e.javaClass.simpleName}"
                }
            }
            progress.visibility = View.GONE
            Toast.makeText(this@MainActivity, result, Toast.LENGTH_LONG).show()
        }
    }

    private fun displayName(uri: Uri): String {
        try {
            contentResolver.query(uri, null, null, null, null)?.use { c ->
                val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0 && c.moveToFirst()) return c.getString(idx) ?: "model.glb"
            }
        } catch (_: Exception) { }
        return uri.lastPathSegment?.substringAfterLast('/') ?: "model.glb"
    }
}
