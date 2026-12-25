package com.openlegend.rpnova

import android.content.Context
import android.graphics.Rect
import android.os.Build
import android.os.Bundle
import android.system.Os
import android.util.Log
import android.view.KeyEvent
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.view.inputmethod.InputMethodManager
import org.libsdl.app.SDLActivity

class OpenLegendActivity : SDLActivity() {
    private external fun nativeOnSystemBackPressed()
    private var backForwardingToIme = false

    private fun readSoftKeyboardSnapshot(): SoftKeyboardSnapshot {
        val decorView = window?.decorView
        val imeInsetsVisible: Boolean? =
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                decorView?.rootWindowInsets?.isVisible(WindowInsets.Type.ime())
            } else {
                null
            }
        val textEdit = SDLActivity.mTextEdit
        val textEditVisible = textEdit != null && textEdit.visibility == View.VISIBLE
        // Read layoutParams first because SDL COMMAND_TEXTEDIT_HIDE shrinks it to 0x0
        // before the next layout pass updates View.getWidth()/getHeight().
        val textEditWidth = textEdit?.layoutParams?.width ?: textEdit?.width ?: 0
        val textEditHeight = textEdit?.layoutParams?.height ?: textEdit?.height ?: 0
        val textEditHasFocus = textEdit?.hasFocus() == true
        val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
        val immAcceptingText = imm?.isAcceptingText == true
        val visibleFrame = Rect()
        val rootHeightPx = decorView?.height ?: 0
        val visibleFrameBottomPx =
            if (decorView != null && rootHeightPx > 0) {
                decorView.getWindowVisibleDisplayFrame(visibleFrame)
                visibleFrame.bottom
            } else {
                0
            }
        return SoftKeyboardSnapshot(
            imeInsetsVisible = imeInsetsVisible,
            textEditVisible = textEditVisible,
            textEditWidth = textEditWidth,
            textEditHeight = textEditHeight,
            textEditHasFocus = textEditHasFocus,
            immAcceptingText = immAcceptingText,
            rootHeightPx = rootHeightPx,
            visibleFrameBottomPx = visibleFrameBottomPx,
        )
    }

    private fun isSoftKeyboardVisible(): Boolean {
        return SystemBackImePolicy.isSoftKeyboardVisible(readSoftKeyboardSnapshot())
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
            val decision = SystemBackImePolicy.decideBackKey(
                actionDown = event.action == KeyEvent.ACTION_DOWN,
                actionUp = event.action == KeyEvent.ACTION_UP,
                repeatCount = event.repeatCount,
                softKeyboardVisible = isSoftKeyboardVisible(),
                forwardingToIme = backForwardingToIme,
            )
            backForwardingToIme = decision.nextForwardingToIme
            return when (decision.action) {
                BackKeyAction.FORWARD_TO_IME -> super.dispatchKeyEvent(event)
                BackKeyAction.DISPATCH_TO_GAME -> {
                    dispatchSystemBack()
                    true
                }
                BackKeyAction.CONSUME_NOOP -> true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    @Deprecated("Deprecated in Java")
    @Suppress("DEPRECATION")
    override fun onBackPressed() {
        if (isSoftKeyboardVisible()) {
            super.onBackPressed()
            return
        }
        dispatchSystemBack()
    }

    override fun onPause() {
        backForwardingToIme = false
        super.onPause()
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
