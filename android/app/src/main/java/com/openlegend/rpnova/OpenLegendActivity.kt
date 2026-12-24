package com.openlegend.rpnova

import android.os.Build
import android.os.Bundle
import android.system.Os
import android.util.Log
import android.view.KeyEvent
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import org.libsdl.app.SDLActivity

class OpenLegendActivity : SDLActivity() {
    private external fun nativeOnSystemBackPressed()

    private fun isTextInputActive(): Boolean {
        val textEdit = SDLActivity.mTextEdit
        return textEdit != null && textEdit.visibility == View.VISIBLE
    }

    private fun dispatchSystemBack(): Boolean {
        return try {
            nativeOnSystemBackPressed()
            true
        } catch (_: UnsatisfiedLinkError) {
            false
        }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_BACK) {
            if (isTextInputActive()) {
                return super.dispatchKeyEvent(event)
            }
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                dispatchSystemBack()
            }
            return true
        }
        return super.dispatchKeyEvent(event)
    }

    @Deprecated("Deprecated in Java")
    @Suppress("DEPRECATION")
    override fun onBackPressed() {
        if (isTextInputActive()) {
            super.onBackPressed()
            return
        }
        dispatchSystemBack()
    }

    override fun getLibraries(): Array<String> {
        return arrayOf("SDL3", "openlegend")
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        val rootDir = intent.getStringExtra(StorageSetup.EXTRA_ROOT_DIR)
            ?.takeIf { it.isNotBlank() }
            ?: StorageSetup.DEFAULT_SHARED_ROOT_PATH
        Os.setenv("OPENLEGEND_ANDROID_ROOT", rootDir, true)

        val buildInfo = "${BuildConfig.GIT_COMMIT} ${BuildConfig.BUILD_TIME}"
        Log.i("OpenLegend", "APK build version=$buildInfo")
        Os.setenv("OPENLEGEND_BUILD_INFO", buildInfo, true)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        super.onCreate(savedInstanceState)
        applyImmersiveFullscreen()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            applyImmersiveFullscreen()
        }
    }

    private fun applyImmersiveFullscreen() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setDecorFitsSystemWindows(false)
            window.insetsController?.let { controller ->
                controller.hide(WindowInsets.Type.systemBars())
                controller.systemBarsBehavior =
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        } else {
            @Suppress("DEPRECATION")
            window.decorView.systemUiVisibility =
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                    View.SYSTEM_UI_FLAG_FULLSCREEN or
                    View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                    View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
                    View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
                    View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
        }
    }
}
